#!/usr/bin/env python3
"""Cross-platform Windows/macOS RawHID (0xFF60) CLI, app-layer daemon, and CS2 GSI bridge
for the Dark Project ALU81A Terra Nova (V1 / WB32).

Works over BOTH wired USB and the 2.4 GHz wireless dongle (both expose 0x342D:0xE40B / 0xFF60).
All keyboard mutations are RAM-only (zero EEPROM wear).
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
from datetime import datetime
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import sys
import threading
import time
from typing import Any, Callable, Optional, Union

VENDOR_ID = 0x342D
PRODUCT_ID = 0xE40B
RAWHID_USAGE_PAGE = 0xFF60
REPORT_SIZE = 32

VENDOR_PREFIX = 0xFC
TACTICAL_PREFIX = 0xAB

CMD_GET_STATUS = 0x01
CMD_SET_APP_LAYER = 0x02
CMD_SET_ALERT = 0x03
CMD_SET_RUNTIME_FLAGS = 0x04
CMD_SET_TACTICAL = 0x05
CMD_GET_TRAINER_STATS = 0x06
CMD_RESET_TRAINER_STATS = 0x07
CMD_SET_THEME = 0x08

SOCD_MODE_NAMES = {
    0: "OFF",
    1: "NEUTRAL",
    2: "LAST",
}

THEME_NAMES = {
    0: "sunset",
    1: "night",
    2: "dawn",
}

THEME_IDS = {
    "sunset": 0,
    "night": 1,
    "dawn": 2,
}

DEV_NAMES = {
    0: "USB",
    1: "BT1",
    2: "BT2",
    3: "BT3",
    4: "BT4",
    5: "BT5",
    6: "2.4G",
}

WEAPON_TYPE_TO_SLOT = {
    "rifle": 1,
    "sniperrifle": 1,
    "smg": 1,
    "submachine gun": 1,
    "shotgun": 1,
    "machine gun": 1,
    "pistol": 2,
    "knife": 3,
    "fists": 3,
    "melee": 3,
    "grenade": 4,
    "c4": 5,
    "breachcharge": 5,
}


def _import_hid() -> Any:
    """Import hid/hidapi lazily, resolving Homebrew libhidapi.dylib on macOS automatically."""
    try:
        import hid  # type: ignore

        return hid
    except ImportError:
        if sys.platform != "darwin":
            raise

    import ctypes

    for libdir in ("/opt/homebrew/lib", "/usr/local/lib"):
        candidate = Path(libdir) / "libhidapi.dylib"
        if candidate.exists():
            orig_load = ctypes.cdll.LoadLibrary

            def _patched_load(name: str) -> Any:
                if name == "libhidapi.dylib":
                    return orig_load(str(candidate))
                return orig_load(name)

            ctypes.cdll.LoadLibrary = _patched_load  # type: ignore[method-assign]
            try:
                import hid  # type: ignore

                return hid
            finally:
                ctypes.cdll.LoadLibrary = orig_load  # type: ignore[method-assign]
    import hid  # type: ignore

    return hid


@dataclass
class TerraNovaStatus:
    active_layer: int
    default_os: int
    transport_dev: int
    battery_pct: int
    charging: bool
    gaming_mode: bool
    socd_ad: bool
    socd_ws: bool
    debounce_mode: int
    tactical_active: bool
    active_slot: int
    c4_leds: int
    app_layer: int = 0xFF
    rf_state: int = 0
    socd_ad_mode: int = 0
    socd_ws_mode: int = 0
    usb_powered: bool = True
    rgb_user_off: bool = False
    trainer_on: bool = False
    bhop_streak: int = 0
    seascape_theme: int = 0
    debounce_ms: int = 5


@dataclass
class TrainerSessionStats:
    strafe_total: int
    strafe_perf: int
    strafe_overlaps: int
    strafe_gap_sum_ms: int
    bhop_attempts: int
    bhop_perf: int
    bhop_best_streak: int
    cj_attempts: int
    cj_perf: int
    jb_attempts: int
    jb_hits: int

    @property
    def strafe_perf_pct(self) -> float:
        return (100.0 * self.strafe_perf / self.strafe_total) if self.strafe_total else 0.0

    @property
    def strafe_avg_gap_ms(self) -> float:
        return (float(self.strafe_gap_sum_ms) / self.strafe_total) if self.strafe_total else 0.0

    @property
    def bhop_perf_pct(self) -> float:
        return (100.0 * self.bhop_perf / self.bhop_attempts) if self.bhop_attempts else 0.0

    @property
    def cj_perf_pct(self) -> float:
        return (100.0 * self.cj_perf / self.cj_attempts) if self.cj_attempts else 0.0


def _pad32(payload: bytes) -> bytes:
    if len(payload) > REPORT_SIZE:
        raise ValueError(f"RawHID payload exceeds {REPORT_SIZE} bytes")
    return payload + bytes(REPORT_SIZE - len(payload))


def _encode_socd_mode(value: Optional[Union[bool, int, str]]) -> int:
    if value is None:
        return 0xFF
    if isinstance(value, bool):
        return 1 if value else 0
    if isinstance(value, str):
        key = value.strip().lower()
        mapping = {
            "off": 0,
            "0": 0,
            "neutral": 1,
            "valve": 1,
            "1": 1,
            "last": 2,
            "last_input": 2,
            "snaptap": 2,
            "2": 2,
        }
        if key not in mapping:
            raise ValueError(f"Unknown SOCD mode: {value!r}")
        return mapping[key]
    return max(0, min(2, int(value)))


def theme_for_hour(hour: int) -> int:
    """Map local clock hour (0..23) to Seascape theme (0=sunset, 1=night, 2=dawn)."""
    h = int(hour) % 24
    if 5 <= h <= 10:
        return THEME_IDS["dawn"]
    if 11 <= h <= 19:
        return THEME_IDS["sunset"]
    return THEME_IDS["night"]


def build_get_status_packet() -> bytes:
    return _pad32(bytes([VENDOR_PREFIX, CMD_GET_STATUS]))


def build_set_app_layer_packet(layer: Optional[int]) -> bytes:
    val = 0xFF if layer is None else max(0, min(255, int(layer)))
    return _pad32(bytes([VENDOR_PREFIX, CMD_SET_APP_LAYER, val]))


def build_set_alert_packet(r: int, g: int, b: int, duration_100ms: int) -> bytes:
    return _pad32(
        bytes(
            [
                VENDOR_PREFIX,
                CMD_SET_ALERT,
                max(0, min(255, int(r))),
                max(0, min(255, int(g))),
                max(0, min(255, int(b))),
                max(0, min(250, int(duration_100ms))),
            ]
        )
    )


def build_set_runtime_flags_packet(
    socd_ad: Optional[Union[bool, int, str]] = None,
    socd_ws: Optional[Union[bool, int, str]] = None,
    debounce_mode: Optional[int] = None,
    debounce_ms: Optional[int] = None,
) -> bytes:
    b_ad = _encode_socd_mode(socd_ad)
    b_ws = _encode_socd_mode(socd_ws)
    b_db = 0xFF if debounce_mode is None else (1 if int(debounce_mode) == 1 else 0)
    b_ms = 0xFF if debounce_ms is None else max(3, min(15, int(debounce_ms)))
    return _pad32(bytes([VENDOR_PREFIX, CMD_SET_RUNTIME_FLAGS, b_ad, b_ws, b_db, b_ms]))


def build_set_tactical_packet(
    game_active: bool,
    active_slot: int = 0,
    c4_leds: int = 0,
    ammo_low: bool = False,
    hp_pct: int = 0,
    flash_lvl: int = 0,
) -> bytes:
    slot = max(0, min(5, int(active_slot)))
    c4 = max(0, min(12, int(c4_leds)))
    gsi_flags = 0x01 if ammo_low else 0x00
    hp = max(0, min(100, int(hp_pct)))
    flash = max(0, min(255, int(flash_lvl)))
    return _pad32(bytes([VENDOR_PREFIX, CMD_SET_TACTICAL, 1 if game_active else 0, slot, c4, gsi_flags, hp, flash]))


def build_get_trainer_stats_packet() -> bytes:
    return _pad32(bytes([VENDOR_PREFIX, CMD_GET_TRAINER_STATS]))


def build_reset_trainer_stats_packet() -> bytes:
    return _pad32(bytes([VENDOR_PREFIX, CMD_RESET_TRAINER_STATS]))


def build_set_theme_packet(theme: Union[int, str]) -> bytes:
    if isinstance(theme, str):
        key = theme.strip().lower()
        if key == "auto":
            tid = theme_for_hour(datetime.now().hour)
        elif key in THEME_IDS:
            tid = THEME_IDS[key]
        else:
            raise ValueError(f"Unknown seascape theme: {theme!r}")
    else:
        tid = int(theme) % 3
    return _pad32(bytes([VENDOR_PREFIX, CMD_SET_THEME, tid]))


def parse_status_reply(reply: bytes) -> Optional[TerraNovaStatus]:
    if not reply or len(reply) < 13:
        return None
    if reply[0] != VENDOR_PREFIX or reply[1] != CMD_GET_STATUS:
        return None
    socd_flags = reply[8]
    socd_ad = bool(socd_flags & 0x01)
    socd_ws = bool(socd_flags & 0x02)
    ad_mode = (socd_flags >> 2) & 0x03
    ws_mode = (socd_flags >> 4) & 0x03
    if ad_mode == 0 and socd_ad:
        ad_mode = 2
    if ws_mode == 0 and socd_ws:
        ws_mode = 2

    has_ext = len(reply) >= 21 and reply[20] != 0
    return TerraNovaStatus(
        active_layer=reply[2],
        default_os=reply[3],
        transport_dev=reply[4],
        battery_pct=reply[5],
        charging=bool(reply[6]),
        gaming_mode=bool(reply[7]),
        socd_ad=socd_ad,
        socd_ws=socd_ws,
        debounce_mode=reply[9],
        tactical_active=bool(reply[10]),
        active_slot=reply[11],
        c4_leds=reply[12],
        app_layer=reply[13] if len(reply) > 13 else 0xFF,
        rf_state=reply[14] if len(reply) > 14 else 0,
        socd_ad_mode=ad_mode,
        socd_ws_mode=ws_mode,
        usb_powered=bool(reply[15]) if has_ext else (reply[4] == 0),
        rgb_user_off=bool(reply[16]) if has_ext else False,
        trainer_on=bool(reply[17]) if has_ext else False,
        bhop_streak=reply[18] if has_ext else 0,
        seascape_theme=reply[19] if has_ext else 0,
        debounce_ms=reply[20] if has_ext else 5,
    )


def parse_trainer_stats_reply(reply: bytes) -> Optional[TrainerSessionStats]:
    if not reply or len(reply) < 25:
        return None
    if reply[0] != VENDOR_PREFIX or reply[1] != CMD_GET_TRAINER_STATS:
        return None
    vals = struct.unpack_from("<HHHIHHBHHHH", reply, 2)
    return TrainerSessionStats(
        strafe_total=vals[0],
        strafe_perf=vals[1],
        strafe_overlaps=vals[2],
        strafe_gap_sum_ms=vals[3],
        bhop_attempts=vals[4],
        bhop_perf=vals[5],
        bhop_best_streak=vals[6],
        cj_attempts=vals[7],
        cj_perf=vals[8],
        jb_attempts=vals[9],
        jb_hits=vals[10],
    )


def match_app_layer(app_name: Optional[str], rules: dict[str, int]) -> Optional[int]:
    if not app_name:
        return None
    low = app_name.strip().lower()
    for pattern, layer in rules.items():
        if pattern.strip().lower() == low:
            return int(layer)
    return None


class CS2GsiTracker:
    """Tracks CS2 Game State Integration JSON -> weapon slot, C4 countdown, low ammo, HP, and flash."""

    def __init__(self, c4_duration_s: float = 40.0) -> None:
        self.c4_duration_s = c4_duration_s
        self._bomb_planted_at: Optional[float] = None
        self._last_slot: int = 0
        self._last_seen_at: Optional[float] = None
        self._last_ammo_low: bool = False
        self._last_hp_pct: int = 0
        self._last_flash_lvl: int = 0

    def update(self, payload: dict[str, Any], now: Optional[float] = None) -> tuple[bool, int, int]:
        ts = time.monotonic() if now is None else now
        self._last_seen_at = ts

        slot = 0
        ammo_low = False
        player = payload.get("player", {})
        weapons = player.get("weapons", {}) if isinstance(player, dict) else {}
        if isinstance(weapons, dict):
            for w in weapons.values():
                if isinstance(w, dict) and w.get("state") == "active":
                    wtype = str(w.get("type", "")).strip().lower()
                    slot = WEAPON_TYPE_TO_SLOT.get(wtype, 0)
                    clip = w.get("ammo_clip")
                    clip_max = w.get("ammo_clip_max")
                    if isinstance(clip, (int, float)) and isinstance(clip_max, (int, float)) and clip_max > 0:
                        ammo_low = (clip * 4) < clip_max
                    break
        self._last_slot = slot
        self._last_ammo_low = ammo_low

        pstate = player.get("state", {}) if isinstance(player, dict) else {}
        if isinstance(pstate, dict):
            hp = pstate.get("health")
            fl = pstate.get("flashed")
            self._last_hp_pct = max(0, min(100, int(hp))) if isinstance(hp, (int, float)) else 0
            self._last_flash_lvl = max(0, min(255, int(fl))) if isinstance(fl, (int, float)) else 0
        else:
            self._last_hp_pct = 0
            self._last_flash_lvl = 0

        round_info = payload.get("round", {})
        bomb_state = str(round_info.get("bomb", "")).strip().lower() if isinstance(round_info, dict) else ""

        if bomb_state == "planted":
            if self._bomb_planted_at is None:
                self._bomb_planted_at = ts
            remaining = max(0.0, self.c4_duration_s - (ts - self._bomb_planted_at))
            if remaining <= 0.0:
                c4_leds = 0
            else:
                c4_leds = max(1, min(12, int(math.ceil((remaining / self.c4_duration_s) * 12.0))))
        else:
            self._bomb_planted_at = None
            c4_leds = 0

        return (True, slot, c4_leds)

    def current_c4_leds(self, now: Optional[float] = None) -> int:
        if self._bomb_planted_at is None:
            return 0
        ts = time.monotonic() if now is None else now
        remaining = max(0.0, self.c4_duration_s - (ts - self._bomb_planted_at))
        if remaining <= 0.0:
            self._bomb_planted_at = None
            return 0
        return max(1, min(12, int(math.ceil((remaining / self.c4_duration_s) * 12.0))))

    @property
    def last_slot(self) -> int:
        return self._last_slot

    @property
    def last_ammo_low(self) -> bool:
        return self._last_ammo_low

    @property
    def last_hp_pct(self) -> int:
        return self._last_hp_pct

    @property
    def last_flash_lvl(self) -> int:
        return self._last_flash_lvl


class TerraNovaHID:
    """Resilient RawHID 0xFF60 client supporting both wired USB and 2.4 GHz dongle."""

    def __init__(
        self,
        enumerator: Optional[Callable[[], list[dict[str, Any]]]] = None,
        opener: Optional[Callable[[Any], Any]] = None,
    ) -> None:
        self._enumerator = enumerator
        self._opener = opener
        self._dev: Any = None
        self._lock = threading.Lock()

    def _default_enumerate(self) -> list[dict[str, Any]]:
        hid = _import_hid()
        return list(hid.enumerate(VENDOR_ID, 0))

    def _default_open(self, path: Any) -> Any:
        hid = _import_hid()
        if hasattr(hid, "Device"):
            return hid.Device(path=path)
        dev = hid.device()
        dev.open_path(path)
        return dev

    def _list_candidates(self) -> list[dict[str, Any]]:
        try:
            items = self._enumerator() if self._enumerator is not None else self._default_enumerate()
        except Exception:
            return []
        matches = [
            d
            for d in items
            if d.get("vendor_id") == VENDOR_ID and d.get("usage_page") == RAWHID_USAGE_PAGE
        ]
        # Prefer wired keyboard (bcdDevice != 0x0100) before 2.4G dongle (bcdDevice == 0x0100)
        matches.sort(key=lambda d: (1 if d.get("release_number") == 0x0100 else 0))
        return matches

    def close(self) -> None:
        if self._dev is not None:
            try:
                self._dev.close()
            except Exception:
                pass
            self._dev = None

    def connect(self) -> bool:
        with self._lock:
            self.close()
            candidates = self._list_candidates()
            if not candidates:
                return False
            opener = self._opener if self._opener is not None else self._default_open
            for info in candidates:
                try:
                    dev = opener(info["path"])
                    # Probe with GET_STATUS so an idle/disconnected dongle is skipped if wired is present
                    if len(candidates) > 1:
                        probe = self._exchange_unlocked(dev, build_get_status_packet(), timeout_ms=250)
                        if not probe or probe[0] != VENDOR_PREFIX:
                            try:
                                dev.close()
                            except Exception:
                                pass
                            continue
                    self._dev = dev
                    return True
                except Exception:
                    continue
            return False

    def _exchange_unlocked(self, dev: Any, packet: bytes, timeout_ms: int = 500) -> Optional[bytes]:
        try:
            # Report ID 0x00 prefix required by hidapi on Windows & macOS
            dev.write(bytes([0x00]) + packet)
            # python-hid (`Device.read(size, timeout=ms)`) vs cython-hidapi (`device.read(size, timeout_ms)`)
            try:
                resp = dev.read(REPORT_SIZE, timeout=timeout_ms)
            except TypeError:
                resp = dev.read(REPORT_SIZE, timeout_ms)
            return bytes(resp) if resp else None
        except Exception:
            return None

    def exchange(self, packet: bytes, timeout_ms: int = 500) -> Optional[bytes]:
        with self._lock:
            if self._dev is None:
                pass
            else:
                resp = self._exchange_unlocked(self._dev, packet, timeout_ms=timeout_ms)
                if resp:
                    return resp
                self.close()

        if not self.connect():
            return None
        with self._lock:
            if self._dev is None:
                return None
            resp = self._exchange_unlocked(self._dev, packet, timeout_ms=timeout_ms)
            if not resp:
                self.close()
            return resp

    def get_status(self) -> Optional[TerraNovaStatus]:
        resp = self.exchange(build_get_status_packet())
        return parse_status_reply(resp) if resp else None

    def set_app_layer(self, layer: Optional[int]) -> bool:
        resp = self.exchange(build_set_app_layer_packet(layer))
        return bool(resp and resp[0] == VENDOR_PREFIX and resp[1] == CMD_SET_APP_LAYER)

    def set_alert(self, r: int, g: int, b: int, duration_100ms: int) -> bool:
        resp = self.exchange(build_set_alert_packet(r, g, b, duration_100ms))
        return bool(resp and resp[0] == VENDOR_PREFIX and resp[1] == CMD_SET_ALERT)

    def set_runtime_flags(
        self,
        socd_ad: Optional[Union[bool, int, str]] = None,
        socd_ws: Optional[Union[bool, int, str]] = None,
        debounce_mode: Optional[int] = None,
        debounce_ms: Optional[int] = None,
    ) -> bool:
        resp = self.exchange(build_set_runtime_flags_packet(socd_ad, socd_ws, debounce_mode, debounce_ms))
        return bool(resp and resp[0] == VENDOR_PREFIX and resp[1] == CMD_SET_RUNTIME_FLAGS)

    def set_tactical(
        self,
        game_active: bool,
        active_slot: int = 0,
        c4_leds: int = 0,
        ammo_low: bool = False,
        hp_pct: int = 0,
        flash_lvl: int = 0,
    ) -> bool:
        resp = self.exchange(
            build_set_tactical_packet(game_active, active_slot, c4_leds, ammo_low, hp_pct, flash_lvl)
        )
        return bool(resp and resp[0] == VENDOR_PREFIX and resp[1] == CMD_SET_TACTICAL)

    def get_trainer_stats(self) -> Optional[TrainerSessionStats]:
        resp = self.exchange(build_get_trainer_stats_packet())
        return parse_trainer_stats_reply(resp) if resp else None

    def reset_trainer_stats(self) -> bool:
        resp = self.exchange(build_reset_trainer_stats_packet())
        return bool(resp and resp[0] == VENDOR_PREFIX and resp[1] == CMD_RESET_TRAINER_STATS)

    def set_theme(self, theme: Union[int, str]) -> bool:
        resp = self.exchange(build_set_theme_packet(theme))
        return bool(resp and resp[0] == VENDOR_PREFIX and resp[1] == CMD_SET_THEME)


def get_foreground_app() -> Optional[str]:
    """Return active foreground process/app name on Windows or macOS."""
    if sys.platform == "win32":
        import ctypes
        from ctypes import wintypes

        user32 = ctypes.WinDLL("user32", use_last_error=True)
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)

        user32.GetForegroundWindow.argtypes = []
        user32.GetForegroundWindow.restype = wintypes.HWND
        user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
        user32.GetWindowThreadProcessId.restype = wintypes.DWORD
        kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
        kernel32.OpenProcess.restype = wintypes.HANDLE
        kernel32.QueryFullProcessImageNameW.argtypes = [
            wintypes.HANDLE,
            wintypes.DWORD,
            wintypes.LPWSTR,
            ctypes.POINTER(wintypes.DWORD),
        ]
        kernel32.QueryFullProcessImageNameW.restype = wintypes.BOOL
        kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
        kernel32.CloseHandle.restype = wintypes.BOOL

        hwnd = user32.GetForegroundWindow()
        if not hwnd:
            return None
        pid = wintypes.DWORD(0)
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        if not pid.value:
            return None
        PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
        handle = kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid.value)
        if not handle:
            return None
        try:
            buf = ctypes.create_unicode_buffer(512)
            size = wintypes.DWORD(len(buf))
            if kernel32.QueryFullProcessImageNameW(handle, 0, buf, ctypes.byref(size)):
                return Path(buf.value).name
            return None
        finally:
            kernel32.CloseHandle(handle)

    if sys.platform == "darwin":
        try:
            out = subprocess.check_output(
                [
                    "osascript",
                    "-e",
                    'tell application "System Events" to get name of first application process whose frontmost is true',
                ],
                text=True,
                stderr=subprocess.DEVNULL,
                timeout=1.0,
            )
            return out.strip() or None
        except Exception:
            return None

    return None


def _start_cs2_gsi_server(
    host: str,
    port: int,
    tracker: CS2GsiTracker,
    on_update: Callable[[bool, int, int], None],
) -> HTTPServer:
    class GsiHandler(BaseHTTPRequestHandler):
        def do_POST(self) -> None:  # noqa: N802
            try:
                length = int(self.headers.get("Content-Length", "0"))
                body = self.rfile.read(length) if length > 0 else b"{}"
                payload = json.loads(body.decode("utf-8", errors="replace"))
                active, slot, c4 = tracker.update(payload)
                on_update(active, slot, c4)
            except Exception:
                pass
            self.send_response(200)
            self.end_headers()

        def log_message(self, format: str, *args: Any) -> None:
            return

    server = HTTPServer((host, port), GsiHandler)
    t = threading.Thread(target=server.serve_forever, daemon=True)
    t.start()
    return server


def run_daemon(
    config_path: Optional[Path],
    gsi_port: Optional[int],
    poll_s: float,
    auto_theme: bool = False,
) -> int:
    rules: dict[str, int] = {}
    tactical_apps: set[str] = {"cs2.exe", "csgo.exe", "cs2"}

    if config_path is not None and config_path.exists():
        cfg = json.loads(config_path.read_text(encoding="utf-8"))
        rules = {str(k): int(v) for k, v in cfg.get("app_layers", {}).items()}
        if "tactical_apps" in cfg:
            tactical_apps = {str(a).strip().lower() for a in cfg["tactical_apps"]}

    client = TerraNovaHID()
    tracker = CS2GsiTracker()
    state_lock = threading.Lock()
    last_layer: Optional[int] = -1  # sentinel
    last_tactical: tuple[bool, int, int, bool, int, int] = (False, 0, 0, False, 0, 0)
    last_theme: Optional[int] = None
    gsi_focused = False

    def push_tactical(
        active: bool,
        slot: int,
        c4: int,
        ammo_low: bool = False,
        hp_pct: int = 0,
        flash_lvl: int = 0,
    ) -> None:
        nonlocal last_tactical
        nxt = (active, slot, c4, ammo_low, hp_pct, flash_lvl)
        with state_lock:
            if nxt == last_tactical:
                return
            if client.set_tactical(active, slot, c4, ammo_low, hp_pct, flash_lvl):
                last_tactical = nxt

    def on_gsi_update(active: bool, slot: int, c4: int) -> None:
        with state_lock:
            focused = gsi_focused
        push_tactical(
            active and focused,
            slot,
            c4,
            tracker.last_ammo_low,
            tracker.last_hp_pct,
            tracker.last_flash_lvl,
        )

    server: Optional[HTTPServer] = None
    if gsi_port:
        server = _start_cs2_gsi_server(
            "127.0.0.1",
            gsi_port,
            tracker,
            on_gsi_update,
        )
        print(f"CS2 GSI listener active on http://127.0.0.1:{gsi_port}")

    print("Terra Nova daemon running (Ctrl+C to stop)...")
    try:
        while True:
            app = get_foreground_app()
            app_low = app.strip().lower() if app else ""
            focused_now = app_low in tactical_apps
            with state_lock:
                gsi_focused = focused_now
                was_tactical = last_tactical[0]

            desired_layer = match_app_layer(app, rules)
            if desired_layer != last_layer:
                if client.set_app_layer(desired_layer):
                    last_layer = desired_layer

            if auto_theme:
                desired_theme = theme_for_hour(datetime.now().hour)
                if desired_theme != last_theme:
                    if client.set_theme(desired_theme):
                        last_theme = desired_theme

            if focused_now:
                push_tactical(
                    True,
                    tracker.last_slot,
                    tracker.current_c4_leds(),
                    tracker.last_ammo_low,
                    tracker.last_hp_pct,
                    tracker.last_flash_lvl,
                )
            elif was_tactical:
                push_tactical(False, 0, 0, False, 0, 0)

            time.sleep(poll_s)
    except KeyboardInterrupt:
        return 0
    finally:
        if server is not None:
            server.shutdown()
        client.close()


def main(argv: Optional[list[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Dark Project ALU81A Terra Nova RawHID controller & CS2 GSI daemon")
    sub = ap.add_subparsers(dest="cmd", required=True)

    sub.add_parser("status", help="Read live telemetry over USB or 2.4GHz dongle")

    p_layer = sub.add_parser("layer", help="Set or clear RAM-only app layer (4..9 or clear)")
    p_layer.add_argument("layer", help="Layer index 4..9, or 'clear'")

    p_alert = sub.add_parser("alert", help="Trigger transient RAM-only RGB alert")
    p_alert.add_argument("r", type=int)
    p_alert.add_argument("g", type=int)
    p_alert.add_argument("b", type=int)
    p_alert.add_argument("duration_100ms", type=int, help="Duration in 100ms ticks (e.g. 15 = 1.5s)")

    p_flags = sub.add_parser("flags", help="Set RAM-only 3-mode SOCD / debounce flags")
    p_flags.add_argument("--socd-ad", choices=["0", "1", "2", "off", "neutral", "last"], default=None)
    p_flags.add_argument("--socd-ws", choices=["0", "1", "2", "off", "neutral", "last"], default=None)
    p_flags.add_argument("--debounce", choices=["asym", "sym"], default=None)
    p_flags.add_argument("--debounce-ms", type=int, choices=[3, 5, 8], default=None)

    p_tac = sub.add_parser("tactical", help="Manually set CS2 tactical display state (RAM)")
    p_tac.add_argument("active", type=int, choices=[0, 1])
    p_tac.add_argument("--slot", type=int, default=0, help="Active weapon slot 0..5")
    p_tac.add_argument("--c4", type=int, default=0, help="C4 countdown LEDs 0..12")
    p_tac.add_argument("--ammo-low", action="store_true", help="Pulse R key for low magazine (<25%)")
    p_tac.add_argument("--hp", type=int, default=0, help="Player HP 0..100 (<=25 pulses Esc/~)")
    p_tac.add_argument("--flash", type=int, default=0, help="Flashbang blind level 0..255")

    p_stats = sub.add_parser("trainer-stats", help="Read live CS2 Movement Trainer session telemetry (RAM)")
    p_stats.add_argument("--reset", action="store_true", help="Reset session counters after reading")

    p_theme = sub.add_parser("theme", help="Switch Normal Mode Living Seascape theme in RAM")
    p_theme.add_argument("theme", choices=["sunset", "night", "dawn", "auto"])

    p_daemon = sub.add_parser("daemon", help="Run active-window layer switcher + optional CS2 GSI bridge")
    p_daemon.add_argument("--config", type=Path, default=None)
    p_daemon.add_argument("--cs2-gsi-port", type=int, default=59873, help="Local CS2 GSI port (0 to disable)")
    p_daemon.add_argument("--poll", type=float, default=0.35, help="Foreground window poll interval (seconds)")
    p_daemon.add_argument("--auto-theme", action="store_true", help="Auto-switch Seascape theme by local time of day")

    args = ap.parse_args(argv)

    if args.cmd == "daemon":
        return run_daemon(
            args.config,
            args.cs2_gsi_port if args.cs2_gsi_port > 0 else None,
            args.poll,
            auto_theme=args.auto_theme,
        )

    client = TerraNovaHID()
    try:
        if args.cmd == "status":
            st = client.get_status()
            if st is None:
                print("Terra Nova RawHID (0xFF60) not found or no reply.", file=sys.stderr)
                return 1
            dev = DEV_NAMES.get(st.transport_dev, f"DEV{st.transport_dev}")
            deb = "asym_eager_defer_pk (Moonstone)" if st.debounce_mode == 0 else "sym_eager_pk"
            ad_name = SOCD_MODE_NAMES.get(st.socd_ad_mode, str(st.socd_ad_mode))
            ws_name = SOCD_MODE_NAMES.get(st.socd_ws_mode, str(st.socd_ws_mode))
            theme_name = THEME_NAMES.get(st.seascape_theme, str(st.seascape_theme))
            pwr = "USB" if st.usb_powered else ("ECO" if 0 < st.battery_pct <= 25 else "BAT")
            print(
                f"Transport={dev} ({pwr})  Battery={st.battery_pct}%{' (CHARGING)' if st.charging else ''}  "
                f"Layer={st.active_layer}  BaseOS={'Mac' if st.default_os else 'Win'}\n"
                f"GamingMode={'ON' if st.gaming_mode else 'OFF'}  "
                f"SOCD(A+D={ad_name}, W+S={ws_name})  "
                f"Debounce={deb} ({st.debounce_ms}ms)\n"
                f"SeascapeTheme={theme_name}  RGB={'OFF' if st.rgb_user_off else 'ON'}  "
                f"Trainer={'ON' if st.trainer_on else 'OFF'} (streak={st.bhop_streak})  "
                f"Tactical={'ON' if st.tactical_active else 'OFF'}  Slot={st.active_slot}  C4_LEDs={st.c4_leds}/12"
            )
            return 0

        if args.cmd == "layer":
            val = None if args.layer.lower() in ("clear", "none", "off") else int(args.layer)
            ok = client.set_app_layer(val)
            print("OK" if ok else "FAILED")
            return 0 if ok else 1

        if args.cmd == "alert":
            ok = client.set_alert(args.r, args.g, args.b, args.duration_100ms)
            print("OK" if ok else "FAILED")
            return 0 if ok else 1

        if args.cmd == "flags":
            deb = None if args.debounce is None else (0 if args.debounce == "asym" else 1)
            ok = client.set_runtime_flags(
                socd_ad=args.socd_ad,
                socd_ws=args.socd_ws,
                debounce_mode=deb,
                debounce_ms=args.debounce_ms,
            )
            print("OK" if ok else "FAILED")
            return 0 if ok else 1

        if args.cmd == "tactical":
            ok = client.set_tactical(
                bool(args.active),
                args.slot,
                args.c4,
                ammo_low=args.ammo_low,
                hp_pct=args.hp,
                flash_lvl=args.flash,
            )
            print("OK" if ok else "FAILED")
            return 0 if ok else 1

        if args.cmd == "trainer-stats":
            st = client.get_trainer_stats()
            if st is None:
                print("Terra Nova RawHID (0xFF60) not found or no reply.", file=sys.stderr)
                return 1
            print(
                f"Counter-Strafe: {st.strafe_perf}/{st.strafe_total} perfect ({st.strafe_perf_pct:.1f}%)  "
                f"Overlaps={st.strafe_overlaps}  AvgGap={st.strafe_avg_gap_ms:.1f}ms\n"
                f"Bhop:           {st.bhop_perf}/{st.bhop_attempts} perfect ({st.bhop_perf_pct:.1f}%)  "
                f"BestStreak={st.bhop_best_streak}\n"
                f"Crouch-Jump:    {st.cj_perf}/{st.cj_attempts} perfect ({st.cj_perf_pct:.1f}%)  "
                f"Jumpbug={st.jb_hits}/{st.jb_attempts}"
            )
            if args.reset:
                ok = client.reset_trainer_stats()
                print("Reset: OK" if ok else "Reset: FAILED")
                return 0 if ok else 1
            return 0

        if args.cmd == "theme":
            ok = client.set_theme(args.theme)
            print("OK" if ok else "FAILED")
            return 0 if ok else 1

        return 1
    finally:
        client.close()


if __name__ == "__main__":
    raise SystemExit(main())
