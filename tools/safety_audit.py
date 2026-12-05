#!/usr/bin/env python3
"""Pre-flash static safety auditor enforcing Part 1 anti-brick & hardware safety constraints."""

from __future__ import annotations

import argparse
from dataclasses import dataclass, field
import json
from pathlib import Path
import re
import struct
import sys

FLASH_BASE = 0x08000000
SRAM_BASE = 0x20000000

FORBIDDEN_TOKENS = (
    "0x1FFFF800",
    "0x1ffff800",
    "FLASH_OB",
    "OB_RDP",
    "RDP_Level_2",
    "OB_RDP_Level_2",
)

HOT_PATH_FUNC_RE = re.compile(
    r"\b(?:void|bool|uint\d+_t|int)\s+"
    r"((?:matrix_scan|housekeeping_task|rgb_matrix_indicators|raw_hid_receive|"
    r"gaming_mode|tn_apply_gaming_mode|wireless_[a-z0-9_]*task|rgb_shaders_render|"
    r"KANAGAWA_TACTICAL)[a-zA-Z0-9_]*)\s*\([^;{]*\)\s*\{"
)

FORBIDDEN_HOT_CALLS = (
    "eeconfig_update_",
    "dynamic_keymap_set_",
    "rgb_matrix_mode(",
    "rgb_matrix_sethsv(",
    "rgb_matrix_enable(",
    "rgb_matrix_disable(",
    "set_single_persistent_default_layer(",
)

PIN_OUTPUT_CALL_RE = re.compile(
    r"\b(?:setPinOutput(?:PushPull|OpenDrain)?|writePinHigh|gpio_set_pin_output(?:_push_pull|_open_drain)?|gpio_write_pin_high)\s*\(\s*([A-D]\d{1,2})\s*\)"
)
PAL_OUTPUT_RE = re.compile(
    r"\b(?:palSetLineMode|palSetPadMode)\s*\(\s*(?:GPIO[A-D]\s*,\s*)?([A-D]\d{1,2})\s*,\s*[^)]*PAL_MODE_OUTPUT_PUSHPULL"
)


@dataclass
class AuditResult:
    ok: bool = True
    errors: list[str] = field(default_factory=list)

    def fail(self, msg: str) -> None:
        self.ok = False
        self.errors.append(msg)


def strip_c_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    return text


def parse_hardware_map(hw_map_path: Path) -> dict:
    content = hw_map_path.read_text(encoding="utf-8")
    blocks = re.findall(r"```json\s*(\{.*?\})\s*```", content, flags=re.S)
    for blk in blocks:
        data = json.loads(blk)
        if "allowed_output_pins" in data:
            data["allowed_output_pins"] = set(data["allowed_output_pins"])
            return data
    raise ValueError(f"No JSON allowlist block found in {hw_map_path}")


def audit_flash_bounds(
    bin_size: int,
    flash_size: int,
    eeprom_backing: int,
    min_margin: int = 4096,
) -> AuditResult:
    res = AuditResult()
    if bin_size <= 0:
        res.fail(f"Binary size must be positive (got {bin_size})")
        return res
    usable = flash_size - eeprom_backing
    max_allowed = usable - min_margin
    if bin_size > usable:
        res.fail(
            f"Binary ({bin_size} B) exceeds usable flash ({usable} B) and overlaps EEPROM backing ({eeprom_backing} B)"
        )
    elif bin_size > max_allowed:
        res.fail(
            f"Binary ({bin_size} B) leaves less than {min_margin} B margin before EEPROM/flash end ({usable} B)"
        )
    return res


def audit_binary(
    bin_path: Path,
    flash_size: int,
    ram_size: int,
    eeprom_backing: int,
    min_margin: int = 4096,
) -> AuditResult:
    res = AuditResult()
    if not bin_path.exists():
        res.fail(f"Binary not found: {bin_path}")
        return res
    data = bin_path.read_bytes()
    bounds = audit_flash_bounds(len(data), flash_size, eeprom_backing, min_margin=min_margin)
    for err in bounds.errors:
        res.fail(err)
    if len(data) < 8:
        res.fail("Binary too small to contain Cortex-M3 vector table")
        return res
    sp, reset = struct.unpack_from("<2I", data, 0)
    if not (SRAM_BASE < sp <= SRAM_BASE + ram_size):
        res.fail(f"Initial SP 0x{sp:08X} outside verified SRAM 0x{SRAM_BASE:08X}..0x{SRAM_BASE + ram_size:08X}")
    if not (FLASH_BASE <= reset < FLASH_BASE + flash_size and (reset & 1) == 1):
        res.fail(f"Reset_Handler 0x{reset:08X} invalid Thumb address for flash range")
    return res


def _extract_brace_body(text: str, open_brace_idx: int) -> str:
    depth = 0
    for i in range(open_brace_idx, len(text)):
        ch = text[i]
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return text[open_brace_idx : i + 1]
    return text[open_brace_idx:]


def audit_sources(src_dir: Path, allowed_output_pins: set[str]) -> AuditResult:
    res = AuditResult()
    files = sorted(list(src_dir.rglob("*.c")) + list(src_dir.rglob("*.h")))
    if not files:
        res.fail(f"No C source files found under {src_dir}")
        return res
    for path in files:
        raw = path.read_text(encoding="utf-8", errors="replace")
        clean = strip_c_comments(raw)

        for tok in FORBIDDEN_TOKENS:
            if tok in clean:
                res.fail(f"{path}: forbidden Option Bytes / RDP reference '{tok}'")

        for rx in (PIN_OUTPUT_CALL_RE, PAL_OUTPUT_RE):
            for m in rx.finditer(clean):
                pin = m.group(1)
                if pin not in allowed_output_pins:
                    res.fail(f"{path}: unverified GPIO output pin '{pin}' not in hardware_map allowlist")

        for m in HOT_PATH_FUNC_RE.finditer(clean):
            fn_name = m.group(1)
            body = _extract_brace_body(clean, m.end() - 1)
            for bad in FORBIDDEN_HOT_CALLS:
                if bad in body:
                    res.fail(f"{path}: persistent EEPROM/RGB call '{bad}' inside hot-path function '{fn_name}'")
    return res


def main() -> int:
    ap = argparse.ArgumentParser(description="Pre-flash static safety auditor for Terra Nova WB32 firmware.")
    ap.add_argument("--hardware-map", type=Path, required=True)
    ap.add_argument("--bin", type=Path, required=True)
    ap.add_argument("--src-dir", type=Path, required=True)
    ap.add_argument("--eeprom-backing", type=int, default=0)
    args = ap.parse_args()

    hw = parse_hardware_map(args.hardware_map)
    bin_res = audit_binary(
        args.bin,
        flash_size=hw["flash_size_bytes"],
        ram_size=hw["ram_size_bytes"],
        eeprom_backing=args.eeprom_backing,
    )
    src_res = audit_sources(args.src_dir, hw["allowed_output_pins"])

    errors = bin_res.errors + src_res.errors
    if errors:
        print("SAFETY AUDIT FAILED:")
        for e in errors:
            print(f"  - {e}")
        return 1
    print(
        f"SAFETY AUDIT PASS: {args.bin.name} ({args.bin.stat().st_size} B / {hw['flash_size_bytes']} B flash, "
        f"SRAM limit {hw['ram_size_bytes']} B, {len(hw['allowed_output_pins'])} verified output pins)"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
