# SPDX-License-Identifier: GPL-2.0-or-later
"""OS-specific platform helpers for Windows, macOS, and Linux used by Terra Nova GUI & CLI."""

from __future__ import annotations

import os
from pathlib import Path
import platform
import shutil
import sys
from typing import Any, Optional

REPO_ROOT = Path(__file__).resolve().parent.parent

LINUX_UDEV_RULES = """\
# Dark Project ALU81A Terra Nova V1 (WB32FQ95) — RawHID 0xFF60 + WB32 DFU
KERNEL=="hidraw*", SUBSYSTEM=="hidraw", ATTRS{idVendor}=="342d", ATTRS{idProduct}=="e40b", MODE="0660", TAG+="uaccess"
SUBSYSTEM=="usb", ATTR{idVendor}=="342d", ATTR{idProduct}=="e40b", MODE="0660", TAG+="uaccess"
SUBSYSTEM=="usb", ATTR{idVendor}=="342d", ATTR{idProduct}=="dfa0", MODE="0660", TAG+="uaccess"
"""


def platform_id() -> str:
    if sys.platform == "darwin":
        return "macos"
    if sys.platform == "win32":
        return "windows"
    return "linux"


def platform_label() -> str:
    pid = platform_id()
    arch = platform.machine() or "unknown"
    if pid == "macos":
        return f"macOS {platform.mac_ver()[0]} ({arch})"
    if pid == "windows":
        return f"Windows {platform.release()} ({arch})"
    session = os.environ.get("XDG_SESSION_TYPE", "").strip()
    sess_txt = f" · {session}" if session else ""
    return f"Linux ({arch}{sess_txt})"


def subprocess_creation_flags() -> int:
    """Suppress transient black console windows on Windows when invoking wb32-dfu-updater_cli."""
    if sys.platform == "win32":
        return 0x08000000  # subprocess.CREATE_NO_WINDOW
    return 0


def find_wb32_dfu_cli() -> Optional[str]:
    """Locate wb32-dfu-updater_cli across macOS, Windows, and Linux."""
    pid = platform_id()
    exe_names = ["wb32-dfu-updater_cli.exe", "wb32-dfu-updater_cli"] if pid == "windows" else ["wb32-dfu-updater_cli"]
    for name in exe_names:
        found = shutil.which(name)
        if found:
            return found

    candidates: list[Path] = []
    if pid == "macos":
        candidates.extend(
            [
                Path("/opt/homebrew/bin/wb32-dfu-updater_cli"),
                Path("/usr/local/bin/wb32-dfu-updater_cli"),
                REPO_ROOT / "tools" / "wb32-dfu-updater_cli",
            ]
        )
    elif pid == "windows":
        local_app = os.environ.get("LOCALAPPDATA", "")
        prog_files = os.environ.get("PROGRAMFILES", "")
        candidates.extend(
            [
                REPO_ROOT / "tools" / "wb32-dfu-updater_cli.exe",
                REPO_ROOT / "prebuilt" / "wb32-dfu-updater_cli.exe",
            ]
        )
        if local_app:
            candidates.append(Path(local_app) / "wb32-dfu-updater" / "wb32-dfu-updater_cli.exe")
        if prog_files:
            candidates.append(Path(prog_files) / "wb32-dfu-updater" / "wb32-dfu-updater_cli.exe")
    else:
        candidates.extend(
            [
                Path("/usr/local/bin/wb32-dfu-updater_cli"),
                Path("/usr/bin/wb32-dfu-updater_cli"),
                Path.home() / ".local" / "bin" / "wb32-dfu-updater_cli",
                REPO_ROOT / "tools" / "wb32-dfu-updater_cli",
            ]
        )

    for p in candidates:
        if p.exists() and p.is_file():
            return str(p)
    return None


def dfu_install_instructions() -> str:
    pid = platform_id()
    if pid == "macos":
        return (
            "macOS DFU Tool Setup:\n"
            "  1. Install Homebrew (https://brew.sh) if not installed.\n"
            "  2. Run: brew install wb32-dfu-updater\n"
            "  3. Ensure Terminal / Python has Input Monitoring permission if RawHID fails."
        )
    if pid == "windows":
        return (
            "Windows DFU Tool & Driver Setup:\n"
            "  1. Download wb32-dfu-updater_cli.exe from:\n"
            "     https://github.com/WestberryTech/wb32-dfu-updater/releases\n"
            "  2. Place it in PATH or select it with Browse.\n"
            "  3. When keyboard is in DFU mode (0x342D:0xDFA0), install the WinUSB driver via Zadig\n"
            "     (https://zadig.akeo.ie) if wb32-dfu-updater_cli cannot open the DFU device."
        )
    return (
        "Linux DFU Tool & udev Setup:\n"
        "  1. Install or build wb32-dfu-updater_cli:\n"
        "     https://github.com/WestberryTech/wb32-dfu-updater\n"
        "  2. Install non-root udev rules:\n"
        "     sudo cp host/99-terra-nova.rules /etc/udev/rules.d/\n"
        "     sudo udevadm control --reload-rules && sudo udevadm trigger"
    )


def check_os_hid_permissions() -> tuple[bool, str]:
    """Return (ready_ok, concise_os_hint) for HID / DFU access on the current OS."""
    pid = platform_id()
    if pid == "macos":
        return True, "macOS: Uses native IOKit HID + Homebrew libhidapi / wb32-dfu-updater_cli."
    if pid == "windows":
        return True, "Windows: RawHID 0xFF60 works driverless; DFU (0x342D:0xDFA0) requires WinUSB via Zadig."

    # Linux: check udev rules unless running as root
    if hasattr(os, "geteuid") and os.geteuid() == 0:
        return True, "Linux: Running with root privileges (HID & DFU accessible)."
    udev_dirs = [Path("/etc/udev/rules.d"), Path("/usr/lib/udev/rules.d"), Path("/lib/udev/rules.d")]
    for d in udev_dirs:
        if not d.exists():
            continue
        for rule_file in d.glob("*.rules"):
            try:
                txt = rule_file.read_text(encoding="utf-8", errors="ignore").lower()
                if "342d" in txt and ("e40b" in txt or "dfa0" in txt):
                    return True, f"Linux: udev rules detected ({rule_file.name})."
            except OSError:
                continue
    return (
        False,
        "Linux: Missing udev rules for 0x342D:0xE40B / 0xDFA0 — install host/99-terra-nova.rules for non-root access.",
    )


def apply_qt_window_os_polish(window: Any) -> None:
    """Apply native OS-specific Qt window integration (Windows dark titlebar, Linux desktop ID)."""
    pid = platform_id()
    if pid == "windows":
        try:
            import ctypes

            hwnd = int(window.winId())
            value = ctypes.c_int(1)
            dwmapi = ctypes.windll.dwmapi
            # DWMWA_USE_IMMERSIVE_DARK_MODE = 20 (Win11 / Win10 20H1+), fallback 19 (Win10 1903)
            res = dwmapi.DwmSetWindowAttribute(hwnd, 20, ctypes.byref(value), ctypes.sizeof(value))
            if res != 0:
                dwmapi.DwmSetWindowAttribute(hwnd, 19, ctypes.byref(value), ctypes.sizeof(value))
        except Exception:
            pass
    elif pid == "linux":
        try:
            from PySide6.QtGui import QGuiApplication  # type: ignore

            QGuiApplication.setDesktopFileName("terra-nova-control-center")
        except Exception:
            pass
