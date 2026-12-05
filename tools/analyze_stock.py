#!/usr/bin/env python3
"""Static analyzer for WB32F3G71 / WB32FQ95 Dark Project Terra Nova firmware images."""

import argparse
import lzma
import re
import struct
import sys
from pathlib import Path
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

FLASH_BASE = 0x08000000

WB32_IRQS = {
    -15: "Reset", -5: "SVCall", -2: "PendSV", -1: "SysTick",
    0: "WWDG", 1: "PVD", 2: "TAMPER", 3: "RTC", 4: "FMC", 5: "RCC",
    6: "EXTI0", 7: "EXTI1", 8: "EXTI2", 9: "EXTI3", 10: "EXTI4",
    11: "DMAC1", 12: "DMAC2", 13: "ADC", 14: "USB", 15: "USB_DMA",
    16: "EXTI9_5", 17: "TIM1_BRK", 18: "TIM1_UP", 19: "TIM1_TRG_COM",
    20: "TIM1_CC", 21: "TIM2", 22: "TIM3", 23: "TIM4", 24: "I2C1",
    25: "I2C2", 26: "QSPI", 27: "SPIM2", 28: "SPIS1", 29: "SPIS2",
    30: "UART1", 31: "UART2", 32: "UART3", 33: "EXTI15_10",
    34: "RTCAlarm", 35: "USBP_WKUP", 36: "I2S",
}

WB32_PERIPHS = {
    0x40000000: "GPIOA", 0x40000400: "GPIOB", 0x40000800: "GPIOC", 0x40000C00: "GPIOD",
    0x40001400: "AFIO", 0x40001800: "EXTI", 0x40001C00: "TIM1", 0x40002000: "TIM2",
    0x40002400: "TIM3", 0x40002800: "TIM4", 0x40003000: "QSPI", 0x40003400: "SPIS1",
    0x40003800: "UART1", 0x40003C00: "ADC", 0x40007C00: "DMAC1",
    0x40008000: "UART2", 0x40008400: "UART3", 0x40008800: "I2C1", 0x40008C00: "I2C2",
    0x40009000: "SPIM2", 0x40009400: "SPIS2", 0x40009800: "WWDG",
    0x40010000: "PWR", 0x40010400: "ANCTL", 0x40010800: "IWDG", 0x40010C00: "RCC",
    0x40014000: "USB", 0x40014800: "CRC", 0x40014C00: "SFM", 0x40015400: "CACHE",
    0x40015800: "RTC", 0x40015C00: "BKP", 0x40016400: "SYS", 0x40017800: "FMC",
    0x1FFFE000: "ROM_DFU",
}


def load_image(path: Path) -> bytes:
    if path.suffix.lower() == ".hex":
        mem, base = {}, 0
        for line in path.read_text().splitlines():
            line = line.strip()
            if not line.startswith(":"):
                continue
            bc = int(line[1:3], 16)
            addr = int(line[3:7], 16)
            rt = int(line[7:9], 16)
            d = bytes.fromhex(line[9 : 9 + bc * 2])
            if rt == 0:
                for i, b in enumerate(d):
                    mem[base + addr + i] = b
            elif rt == 4:
                base = int.from_bytes(d, "big") << 16
        end = max(mem) - FLASH_BASE + 1
        buf = bytearray([0xFF] * end)
        for a, b in mem.items():
            if a >= FLASH_BASE:
                buf[a - FLASH_BASE] = b
        return bytes(buf)
    return path.read_bytes()


def decode_pal_line(val: int):
    port_base = val & 0xFFFFFF00
    pin = val & 0xFF
    if port_base in (0x40000000, 0x40000400, 0x40000800, 0x40000C00) and pin < 16:
        port = {0x40000000: "A", 0x40000400: "B", 0x40000800: "C", 0x40000C00: "D"}[port_base]
        return f"{port}{pin}"
    return None


def find_literal_loads(code: bytes):
    """Find all Thumb LDR Rn, [PC, #imm] instructions and the 32-bit values they load."""
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    md.skipdata = True
    refs = {}  # value -> list of (insn_addr, pool_addr)
    start_off = 0x1B8
    for insn in md.disasm(code[start_off:], FLASH_BASE + start_off):
        if insn.mnemonic in ("ldr", "ldr.w") and "[pc" in insn.op_str:
            m = re.search(r"\[pc,\s*#(0x[0-9a-fA-F]+|\d+)\]", insn.op_str)
            if not m:
                continue
            imm = int(m.group(1), 0)
            pc_aligned = (insn.address + 4) & ~3
            pool_addr = pc_aligned + imm
            off = pool_addr - FLASH_BASE
            if 0 <= off <= len(code) - 4:
                val = struct.unpack_from("<I", code, off)[0]
                refs.setdefault(val, []).append((insn.address, pool_addr))
    return refs


def disasm_range(code: bytes, start_addr: int, length: int):
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    md.skipdata = True
    off = start_addr - FLASH_BASE
    lines = []
    for insn in md.disasm(code[off : off + length], start_addr):
        extra = ""
        if insn.mnemonic in ("ldr", "ldr.w") and "[pc" in insn.op_str:
            m = re.search(r"\[pc,\s*#(0x[0-9a-fA-F]+|\d+)\]", insn.op_str)
            if m:
                imm = int(m.group(1), 0)
                pool = ((insn.address + 4) & ~3) + imm
                poff = pool - FLASH_BASE
                if 0 <= poff <= len(code) - 4:
                    val = struct.unpack_from("<I", code, poff)[0]
                    tag = WB32_PERIPHS.get(val) or decode_pal_line(val) or ""
                    extra = f"  ; =0x{val:08X} {tag}".rstrip()
        lines.append(f"  0x{insn.address:08X}: {insn.mnemonic:8s} {insn.op_str}{extra}")
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", type=Path)
    ap.add_argument("--hex", type=Path)
    ap.add_argument("--disasm", type=lambda s: int(s, 0), help="Disassemble at flash address")
    ap.add_argument("--len", type=int, default=0x120)
    args = ap.parse_args()
    path = args.bin or args.hex
    if not path:
        ap.error("Provide --bin or --hex")

    img = load_image(path)
    # Trim trailing 0x00/0xFF padding to actual code end
    last = len(img) - 1
    while last > 0 and img[last] in (0x00, 0xFF):
        last -= 1
    code = img[: (last + 16) & ~3]

    if args.disasm:
        print(disasm_range(code, args.disasm, args.len))
        return

    print(f"Image: {path} (total={len(img)} B, used={len(code)} B, end=0x{FLASH_BASE+len(code):08X})")
    vecs = struct.unpack_from("<56I", code, 0)
    print("\n=== ACTIVE INTERRUPT VECTORS ===")
    default_h = vecs[2]
    print(f"  SP=0x{vecs[0]:08X}, DefaultHandler=0x{default_h:08X}")
    for i in range(1, 56):
        if vecs[i] != 0 and vecs[i] != default_h:
            irq = i - 16
            print(f"  vec[{i:2d}] IRQ={irq:3d} ({WB32_IRQS.get(irq, '?'):12s}): 0x{vecs[i]:08X}")

    # Vial XZ JSON & USB descriptor
    idx = code.find(b"\xfd7zXZ\x00")
    if idx != -1:
        vjson = lzma.decompress(code[idx:]).decode("utf-8", errors="replace")
        print(f"\n=== VIAL JSON @ 0x{FLASH_BASE+idx:08X} ({len(vjson)} B) ===")
        print(vjson)

    for m in re.finditer(rb"\x12\x01.\x02", code):
        p = m.start()
        if p + 18 <= len(code):
            vid = int.from_bytes(code[p + 8 : p + 10], "little")
            pid = int.from_bytes(code[p + 10 : p + 12], "little")
            bcd = int.from_bytes(code[p + 12 : p + 14], "little")
            if vid == 0x342D:
                print(f"\n=== USB DEVICE DESC @ 0x{FLASH_BASE+p:08X}: VID=0x{vid:04X} PID=0x{pid:04X} bcd=0x{bcd:04X} ===")

    # Literal pool references
    refs = find_literal_loads(code)
    print("\n=== REFERENCED WB32 PERIPHERALS ===")
    for val in sorted(refs):
        if val in WB32_PERIPHS:
            locs = [hex(a) for a, _ in refs[val][:8]]
            print(f"  0x{val:08X} ({WB32_PERIPHS[val]:8s}) [{len(refs[val]):2d} refs]: {locs}")

    print("\n=== ALL REFERENCED PAL_LINE GPIO PINS (via LDR literal pools) ===")
    for val in sorted(refs):
        pin = decode_pal_line(val)
        if pin and val not in WB32_PERIPHS:
            locs = [hex(a) for a, _ in refs[val][:8]]
            print(f"  {pin:4s} (0x{val:08X}) [{len(refs[val]):2d} refs]: {locs}")

    print("\n=== PAL_LINE PIN ARRAYS IN RODATA (consecutive >= 4 valid GPIO lines) ===")
    i = 0
    while i < len(code) - 16:
        run = []
        j = i
        while j <= len(code) - 4:
            v = struct.unpack_from("<I", code, j)[0]
            p = decode_pal_line(v)
            if p:
                run.append(p)
                j += 4
            else:
                break
        if len(run) >= 4:
            print(f"  0x{FLASH_BASE+i:08X} ({len(run):2d} pins): {run}")
            i = j
        else:
            i += 4

    print("\n=== BAUD RATE LITERALS (115200 / 921600 / 460800 / 57600 / 230400) ===")
    for baud in (57600, 115200, 230400, 460800, 921600):
        if baud in refs:
            print(f"  {baud}: {[hex(a) for a, _ in refs[baud]]}")

    print("\n=== FLASH / EEPROM ADDRESS LITERALS (0x08010000..0x08040000) ===")
    for val in sorted(refs):
        if 0x08010000 <= val <= 0x08040000:
            print(f"  0x{val:08X}: {[hex(a) for a, _ in refs[val][:8]]}")


if __name__ == "__main__":
    main()
