"""Unit tests for Terra Nova RawHID protocol, host client, app matcher, and CS2 GSI parser."""

from __future__ import annotations

import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "host"))

from terra_nova_ctl import (  # noqa: E402
    CUSTOM_THEME_PRESETS,
    TACTICAL_PREFIX,
    VENDOR_PREFIX,
    CS2GsiTracker,
    TerraNovaHID,
    build_audio_pulse_packet,
    build_get_health_packet,
    build_get_status_packet,
    build_get_trainer_stats_packet,
    build_reset_health_packet,
    build_reset_trainer_stats_packet,
    build_set_alert_packet,
    build_set_app_layer_packet,
    build_set_custom_theme_packet,
    build_set_osd_bar_packet,
    build_set_runtime_flags_packet,
    build_set_tactical_packet,
    build_set_theme_packet,
    match_app_layer,
    parse_health_reply,
    parse_status_reply,
    parse_trainer_stats_reply,
    theme_for_hour,
)


def test_vendor_prefix_does_not_collide_with_via_or_vial():
    assert VENDOR_PREFIX == 0xFC
    assert TACTICAL_PREFIX == 0xAB
    assert VENDOR_PREFIX not in range(0x00, 0x20)
    assert TACTICAL_PREFIX not in range(0x00, 0x20)
    assert VENDOR_PREFIX != 0xFE
    assert TACTICAL_PREFIX != 0xFE


def test_encode_decode_status_roundtrip():
    pkt = build_get_status_packet()
    assert len(pkt) == 32
    assert pkt[0] == 0xFC and pkt[1] == 0x01

    raw_reply = bytes([0xFC, 0x01, 2, 0, 6, 85, 1, 1, 0x01, 0, 1, 1, 9]) + bytes(19)
    st = parse_status_reply(raw_reply)
    assert st is not None
    assert st.active_layer == 2
    assert st.default_os == 0
    assert st.transport_dev == 6
    assert st.battery_pct == 85
    assert st.charging is True
    assert st.gaming_mode is True
    assert st.socd_ad is True
    assert st.socd_ws is False
    assert st.debounce_mode == 0
    assert st.tactical_active is True
    assert st.active_slot == 1
    assert st.c4_leds == 9


def test_packet_builders_clamp_and_format():
    p_layer = build_set_app_layer_packet(4)
    assert len(p_layer) == 32 and p_layer[:3] == bytes([0xFC, 0x02, 4])

    p_clear = build_set_app_layer_packet(None)
    assert p_clear[:3] == bytes([0xFC, 0x02, 0xFF])

    p_alert = build_set_alert_packet(0, 255, 128, 15)
    assert len(p_alert) == 32 and p_alert[:6] == bytes([0xFC, 0x03, 0, 255, 128, 15])

    p_flags = build_set_runtime_flags_packet(socd_ad=True, socd_ws=False, debounce_mode=1)
    assert len(p_flags) == 32 and p_flags[:5] == bytes([0xFC, 0x04, 1, 0, 1])

    p_tac = build_set_tactical_packet(True, active_slot=9, c4_leds=20)
    assert len(p_tac) == 32 and p_tac[:5] == bytes([0xFC, 0x05, 1, 5, 12])


def test_daemon_handles_missing_rawhid_device_gracefully():
    """Review Focus #5: missing 0xFF60 interface or unplugged board must never raise."""
    client = TerraNovaHID(enumerator=lambda: [])
    assert client.connect() is False
    assert client.get_status() is None
    assert client.set_tactical(True, 1, 6) is False


def test_app_matcher_maps_windows_and_macos_process_names():
    rules = {"code.exe": 4, "Visual Studio Code": 4, "cs2.exe": 2}
    assert match_app_layer("Code.exe", rules) == 4
    assert match_app_layer("Visual Studio Code", rules) == 4
    assert match_app_layer("notepad.exe", rules) is None


def test_cs2_gsi_tracker_weapon_slots_and_c4_countdown():
    tracker = CS2GsiTracker(c4_duration_s=40.0)

    # Active rifle + no bomb
    state = tracker.update(
        {
            "player": {
                "weapons": {
                    "weapon_0": {"type": "Knife", "state": "holstered"},
                    "weapon_1": {"type": "Rifle", "state": "active"},
                }
            },
            "round": {"phase": "live"},
        },
        now=100.0,
    )
    assert state == (True, 1, 0)

    # Bomb planted at t=100.0 -> 12 LEDs initially
    state = tracker.update(
        {
            "player": {"weapons": {"weapon_1": {"type": "C4", "state": "active"}}},
            "round": {"phase": "live", "bomb": "planted"},
        },
        now=100.0,
    )
    assert state == (True, 5, 12)

    # 31s elapsed -> 9s remaining -> ceil(9 / 40 * 12) = 3 LEDs (<10s danger red!)
    state = tracker.update(
        {
            "player": {"weapons": {"weapon_1": {"type": "Pistol", "state": "active"}}},
            "round": {"phase": "live", "bomb": "planted"},
        },
        now=131.0,
    )
    assert state == (True, 2, 3)

    # Bomb defused -> c4_leds clears to 0
    state = tracker.update(
        {
            "player": {"weapons": {"weapon_1": {"type": "Knife", "state": "active"}}},
            "round": {"phase": "over", "bomb": "defused"},
        },
        now=135.0,
    )
    assert state == (True, 3, 0)

    # CS2 GSI Submachine Gun -> primary slot 1
    state = tracker.update(
        {
            "player": {"weapons": {"weapon_1": {"type": "Submachine Gun", "state": "active"}}},
            "round": {"phase": "live"},
        },
        now=140.0,
    )
    assert state == (True, 1, 0)


def test_extended_status_3mode_socd_and_v2_fields():
    # socd_flags: ad_en=1, ws_en=1, ad_mode=1 (NEUTRAL -> bits 3:2 = 01), ws_mode=2 (LAST -> bits 5:4 = 10)
    socd_byte = 0x01 | 0x02 | (1 << 2) | (2 << 4)
    raw = bytes(
        [
            0xFC, 0x01,
            2, 0, 0, 72, 0, 1, socd_byte, 0, 1, 1, 0,
            0xFF, 2,
            1, 0, 1, 4, 2, 3,
        ]
    ) + bytes(11)
    st = parse_status_reply(raw)
    assert st is not None
    assert st.socd_ad is True and st.socd_ad_mode == 1
    assert st.socd_ws is True and st.socd_ws_mode == 2
    assert st.usb_powered is True
    assert st.rgb_user_off is False
    assert st.trainer_on is True
    assert st.bhop_streak == 4
    assert st.seascape_theme == 2
    assert st.debounce_ms == 3


def test_runtime_flags_3mode_socd_debounce_ms_and_theme_packets():
    p_flags = build_set_runtime_flags_packet(socd_ad="neutral", socd_ws="last", debounce_mode=0, debounce_ms=3)
    assert len(p_flags) == 32
    assert p_flags[:6] == bytes([0xFC, 0x04, 1, 2, 0, 3])

    p_tac = build_set_tactical_packet(True, active_slot=1, c4_leds=5, ammo_low=True, hp_pct=18, flash_lvl=210)
    assert len(p_tac) == 32
    assert p_tac[:8] == bytes([0xFC, 0x05, 1, 1, 5, 1, 18, 210])

    assert build_set_theme_packet("sunset")[:3] == bytes([0xFC, 0x08, 0])
    assert build_set_theme_packet("night")[:3] == bytes([0xFC, 0x08, 1])
    assert build_set_theme_packet("dawn")[:3] == bytes([0xFC, 0x08, 2])
    assert theme_for_hour(7) == 2
    assert theme_for_hour(15) == 0
    assert theme_for_hour(23) == 1
    assert theme_for_hour(2) == 1


def test_trainer_stats_packet_and_decode():
    assert build_get_trainer_stats_packet()[:2] == bytes([0xFC, 0x06])
    assert build_reset_trainer_stats_packet()[:2] == bytes([0xFC, 0x07])

    payload = bytes([0xFC, 0x06]) + struct.pack("<HHHIHHBHHHH", 20, 15, 2, 240, 10, 6, 4, 8, 5, 6, 3)
    payload += bytes(32 - len(payload))
    stats = parse_trainer_stats_reply(payload)
    assert stats is not None
    assert stats.strafe_total == 20
    assert stats.strafe_perf == 15
    assert stats.strafe_overlaps == 2
    assert stats.strafe_gap_sum_ms == 240
    assert abs(stats.strafe_perf_pct - 75.0) < 1e-6
    assert abs(stats.strafe_avg_gap_ms - 12.0) < 1e-6
    assert stats.bhop_attempts == 10 and stats.bhop_perf == 6 and stats.bhop_best_streak == 4
    assert stats.cj_attempts == 8 and stats.cj_perf == 5
    assert stats.jb_attempts == 6 and stats.jb_hits == 3


def test_cs2_gsi_tracker_extended_ammo_hp_flash():
    tracker = CS2GsiTracker()
    tracker.update(
        {
            "player": {
                "state": {"health": 19, "flashed": 180},
                "weapons": {
                    "weapon_1": {
                        "type": "Rifle",
                        "state": "active",
                        "ammo_clip": 6,
                        "ammo_clip_max": 30,
                    }
                },
            },
            "round": {"phase": "live"},
        },
        now=10.0,
    )
    assert tracker.last_slot == 1
    assert tracker.last_ammo_low is True
    assert tracker.last_hp_pct == 19
    assert tracker.last_flash_lvl == 180

    # Full magazine + healthy + unblinded clears alerts
    tracker.update(
        {
            "player": {
                "state": {"health": 100, "flashed": 0},
                "weapons": {
                    "weapon_1": {
                        "type": "Rifle",
                        "state": "active",
                        "ammo_clip": 25,
                        "ammo_clip_max": 30,
                    }
                },
            },
            "round": {"phase": "live"},
        },
        now=12.0,
    )
    assert tracker.last_ammo_low is False
    assert tracker.last_hp_pct == 100
    assert tracker.last_flash_lvl == 0


def test_v3_status_health_report_and_cs2_kit_kill_pulse():
    # Status v3 bytes 21..25: safe_mode=1, wpm_live=92, wpm_peak=118, rain=1, strict=1
    raw = bytes(
        [
            0xFC, 0x01,
            0, 0, 0, 100, 1, 0, 0, 0, 0, 0, 0,
            0xFF, 3,
            1, 0, 0, 0, 1, 5,
            1, 92, 118, 1, 1,
        ]
    ) + bytes(6)
    st = parse_status_reply(raw)
    assert st is not None
    assert st.safe_mode is True
    assert st.wpm_live == 92 and st.wpm_peak == 118
    assert st.rain_enabled is True
    assert st.trainer_strict is True

    # Runtime flags with strict + rain
    pf = build_set_runtime_flags_packet(trainer_strict=True, rain=True)
    assert pf[:8] == bytes([0xFC, 0x04, 0xFF, 0xFF, 0xFF, 0xFF, 2, 2])

    # Tactical packet with kit (bit 1) + kill_pulse (bit 2)
    pt = build_set_tactical_packet(True, 1, 3, ammo_low=True, hp_pct=80, flash_lvl=0, has_defuse_kit=True, kill_pulse=True)
    assert pt[:8] == bytes([0xFC, 0x05, 1, 1, 3, 0x07, 80, 0])

    # Switch health report decode
    assert build_get_health_packet()[:2] == bytes([0xFC, 0x09])
    assert build_reset_health_packet()[:2] == bytes([0xFC, 0x0A])
    hraw = bytes([0xFC, 0x09]) + struct.pack("<HB", 5, 2) + bytes([2, 2, 3, 5, 3, 2]) + bytes(21)
    rep = parse_health_reply(hraw)
    assert rep is not None
    assert rep.total_chatter == 5
    assert rep.top_keys == [(2, 2, 3), (5, 3, 2)]

    # CS2 GSI tracker defusekit & round_kills increment
    tr = CS2GsiTracker()
    tr.update({"player": {"state": {"health": 100, "defusekit": True, "round_kills": 0}}}, now=1.0)
    assert tr.last_defuse_kit is True
    assert tr.consume_kill_pulse() is False
    tr.update({"player": {"state": {"health": 100, "defusekit": True, "round_kills": 1}}}, now=2.0)
    assert tr.consume_kill_pulse() is True
    assert tr.consume_kill_pulse() is False


def test_custom_theme_and_audio_pulse_packets():
    assert build_set_theme_packet("custom")[:3] == bytes([0xFC, 0x08, 3])
    pal = CUSTOM_THEME_PRESETS["synthwave"]
    p_ct = build_set_custom_theme_packet(pal, apply_now=True)
    assert len(p_ct) == 32
    assert p_ct[:3] == bytes([0xFC, 0x0B, 1])
    assert tuple(p_ct[3:6]) == pal["sun"]
    assert tuple(p_ct[21:24]) == pal["glint"]

    p_aud = build_audio_pulse_packet(210, beat=True, col_hint=7)
    assert len(p_aud) == 32
    assert p_aud[:5] == bytes([0xFC, 0x0C, 210, 1, 7])
    assert build_audio_pulse_packet(120, beat=False)[:5] == bytes([0xFC, 0x0C, 120, 0, 0xFF])


def test_osd_bar_packet_encoding():
    pkt = build_set_osd_bar_packet(0, 1, 65, 56, 189, 248, 15, trough=True, fade=True)
    assert len(pkt) == 32
    assert pkt[:10] == bytes([0xFC, 0x0D, 0, 1, 65, 56, 189, 248, 15, 0x03])

    clr = build_set_osd_bar_packet(0xFF, 1, 0, 0, 0, 0, 0, trough=False, fade=False)
    assert clr[:10] == bytes([0xFC, 0x0D, 0xFF, 1, 0, 0, 0, 0, 0, 0x00])


