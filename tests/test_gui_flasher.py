# SPDX-License-Identifier: GPL-2.0-or-later
"""Unit tests for Terra Nova GUI firmware pre-flash validator and WB32 DFU parser."""

from __future__ import annotations

import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "host"))

import terra_nova_gui  # noqa: E402
from terra_nova_gui import (  # noqa: E402
    TERRA_NOVA_81_LAYOUT,
    BackgroundDaemonController,
    find_default_firmware_bin,
    parse_dfu_list_output,
    validate_wb32_firmware_binary,
)
import os_platform  # noqa: E402


def _make_bin(tmp_path: Path, name: str, msp: int, reset: int, size: int = 16384) -> Path:
    p = tmp_path / name
    p.write_bytes(struct.pack("<2I", msp, reset) + bytes(size - 8))
    return p


def test_validate_accepts_valid_wb32_cortex_m3_binary(tmp_path: Path):
    p = _make_bin(tmp_path, "good.bin", 0x20000400, 0x08000101, size=65536)
    res = validate_wb32_firmware_binary(p)
    assert res.valid is True
    assert res.size_bytes == 65536
    assert res.msp == 0x20000400
    assert res.reset_handler == 0x08000101
    assert len(res.sha256) == 64


def test_validate_rejects_oversized_or_undersized_binary(tmp_path: Path):
    tiny = _make_bin(tmp_path, "tiny.bin", 0x20000400, 0x08000101, size=1024)
    assert validate_wb32_firmware_binary(tiny).valid is False

    huge = _make_bin(tmp_path, "huge.bin", 0x20000400, 0x08000101, size=130000)
    assert validate_wb32_firmware_binary(huge).valid is False


def test_validate_rejects_bad_vectors(tmp_path: Path):
    # MSP out of WB32 SRAM ceiling
    bad_msp = _make_bin(tmp_path, "bad_msp.bin", 0x20009000, 0x08000101)
    assert validate_wb32_firmware_binary(bad_msp).valid is False

    # Unaligned MSP
    unaligned = _make_bin(tmp_path, "unaligned.bin", 0x20000402, 0x08000101)
    assert validate_wb32_firmware_binary(unaligned).valid is False

    # Reset vector missing Thumb bit (even address)
    no_thumb = _make_bin(tmp_path, "no_thumb.bin", 0x20000400, 0x08000100)
    assert validate_wb32_firmware_binary(no_thumb).valid is False

    # Reset vector outside Flash range
    bad_flash = _make_bin(tmp_path, "bad_flash.bin", 0x20000400, 0x08030001)
    assert validate_wb32_firmware_binary(bad_flash).valid is False

    # Missing file
    assert validate_wb32_firmware_binary(tmp_path / "missing.bin").valid is False


def test_parse_dfu_list_output():
    ok, msg = parse_dfu_list_output("Found DFU: [0x342D:0xDFA0] ver=0x0100, devnum=1, cfg=1, intf=0\n")
    assert ok is True and "0x342D:0xDFA0" in msg

    ok_other, msg_other = parse_dfu_list_output("Found DFU: [0x0483:0xDF11] ver=0x0100\n")
    assert ok_other is False and "NOT 0x342D:0xDFA0" in msg_other

    ok_none, _ = parse_dfu_list_output("Not found device!\n")
    assert ok_none is False


def test_validate_real_compiled_firmware_if_present():
    default_bin = find_default_firmware_bin()
    assert default_bin is not None
    res = validate_wb32_firmware_binary(default_bin)
    assert res.valid is True, res.message
    assert res.msp == 0x20000400


def test_os_platform_helpers():
    assert os_platform.platform_id() in ("macos", "windows", "linux")
    assert len(os_platform.platform_label()) > 0
    assert "wb32-dfu-updater" in os_platform.dfu_install_instructions()
    assert "342d" in os_platform.LINUX_UDEV_RULES and "dfa0" in os_platform.LINUX_UDEV_RULES
    ok, hint = os_platform.check_os_hid_permissions()
    assert isinstance(ok, bool) and len(hint) > 0


def test_visual_layout_has_all_81_keys_and_daemon_uses_dispatch(monkeypatch):
    import threading

    assert len(TERRA_NOVA_81_LAYOUT) == 81
    coords = {(r, c) for r, c, *_ in TERRA_NOVA_81_LAYOUT}
    assert len(coords) == 81

    monkeypatch.setattr(terra_nova_gui, "get_foreground_app", lambda: "Code")
    dispatched: list[str] = []
    seen_theme = threading.Event()

    class FakeClient:
        def set_app_layer(self, _l):
            dispatched.append("layer")
            return True

        def set_theme(self, _t):
            dispatched.append("theme")
            seen_theme.set()
            return True

        def set_tactical(self, *_a, **_kw):
            dispatched.append("tactical")
            return True

    fake = FakeClient()
    d = BackgroundDaemonController(
        dispatch_hid=lambda fn: fn(fake),
        config_path=None,
        gsi_port=None,
        auto_theme=True,
        on_log=lambda _m: None,
    )
    d.start()
    assert seen_theme.wait(timeout=2.0), f"Expected theme dispatch, got {dispatched}"
    d.stop()
    if d._thread is not None:
        d._thread.join(timeout=2.0)
    assert "layer" in dispatched and "theme" in dispatched


