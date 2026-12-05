#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Terra Nova Control Center — Cross-platform Qt6 (PySide6 / PyQt6) GUI & WB32 DFU Flasher
for the Dark Project ALU81A Terra Nova (V1, ANSI 81-key, Westberry Tech WB32FQ95).

Supported Operating Systems (with native OS integrations):
  - macOS:   Native Cocoa HiDPI, Homebrew libhidapi & wb32-dfu-updater_cli auto-detection,
             osascript active-window daemon, main-thread IOKit HID lifecycle.
  - Windows: Native Win10/11 dark titlebar (DwmSetWindowAttribute), CREATE_NO_WINDOW DFU execution,
             Win32 GetForegroundWindow daemon, Zadig WinUSB DFU guidance.
  - Linux:   X11 / Wayland (Hyprland, Sway/i3, KDE, xdotool, xprop) active-window daemon,
             automatic udev rule detection & one-click 99-terra-nova.rules helper.

Hardware Target ONLY:
  - Dark Project ALU81A Terra Nova (V1, ANSI 81-key 6x15, g3ms Moonstone switches)
  - MCU: Westberry Tech WB32FQ95 (ARM Cortex-M3, 36 KB physical / 28 KB linker-usable SRAM, 256 KB Flash)
  - USB: 0x342D:0xE40B (RawHID 0xFF60 wired + 2.4GHz dongle) / 0x342D:0xDFA0 (ROM DFU)
"""

from __future__ import annotations

from dataclasses import dataclass
from datetime import datetime
import hashlib
import json
from pathlib import Path
import queue
import struct
import subprocess
import sys
import threading
import time
from typing import Any, Callable, Optional

# Allow running directly as `python host/terra_nova_gui.py` or imported from tests
_THIS_DIR = Path(__file__).resolve().parent
if str(_THIS_DIR) not in sys.path:
    sys.path.insert(0, str(_THIS_DIR))

from os_platform import (  # noqa: E402
    LINUX_UDEV_RULES,
    apply_qt_window_os_polish,
    check_os_hid_permissions,
    dfu_install_instructions,
    find_wb32_dfu_cli,
    platform_id,
    platform_label,
    subprocess_creation_flags,
)
from terra_nova_ctl import (  # noqa: E402
    CUSTOM_THEME_PRESETS,
    DEV_NAMES,
    MATRIX_KEY_NAMES,
    SOCD_MODE_NAMES,
    THEME_NAMES,
    CS2GsiTracker,
    SwitchHealthReport,
    TerraNovaHID,
    TerraNovaStatus,
    TrainerSessionStats,
    _import_hid,
    _start_cs2_gsi_server,
    get_foreground_app,
    match_app_layer,
    theme_for_hour,
)

REPO_ROOT = _THIS_DIR.parent

# WB32FQ95 memory map bounds for safe pre-flash validation
WB32_FLASH_BASE = 0x08000000
WB32_FLASH_LIMIT = 0x08020000  # 128 KB firmware partition target (256 KB die)
WB32_SRAM_BASE = 0x20000000
WB32_SRAM_LIMIT = 0x20007000   # 28 KB safe SRAM ceiling (matches stock linker map)
WB32_MIN_BIN_BYTES = 4096
WB32_MAX_BIN_BYTES = 126976    # 124 KB max (4 KB safety margin below 128 KB)


@dataclass
class FirmwareValidationResult:
    valid: bool
    message: str
    size_bytes: int = 0
    msp: int = 0
    reset_handler: int = 0
    sha256: str = ""


def validate_wb32_firmware_binary(path: Path) -> FirmwareValidationResult:
    """Verify a .bin file is a valid Cortex-M3 / WB32FQ95 firmware image before flashing."""
    try:
        if not path.exists() or not path.is_file():
            return FirmwareValidationResult(False, f"File not found: {path}")
        data = path.read_bytes()
    except OSError as exc:
        return FirmwareValidationResult(False, f"Unable to read file: {exc}")

    size = len(data)
    if size < WB32_MIN_BIN_BYTES:
        return FirmwareValidationResult(False, f"Binary too small ({size} B < {WB32_MIN_BIN_BYTES} B)", size_bytes=size)
    if size > WB32_MAX_BIN_BYTES:
        return FirmwareValidationResult(
            False,
            f"Binary too large ({size} B > {WB32_MAX_BIN_BYTES} B safety ceiling)",
            size_bytes=size,
        )

    msp, reset_vec = struct.unpack_from("<2I", data, 0)
    if not (WB32_SRAM_BASE < msp <= WB32_SRAM_LIMIT) or (msp & 0x3) != 0:
        return FirmwareValidationResult(
            False,
            f"Invalid Cortex-M3 Initial MSP 0x{msp:08X} (expected 4-byte aligned in 0x20000004..0x20007000)",
            size_bytes=size,
            msp=msp,
            reset_handler=reset_vec,
        )
    if not (WB32_FLASH_BASE < reset_vec < WB32_FLASH_LIMIT) or (reset_vec & 0x1) == 0:
        return FirmwareValidationResult(
            False,
            f"Invalid Thumb Reset Handler 0x{reset_vec:08X} (expected odd addr in 0x08000001..0x0801FFFF)",
            size_bytes=size,
            msp=msp,
            reset_handler=reset_vec,
        )

    digest = hashlib.sha256(data).hexdigest()
    return FirmwareValidationResult(
        True,
        f"Valid WB32FQ95 Cortex-M3 image ({size:,} B · MSP=0x{msp:08X} · Reset=0x{reset_vec:08X})",
        size_bytes=size,
        msp=msp,
        reset_handler=reset_vec,
        sha256=digest,
    )


def parse_dfu_list_output(output: str) -> tuple[bool, str]:
    """Parse `wb32-dfu-updater_cli -l` output for Terra Nova WB32 ROM DFU (0x342D:0xDFA0)."""
    for line in output.splitlines():
        low = line.lower()
        if "found dfu" in low and ("342d" in low and "dfa0" in low):
            return True, line.strip()
        if "found dfu" in low:
            return False, f"Other DFU device found (NOT 0x342D:0xDFA0): {line.strip()}"
    return False, "No WB32 DFU device detected (0x342D:0xDFA0)"


def find_default_firmware_bin() -> Optional[Path]:
    """Locate bundled prebuilt or locally compiled darkproject_terra_nova_vial.bin."""
    candidates = [
        REPO_ROOT / "prebuilt" / "darkproject_terra_nova_vial.bin",
        REPO_ROOT / "vial-qmk" / "darkproject_terra_nova_vial.bin",
    ]
    for p in candidates:
        if p.exists() and p.is_file():
            return p
    return None


# Exact Terra Nova ANSI 81-key geometry: (row, col, label, x_u, y_u, w_u)
TERRA_NOVA_81_LAYOUT: list[tuple[int, int, str, float, float, float]] = [
    # Row 0: Esc, F1..F12, Del
    (0, 0, "Esc", 0.0, 0.0, 1.0), (0, 1, "F1", 1.5, 0.0, 1.0), (0, 2, "F2", 2.5, 0.0, 1.0),
    (0, 3, "F3", 3.5, 0.0, 1.0), (0, 4, "F4", 4.5, 0.0, 1.0), (0, 5, "F5", 6.0, 0.0, 1.0),
    (0, 6, "F6", 7.0, 0.0, 1.0), (0, 7, "F7", 8.0, 0.0, 1.0), (0, 8, "F8", 9.0, 0.0, 1.0),
    (0, 9, "F9", 10.5, 0.0, 1.0), (0, 10, "F10", 11.5, 0.0, 1.0), (0, 11, "F11", 12.5, 0.0, 1.0),
    (0, 12, "F12", 13.5, 0.0, 1.0), (0, 13, "Del", 15.0, 0.0, 1.0),
    # Row 1: ~, 1..0, -, =, Bspc(2u), Home
    (1, 0, "~", 0.0, 1.0, 1.0), (1, 1, "1", 1.0, 1.0, 1.0), (1, 2, "2", 2.0, 1.0, 1.0),
    (1, 3, "3", 3.0, 1.0, 1.0), (1, 4, "4", 4.0, 1.0, 1.0), (1, 5, "5", 5.0, 1.0, 1.0),
    (1, 6, "6", 6.0, 1.0, 1.0), (1, 7, "7", 7.0, 1.0, 1.0), (1, 8, "8", 8.0, 1.0, 1.0),
    (1, 9, "9", 9.0, 1.0, 1.0), (1, 10, "0", 10.0, 1.0, 1.0), (1, 11, "-", 11.0, 1.0, 1.0),
    (1, 12, "=", 12.0, 1.0, 1.0), (1, 13, "Bspc", 13.0, 1.0, 2.0), (1, 14, "Home", 15.0, 1.0, 1.0),
    # Row 2: Tab(1.5u), Q..], \(1.5u), End
    (2, 0, "Tab", 0.0, 2.0, 1.5), (2, 1, "Q", 1.5, 2.0, 1.0), (2, 2, "W", 2.5, 2.0, 1.0),
    (2, 3, "E", 3.5, 2.0, 1.0), (2, 4, "R", 4.5, 2.0, 1.0), (2, 5, "T", 5.5, 2.0, 1.0),
    (2, 6, "Y", 6.5, 2.0, 1.0), (2, 7, "U", 7.5, 2.0, 1.0), (2, 8, "I", 8.5, 2.0, 1.0),
    (2, 9, "O", 9.5, 2.0, 1.0), (2, 10, "P", 10.5, 2.0, 1.0), (2, 11, "[", 11.5, 2.0, 1.0),
    (2, 12, "]", 12.5, 2.0, 1.0), (2, 13, "\\", 13.5, 2.0, 1.5), (2, 14, "End", 15.0, 2.0, 1.0),
    # Row 3: Caps(1.75u), A..', Enter(2.25u), PgUp
    (3, 0, "Caps", 0.0, 3.0, 1.75), (3, 1, "A", 1.75, 3.0, 1.0), (3, 2, "S", 2.75, 3.0, 1.0),
    (3, 3, "D", 3.75, 3.0, 1.0), (3, 4, "F", 4.75, 3.0, 1.0), (3, 5, "G", 5.75, 3.0, 1.0),
    (3, 6, "H", 6.75, 3.0, 1.0), (3, 7, "J", 7.75, 3.0, 1.0), (3, 8, "K", 8.75, 3.0, 1.0),
    (3, 9, "L", 9.75, 3.0, 1.0), (3, 10, ";", 10.75, 3.0, 1.0), (3, 11, "'", 11.75, 3.0, 1.0),
    (3, 12, "Enter", 12.75, 3.0, 2.25), (3, 13, "PgUp", 15.0, 3.0, 1.0),
    # Row 4: LShift(2.25u), Z../, RShift(1.75u), Up, PgDn
    (4, 0, "LShift", 0.0, 4.0, 2.25), (4, 1, "Z", 2.25, 4.0, 1.0), (4, 2, "X", 3.25, 4.0, 1.0),
    (4, 3, "C", 4.25, 4.0, 1.0), (4, 4, "V", 5.25, 4.0, 1.0), (4, 5, "B", 6.25, 4.0, 1.0),
    (4, 6, "N", 7.25, 4.0, 1.0), (4, 7, "M", 8.25, 4.0, 1.0), (4, 8, ",", 9.25, 4.0, 1.0),
    (4, 9, ".", 10.25, 4.0, 1.0), (4, 10, "/", 11.25, 4.0, 1.0), (4, 11, "RShift", 12.25, 4.0, 1.75),
    (4, 12, "Up", 14.0, 4.0, 1.0), (4, 13, "PgDn", 15.0, 4.0, 1.0),
    # Row 5: LCtrl..Space(6.25u)..Arrows
    (5, 0, "LCtrl", 0.0, 5.0, 1.25), (5, 1, "Win", 1.25, 5.0, 1.25), (5, 2, "Alt", 2.5, 5.0, 1.25),
    (5, 3, "Space", 3.75, 5.0, 6.25), (5, 10, "RAlt", 10.0, 5.0, 1.0), (5, 11, "Fn", 11.0, 5.0, 1.0),
    (5, 12, "Left", 13.0, 5.0, 1.0), (5, 13, "Down", 14.0, 5.0, 1.0), (5, 14, "Right", 15.0, 5.0, 1.0),
]

FN_SHORTCUT_INFO: dict[tuple[int, int], tuple[str, str]] = {
    (0, 0): ("#14E85A", "Fn + Esc (hold): Live Battery % Bar (1–0)"),
    (0, 1): ("#28DCFF", "Fn + F1: Screen Brightness Down"),
    (0, 2): ("#28DCFF", "Fn + F2: Screen Brightness Up"),
    (0, 4): ("#FF2D46", "Fn + F4: Record Dynamic Macro 1 (RAM)"),
    (0, 5): ("#32FF8C", "Fn + F5: Play Dynamic Macro 1 (RAM)"),
    (0, 6): ("#FFAF23", "Fn + F6: Stop Dynamic Macro Recording"),
    (0, 7): ("#28DCFF", "Fn + F7: Media Previous"),
    (0, 8): ("#28DCFF", "Fn + F8: Media Play / Pause"),
    (0, 9): ("#28DCFF", "Fn + F9: Media Next"),
    (0, 10): ("#28DCFF", "Fn + F10: Mute"),
    (0, 11): ("#28DCFF", "Fn + F11: Volume Down"),
    (0, 12): ("#28DCFF", "Fn + F12: Volume Up"),
    (0, 13): ("#FF2424", "Fn + Del (hold 3.0 s): Factory EEPROM Reset (EE_CLR)"),
    (1, 1): ("#287BFF", "Fn + 1: Bluetooth 1 (hold 3 s pair)"),
    (1, 2): ("#287BFF", "Fn + 2: Bluetooth 2 (hold 3 s pair)"),
    (1, 3): ("#287BFF", "Fn + 3: Bluetooth 3 (hold 3 s pair)"),
    (1, 4): ("#00DC46", "Fn + 4: 2.4 GHz Dongle (hold 3 s pair)"),
    (1, 5): ("#E2F0FF", "Fn + 5: Wired USB Mode"),
    (1, 6): ("#287BFF", "Fn + 6: Bluetooth 4 (hold 3 s pair)"),
    (1, 7): ("#287BFF", "Fn + 7: Bluetooth 5 (hold 3 s pair)"),
    (1, 13): ("#FF2424", "Fn + Backspace (hold 1.5 s): Enter WB32 DFU Bootloader"),
    (1, 14): ("#DC46FF", "Fn + Home: Soft RGB Off (keeps indicators alive)"),
    (2, 0): ("#28EBFF", "Fn + Tab (hold): Live Typing WPM Bar (1–0)"),
    (2, 1): ("#28DC8C", "Fn + Q: Repeat Key (QK_REP)"),
    (2, 2): ("#28DC8C", "Fn + W: Alternate Repeat Key (QK_AREP)"),
    (2, 4): ("#50C3FF", "Fn + R: Toggle Gentle Rain in Seascape"),
    (2, 10): ("#28DC8C", "Fn + P: Print Screen"),
    (2, 11): ("#28DC8C", "Fn + [: Scroll Lock"),
    (2, 12): ("#28DC8C", "Fn + ]: Pause"),
    (2, 14): ("#DC46FF", "Fn + End: Next RGB Mode (RAM)"),
    (3, 0): ("#28DC8C", "Fn + Caps: Caps Word Toggle"),
    (3, 2): ("#00FF8C", "Fn + S: Hardware Safe Mode (persisted USB write-lock)"),
    (3, 7): ("#FFA528", "Fn + J: Cycle Seascape Theme (Sunset / Night / Dawn / Custom)"),
    (3, 8): ("#DC46FF", "Fn + K: Activate Kanagawa Seascape Shader"),
    (3, 9): ("#82D7FF", "Fn + L: Layer Lock (60 s auto-unlock)"),
    (3, 13): ("#DC46FF", "Fn + PgUp: Previous RGB Mode"),
    (4, 1): ("#00EBFF", "Fn + Z: Cycle A+D 3-Mode SOCD (Game Mode only)"),
    (4, 2): ("#00EBFF", "Fn + X: Cycle W+S 3-Mode SOCD (Game Mode only)"),
    (4, 3): ("#B48232", "Fn + C: Toggle Debounce (Asym Moonstone / Sym Eager)"),
    (4, 4): ("#DCA832", "Fn + V: Cycle Debounce Window (5 / 3 / 8 ms)"),
    (4, 7): ("#F0DC9E", "Fn + M: Toggle Windows / macOS Base Layer (persistent)"),
    (4, 12): ("#DC46FF", "Fn + Up: RGB Brightness Up"),
    (5, 1): ("#FF9614", "Fn + Win: Toggle GUI/Win Lock"),
    (5, 12): ("#DC46FF", "Fn + Left: RGB Speed Down"),
    (5, 13): ("#DC46FF", "Fn + Down: RGB Brightness Down"),
    (5, 14): ("#DC46FF", "Fn + Right: RGB Speed Up"),
}


class BackgroundDaemonController:
    """In-process controllable active-window layer switcher + CS2 GSI bridge + auto-theme.
    Routes 100% of RawHID calls through `dispatch_hid` (HidWorkerThread) so libhidapi stays strictly single-threaded.
    """

    def __init__(
        self,
        dispatch_hid: Callable[[Callable[[TerraNovaHID], bool]], bool],
        config_path: Optional[Path],
        gsi_port: Optional[int],
        auto_theme: bool,
        on_log: Callable[[str], None],
    ) -> None:
        self._dispatch_hid = dispatch_hid
        self._config_path = config_path
        self._gsi_port = gsi_port
        self._auto_theme = auto_theme
        self._on_log = on_log
        self._stop = threading.Event()
        self._thread: Optional[threading.Thread] = None
        self._server: Any = None

    @property
    def running(self) -> bool:
        return self._thread is not None and self._thread.is_alive()

    def start(self) -> None:
        if self.running:
            return
        self._stop.clear()
        self._thread = threading.Thread(target=self._run, daemon=True)
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        if self._server is not None:
            try:
                self._server.shutdown()
                self._server.server_close()
            except Exception:
                pass
            self._server = None

    def _run(self) -> None:
        rules: dict[str, int] = {}
        tactical_apps: set[str] = {"cs2.exe", "csgo.exe", "cs2"}
        if self._config_path is not None and self._config_path.exists():
            try:
                cfg = json.loads(self._config_path.read_text(encoding="utf-8"))
                rules = {str(k): int(v) for k, v in cfg.get("app_layers", {}).items()}
                if "tactical_apps" in cfg:
                    tactical_apps = {str(a).strip().lower() for a in cfg["tactical_apps"]}
            except Exception as exc:
                self._on_log(f"Config load warning: {exc}")

        tracker = CS2GsiTracker()
        state_lock = threading.Lock()
        last_layer: Optional[int] = -1
        last_tactical: tuple[bool, int, int, bool, int, int, bool] = (False, 0, 0, False, 0, 0, False)
        last_theme: Optional[int] = None
        gsi_focused = False

        def push_tactical(
            active: bool,
            slot: int,
            c4: int,
            ammo_low: bool = False,
            hp_pct: int = 0,
            flash_lvl: int = 0,
            has_defuse_kit: bool = False,
            kill_pulse: bool = False,
        ) -> None:
            nonlocal last_tactical
            nxt = (active, slot, c4, ammo_low, hp_pct, flash_lvl, has_defuse_kit)
            with state_lock:
                if nxt == last_tactical and not kill_pulse:
                    return
                if self._dispatch_hid(
                    lambda c: c.set_tactical(
                        active, slot, c4, ammo_low, hp_pct, flash_lvl, has_defuse_kit, kill_pulse
                    )
                ):
                    last_tactical = nxt

        def on_gsi_update(active: bool, slot: int, c4: int) -> None:
            with state_lock:
                focused = gsi_focused
            kp = tracker.consume_kill_pulse() if focused else False
            push_tactical(
                active and focused,
                slot,
                c4,
                tracker.last_ammo_low,
                tracker.last_hp_pct,
                tracker.last_flash_lvl,
                tracker.last_defuse_kit,
                kp,
            )

        if self._gsi_port and self._gsi_port > 0:
            try:
                self._server = _start_cs2_gsi_server("127.0.0.1", self._gsi_port, tracker, on_gsi_update)
                self._on_log(f"Daemon started — CS2 GSI listening on http://127.0.0.1:{self._gsi_port}")
            except OSError as exc:
                self._on_log(f"CS2 GSI bind failed on port {self._gsi_port}: {exc}")
        else:
            self._on_log("Daemon started (foreground app-layer watcher only)")

        try:
            while not self._stop.is_set():
                app = get_foreground_app()
                app_low = app.strip().lower() if app else ""
                focused_now = app_low in tactical_apps
                with state_lock:
                    gsi_focused = focused_now
                    was_tactical = last_tactical[0]

                desired_layer = match_app_layer(app, rules)
                if desired_layer != last_layer:
                    if self._dispatch_hid(lambda c, dl=desired_layer: c.set_app_layer(dl)):
                        last_layer = desired_layer
                        self._on_log(f"App '{app or '-'}' -> layer {desired_layer if desired_layer is not None else 'cleared'}")

                if self._auto_theme:
                    desired_theme = theme_for_hour(datetime.now().hour)
                    if desired_theme != last_theme:
                        if self._dispatch_hid(lambda c, dt=desired_theme: c.set_theme(dt)):
                            last_theme = desired_theme
                            self._on_log(f"Auto-theme -> {THEME_NAMES.get(desired_theme, desired_theme)}")

                if focused_now:
                    push_tactical(
                        True,
                        tracker.last_slot,
                        tracker.current_c4_leds(),
                        tracker.last_ammo_low,
                        tracker.last_hp_pct,
                        tracker.last_flash_lvl,
                        tracker.last_defuse_kit,
                    )
                elif was_tactical:
                    push_tactical(False, 0, 0, False, 0, 0, False)

                self._stop.wait(0.35)
        finally:
            if self._server is not None:
                try:
                    self._server.shutdown()
                    self._server.server_close()
                except Exception:
                    pass
                self._server = None
            self._on_log("Daemon stopped.")


KANAGAWA_QSS = """
QMainWindow, QWidget {
    background-color: #0D1422;
    color: #E6EDF7;
    font-size: 13px;
}
QMenuBar {
    background-color: #0B111D;
    color: #CBD5E1;
    border-bottom: 1px solid #1E2D45;
}
QMenuBar::item:selected, QMenu::item:selected {
    background-color: #1E3A5F;
    color: #FFFFFF;
}
QMenu {
    background-color: #141E30;
    color: #E6EDF7;
    border: 1px solid #263854;
}
QTabWidget::pane {
    border: 1px solid #22324D;
    border-radius: 8px;
    background-color: #111A2B;
    top: -1px;
}
QTabBar::tab {
    background-color: #152136;
    color: #93A6C4;
    padding: 9px 18px;
    margin-right: 4px;
    border-top-left-radius: 7px;
    border-top-right-radius: 7px;
    font-weight: 600;
}
QTabBar::tab:selected {
    background-color: #1D2E49;
    color: #38BDF8;
    border-bottom: 2px solid #38BDF8;
}
QTabBar::tab:hover:!selected {
    background-color: #192842;
    color: #DCE8F8;
}
QGroupBox {
    background-color: #152033;
    border: 1px solid #243654;
    border-radius: 8px;
    margin-top: 12px;
    padding: 14px 12px 12px 12px;
    font-weight: 600;
    color: #38BDF8;
}
QGroupBox::title {
    subcontrol-origin: margin;
    left: 12px;
    padding: 0 6px;
}
QLabel {
    background: transparent;
}
QLabel#TitleLabel {
    font-size: 20px;
    font-weight: 700;
    color: #F8FAFC;
}
QLabel#SubLabel {
    font-size: 11px;
    color: #8EA3C2;
}
QLabel#PillLabel {
    background-color: #1A2840;
    border: 1px solid #263B5C;
    border-radius: 6px;
    padding: 5px 10px;
    font-size: 12px;
    font-weight: 600;
    color: #E2ECF9;
}
QLabel#SafeBanner {
    background-color: #064E3B;
    border: 1px solid #10B981;
    border-radius: 7px;
    color: #A7F3D0;
    padding: 8px 12px;
    font-weight: 700;
}
QLabel#WarnBanner {
    background-color: #451A03;
    border: 1px solid #F59E0B;
    border-radius: 7px;
    color: #FDE68A;
    padding: 9px 12px;
    font-weight: 600;
}
QLabel#ConnOnline {
    background-color: #064E3B;
    border: 1px solid #10B981;
    border-radius: 6px;
    color: #6EE7B7;
    padding: 6px 12px;
    font-weight: 700;
}
QLabel#ConnOffline {
    background-color: #3B1622;
    border: 1px solid #EF4444;
    border-radius: 6px;
    color: #FCA5A5;
    padding: 6px 12px;
    font-weight: 700;
}
QPushButton {
    background-color: #1E2E48;
    border: 1px solid #2E4468;
    border-radius: 6px;
    color: #E6EDF7;
    padding: 6px 13px;
    font-weight: 600;
}
QPushButton:hover {
    background-color: #283D5E;
    border-color: #38BDF8;
}
QPushButton:pressed {
    background-color: #16243A;
}
QPushButton:disabled {
    background-color: #121B2B;
    border-color: #1B273D;
    color: #53647F;
}
QPushButton#AccentBtn {
    background-color: #0284C7;
    border: 1px solid #38BDF8;
    color: #FFFFFF;
}
QPushButton#AccentBtn:hover {
    background-color: #0369A1;
}
QPushButton#DangerBtn {
    background-color: #B91C1C;
    border: 1px solid #EF4444;
    color: #FFFFFF;
}
QPushButton#DangerBtn:hover {
    background-color: #991B1B;
}
QPushButton#DangerBtn:disabled {
    background-color: #3B1818;
    border-color: #572222;
    color: #876363;
}
QPushButton[activeOption="true"] {
    background-color: #0C4A6E;
    border: 1px solid #38BDF8;
    color: #E0F2FE;
}
QLineEdit, QSpinBox, QPlainTextEdit {
    background-color: #0F1929;
    border: 1px solid #2A3F61;
    border-radius: 6px;
    color: #E6EDF7;
    padding: 5px 8px;
}
QLineEdit:focus, QSpinBox:focus, QPlainTextEdit:focus {
    border-color: #38BDF8;
}
QProgressBar {
    background-color: #0F1929;
    border: 1px solid #243654;
    border-radius: 5px;
    text-align: center;
    color: #F8FAFC;
    font-weight: 600;
    height: 18px;
}
QProgressBar::chunk {
    background-color: #10B981;
    border-radius: 4px;
}
QTableWidget {
    background-color: #0F1929;
    alternate-background-color: #142033;
    border: 1px solid #243654;
    border-radius: 6px;
    gridline-color: #1E2E48;
}
QHeaderView::section {
    background-color: #17243A;
    color: #38BDF8;
    border: none;
    border-bottom: 1px solid #2A3F61;
    padding: 6px;
    font-weight: 700;
}
QStatusBar {
    background-color: #0B111D;
    color: #94A6C2;
    border-top: 1px solid #1E2D45;
}
"""


def _import_qt() -> tuple[Any, Any, Any, Any, str]:
    try:
        from PySide6 import QtCore, QtGui, QtWidgets  # type: ignore

        return QtCore, QtGui, QtWidgets, QtCore.Signal, "PySide6"
    except ImportError:
        try:
            from PyQt6 import QtCore, QtGui, QtWidgets  # type: ignore

            return QtCore, QtGui, QtWidgets, QtCore.pyqtSignal, "PyQt6"
        except ImportError as exc:
            raise RuntimeError(
                "Qt6 for Python is required. Install it with:\n"
                "  pip install PySide6-Essentials hidapi\n"
                "(or install PyQt6 via your system package manager)."
            ) from exc


def launch_gui(auto_close_ms: Optional[int] = None, headless_smoke: bool = False) -> int:
    # Pre-load hidapi on the main thread so macOS IOKit teardown exits cleanly alongside Qt
    try:
        _import_hid()
    except Exception:
        pass

    QtCore, QtGui, QtWidgets, Signal, qt_binding = _import_qt()

    def _create_app_icon() -> Any:
        pm = QtGui.QPixmap(64, 64)
        pm.fill(QtCore.Qt.GlobalColor.transparent)
        p = QtGui.QPainter(pm)
        p.setRenderHint(QtGui.QPainter.RenderHint.Antialiasing)
        # Deep Prussian night circle
        p.setBrush(QtGui.QColor("#0F1E3A"))
        p.setPen(QtGui.QPen(QtGui.QColor("#38BDF8"), 3))
        p.drawEllipse(4, 4, 56, 56)
        # Golden Esc Sun
        p.setBrush(QtGui.QColor("#F59E0B"))
        p.setPen(QtCore.Qt.PenStyle.NoPen)
        p.drawEllipse(14, 14, 14, 14)
        # Kanagawa wave crest arc
        wave = QtGui.QPainterPath()
        wave.moveTo(10, 44)
        wave.cubicTo(22, 26, 36, 32, 54, 42)
        wave.lineTo(54, 52)
        wave.lineTo(10, 52)
        wave.closeSubpath()
        p.setBrush(QtGui.QColor("#0284C7"))
        p.drawPath(wave)
        p.setPen(QtGui.QPen(QtGui.QColor("#E0F2FE"), 3))
        p.drawArc(16, 28, 30, 20, 20 * 16, 130 * 16)
        p.end()
        return QtGui.QIcon(pm)

    class HidWorkerThread(QtCore.QThread):
        """Single persistent HID QThread owning all RawHID open/exchange/close calls."""

        telemetry_ready = Signal(object, object, object)  # status, trainer_stats, health_report
        command_finished = Signal(str, bool, str)         # label, ok, error_msg

        def __init__(self, client: TerraNovaHID) -> None:
            super().__init__()
            self._client = client
            self._queue: queue.Queue[tuple[str, Callable[[], Any]]] = queue.Queue()
            self._stop = threading.Event()
            self._paused = threading.Event()
            self._active_tab = 0

        def set_active_tab(self, idx: int) -> None:
            self._active_tab = idx

        def set_paused(self, paused: bool) -> None:
            if paused:
                self._paused.set()
                self._queue.put(("__close__", self._client.close))
            else:
                self._paused.clear()

        def enqueue_command(self, label: str, fn: Callable[[], Any]) -> None:
            self._queue.put((label, fn))

        def call_sync(self, fn: Callable[[TerraNovaHID], bool], timeout: float = 1.5) -> bool:
            """Synchronously marshal a daemon/GSI HID call onto this single HID thread."""
            if self._stop.is_set() or self._paused.is_set():
                return False
            done = threading.Event()
            box: list[bool] = [False]

            def _thunk() -> bool:
                try:
                    box[0] = bool(fn(self._client))
                except Exception:
                    box[0] = False
                finally:
                    done.set()
                return box[0]

            self._queue.put(("__sync__", _thunk))
            done.wait(timeout=timeout)
            return box[0]

        def stop(self) -> None:
            self._stop.set()

        def run(self) -> None:
            next_poll = 0.0
            try:
                while not self._stop.is_set():
                    try:
                        label, fn = self._queue.get(timeout=0.08)
                        if label == "__close__":
                            fn()
                            continue
                        if label == "__sync__":
                            fn()
                            continue
                        try:
                            res = fn()
                            if label == "__health_refresh__":
                                self.telemetry_ready.emit(None, None, res)
                                self.command_finished.emit("Refresh Health", res is not None, "")
                            else:
                                self.command_finished.emit(label, bool(res), "")
                        except Exception as exc:
                            self.command_finished.emit(label, False, str(exc))
                        next_poll = 0.0
                        continue
                    except queue.Empty:
                        pass

                    if self._paused.is_set():
                        continue

                    now = time.monotonic()
                    if now >= next_poll:
                        next_poll = now + 0.55
                        st = self._client.get_status()
                        mt: Optional[TrainerSessionStats] = None
                        health: Optional[SwitchHealthReport] = None
                        if st is not None and not st.safe_mode:
                            tab = self._active_tab
                            if tab == 1:
                                mt = self._client.get_trainer_stats()
                            elif tab == 2:
                                health = self._client.get_health()
                        self.telemetry_ready.emit(st, mt, health)
            finally:
                self._client.close()

    class DfuCommandThread(QtCore.QThread):
        """Runs wb32-dfu-updater_cli steps off the UI thread with live streaming stdout."""

        log_line = Signal(str)
        finished_result = Signal(bool, str)

        def __init__(self, steps: list[tuple[str, list[str]]], success_msg: str) -> None:
            super().__init__()
            self._steps = steps
            self._success_msg = success_msg

        def run(self) -> None:
            cflags = subprocess_creation_flags()
            last_out = ""
            for step_name, cmd in self._steps:
                self.log_line.emit(f"$ {' '.join(cmd)}")
                try:
                    proc = subprocess.Popen(
                        cmd,
                        stdout=subprocess.PIPE,
                        stderr=subprocess.STDOUT,
                        text=True,
                        creationflags=cflags,
                    )
                    lines: list[str] = []
                    assert proc.stdout is not None
                    for line in proc.stdout:
                        lines.append(line)
                        self.log_line.emit(line.rstrip("\n"))
                    rc = proc.wait()
                    last_out = "".join(lines)
                except OSError as exc:
                    self.log_line.emit(f"ERROR executing {step_name}: {exc}")
                    self.finished_result.emit(False, f"{step_name} failed: {exc}")
                    return

                if step_name == "check_dfu":
                    ok, summary = parse_dfu_list_output(last_out)
                    if not ok:
                        self.log_line.emit(f"ABORTED: {summary}")
                        self.finished_result.emit(False, summary)
                        return
                elif rc != 0:
                    self.log_line.emit(f"ERROR: {step_name} exited with code {rc}")
                    self.finished_result.emit(False, f"{step_name} failed (exit {rc})")
                    return

            self.finished_result.emit(True, self._success_msg or last_out.strip())

    class TerraNovaBoardWidget(QtWidgets.QWidget):
        """Interactive 81-key ANSI Terra Nova visual keyboard map (Fn Explorer + Switch Health Heatmap)."""

        key_selected = Signal(str)

        def __init__(self) -> None:
            super().__init__()
            self.setMinimumHeight(210)
            self.setMouseTracking(True)
            self._mode = "fn"  # "fn" or "health"
            self._chatter: dict[tuple[int, int], int] = {}
            self._hover_key: Optional[tuple[int, int]] = None
            self._rects: list[tuple[QtCore.QRectF, int, int, str]] = []

        def set_mode(self, mode: str) -> None:
            self._mode = mode
            self.update()

        def set_chatter_map(self, entries: list[tuple[int, int, int]]) -> None:
            self._chatter = {(r, c): cnt for r, c, cnt in entries}
            self.update()

        def _describe_key(self, row: int, col: int, label: str) -> str:
            cnt = self._chatter.get((row, col), 0)
            fn_info = FN_SHORTCUT_INFO.get((row, col))
            fn_txt = fn_info[1] if fn_info else "No _FN shortcut (transparent / customizable in Vial)"
            return f"Key: {label} [{row},{col}]  |  Chatter: {cnt}  |  {fn_txt}"

        def paintEvent(self, _ev: Any) -> None:
            p = QtGui.QPainter(self)
            p.setRenderHint(QtGui.QPainter.RenderHint.Antialiasing)
            w = float(self.width()) - 16.0
            h = float(self.height()) - 16.0
            unit = min(w / 16.0, h / 6.0)
            ox = (self.width() - unit * 16.0) / 2.0
            oy = (self.height() - unit * 6.0) / 2.0
            gap = max(2.0, unit * 0.09)

            self._rects.clear()
            font = QtGui.QFont("Helvetica", max(8, int(unit * 0.25)), QtGui.QFont.Weight.Bold)
            p.setFont(font)

            for r, c, lbl, x, y, kw in TERRA_NOVA_81_LAYOUT:
                rect = QtCore.QRectF(ox + x * unit + gap / 2, oy + y * unit + gap / 2, kw * unit - gap, unit - gap)
                self._rects.append((rect, r, c, lbl))

                bg = QtGui.QColor("#1A2740")
                border = QtGui.QColor("#2D4266")
                fg = QtGui.QColor("#CBD5E1")

                if self._mode == "fn":
                    fn_entry = FN_SHORTCUT_INFO.get((r, c))
                    if fn_entry:
                        col_q = QtGui.QColor(fn_entry[0])
                        bg = QtGui.QColor(col_q.red(), col_q.green(), col_q.blue(), 68)
                        border = col_q
                        fg = QtGui.QColor("#F8FAFC")
                else:
                    cnt = self._chatter.get((r, c), 0)
                    if cnt >= 5:
                        bg = QtGui.QColor(239, 68, 68, 120)
                        border = QtGui.QColor("#EF4444")
                        fg = QtGui.QColor("#FFFFFF")
                    elif cnt > 0:
                        bg = QtGui.QColor(245, 158, 11, 110)
                        border = QtGui.QColor("#F59E0B")
                        fg = QtGui.QColor("#FFFFFF")
                    else:
                        bg = QtGui.QColor(16, 185, 129, 34)
                        border = QtGui.QColor("#10B981")

                if self._hover_key == (r, c):
                    border = QtGui.QColor("#38BDF8")

                p.setBrush(bg)
                p.setPen(QtGui.QPen(border, 1.5))
                p.drawRoundedRect(rect, 5.0, 5.0)
                p.setPen(fg)
                p.drawText(rect, QtCore.Qt.AlignmentFlag.AlignCenter, lbl)
            p.end()

        def mouseMoveEvent(self, ev: Any) -> None:
            pt = ev.position() if hasattr(ev, "position") else ev.pos()
            for rect, r, c, lbl in self._rects:
                if rect.contains(pt):
                    if self._hover_key != (r, c):
                        self._hover_key = (r, c)
                        self.key_selected.emit(self._describe_key(r, c, lbl))
                        self.update()
                    return

        def mousePressEvent(self, ev: Any) -> None:
            self.mouseMoveEvent(ev)

    class TerraNovaMainWindow(QtWidgets.QMainWindow):
        daemon_log_signal = Signal(str)

        def __init__(self, app_icon: Any) -> None:
            super().__init__()
            self.setWindowTitle("Terra Nova Control Center — Dark Project ALU81A V1 (WB32FQ95)")
            self.setWindowIcon(app_icon)
            self.resize(1020, 790)
            self.setMinimumSize(900, 700)

            self._client = TerraNovaHID()
            self._daemon: Optional[BackgroundDaemonController] = None
            self._last_status: Optional[TerraNovaStatus] = None
            self._flash_thread: Optional[DfuCommandThread] = None
            self._flash_busy = False
            self._really_quit = False
            self._app_icon = app_icon

            self._hid_worker = HidWorkerThread(self._client)
            self._hid_worker.telemetry_ready.connect(self._on_telemetry)
            self._hid_worker.command_finished.connect(self._on_command_finished)
            self.daemon_log_signal.connect(self._append_daemon_log)

            self._build_menu()
            self._build_central_ui()
            self._build_tray()

            self.statusBar().showMessage(f"Ready · {platform_label()} · {qt_binding} Qt {QtCore.qVersion()}")
            self._refresh_firmware_validation()
            self._hid_worker.start()

        def showEvent(self, event: Any) -> None:
            super().showEvent(event)
            apply_qt_window_os_polish(self)

        # ------------------------------------------------------------------
        # Menus & System Tray
        # ------------------------------------------------------------------
        def _build_menu(self) -> None:
            mb = self.menuBar()
            m_file = mb.addMenu("&File")
            act_quit = m_file.addAction("Quit")
            act_quit.setShortcut("Ctrl+Q")
            act_quit.triggered.connect(self._quit_completely)

            m_tools = mb.addMenu("&Tools")
            act_dfu = m_tools.addAction("Check WB32 DFU Device (-l)")
            act_dfu.triggered.connect(self._check_dfu_device)
            act_udev = m_tools.addAction("Copy Linux udev Rules (99-terra-nova.rules)")
            act_udev.triggered.connect(self._copy_udev_rules)
            act_os = m_tools.addAction("OS Driver & DFU Setup Instructions")
            act_os.triggered.connect(self._show_os_help)

            m_help = mb.addMenu("&Help")
            act_about = m_help.addAction("About & Hardware Compatibility")
            act_about.triggered.connect(self._show_about)

        def _build_tray(self) -> None:
            self._tray: Optional[Any] = None
            if not QtWidgets.QSystemTrayIcon.isSystemTrayAvailable():
                return
            tray = QtWidgets.QSystemTrayIcon(self._app_icon, self)
            menu = QtWidgets.QMenu()
            menu.addAction("Show Control Center", self._restore_from_tray)
            menu.addSeparator()
            menu.addAction("Theme: Sunset", lambda: self._send_theme("sunset"))
            menu.addAction("Theme: Moonlit Night", lambda: self._send_theme("night"))
            menu.addAction("Theme: Sakura Dawn", lambda: self._send_theme("dawn"))
            menu.addSeparator()
            menu.addAction("Quit", self._quit_completely)
            tray.setContextMenu(menu)
            tray.setToolTip("Terra Nova Control Center")
            tray.activated.connect(self._on_tray_activated)
            tray.show()
            self._tray = tray

        def _on_tray_activated(self, reason: Any) -> None:
            if reason == QtWidgets.QSystemTrayIcon.ActivationReason.Trigger:
                self._restore_from_tray()

        def _restore_from_tray(self) -> None:
            self.showNormal()
            self.raise_()
            self.activateWindow()

        # ------------------------------------------------------------------
        # Main Layout & Tabs
        # ------------------------------------------------------------------
        def _build_central_ui(self) -> None:
            root = QtWidgets.QWidget()
            self.setCentralWidget(root)
            layout = QtWidgets.QVBoxLayout(root)
            layout.setContentsMargins(16, 12, 16, 10)
            layout.setSpacing(10)

            # Header
            hdr = QtWidgets.QHBoxLayout()
            title_box = QtWidgets.QVBoxLayout()
            title_box.setSpacing(2)
            lbl_t = QtWidgets.QLabel("Terra Nova Control Center")
            lbl_t.setObjectName("TitleLabel")
            lbl_s = QtWidgets.QLabel(
                f"Dark Project ALU81A Terra Nova V1 · ANSI 81-key · WB32FQ95 (0x342D:0xE40B / DFU 0xDFA0) · {platform_label()}"
            )
            lbl_s.setObjectName("SubLabel")
            title_box.addWidget(lbl_t)
            title_box.addWidget(lbl_s)
            hdr.addLayout(title_box, 1)

            self.conn_badge = QtWidgets.QLabel("○ CHECKING USB/2.4G...")
            self.conn_badge.setObjectName("ConnOffline")
            hdr.addWidget(self.conn_badge)
            layout.addLayout(hdr)

            # Hardware Safe Mode banner (hidden unless SafeMode=ON)
            self.safe_banner = QtWidgets.QLabel(
                "HARDWARE SAFE MODE ACTIVE (USB WRITES LOCKED) — Read-only status active. Press Fn + S on the keyboard to unlock."
            )
            self.safe_banner.setObjectName("SafeBanner")
            self.safe_banner.setWordWrap(True)
            self.safe_banner.setVisible(False)
            layout.addWidget(self.safe_banner)

            # Live Telemetry Pills
            pills_row = QtWidgets.QHBoxLayout()
            pills_row.setSpacing(6)
            self.pills: dict[str, Any] = {}
            for key, text in [
                ("battery", "Battery: --"),
                ("mode", "Mode: --"),
                ("socd", "SOCD: --"),
                ("debounce", "Debounce: --"),
                ("theme", "Seascape: --"),
                ("wpm", "WPM: --"),
                ("layer", "Layer: --"),
            ]:
                lbl = QtWidgets.QLabel(text)
                lbl.setObjectName("PillLabel")
                self.pills[key] = lbl
                pills_row.addWidget(lbl)
            pills_row.addStretch(1)
            layout.addLayout(pills_row)

            # Tabs
            self.tabs = QtWidgets.QTabWidget()
            self.tabs.currentChanged.connect(self._hid_worker.set_active_tab)
            layout.addWidget(self.tabs, 1)

            self.tabs.addTab(self._build_visuals_tab(), "Seascape & Daemon")
            self.tabs.addTab(self._build_gaming_tab(), "Gaming, SOCD & CS2 Trainer")
            self.tabs.addTab(self._build_health_tab(), "Switch Health & Shortcuts")
            self.tabs.addTab(self._build_flasher_tab(), "WB32 Firmware Flasher")

        def _build_visuals_tab(self) -> Any:
            tab = QtWidgets.QWidget()
            lay = QtWidgets.QVBoxLayout(tab)
            lay.setContentsMargins(14, 14, 14, 14)
            lay.setSpacing(12)

            # Seascape Themes & Rain
            gb_theme = QtWidgets.QGroupBox("Living Seascape Theme (RAM-only · 0 EEPROM wear · 350 ms cross-fade)")
            l_th_outer = QtWidgets.QVBoxLayout(gb_theme)
            l_th = QtWidgets.QHBoxLayout()
            self.theme_btns: dict[int, Any] = {}
            for tid, name, label in [
                (0, "sunset", "Sunset"),
                (1, "night", "Moonlit Night"),
                (2, "dawn", "Sakura Dawn"),
                (3, "custom", "Custom"),
            ]:
                btn = QtWidgets.QPushButton(label)
                btn.clicked.connect(lambda _=False, n=name: self._send_theme(n))
                l_th.addWidget(btn)
                self.theme_btns[tid] = btn
            btn_auto = QtWidgets.QPushButton("Auto by Time")
            btn_auto.clicked.connect(lambda: self._send_theme("auto"))
            l_th.addWidget(btn_auto)
            l_th.addStretch(1)

            self.rain_chk = QtWidgets.QCheckBox("Gentle Rain (Fn + R)")
            self.rain_chk.clicked.connect(self._on_rain_clicked)
            l_th.addWidget(self.rain_chk)
            l_th_outer.addLayout(l_th)

            # 4th Custom Seascape Palette Editor (0xFC 0x0B)
            self._custom_pal: dict[str, tuple[int, int, int]] = dict(CUSTOM_THEME_PRESETS["bioluminescent"])
            self._swatch_btns: dict[str, Any] = {}
            r_ct = QtWidgets.QHBoxLayout()
            r_ct.addWidget(QtWidgets.QLabel("Custom Preset:"))
            self.cb_ct_preset = QtWidgets.QComboBox()
            self.cb_ct_preset.addItems(list(CUSTOM_THEME_PRESETS.keys()))
            self.cb_ct_preset.currentTextChanged.connect(self._load_custom_preset_name)
            r_ct.addWidget(self.cb_ct_preset)

            for key, lbl in [
                ("sun", "Sun"),
                ("sky_left", "Sky L"),
                ("sky_right", "Sky R"),
                ("cloud", "Cloud"),
                ("ocean_top", "Crest"),
                ("ocean_deep", "Abyss"),
                ("glint", "Glint"),
            ]:
                sb = QtWidgets.QPushButton(lbl)
                sb.clicked.connect(lambda _=False, k=key: self._pick_custom_color(k))
                r_ct.addWidget(sb)
                self._swatch_btns[key] = sb
            self._refresh_custom_swatches()

            b_ct_ap = QtWidgets.QPushButton("Apply Live"); b_ct_ap.setObjectName("AccentBtn")
            b_ct_ap.clicked.connect(self._apply_custom_theme)
            b_ct_ex = QtWidgets.QPushButton("Export")
            b_ct_ex.clicked.connect(self._export_custom_theme)
            b_ct_im = QtWidgets.QPushButton("Import")
            b_ct_im.clicked.connect(self._import_custom_theme)
            r_ct.addWidget(b_ct_ap)
            r_ct.addWidget(b_ct_ex)
            r_ct.addWidget(b_ct_im)
            l_th_outer.addLayout(r_ct)
            lay.addWidget(gb_theme)

            # Transient RGB Alert
            gb_alert = QtWidgets.QGroupBox("Transient Top-Row RGB Alert (RAM-only)")
            l_al = QtWidgets.QVBoxLayout(gb_alert)
            r_pre = QtWidgets.QHBoxLayout()
            r_pre.addWidget(QtWidgets.QLabel("Presets:"))
            for pname, rgb in [
                ("Cyan", (0, 220, 255)),
                ("Emerald", (20, 255, 110)),
                ("Gold", (255, 180, 20)),
                ("Crimson", (255, 30, 30)),
                ("Violet", (180, 70, 255)),
                ("White", (255, 255, 255)),
            ]:
                b = QtWidgets.QPushButton(pname)
                b.clicked.connect(lambda _=False, c=rgb: self._set_alert_rgb(*c))
                r_pre.addWidget(b)
            r_pre.addStretch(1)
            l_al.addLayout(r_pre)

            r_ctrl = QtWidgets.QHBoxLayout()
            self.sp_r = QtWidgets.QSpinBox(); self.sp_r.setRange(0, 255); self.sp_r.setValue(0)
            self.sp_g = QtWidgets.QSpinBox(); self.sp_g.setRange(0, 255); self.sp_g.setValue(210)
            self.sp_b = QtWidgets.QSpinBox(); self.sp_b.setRange(0, 255); self.sp_b.setValue(255)
            self.sp_dur = QtWidgets.QSpinBox(); self.sp_dur.setRange(1, 250); self.sp_dur.setValue(15)
            for lbl, sp in [("R:", self.sp_r), ("G:", self.sp_g), ("B:", self.sp_b), ("Duration (0.1s):", self.sp_dur)]:
                r_ctrl.addWidget(QtWidgets.QLabel(lbl))
                r_ctrl.addWidget(sp)
            btn_send_al = QtWidgets.QPushButton("Send Alert")
            btn_send_al.setObjectName("AccentBtn")
            btn_send_al.clicked.connect(self._send_alert)
            btn_osd_test = QtWidgets.QPushButton("Test OSD Bar (0x0D)")
            btn_osd_test.clicked.connect(
                lambda: self._run_hid(
                    "OSD Bar (65%)",
                    lambda: self._client.set_osd_bar(
                        "bar", "numbers", 65, self.sp_r.value(), self.sp_g.value(), self.sp_b.value(), self.sp_dur.value()
                    ),
                )
            )
            btn_clr_al = QtWidgets.QPushButton("Clear")
            btn_clr_al.clicked.connect(
                lambda: self._run_hid(
                    "Clear Alert/OSD",
                    lambda: bool(
                        self._client.set_alert(0, 0, 0, 0)
                        and self._client.set_osd_bar("clear", "numbers", 0, 0, 0, 0, 0)
                    ),
                )
            )
            r_ctrl.addWidget(btn_send_al)
            r_ctrl.addWidget(btn_osd_test)
            r_ctrl.addWidget(btn_clr_al)
            r_ctrl.addStretch(1)
            l_al.addLayout(r_ctrl)
            lay.addWidget(gb_alert)

            # Per-App Layer
            gb_ly = QtWidgets.QGroupBox("Per-App Profile Layer (_USER0.._USER5 · 0.6 s F1–F6 Badge · RAM-only)")
            l_ly = QtWidgets.QHBoxLayout(gb_ly)
            b_clr = QtWidgets.QPushButton("Clear App Layer")
            b_clr.clicked.connect(lambda: self._run_hid("Clear App Layer", lambda: self._client.set_app_layer(None)))
            l_ly.addWidget(b_clr)
            for idx in range(4, 10):
                b = QtWidgets.QPushButton(f"_USER{idx - 4} (L{idx})")
                b.clicked.connect(lambda _=False, l=idx: self._run_hid(f"App Layer {l}", lambda: self._client.set_app_layer(l)))
                l_ly.addWidget(b)
            l_ly.addStretch(1)
            lay.addWidget(gb_ly)

            # Background Daemon
            gb_dae = QtWidgets.QGroupBox("Background Daemon (Active-Window Layer Switcher + CS2 GSI Bridge + Auto-Theme)")
            l_dae = QtWidgets.QVBoxLayout(gb_dae)
            r_d = QtWidgets.QHBoxLayout()
            default_cfg = REPO_ROOT / "host" / "config.example.json"
            self.ed_daemon_cfg = QtWidgets.QLineEdit(str(default_cfg) if default_cfg.exists() else "")
            b_br = QtWidgets.QPushButton("Browse")
            b_br.clicked.connect(self._browse_daemon_cfg)
            self.sp_gsi_port = QtWidgets.QSpinBox()
            self.sp_gsi_port.setRange(0, 65535)
            self.sp_gsi_port.setValue(59873)
            self.chk_auto_theme = QtWidgets.QCheckBox("Auto-Theme")
            self.chk_auto_theme.setChecked(True)
            self.btn_daemon = QtWidgets.QPushButton("Start Daemon")
            self.btn_daemon.setObjectName("AccentBtn")
            self.btn_daemon.clicked.connect(self._toggle_daemon)

            r_d.addWidget(QtWidgets.QLabel("Config:"))
            r_d.addWidget(self.ed_daemon_cfg, 1)
            r_d.addWidget(b_br)
            r_d.addWidget(QtWidgets.QLabel("GSI Port:"))
            r_d.addWidget(self.sp_gsi_port)
            r_d.addWidget(self.chk_auto_theme)
            r_d.addWidget(self.btn_daemon)
            l_dae.addLayout(r_d)

            self.daemon_log = QtWidgets.QPlainTextEdit()
            self.daemon_log.setReadOnly(True)
            self.daemon_log.setFont(QtGui.QFont("Courier New", 11))
            l_dae.addWidget(self.daemon_log, 1)
            lay.addWidget(gb_dae, 1)
            return tab

        def _build_gaming_tab(self) -> Any:
            tab = QtWidgets.QWidget()
            lay = QtWidgets.QVBoxLayout(tab)
            lay.setContentsMargins(14, 14, 14, 14)
            lay.setSpacing(12)

            top = QtWidgets.QHBoxLayout()

            # Debounce Engine
            gb_deb = QtWidgets.QGroupBox("Sparse Bitmask Debounce Engine (Auto 5 ms Std / 3 ms Game)")
            l_deb = QtWidgets.QVBoxLayout(gb_deb)
            self.rb_asym = QtWidgets.QRadioButton("Asym Eager-Press / Defer-Release (g3ms Moonstone default)")
            self.rb_sym = QtWidgets.QRadioButton("Sym Eager (0 ms press + 0 ms release lockout)")
            self.rb_asym.setChecked(True)
            self.rb_asym.clicked.connect(lambda: self._run_hid("Debounce Asym", lambda: self._client.set_runtime_flags(debounce_mode=0)))
            self.rb_sym.clicked.connect(lambda: self._run_hid("Debounce Sym", lambda: self._client.set_runtime_flags(debounce_mode=1)))
            l_deb.addWidget(self.rb_asym)
            l_deb.addWidget(self.rb_sym)

            r_ms = QtWidgets.QHBoxLayout()
            r_ms.addWidget(QtWidgets.QLabel("Window (Fn+V):"))
            self.deb_ms_btns: dict[int, Any] = {}
            for ms, desc in [(3, "3 ms"), (5, "5 ms"), (8, "8 ms")]:
                b = QtWidgets.QPushButton(desc)
                b.clicked.connect(lambda _=False, m=ms: self._run_hid(f"Debounce {m}ms", lambda: self._client.set_runtime_flags(debounce_ms=m)))
                r_ms.addWidget(b)
                self.deb_ms_btns[ms] = b
            r_ms.addStretch(1)
            l_deb.addLayout(r_ms)
            top.addWidget(gb_deb, 1)

            # 3-Mode SOCD (Game Mode Only)
            gb_socd = QtWidgets.QGroupBox("3-Mode Hardware SOCD (Game Mode Only)")
            l_socd = QtWidgets.QVBoxLayout(gb_socd)
            self.lbl_socd_note = QtWidgets.QLabel(
                "Permanently disabled in Standard Mode — flip top-edge switch to Game Mode to configure."
            )
            self.lbl_socd_note.setObjectName("SubLabel")
            self.lbl_socd_note.setWordWrap(True)
            l_socd.addWidget(self.lbl_socd_note)

            self.socd_btns: dict[tuple[str, int], Any] = {}
            for axis, label in [("ad", "A + D (Fn+Z):"), ("ws", "W + S (Fn+X):")]:
                row = QtWidgets.QHBoxLayout()
                lbl = QtWidgets.QLabel(label)
                lbl.setFixedWidth(92)
                row.addWidget(lbl)
                for mode_id, mode_key, mode_lbl in [(0, "off", "OFF"), (1, "neutral", "Neutral (CS2-Legal)"), (2, "last", "Last-Input")]:
                    b = QtWidgets.QPushButton(mode_lbl)
                    b.clicked.connect(lambda _=False, a=axis, m=mode_key: self._set_socd(a, m))
                    row.addWidget(b)
                    self.socd_btns[(axis, mode_id)] = b
                row.addStretch(1)
                l_socd.addLayout(row)
            top.addWidget(gb_socd, 1)
            lay.addLayout(top)

            # Live Movement Trainer Telemetry
            gb_mt = QtWidgets.QGroupBox("Live CS2 Movement Trainer Telemetry (Home arms · Home+End tactical)")
            l_mt = QtWidgets.QVBoxLayout(gb_mt)
            grid = QtWidgets.QGridLayout()
            mono = QtGui.QFont("Courier New", 12)
            self.lbl_mt_strafe = QtWidgets.QLabel("Counter-Strafe: --"); self.lbl_mt_strafe.setFont(mono)
            self.lbl_mt_bhop = QtWidgets.QLabel("Bhop Rhythm:    --"); self.lbl_mt_bhop.setFont(mono)
            self.lbl_mt_cj = QtWidgets.QLabel("Crouch-Jump:    --"); self.lbl_mt_cj.setFont(mono)
            self.lbl_mt_jb = QtWidgets.QLabel("Jumpbug:        --"); self.lbl_mt_jb.setFont(mono)

            self.pb_strafe = QtWidgets.QProgressBar(); self.pb_strafe.setRange(0, 100); self.pb_strafe.setFixedWidth(180)
            self.pb_bhop = QtWidgets.QProgressBar(); self.pb_bhop.setRange(0, 100); self.pb_bhop.setFixedWidth(180)
            self.pb_cj = QtWidgets.QProgressBar(); self.pb_cj.setRange(0, 100); self.pb_cj.setFixedWidth(180)

            for r_i, (lbl, pb) in enumerate(
                [(self.lbl_mt_strafe, self.pb_strafe), (self.lbl_mt_bhop, self.pb_bhop), (self.lbl_mt_cj, self.pb_cj), (self.lbl_mt_jb, None)]
            ):
                grid.addWidget(lbl, r_i, 0)
                if pb is not None:
                    grid.addWidget(pb, r_i, 1)
            grid.setColumnStretch(0, 1)
            l_mt.addLayout(grid)

            r_mt = QtWidgets.QHBoxLayout()
            self.chk_strict = QtWidgets.QCheckBox("Strict Pro Mode (<= 8 ms strafe & bhop vs <= 14/12 ms normal)")
            self.chk_strict.clicked.connect(self._on_strict_clicked)
            btn_rst = QtWidgets.QPushButton("Reset Session Stats")
            btn_rst.clicked.connect(lambda: self._run_hid("Reset Trainer Stats", self._client.reset_trainer_stats))
            r_mt.addWidget(self.chk_strict)
            r_mt.addStretch(1)
            r_mt.addWidget(btn_rst)
            l_mt.addLayout(r_mt)
            lay.addWidget(gb_mt)

            # Manual CS2 Tactical Preview
            gb_tac = QtWidgets.QGroupBox("CS2 Tactical & GSI Preview (Game Mode)")
            l_tac = QtWidgets.QVBoxLayout(gb_tac)
            rt1 = QtWidgets.QHBoxLayout()
            self.chk_tac_act = QtWidgets.QCheckBox("Active"); self.chk_tac_act.setChecked(True)
            self.sp_slot = QtWidgets.QSpinBox(); self.sp_slot.setRange(0, 5); self.sp_slot.setValue(1)
            self.sp_c4 = QtWidgets.QSpinBox(); self.sp_c4.setRange(0, 12); self.sp_c4.setValue(0)
            self.sp_hp = QtWidgets.QSpinBox(); self.sp_hp.setRange(0, 100); self.sp_hp.setValue(100)
            self.sp_flash = QtWidgets.QSpinBox(); self.sp_flash.setRange(0, 255); self.sp_flash.setValue(0)
            rt1.addWidget(self.chk_tac_act)
            for lbl, sp in [("Slot:", self.sp_slot), ("C4 (0–12):", self.sp_c4), ("HP:", self.sp_hp), ("Flash:", self.sp_flash)]:
                rt1.addWidget(QtWidgets.QLabel(lbl))
                rt1.addWidget(sp)
            rt1.addStretch(1)
            l_tac.addLayout(rt1)

            rt2 = QtWidgets.QHBoxLayout()
            self.chk_ammo = QtWidgets.QCheckBox("Low Ammo (<25% R pulse)")
            self.chk_kit = QtWidgets.QCheckBox("Defuse Kit (5s danger)")
            b_ap = QtWidgets.QPushButton("Apply Tactical State"); b_ap.setObjectName("AccentBtn")
            b_ap.clicked.connect(lambda: self._apply_tactical(False))
            b_kp = QtWidgets.QPushButton("Test Kill Pulse")
            b_kp.clicked.connect(lambda: self._apply_tactical(True))
            b_cl = QtWidgets.QPushButton("Clear")
            b_cl.clicked.connect(lambda: self._run_hid("Clear Tactical", lambda: self._client.set_tactical(False, 0, 0)))
            rt2.addWidget(self.chk_ammo)
            rt2.addWidget(self.chk_kit)
            rt2.addStretch(1)
            rt2.addWidget(b_ap)
            rt2.addWidget(b_kp)
            rt2.addWidget(b_cl)
            l_tac.addLayout(rt2)
            lay.addWidget(gb_tac)
            lay.addStretch(1)
            return tab

        def _build_health_tab(self) -> Any:
            tab = QtWidgets.QWidget()
            lay = QtWidgets.QVBoxLayout(tab)
            lay.setContentsMargins(14, 14, 14, 14)
            lay.setSpacing(10)

            # Interactive 81-Key Visual Keyboard Map
            gb_map = QtWidgets.QGroupBox("Interactive 81-Key Terra Nova Visual Map (ANSI 6×15)")
            l_map = QtWidgets.QVBoxLayout(gb_map)
            rm = QtWidgets.QHBoxLayout()
            self.rb_map_fn = QtWidgets.QRadioButton("_FN Layer & Shortcut Explorer")
            self.rb_map_hm = QtWidgets.QRadioButton("Switch Health Chatter Heatmap")
            self.rb_map_fn.setChecked(True)
            self.board_widget = TerraNovaBoardWidget()
            self.rb_map_fn.clicked.connect(lambda: self.board_widget.set_mode("fn"))
            self.rb_map_hm.clicked.connect(lambda: self.board_widget.set_mode("health"))
            rm.addWidget(self.rb_map_fn)
            rm.addWidget(self.rb_map_hm)
            rm.addStretch(1)
            l_map.addLayout(rm)
            l_map.addWidget(self.board_widget)
            self.lbl_key_inspect = QtWidgets.QLabel("Hover or click any key above to inspect its matrix coordinate, chatter count, and _FN shortcut.")
            self.lbl_key_inspect.setObjectName("SubLabel")
            self.board_widget.key_selected.connect(self.lbl_key_inspect.setText)
            l_map.addWidget(self.lbl_key_inspect)
            lay.addWidget(gb_map)

            gb_h = QtWidgets.QGroupBox("Per-Key Mechanical Chatter Monitor (sub-25 ms re-trigger detector · RAM-only)")
            l_h = QtWidgets.QVBoxLayout(gb_h)
            rh = QtWidgets.QHBoxLayout()
            self.lbl_health_sum = QtWidgets.QLabel("Total detected sub-25 ms mechanical chatter events: --")
            b_ref = QtWidgets.QPushButton("Refresh Now"); b_ref.setObjectName("AccentBtn")
            b_ref.clicked.connect(lambda: self._hid_worker.enqueue_command("__health_refresh__", self._client.get_health))
            b_rst = QtWidgets.QPushButton("Reset Counters")
            b_rst.clicked.connect(lambda: self._run_hid("Reset Health", self._client.reset_health))
            rh.addWidget(self.lbl_health_sum, 1)
            rh.addWidget(b_ref)
            rh.addWidget(b_rst)
            l_h.addLayout(rh)

            self.tbl_health = QtWidgets.QTableWidget(0, 4)
            self.tbl_health.setHorizontalHeaderLabels(["Key", "Matrix [Row, Col]", "Sub-25 ms Events", "Assessment"])
            self.tbl_health.setAlternatingRowColors(True)
            self.tbl_health.setEditTriggers(QtWidgets.QAbstractItemView.EditTrigger.NoEditTriggers)
            self.tbl_health.horizontalHeader().setStretchLastSection(True)
            self.tbl_health.verticalHeader().setVisible(False)
            l_h.addWidget(self.tbl_health, 1)
            lay.addWidget(gb_h, 1)
            return tab

        def _build_flasher_tab(self) -> Any:
            tab = QtWidgets.QWidget()
            lay = QtWidgets.QVBoxLayout(tab)
            lay.setContentsMargins(14, 14, 14, 14)
            lay.setSpacing(10)

            warn = QtWidgets.QLabel(
                "HARDWARE COMPATIBILITY WARNING: ONLY flash onto Dark Project ALU81A Terra Nova V1 "
                "(ANSI 81-key 6×15 · Westberry Tech WB32FQ95 · ROM DFU 0x342D:0xDFA0).\n"
                "DO NOT flash on ISO variants, different MCU revisions, or other keyboards. Always back up stock firmware first!"
            )
            warn.setObjectName("WarnBanner")
            warn.setWordWrap(True)
            lay.addWidget(warn)

            # OS-specific permissions / driver bar
            perm_ok, perm_hint = check_os_hid_permissions()
            r_os = QtWidgets.QHBoxLayout()
            lbl_os = QtWidgets.QLabel(f"OS Check: {perm_hint}")
            lbl_os.setStyleSheet(f"color: {'#6EE7B7' if perm_ok else '#FCD34D'}; font-weight: 600;")
            r_os.addWidget(lbl_os, 1)
            if platform_id() == "linux":
                b_udev = QtWidgets.QPushButton("Copy 99-terra-nova.rules")
                b_udev.clicked.connect(self._copy_udev_rules)
                r_os.addWidget(b_udev)
            b_os_help = QtWidgets.QPushButton("Setup Guide")
            b_os_help.clicked.connect(self._show_os_help)
            r_os.addWidget(b_os_help)
            lay.addLayout(r_os)

            # 1. DFU Tool & Device
            gb_dfu = QtWidgets.QGroupBox("1. WB32 DFU Tool & Device Detection")
            l_dfu = QtWidgets.QVBoxLayout(gb_dfu)
            r1 = QtWidgets.QHBoxLayout()
            self.ed_dfu_cli = QtWidgets.QLineEdit(find_wb32_dfu_cli() or "")
            b_cli = QtWidgets.QPushButton("Browse")
            b_cli.clicked.connect(self._browse_dfu_cli)
            r1.addWidget(QtWidgets.QLabel("wb32-dfu-updater_cli:"))
            r1.addWidget(self.ed_dfu_cli, 1)
            r1.addWidget(b_cli)
            l_dfu.addLayout(r1)

            r2 = QtWidgets.QHBoxLayout()
            b_chk = QtWidgets.QPushButton("Check DFU Device (-l)")
            b_chk.setObjectName("AccentBtn")
            b_chk.clicked.connect(self._check_dfu_device)
            self.lbl_dfu_status = QtWidgets.QLabel(
                "Enter DFU: Hold Fn + Backspace for 1.5 s (or replug USB-C holding Esc — works even in Safe Mode)."
            )
            self.lbl_dfu_status.setWordWrap(True)
            r2.addWidget(b_chk)
            r2.addWidget(self.lbl_dfu_status, 1)
            l_dfu.addLayout(r2)
            lay.addWidget(gb_dfu)

            # 2. Firmware Binary & Pre-Flash Safety Check
            gb_bin = QtWidgets.QGroupBox("2. Select & Validate Firmware Binary (.bin)")
            l_bin = QtWidgets.QVBoxLayout(gb_bin)
            rb = QtWidgets.QHBoxLayout()
            default_bin = find_default_firmware_bin()
            self.ed_fw_bin = QtWidgets.QLineEdit(str(default_bin) if default_bin else "")
            self.ed_fw_bin.textChanged.connect(lambda _: self._refresh_firmware_validation())
            b_fw = QtWidgets.QPushButton("Browse .bin")
            b_fw.clicked.connect(self._browse_fw_bin)
            rb.addWidget(QtWidgets.QLabel("Firmware .bin:"))
            rb.addWidget(self.ed_fw_bin, 1)
            rb.addWidget(b_fw)
            l_bin.addLayout(rb)

            self.lbl_fw_valid = QtWidgets.QLabel("Select a WB32FQ95 firmware .bin file.")
            self.lbl_fw_sha = QtWidgets.QLabel("SHA-256: --")
            self.lbl_fw_sha.setObjectName("SubLabel")
            self.lbl_fw_sha.setFont(QtGui.QFont("Courier New", 10))
            l_bin.addWidget(self.lbl_fw_valid)
            l_bin.addWidget(self.lbl_fw_sha)
            lay.addWidget(gb_bin)

            # 3. Backup, Two-Step Flash (-D then -R), Console
            gb_act = QtWidgets.QGroupBox("3. Backup & Two-Step Safe Flash (-D download, then separate -R reset)")
            l_act = QtWidgets.QVBoxLayout(gb_act)
            ra = QtWidgets.QHBoxLayout()
            self.btn_backup = QtWidgets.QPushButton("Backup Current Flash (128 KB)")
            self.btn_backup.clicked.connect(self._backup_firmware)
            self.btn_flash = QtWidgets.QPushButton("Flash Firmware & Reboot")
            self.btn_flash.setObjectName("DangerBtn")
            self.btn_flash.clicked.connect(self._flash_firmware)
            self.btn_reset = QtWidgets.QPushButton("Reset DFU Only (-R)")
            self.btn_reset.clicked.connect(self._reset_dfu_only)
            ra.addWidget(self.btn_backup)
            ra.addWidget(self.btn_flash)
            ra.addWidget(self.btn_reset)
            ra.addStretch(1)
            l_act.addLayout(ra)

            self.flash_log = QtWidgets.QPlainTextEdit()
            self.flash_log.setReadOnly(True)
            self.flash_log.setFont(QtGui.QFont("Courier New", 11))
            l_act.addWidget(self.flash_log, 1)
            lay.addWidget(gb_act, 1)
            return tab

        # ------------------------------------------------------------------
        # Telemetry Slots
        # ------------------------------------------------------------------
        def _set_btn_active(self, btn: Any, active: bool) -> None:
            cur = bool(btn.property("activeOption"))
            if cur != active:
                btn.setProperty("activeOption", active)
                btn.style().unpolish(btn)
                btn.style().polish(btn)

        def _on_telemetry(self, st: Any, mt: Any, health: Any) -> None:
            if health is not None:
                self._render_health(health)
            if st is None and (mt is not None or health is not None):
                return
            self._last_status = st
            if st is None:
                self.conn_badge.setText("○ DISCONNECTED (0xFF60)")
                self.conn_badge.setObjectName("ConnOffline")
                self.conn_badge.style().unpolish(self.conn_badge)
                self.conn_badge.style().polish(self.conn_badge)
                self.safe_banner.setVisible(False)
                for k, lbl in [
                    ("battery", "Battery: --"),
                    ("mode", "Mode: --"),
                    ("socd", "SOCD: --"),
                    ("debounce", "Debounce: --"),
                    ("theme", "Seascape: --"),
                    ("wpm", "WPM: --"),
                    ("layer", "Layer: --"),
                ]:
                    self.pills[k].setText(lbl)
                return

            dev = DEV_NAMES.get(st.transport_dev, f"DEV{st.transport_dev}")
            self.conn_badge.setText(f"● CONNECTED ({dev})")
            self.conn_badge.setObjectName("ConnOnline")
            self.conn_badge.style().unpolish(self.conn_badge)
            self.conn_badge.style().polish(self.conn_badge)

            self.safe_banner.setVisible(bool(st.safe_mode))

            chg = " ⚡" if st.charging else (" ECO" if (not st.usb_powered and 0 < st.battery_pct <= 25) else "")
            self.pills["battery"].setText(f"Battery: {st.battery_pct}%{chg}")
            self.pills["mode"].setText(f"Mode: {'GAME' if st.gaming_mode else 'Standard'}")
            ad_n = SOCD_MODE_NAMES.get(st.socd_ad_mode, "OFF")
            ws_n = SOCD_MODE_NAMES.get(st.socd_ws_mode, "OFF")
            self.pills["socd"].setText(f"SOCD: A+D={ad_n} W+S={ws_n}")
            deb_s = "Asym" if st.debounce_mode == 0 else "Sym"
            self.pills["debounce"].setText(f"Debounce: {deb_s} {st.debounce_ms}ms")
            th_s = THEME_NAMES.get(st.seascape_theme, str(st.seascape_theme)).title()
            self.pills["theme"].setText(f"Seascape: {th_s}{' +Rain' if st.rain_enabled else ''}")
            self.pills["wpm"].setText(f"WPM: {st.wpm_live} (pk {st.wpm_peak})")
            self.pills["layer"].setText(f"Layer: {st.active_layer} ({'Mac' if st.default_os else 'Win'})")

            for tid, btn in self.theme_btns.items():
                self._set_btn_active(btn, st.seascape_theme == tid)
            for ms, btn in self.deb_ms_btns.items():
                self._set_btn_active(btn, st.debounce_ms == ms)

            self.rain_chk.setChecked(st.rain_enabled)
            self.rb_asym.setChecked(st.debounce_mode == 0)
            self.rb_sym.setChecked(st.debounce_mode == 1)
            self.chk_strict.setChecked(st.trainer_strict)

            socd_enabled = bool(st.gaming_mode and not st.safe_mode)
            for (axis, mid), btn in self.socd_btns.items():
                btn.setEnabled(socd_enabled)
                cur_m = st.socd_ad_mode if axis == "ad" else st.socd_ws_mode
                self._set_btn_active(btn, st.gaming_mode and cur_m == mid)

            if st.gaming_mode:
                self.lbl_socd_note.setText(f"Game Mode active — A+D={ad_n}, W+S={ws_n} (Fn+Z / Fn+X)")
            else:
                self.lbl_socd_note.setText(
                    "Permanently disabled in Standard Mode — flip top-edge switch to Game Mode to configure."
                )

            if mt is not None:
                self.lbl_mt_strafe.setText(
                    f"Counter-Strafe: {mt.strafe_perf:4d}/{mt.strafe_total:<4d} ({mt.strafe_perf_pct:5.1f}%)  "
                    f"Overlaps={mt.strafe_overlaps:<3d}  AvgGap={mt.strafe_avg_gap_ms:4.1f}ms"
                )
                self.lbl_mt_bhop.setText(
                    f"Bhop Rhythm:    {mt.bhop_perf:4d}/{mt.bhop_attempts:<4d} ({mt.bhop_perf_pct:5.1f}%)  "
                    f"Streak={st.bhop_streak:<2d}  Best={mt.bhop_best_streak}"
                )
                self.lbl_mt_cj.setText(f"Crouch-Jump:    {mt.cj_perf:4d}/{mt.cj_attempts:<4d} ({mt.cj_perf_pct:5.1f}%)")
                self.lbl_mt_jb.setText(f"Jumpbug:        {mt.jb_hits:4d}/{mt.jb_attempts:<4d}")
                self.pb_strafe.setValue(int(round(mt.strafe_perf_pct)))
                self.pb_bhop.setValue(int(round(mt.bhop_perf_pct)))
                self.pb_cj.setValue(int(round(mt.cj_perf_pct)))

        def _render_health(self, rep: SwitchHealthReport) -> None:
            self.board_widget.set_chatter_map(rep.top_keys)
            suffix = " — All 81 switches clean!" if rep.total_chatter == 0 else ""
            self.lbl_health_sum.setText(f"Total detected sub-25 ms mechanical chatter events: {rep.total_chatter}{suffix}")
            self.tbl_health.setRowCount(len(rep.top_keys))
            for i, (row, col, cnt) in enumerate(rep.top_keys):
                kname = MATRIX_KEY_NAMES.get((row, col), f"R{row}C{col}")
                status = "Monitor / try 8 ms debounce" if cnt >= 5 else "Occasional bounce"
                for c_idx, val in enumerate([kname, f"[{row}, {col}]", str(cnt), status]):
                    item = QtWidgets.QTableWidgetItem(val)
                    if c_idx in (1, 2):
                        item.setTextAlignment(QtCore.Qt.AlignmentFlag.AlignCenter)
                    self.tbl_health.setItem(i, c_idx, item)

        def _on_command_finished(self, label: str, ok: bool, err: str) -> None:
            if err:
                self.statusBar().showMessage(f"{label} error: {err}")
            elif ok:
                self.statusBar().showMessage(f"{label}: OK")
            elif self._last_status is not None and self._last_status.safe_mode:
                self.statusBar().showMessage(f"{label}: BLOCKED by Hardware Safe Mode (press Fn + S on keyboard to unlock)")
            else:
                self.statusBar().showMessage(f"{label}: FAILED (check USB/2.4G connection)")

        # ------------------------------------------------------------------
        # Feature Actions
        # ------------------------------------------------------------------
        def _run_hid(self, label: str, fn: Callable[[], bool]) -> None:
            self._hid_worker.enqueue_command(label, fn)

        def _send_theme(self, name: str) -> None:
            self._run_hid(f"Theme -> {name}", lambda: self._client.set_theme(name))

        def _refresh_custom_swatches(self) -> None:
            for k, btn in self._swatch_btns.items():
                r, g, b = self._custom_pal[k]
                fg = "#0B1120" if (r * 0.299 + g * 0.587 + b * 0.114) > 150 else "#F8FAFC"
                btn.setStyleSheet(f"background-color: rgb({r},{g},{b}); color: {fg}; border: 1px solid #475569;")

        def _load_custom_preset_name(self, name: str) -> None:
            if name in CUSTOM_THEME_PRESETS:
                self._custom_pal = dict(CUSTOM_THEME_PRESETS[name])
                self._refresh_custom_swatches()

        def _pick_custom_color(self, key: str) -> None:
            r, g, b = self._custom_pal[key]
            col = QtWidgets.QColorDialog.getColor(QtGui.QColor(r, g, b), self, f"Pick Seascape Color: {key}")
            if col.isValid():
                self._custom_pal[key] = (col.red(), col.green(), col.blue())
                self._refresh_custom_swatches()

        def _apply_custom_theme(self) -> None:
            pal = dict(self._custom_pal)
            self._run_hid("Custom Seascape Theme", lambda: self._client.set_custom_theme(pal, apply_now=True))

        def _export_custom_theme(self) -> None:
            path, _ = QtWidgets.QFileDialog.getSaveFileName(self, "Export Custom Seascape Preset", "terra_nova_theme.json", "JSON (*.json)")
            if path:
                Path(path).write_text(json.dumps({k: list(v) for k, v in self._custom_pal.items()}, indent=2), encoding="utf-8")
                self.statusBar().showMessage(f"Exported custom theme to {Path(path).name}")

        def _import_custom_theme(self) -> None:
            path, _ = QtWidgets.QFileDialog.getOpenFileName(self, "Import Custom Seascape Preset", "", "JSON (*.json)")
            if not path:
                return
            try:
                raw = json.loads(Path(path).read_text(encoding="utf-8"))
                keys = ("sun", "sky_left", "sky_right", "cloud", "ocean_top", "ocean_deep", "glint")
                self._custom_pal = {k: tuple(max(0, min(255, int(x))) for x in raw[k][:3]) for k in keys}
                self._refresh_custom_swatches()
                self._apply_custom_theme()
            except Exception as exc:
                QtWidgets.QMessageBox.warning(self, "Invalid Theme JSON", f"Could not load preset: {exc}")

        def _on_rain_clicked(self) -> None:
            val = self.rain_chk.isChecked()
            self._run_hid(f"Rain -> {'ON' if val else 'OFF'}", lambda: self._client.set_runtime_flags(rain=val))

        def _set_alert_rgb(self, r: int, g: int, b: int) -> None:
            self.sp_r.setValue(r)
            self.sp_g.setValue(g)
            self.sp_b.setValue(b)

        def _send_alert(self) -> None:
            r, g, b, dur = self.sp_r.value(), self.sp_g.value(), self.sp_b.value(), self.sp_dur.value()
            self._run_hid("Send RGB Alert", lambda: self._client.set_alert(r, g, b, dur))

        def _set_socd(self, axis: str, mode: str) -> None:
            if axis == "ad":
                self._run_hid(f"SOCD A+D -> {mode}", lambda: self._client.set_runtime_flags(socd_ad=mode))
            else:
                self._run_hid(f"SOCD W+S -> {mode}", lambda: self._client.set_runtime_flags(socd_ws=mode))

        def _on_strict_clicked(self) -> None:
            val = self.chk_strict.isChecked()
            self._run_hid(f"Trainer Strict -> {'ON' if val else 'OFF'}", lambda: self._client.set_runtime_flags(trainer_strict=val))

        def _apply_tactical(self, kill_pulse: bool) -> None:
            self._run_hid(
                "CS2 Tactical Update",
                lambda: self._client.set_tactical(
                    self.chk_tac_act.isChecked(),
                    self.sp_slot.value(),
                    self.sp_c4.value(),
                    ammo_low=self.chk_ammo.isChecked(),
                    hp_pct=self.sp_hp.value(),
                    flash_lvl=self.sp_flash.value(),
                    has_defuse_kit=self.chk_kit.isChecked(),
                    kill_pulse=kill_pulse,
                ),
            )

        def _browse_daemon_cfg(self) -> None:
            path, _ = QtWidgets.QFileDialog.getOpenFileName(self, "Select Daemon Config JSON", str(REPO_ROOT / "host"), "JSON (*.json);;All (*)")
            if path:
                self.ed_daemon_cfg.setText(path)

        def _append_daemon_log(self, msg: str) -> None:
            self.daemon_log.appendPlainText(f"[{datetime.now().strftime('%H:%M:%S')}] {msg}")

        def _toggle_daemon(self) -> None:
            if self._daemon is not None and self._daemon.running:
                self._daemon.stop()
                self._daemon = None
                self.btn_daemon.setText("Start Daemon")
                return
            cfg_str = self.ed_daemon_cfg.text().strip()
            cfg_path = Path(cfg_str) if cfg_str else None
            port = self.sp_gsi_port.value()
            self._daemon = BackgroundDaemonController(
                dispatch_hid=self._hid_worker.call_sync,
                config_path=cfg_path,
                gsi_port=port if port > 0 else None,
                auto_theme=self.chk_auto_theme.isChecked(),
                on_log=lambda m: self.daemon_log_signal.emit(m),
            )
            self._daemon.start()
            self.btn_daemon.setText("Stop Daemon")

        # ------------------------------------------------------------------
        # Flasher & OS Helper Actions
        # ------------------------------------------------------------------
        def _browse_dfu_cli(self) -> None:
            path, _ = QtWidgets.QFileDialog.getOpenFileName(self, "Locate wb32-dfu-updater_cli")
            if path:
                self.ed_dfu_cli.setText(path)

        def _browse_fw_bin(self) -> None:
            path, _ = QtWidgets.QFileDialog.getOpenFileName(
                self, "Select WB32FQ95 Firmware (.bin)", str(REPO_ROOT / "prebuilt"), "Firmware Binary (*.bin);;All (*)"
            )
            if path:
                self.ed_fw_bin.setText(path)

        def _refresh_firmware_validation(self) -> None:
            raw = self.ed_fw_bin.text().strip()
            if not raw:
                self.lbl_fw_valid.setText("No firmware .bin selected.")
                self.lbl_fw_valid.setStyleSheet("color: #94A6C2;")
                self.lbl_fw_sha.setText("SHA-256: --")
                self.btn_flash.setEnabled(False)
                return
            res = validate_wb32_firmware_binary(Path(raw))
            if res.valid:
                self.lbl_fw_valid.setText(f"PASS: {res.message}")
                self.lbl_fw_valid.setStyleSheet("color: #6EE7B7; font-weight: 600;")
                self.lbl_fw_sha.setText(f"SHA-256: {res.sha256}")
                self.btn_flash.setEnabled(not self._flash_busy)
            else:
                self.lbl_fw_valid.setText(f"REJECTED: {res.message}")
                self.lbl_fw_valid.setStyleSheet("color: #FCA5A5; font-weight: 600;")
                self.lbl_fw_sha.setText("SHA-256: --")
                self.btn_flash.setEnabled(False)

        def _require_dfu_cli(self) -> Optional[str]:
            cli = self.ed_dfu_cli.text().strip()
            if cli and Path(cli).exists():
                return cli
            found = find_wb32_dfu_cli()
            if found:
                self.ed_dfu_cli.setText(found)
                return found
            QtWidgets.QMessageBox.warning(
                self,
                "wb32-dfu-updater_cli Not Found",
                "Could not locate `wb32-dfu-updater_cli`.\n\n" + dfu_install_instructions(),
            )
            return None

        def _set_flash_busy(self, busy: bool) -> None:
            self._flash_busy = busy
            self._hid_worker.set_paused(busy)
            self.btn_backup.setEnabled(not busy)
            self.btn_reset.setEnabled(not busy)
            self._refresh_firmware_validation()

        def _start_dfu_job(self, steps: list[tuple[str, list[str]]], success_msg: str, on_done: Optional[Callable[[bool, str], None]] = None) -> None:
            if self._flash_busy:
                return
            self._set_flash_busy(True)
            t = DfuCommandThread(steps, success_msg)
            t.log_line.connect(self.flash_log.appendPlainText)

            def _done(ok: bool, msg: str) -> None:
                self._set_flash_busy(False)
                self.statusBar().showMessage(msg)
                if on_done is not None:
                    on_done(ok, msg)

            t.finished_result.connect(_done)
            self._flash_thread = t
            t.start()

        def _check_dfu_device(self) -> None:
            cli = self._require_dfu_cli()
            if not cli:
                return
            self._start_dfu_job(
                [("check_dfu", [cli, "-l"])],
                "WB32 DFU device detected (0x342D:0xDFA0) — ready to backup or flash!",
                on_done=lambda ok, msg: self.lbl_dfu_status.setText(msg),
            )

        def _backup_firmware(self) -> None:
            cli = self._require_dfu_cli()
            if not cli:
                return
            default_name = f"terra_nova_backup_{datetime.now().strftime('%Y%m%d_%H%M%S')}.bin"
            save_path, _ = QtWidgets.QFileDialog.getSaveFileName(self, "Save 128 KB Flash Backup", default_name, "Firmware Binary (*.bin)")
            if not save_path:
                return

            def _after(ok: bool, _msg: str) -> None:
                if ok and Path(save_path).exists():
                    sha = hashlib.sha256(Path(save_path).read_bytes()).hexdigest()
                    self.flash_log.appendPlainText(f"BACKUP SAVED: {save_path}\nSHA-256: {sha}")

            self._start_dfu_job(
                [
                    ("check_dfu", [cli, "-l"]),
                    ("backup_upload", [cli, "-s", "0x08000000", "-Z", "131072", "-U", save_path]),
                ],
                f"128 KB flash backup saved to {Path(save_path).name}",
                on_done=_after,
            )

        def _flash_firmware(self) -> None:
            cli = self._require_dfu_cli()
            if not cli:
                return
            bin_path = Path(self.ed_fw_bin.text().strip())
            res = validate_wb32_firmware_binary(bin_path)
            if not res.valid:
                QtWidgets.QMessageBox.critical(self, "Invalid Firmware Binary", res.message)
                return

            reply = QtWidgets.QMessageBox.warning(
                self,
                "Confirm WB32 Firmware Flash",
                f"Flash this verified image to Dark Project ALU81A Terra Nova V1 (WB32FQ95)?\n\n"
                f"File:   {bin_path.name}\n"
                f"Size:   {res.size_bytes:,} bytes\n"
                f"SHA256: {res.sha256[:28]}...\n\n"
                "Verify your keyboard is ONLY a Terra Nova V1 ANSI (0x342D:0xDFA0) in DFU mode,\n"
                "and DO NOT unplug USB-C until both Download (-D) and Reset (-R) complete!",
                QtWidgets.QMessageBox.StandardButton.Ok | QtWidgets.QMessageBox.StandardButton.Cancel,
                QtWidgets.QMessageBox.StandardButton.Cancel,
            )
            if reply != QtWidgets.QMessageBox.StandardButton.Ok:
                return

            # Strict two-step WB32 flash: -D download first, then separate -R reset!
            self._start_dfu_job(
                [
                    ("check_dfu", [cli, "-l"]),
                    ("download", [cli, "-s", "0x08000000", "-D", str(bin_path)]),
                    ("reset", [cli, "-R"]),
                ],
                "Flash & reboot complete! Reconnecting over 0xFF60...",
            )

        def _reset_dfu_only(self) -> None:
            cli = self._require_dfu_cli()
            if not cli:
                return
            self._start_dfu_job([("reset", [cli, "-R"])], "DFU reset complete.")

        def _copy_udev_rules(self) -> None:
            QtWidgets.QApplication.clipboard().setText(LINUX_UDEV_RULES)
            self.statusBar().showMessage("Copied Linux udev rules (99-terra-nova.rules) to clipboard.")
            QtWidgets.QMessageBox.information(
                self,
                "Linux udev Rules Copied",
                "Copied 99-terra-nova.rules to clipboard!\n\n"
                "Install from terminal:\n"
                "  sudo cp host/99-terra-nova.rules /etc/udev/rules.d/\n"
                "  sudo udevadm control --reload-rules && sudo udevadm trigger\n\n"
                "Then unplug and replug your keyboard / 2.4 GHz dongle.",
            )

        def _show_os_help(self) -> None:
            QtWidgets.QMessageBox.information(self, f"OS Setup — {platform_label()}", dfu_install_instructions())

        def _show_about(self) -> None:
            QtWidgets.QMessageBox.information(
                self,
                "About Terra Nova Control Center",
                "Terra Nova Control Center & Custom QMK/Vial Firmware\n\n"
                "Target Hardware ONLY:\n"
                "  Dark Project ALU81A Terra Nova (V1, ANSI 81-key 6x15)\n"
                "  MCU: Westberry Tech WB32FQ95 (0x342D:0xE40B / DFU 0x342D:0xDFA0)\n\n"
                f"Runtime: {platform_label()} · {qt_binding} (Qt {QtCore.qVersion()})\n"
                "License: GNU GPL-2.0-or-later (Qt/PySide6 LGPL-3.0)\n"
                "Unofficial open-source community project — not affiliated with Dark Project.",
            )

        # ------------------------------------------------------------------
        # Lifecycle
        # ------------------------------------------------------------------
        def _shutdown_workers(self) -> None:
            if self._daemon is not None:
                self._daemon.stop()
                self._daemon = None
            self._hid_worker.stop()
            self._hid_worker.wait(1500)
            if self._tray is not None:
                self._tray.hide()

        def _quit_completely(self) -> None:
            self._really_quit = True
            self._shutdown_workers()
            self.close()
            inst = QtWidgets.QApplication.instance()
            if inst is not None:
                inst.quit()

        def closeEvent(self, event: Any) -> None:
            if not self._really_quit and self._daemon is not None and self._daemon.running and self._tray is not None:
                self.hide()
                self._tray.showMessage(
                    "Terra Nova Control Center",
                    "Still running in background tray (daemon active). Right-click tray icon -> Quit to exit.",
                )
                event.ignore()
                return

            self._shutdown_workers()
            event.accept()

    app = QtWidgets.QApplication.instance()
    if app is None:
        app = QtWidgets.QApplication(sys.argv)
    app.setStyle("Fusion")
    app.setApplicationName("Terra Nova Control Center")
    app.setApplicationDisplayName("Terra Nova Control Center")
    app.setStyleSheet(KANAGAWA_QSS)

    icon = _create_app_icon()
    app.setWindowIcon(icon)

    win = TerraNovaMainWindow(icon)
    if not headless_smoke:
        win.show()

    if auto_close_ms is not None and auto_close_ms > 0:
        QtCore.QTimer.singleShot(auto_close_ms, win._quit_completely)

    return int(app.exec())


if __name__ == "__main__":
    raise SystemExit(launch_gui())
