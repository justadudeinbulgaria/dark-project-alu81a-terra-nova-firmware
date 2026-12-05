from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from safety_audit import (
    audit_binary,
    audit_flash_bounds,
    audit_sources,
    parse_hardware_map,
)


def test_rejects_binary_overlapping_eeprom_backing():
    # 256 KB flash, 16 KB backing -> max binary = 240 KB - 4 KB margin = 236 KB
    res = audit_flash_bounds(bin_size=242 * 1024, flash_size=256 * 1024, eeprom_backing=16 * 1024)
    assert not res.ok and "EEPROM" in res.errors[0]


def test_rejects_option_bytes_address_in_source(tmp_path):
    src = tmp_path / "bad.c"
    src.write_text("volatile uint32_t *ob = (uint32_t *)0x1FFFF800;\n")
    res = audit_sources(tmp_path, allowed_output_pins={"A0", "B13"})
    assert not res.ok and "0x1FFFF800" in res.errors[0]


def test_rejects_unverified_gpio_push_pull_output(tmp_path):
    src = tmp_path / "bad_gpio.c"
    src.write_text("void init(void) { setPinOutput(C15); writePinHigh(C15); }\n")
    res = audit_sources(tmp_path, allowed_output_pins={"A0", "B13"})
    assert not res.ok and "C15" in res.errors[0]


def test_rejects_persistent_eeprom_write_in_hot_path(tmp_path):
    src = tmp_path / "bad_rgb.c"
    src.write_text(
        "bool rgb_matrix_indicators_advanced_user(uint8_t a, uint8_t b) {\n"
        "    rgb_matrix_sethsv(0, 255, 255);\n"
        "    return false;\n"
        "}\n"
    )
    res = audit_sources(tmp_path, allowed_output_pins={"A0", "B13"})
    assert not res.ok and "rgb_matrix_sethsv" in res.errors[0]


def test_accepts_noeeprom_in_hot_path_and_verified_output_pin(tmp_path):
    src = tmp_path / "good.c"
    src.write_text(
        "void keyboard_post_init_kb(void) { setPinOutput(B13); writePinHigh(B13); }\n"
        "bool rgb_matrix_indicators_advanced_user(uint8_t a, uint8_t b) {\n"
        "    rgb_matrix_sethsv_noeeprom(0, 255, 255);\n"
        "    return false;\n"
        "}\n"
    )
    res = audit_sources(tmp_path, allowed_output_pins={"B13"})
    assert res.ok, res.errors


def test_audit_binary_validates_cortex_m3_vectors_and_bounds(tmp_path):
    good_bin = tmp_path / "good.bin"
    good_bin.write_bytes(struct.pack("<2I", 0x20000400, 0x080001B9) + bytes(1024))
    res = audit_binary(good_bin, flash_size=128 * 1024, ram_size=28 * 1024, eeprom_backing=0)
    assert res.ok, res.errors

    bad_bin = tmp_path / "bad.bin"
    bad_bin.write_bytes(struct.pack("<2I", 0x20009000, 0x080001B9) + bytes(1024))
    res2 = audit_binary(bad_bin, flash_size=128 * 1024, ram_size=28 * 1024, eeprom_backing=0)
    assert not res2.ok and "SP" in res2.errors[0]


def test_parse_hardware_map_loads_verified_pins():
    hw = parse_hardware_map(Path(__file__).resolve().parent.parent / "docs" / "hardware_map.md")
    assert "B13" in hw["allowed_output_pins"]
    assert "C15" not in hw["allowed_output_pins"]
    assert hw["ram_size_bytes"] == 28672
