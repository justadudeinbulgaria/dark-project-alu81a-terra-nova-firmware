"""Unit tests for Terra Nova RawHID protocol, host client, app matcher, and CS2 GSI parser."""

from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "host"))

from terra_nova_ctl import (  # noqa: E402
    TACTICAL_PREFIX,
    VENDOR_PREFIX,
    CS2GsiTracker,
    TerraNovaHID,
    build_get_status_packet,
    build_set_alert_packet,
    build_set_app_layer_packet,
    build_set_runtime_flags_packet,
    build_set_tactical_packet,
    match_app_layer,
    parse_status_reply,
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
