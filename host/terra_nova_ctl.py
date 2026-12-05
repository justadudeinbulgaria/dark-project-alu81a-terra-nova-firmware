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
CMD_GET_HEALTH = 0x09
CMD_RESET_HEALTH = 0x0A
CMD_SET_CUSTOM_THEME = 0x0B
CMD_AUDIO_PULSE = 0x0C
CMD_SET_OSD_BAR = 0x0D

OSD_STYLE_IDS = {"bar": 0, "pulse": 1, "edge_flash": 2, "vu": 3, "clear": 0xFF}
OSD_ROW_IDS = {"fn": 0, "numbers": 1, "edges": 2}

THEME_NAMES = {
    0: "sunset",
    1: "night",
    2: "dawn",
    3: "custom",
}

THEME_IDS = {
    "sunset": 0,
    "night": 1,
    "dawn": 2,
    "custom": 3,
}

CUSTOM_THEME_PRESETS: dict[str, dict[str, tuple[int, int, int]]] = {
    "bioluminescent": {
        "sun": (80, 255, 235),
        "sky_left": (52, 24, 96),
        "sky_right": (14, 18, 52),
        "cloud": (160, 240, 255),
        "ocean_top": (16, 138, 168),
        "ocean_deep": (2, 14, 42),
        "glint": (80, 255, 215),
    },
    "synthwave": {
        "sun": (255, 195, 30),
        "sky_left": (195, 32, 120),
        "sky_right": (36, 14, 92),
        "cloud": (255, 140, 235),
        "ocean_top": (16, 175, 215),
        "ocean_deep": (18, 6, 48),
        "glint": (255, 80, 190),
    },
    "emerald_fjord": {
        "sun": (180, 255, 215),
        "sky_left": (16, 86, 74),
        "sky_right": (10, 24, 42),
        "cloud": (140, 245, 200),
        "ocean_top": (14, 120, 110),
        "ocean_deep": (2, 20, 28),
        "glint": (105, 255, 180),
    },
    "volcanic_ember": {
        "sun": (255, 125, 20),
        "sky_left": (140, 26, 18),
        "sky_right": (32, 10, 22),
        "cloud": (255, 175, 110),
        "ocean_top": (165, 48, 22),
        "ocean_deep": (26, 6, 10),
        "glint": (255, 190, 50),
    },
    "arctic_ice": {
        "sun": (235, 248, 255),
        "sky_left": (58, 115, 165),
        "sky_right": (18, 34, 68),
        "cloud": (225, 242, 255),
        "ocean_top": (36, 145, 210),
        "ocean_deep": (4, 22, 54),
        "glint": (210, 245, 255),
    },
}

MATRIX_KEY_NAMES: dict[tuple[int, int], str] = {
    (0, 0): "Esc", (0, 1): "F1", (0, 2): "F2", (0, 3): "F3", (0, 4): "F4",
    (0, 5): "F5", (0, 6): "F6", (0, 7): "F7", (0, 8): "F8", (0, 9): "F9",
    (0, 10): "F10", (0, 11): "F11", (0, 12): "F12", (0, 13): "Del",
    (1, 0): "~", (1, 1): "1", (1, 2): "2", (1, 3): "3", (1, 4): "4",
    (1, 5): "5", (1, 6): "6", (1, 7): "7", (1, 8): "8", (1, 9): "9",
    (1, 10): "0", (1, 11): "-", (1, 12): "=", (1, 13): "Backspace", (1, 14): "Home",
    (2, 0): "Tab", (2, 1): "Q", (2, 2): "W", (2, 3): "E", (2, 4): "R",
    (2, 5): "T", (2, 6): "Y", (2, 7): "U", (2, 8): "I", (2, 9): "O",
    (2, 10): "P", (2, 11): "[", (2, 12): "]", (2, 13): "\\", (2, 14): "End",
    (3, 0): "Caps", (3, 1): "A", (3, 2): "S", (3, 3): "D", (3, 4): "F",
    (3, 5): "G", (3, 6): "H", (3, 7): "J", (3, 8): "K", (3, 9): "L",
    (3, 10): ";", (3, 11): "'", (3, 12): "Enter", (3, 13): "PgUp",
    (4, 0): "LShift", (4, 1): "Z", (4, 2): "X", (4, 3): "C", (4, 4): "V",
    (4, 5): "B", (4, 6): "N", (4, 7): "M", (4, 8): ",", (4, 9): ".",
    (4, 10): "/", (4, 11): "RShift", (4, 12): "Up", (4, 13): "PgDn",
    (5, 0): "LCtrl", (5, 1): "LWin", (5, 2): "LAlt", (5, 3): "Space",
    (5, 10): "RAlt", (5, 11): "Fn", (5, 12): "Left", (5, 13): "Down", (5, 14): "Right",
}

SOCD_MODE_NAMES = {
    0: "OFF",
    1: "NEUTRAL",
    2: "LAST",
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
    safe_mode: bool = False
    wpm_live: int = 0
    wpm_peak: int = 0
    rain_enabled: bool = False
    trainer_strict: bool = False


@dataclass
class SwitchHealthReport:
    total_chatter: int
    top_keys: list[tuple[int, int, int]]  # (row, col, count)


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
    trainer_strict: Optional[bool] = None,
    rain: Optional[bool] = None,
) -> bytes:
    b_ad = _encode_socd_mode(socd_ad)
    b_ws = _encode_socd_mode(socd_ws)
    b_db = 0xFF if debounce_mode is None else (1 if int(debounce_mode) == 1 else 0)
    b_ms = 0xFF if debounce_ms is None else max(3, min(15, int(debounce_ms)))
    b_st = 0xFF if trainer_strict is None else (2 if trainer_strict else 1)
    b_rn = 0xFF if rain is None else (2 if rain else 1)
    return _pad32(bytes([VENDOR_PREFIX, CMD_SET_RUNTIME_FLAGS, b_ad, b_ws, b_db, b_ms, b_st, b_rn]))


def build_set_tactical_packet(
    game_active: bool,
    active_slot: int = 0,
    c4_leds: int = 0,
    ammo_low: bool = False,
    hp_pct: int = 0,
    flash_lvl: int = 0,
    has_defuse_kit: bool = False,
    kill_pulse: bool = False,
) -> bytes:
    slot = max(0, min(5, int(active_slot)))
    c4 = max(0, min(12, int(c4_leds)))
    gsi_flags = (0x01 if ammo_low else 0x00) | (0x02 if has_defuse_kit else 0x00) | (0x04 if kill_pulse else 0x00)
    hp = max(0, min(100, int(hp_pct)))
    flash = max(0, min(255, int(flash_lvl)))
    return _pad32(bytes([VENDOR_PREFIX, CMD_SET_TACTICAL, 1 if game_active else 0, slot, c4, gsi_flags, hp, flash]))


def build_get_health_packet() -> bytes:
    return _pad32(bytes([VENDOR_PREFIX, CMD_GET_HEALTH]))


def build_reset_health_packet() -> bytes:
    return _pad32(bytes([VENDOR_PREFIX, CMD_RESET_HEALTH]))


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
        tid = int(theme) % 4
    return _pad32(bytes([VENDOR_PREFIX, CMD_SET_THEME, tid]))


def build_set_custom_theme_packet(
    palette: dict[str, tuple[int, int, int]],
    apply_now: bool = True,
) -> bytes:
    keys = ("sun", "sky_left", "sky_right", "cloud", "ocean_top", "ocean_deep", "glint")
    buf = bytearray([VENDOR_PREFIX, CMD_SET_CUSTOM_THEME, 1 if apply_now else 0])
    for k in keys:
        rgb = palette[k]
        buf.extend(max(0, min(255, int(c))) for c in rgb[:3])
    return _pad32(bytes(buf))


def build_audio_pulse_packet(energy: int, beat: bool = False, col_hint: int = 0xFF) -> bytes:
    e = max(0, min(255, int(energy)))
    c = 0xFF if col_hint >= 15 or col_hint < 0 else int(col_hint)
    return _pad32(bytes([VENDOR_PREFIX, CMD_AUDIO_PULSE, e, 1 if beat else 0, c]))


def build_set_osd_bar_packet(
    style: Union[int, str],
    row_sel: Union[int, str],
    level: int,
    r: int,
    g: int,
    b: int,
    dur_100ms: int,
    trough: bool = True,
    fade: bool = True,
) -> bytes:
    st = OSD_STYLE_IDS[style.strip().lower()] if isinstance(style, str) else int(style) & 0xFF
    rw = OSD_ROW_IDS[row_sel.strip().lower()] if isinstance(row_sel, str) else max(0, min(2, int(row_sel)))
    lvl = max(0, min(100, int(level)))
    flags = (0x01 if trough else 0) | (0x02 if fade else 0)
    return _pad32(
        bytes(
            [
                VENDOR_PREFIX,
                CMD_SET_OSD_BAR,
                st,
                rw,
                lvl,
                max(0, min(255, int(r))),
                max(0, min(255, int(g))),
                max(0, min(255, int(b))),
                max(0, min(250, int(dur_100ms))),
                flags,
            ]
        )
    )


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
    has_v3 = len(reply) >= 26 and has_ext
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
        safe_mode=bool(reply[21]) if has_v3 else False,
        wpm_live=reply[22] if has_v3 else 0,
        wpm_peak=reply[23] if has_v3 else 0,
        rain_enabled=bool(reply[24]) if has_v3 else False,
        trainer_strict=bool(reply[25]) if has_v3 else False,
    )


def parse_health_reply(reply: bytes) -> Optional[SwitchHealthReport]:
    if not reply or len(reply) < 29:
        return None
    if reply[0] != VENDOR_PREFIX or reply[1] != CMD_GET_HEALTH:
        return None
    total = struct.unpack_from("<H", reply, 2)[0]
    count = min(8, reply[4])
    entries: list[tuple[int, int, int]] = []
    for i in range(count):
        base = 5 + i * 3
        entries.append((reply[base], reply[base + 1], reply[base + 2]))
    return SwitchHealthReport(total_chatter=total, top_keys=entries)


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
        self._last_defuse_kit: bool = False
        self._last_round_kills: int = 0
        self._pending_kill_pulse: bool = False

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
            rk = pstate.get("round_kills")
            self._last_hp_pct = max(0, min(100, int(hp))) if isinstance(hp, (int, float)) else 0
            self._last_flash_lvl = max(0, min(255, int(fl))) if isinstance(fl, (int, float)) else 0
            self._last_defuse_kit = bool(pstate.get("defusekit", False))
            if isinstance(rk, int):
                if rk > self._last_round_kills:
                    self._pending_kill_pulse = True
                self._last_round_kills = rk
        else:
            self._last_hp_pct = 0
            self._last_flash_lvl = 0
            self._last_defuse_kit = False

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

    @property
    def last_defuse_kit(self) -> bool:
        return self._last_defuse_kit

    def consume_kill_pulse(self) -> bool:
        val = self._pending_kill_pulse
        self._pending_kill_pulse = False
        return val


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

    def _close_unlocked(self) -> None:
        if self._dev is not None:
            try:
                self._dev.close()
            except Exception:
                pass
            self._dev = None

    def close(self) -> None:
        with self._lock:
            self._close_unlocked()

    def connect(self) -> bool:
        with self._lock:
            self._close_unlocked()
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
                self._close_unlocked()

        if not self.connect():
            return None
        with self._lock:
            if self._dev is None:
                return None
            resp = self._exchange_unlocked(self._dev, packet, timeout_ms=timeout_ms)
            if not resp:
                self._close_unlocked()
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
        trainer_strict: Optional[bool] = None,
        rain: Optional[bool] = None,
    ) -> bool:
        resp = self.exchange(
            build_set_runtime_flags_packet(socd_ad, socd_ws, debounce_mode, debounce_ms, trainer_strict, rain)
        )
        return bool(resp and resp[0] == VENDOR_PREFIX and resp[1] == CMD_SET_RUNTIME_FLAGS)

    def set_tactical(
        self,
        game_active: bool,
        active_slot: int = 0,
        c4_leds: int = 0,
        ammo_low: bool = False,
        hp_pct: int = 0,
        flash_lvl: int = 0,
        has_defuse_kit: bool = False,
        kill_pulse: bool = False,
    ) -> bool:
        resp = self.exchange(
            build_set_tactical_packet(
                game_active, active_slot, c4_leds, ammo_low, hp_pct, flash_lvl, has_defuse_kit, kill_pulse
            )
        )
        return bool(resp and resp[0] == VENDOR_PREFIX and resp[1] == CMD_SET_TACTICAL)

    def get_health(self) -> Optional[SwitchHealthReport]:
        resp = self.exchange(build_get_health_packet())
        return parse_health_reply(resp) if resp else None

    def reset_health(self) -> bool:
        resp = self.exchange(build_reset_health_packet())
        return bool(resp and resp[0] == VENDOR_PREFIX and resp[1] == CMD_RESET_HEALTH)

    def get_trainer_stats(self) -> Optional[TrainerSessionStats]:
        resp = self.exchange(build_get_trainer_stats_packet())
        return parse_trainer_stats_reply(resp) if resp else None

    def reset_trainer_stats(self) -> bool:
        resp = self.exchange(build_reset_trainer_stats_packet())
        return bool(resp and resp[0] == VENDOR_PREFIX and resp[1] == CMD_RESET_TRAINER_STATS)

    def set_theme(self, theme: Union[int, str]) -> bool:
        resp = self.exchange(build_set_theme_packet(theme))
        return bool(resp and resp[0] == VENDOR_PREFIX and resp[1] == CMD_SET_THEME)

    def set_custom_theme(self, palette: dict[str, tuple[int, int, int]], apply_now: bool = True) -> bool:
        resp = self.exchange(build_set_custom_theme_packet(palette, apply_now=apply_now))
        return bool(resp and resp[0] == VENDOR_PREFIX and resp[1] == CMD_SET_CUSTOM_THEME)

    def send_audio_pulse(self, energy: int, beat: bool = False, col_hint: int = 0xFF) -> bool:
        resp = self.exchange(build_audio_pulse_packet(energy, beat=beat, col_hint=col_hint))
        return bool(resp and resp[0] == VENDOR_PREFIX and resp[1] == CMD_AUDIO_PULSE)

    def set_osd_bar(
        self,
        style: Union[int, str],
        row_sel: Union[int, str],
        level: int,
        r: int,
        g: int,
        b: int,
        dur_100ms: int,
        trough: bool = True,
        fade: bool = True,
    ) -> bool:
        resp = self.exchange(
            build_set_osd_bar_packet(style, row_sel, level, r, g, b, dur_100ms, trough=trough, fade=fade)
        )
        return bool(resp and resp[0] == VENDOR_PREFIX and resp[1] == CMD_SET_OSD_BAR)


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

    if sys.platform.startswith("linux"):
        return _get_linux_foreground_app()

    return None


def _get_linux_foreground_app() -> Optional[str]:
    """Detect active window application name on Linux (X11, Hyprland, Sway/i3, KDE Wayland)."""
    # 1. Hyprland (Wayland)
    if os.environ.get("HYPRLAND_INSTANCE_SIGNATURE"):
        try:
            out = subprocess.check_output(["hyprctl", "activewindow", "-j"], text=True, stderr=subprocess.DEVNULL, timeout=0.6)
            data = json.loads(out)
            cls = str(data.get("class") or data.get("initialClass") or "").strip()
            if cls:
                return cls
        except Exception:
            pass

    # 2. Sway / i3
    if os.environ.get("SWAYSOCK") or os.environ.get("I3SOCK"):
        cmd = ["swaymsg", "-t", "get_tree"] if os.environ.get("SWAYSOCK") else ["i3-msg", "-t", "get_tree"]
        try:
            out = subprocess.check_output(cmd, text=True, stderr=subprocess.DEVNULL, timeout=0.6)
            tree = json.loads(out)
            stack = [tree]
            while stack:
                node = stack.pop()
                if isinstance(node, dict):
                    if node.get("focused"):
                        app_id = node.get("app_id") or (node.get("window_properties") or {}).get("class")
                        if app_id:
                            return str(app_id).strip()
                    stack.extend(node.get("nodes", []))
                    stack.extend(node.get("floating_nodes", []))
        except Exception:
            pass

    # 3. X11 via xdotool -> /proc/<pid>/comm
    try:
        pid_str = subprocess.check_output(
            ["xdotool", "getactivewindow", "getwindowpid"],
            text=True,
            stderr=subprocess.DEVNULL,
            timeout=0.6,
        ).strip()
        if pid_str.isdigit():
            comm = Path(f"/proc/{pid_str}/comm").read_text(encoding="utf-8", errors="ignore").strip()
            if comm:
                return comm
    except Exception:
        pass

    # 4. KDE Wayland via kdotool
    try:
        cls = subprocess.check_output(
            ["kdotool", "getactivewindow", "getwindowclassname"],
            text=True,
            stderr=subprocess.DEVNULL,
            timeout=0.6,
        ).strip()
        if cls:
            return cls
    except Exception:
        pass

    # 5. X11 fallback via xprop
    try:
        active = subprocess.check_output(
            ["xprop", "-root", "_NET_ACTIVE_WINDOW"],
            text=True,
            stderr=subprocess.DEVNULL,
            timeout=0.6,
        )
        wid = active.strip().split()[-1]
        if wid.startswith("0x") and wid != "0x0":
            pid_line = subprocess.check_output(
                ["xprop", "-id", wid, "_NET_WM_PID"],
                text=True,
                stderr=subprocess.DEVNULL,
                timeout=0.6,
            )
            pid_str = pid_line.strip().split()[-1]
            if pid_str.isdigit():
                comm = Path(f"/proc/{pid_str}/comm").read_text(encoding="utf-8", errors="ignore").strip()
                if comm:
                    return comm
    except Exception:
        pass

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
            if client.set_tactical(active, slot, c4, ammo_low, hp_pct, flash_lvl, has_defuse_kit, kill_pulse):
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
                    tracker.last_defuse_kit,
                )
            elif was_tactical:
                push_tactical(False, 0, 0, False, 0, 0, False)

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

    p_flags = sub.add_parser("flags", help="Set RAM-only 3-mode SOCD / debounce / trainer / rain flags")
    p_flags.add_argument("--socd-ad", choices=["0", "1", "2", "off", "neutral", "last"], default=None)
    p_flags.add_argument("--socd-ws", choices=["0", "1", "2", "off", "neutral", "last"], default=None)
    p_flags.add_argument("--debounce", choices=["asym", "sym"], default=None)
    p_flags.add_argument("--debounce-ms", type=int, choices=[3, 5, 8], default=None)
    p_flags.add_argument("--trainer-strict", type=int, choices=[0, 1], default=None)
    p_flags.add_argument("--rain", type=int, choices=[0, 1], default=None)

    p_tac = sub.add_parser("tactical", help="Manually set CS2 tactical display state (RAM)")
    p_tac.add_argument("active", type=int, choices=[0, 1])
    p_tac.add_argument("--slot", type=int, default=0, help="Active weapon slot 0..5")
    p_tac.add_argument("--c4", type=int, default=0, help="C4 countdown LEDs 0..12")
    p_tac.add_argument("--ammo-low", action="store_true", help="Pulse R key for low magazine (<25%)")
    p_tac.add_argument("--hp", type=int, default=0, help="Player HP 0..100 (<=25 pulses Esc/~)")
    p_tac.add_argument("--flash", type=int, default=0, help="Flashbang blind level 0..255")
    p_tac.add_argument("--defuse-kit", action="store_true", help="Enable 5s kit C4 danger threshold")
    p_tac.add_argument("--kill-pulse", action="store_true", help="Trigger 400ms emerald kill confirmation edge flash")

    p_stats = sub.add_parser("trainer-stats", help="Read live CS2 Movement Trainer session telemetry (RAM)")
    p_stats.add_argument("--reset", action="store_true", help="Reset session counters after reading")

    p_live = sub.add_parser("trainer-live", help="Live streaming CS2 Movement Trainer terminal dashboard")
    p_live.add_argument("--interval", type=float, default=0.4, help="Refresh interval in seconds")

    p_health = sub.add_parser("health", help="Inspect per-key mechanical chatter / switch health monitor (RAM)")
    p_health.add_argument("--reset", action="store_true", help="Reset chatter counters after reading")

    p_theme = sub.add_parser("theme", help="Switch Normal Mode Living Seascape theme in RAM")
    p_theme.add_argument("theme", choices=["sunset", "night", "dawn", "custom", "auto"])

    p_cthm = sub.add_parser("custom-theme", help="Apply a live Custom Seascape palette in RAM (0 EEPROM wear)")
    p_cthm.add_argument("--preset", choices=sorted(CUSTOM_THEME_PRESETS.keys()), default="bioluminescent")
    p_cthm.add_argument("--json", type=Path, default=None, help="Load custom theme JSON preset file")

    p_aud = sub.add_parser("audio-pulse", help="Inject an audio-reactive wave impulse into Seascape (RAM)")
    p_aud.add_argument("energy", type=int, help="Energy 0..255")
    p_aud.add_argument("--beat", action="store_true", help="Spawn a bass-drop Great Wave")
    p_aud.add_argument("--col", type=int, default=255, help="Optional column hint 0..14 (255=auto)")

    p_osd = sub.add_parser("osd", help="Render Standard/Game Mode hardware OSD bar or edge flash (RAM)")
    p_osd.add_argument("style", choices=["bar", "pulse", "edge_flash", "vu", "clear"])
    p_osd.add_argument("--row", choices=["fn", "numbers", "edges"], default="numbers")
    p_osd.add_argument("--level", type=int, default=50)
    p_osd.add_argument("--r", type=int, default=56)
    p_osd.add_argument("--g", type=int, default=189)
    p_osd.add_argument("--b", type=int, default=248)
    p_osd.add_argument("--dur", type=int, default=15, help="Duration in 100ms ticks (0=clear)")
    p_osd.add_argument("--no-trough", action="store_true")
    p_osd.add_argument("--no-fade", action="store_true")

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
                f"Layer={st.active_layer}  BaseOS={'Mac' if st.default_os else 'Win'}  "
                f"SafeMode={'ON [USB LOCKED]' if st.safe_mode else 'OFF'}\n"
                f"GamingMode={'ON' if st.gaming_mode else 'OFF'}  "
                f"SOCD(A+D={ad_name}, W+S={ws_name})  "
                f"Debounce={deb} ({st.debounce_ms}ms)\n"
                f"Seascape={theme_name}{' +Rain' if st.rain_enabled else ''}  "
                f"WPM={st.wpm_live} (peak {st.wpm_peak})  RGB={'OFF' if st.rgb_user_off else 'ON'}\n"
                f"Trainer={'ON' if st.trainer_on else 'OFF'}{'[STRICT]' if st.trainer_strict else ''} "
                f"(streak={st.bhop_streak})  Tactical={'ON' if st.tactical_active else 'OFF'}  "
                f"Slot={st.active_slot}  C4_LEDs={st.c4_leds}/12"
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
                trainer_strict=None if args.trainer_strict is None else bool(args.trainer_strict),
                rain=None if args.rain is None else bool(args.rain),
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
                has_defuse_kit=args.defuse_kit,
                kill_pulse=args.kill_pulse,
            )
            print("OK" if ok else "FAILED")
            return 0 if ok else 1

        if args.cmd == "trainer-stats":
            st = client.get_trainer_stats()
            if st is None:
                print("Terra Nova RawHID (0xFF60) not found or no reply (check SafeMode).", file=sys.stderr)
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

        if args.cmd == "trainer-live":
            print("Terra Nova CS2 Movement Trainer Live Dashboard (Ctrl+C to stop)...")
            try:
                while True:
                    s = client.get_status()
                    t = client.get_trainer_stats()
                    if s is None or t is None:
                        sys.stdout.write("\rWaiting for Terra Nova (0xFF60)... (check SafeMode)   ")
                        sys.stdout.flush()
                    else:
                        mode = "STRICT (<=8ms)" if s.trainer_strict else "NORMAL (<=14ms)"
                        sys.stdout.write(
                            "\033[2J\033[H"
                            f"=== Terra Nova CS2 Movement Trainer [{mode}] ===\n"
                            f"GameMode={'ON' if s.gaming_mode else 'OFF'}  Tactical={'ON' if s.tactical_active else 'OFF'}  "
                            f"Trainer={'ARMED' if s.trainer_on else 'OFF'}  Debounce={s.debounce_ms}ms\n\n"
                            f"Counter-Strafe : {t.strafe_perf:4d}/{t.strafe_total:<4d} ({t.strafe_perf_pct:5.1f}%)  "
                            f"Overlaps={t.strafe_overlaps:<3d}  AvgGap={t.strafe_avg_gap_ms:5.1f} ms\n"
                            f"Bhop Rhythm    : {t.bhop_perf:4d}/{t.bhop_attempts:<4d} ({t.bhop_perf_pct:5.1f}%)  "
                            f"LiveStreak={s.bhop_streak:<2d}  BestStreak={t.bhop_best_streak}\n"
                            f"Crouch-Jump    : {t.cj_perf:4d}/{t.cj_attempts:<4d} ({t.cj_perf_pct:5.1f}%)  "
                            f"Jumpbug={t.jb_hits}/{t.jb_attempts}\n"
                        )
                        sys.stdout.flush()
                    time.sleep(max(0.1, args.interval))
            except KeyboardInterrupt:
                return 0

        if args.cmd == "health":
            rep = client.get_health()
            if rep is None:
                print("Terra Nova RawHID (0xFF60) not found or no reply (check SafeMode).", file=sys.stderr)
                return 1
            print(f"Total detected sub-25ms mechanical chatter events: {rep.total_chatter}")
            if not rep.top_keys:
                print("All 81 switches clean (0 chatter events).")
            else:
                for row, col, cnt in rep.top_keys:
                    kname = MATRIX_KEY_NAMES.get((row, col), f"R{row}C{col}")
                    print(f"  - {kname:10s} [{row},{col}]: {cnt} event(s)")
            if args.reset:
                ok = client.reset_health()
                print("Reset: OK" if ok else "Reset: FAILED")
                return 0 if ok else 1
            return 0

        if args.cmd == "theme":
            ok = client.set_theme(args.theme)
            print("OK" if ok else "FAILED")
            return 0 if ok else 1

        if args.cmd == "custom-theme":
            if args.json is not None:
                raw = json.loads(args.json.read_text(encoding="utf-8"))
                pal = {k: tuple(int(x) for x in raw[k][:3]) for k in ("sun", "sky_left", "sky_right", "cloud", "ocean_top", "ocean_deep", "glint")}
            else:
                pal = CUSTOM_THEME_PRESETS[args.preset]
            ok = client.set_custom_theme(pal, apply_now=True)
            print("OK" if ok else "FAILED")
            return 0 if ok else 1

        if args.cmd == "audio-pulse":
            ok = client.send_audio_pulse(args.energy, beat=args.beat, col_hint=args.col)
            print("OK" if ok else "FAILED")
            return 0 if ok else 1

        if args.cmd == "osd":
            ok = client.set_osd_bar(
                args.style,
                args.row,
                args.level,
                args.r,
                args.g,
                args.b,
                args.dur,
                trough=not args.no_trough,
                fade=not args.no_fade,
            )
            print("OK" if ok else "FAILED")
            return 0 if ok else 1

        return 1
    finally:
        client.close()


if __name__ == "__main__":
    raise SystemExit(main())
