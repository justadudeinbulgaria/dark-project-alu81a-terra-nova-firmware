// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Pure WebUSB WB32FQ95 ROM DFU Flasher & Pre-Flash Safety Validator
 * Target Hardware ONLY: Dark Project ALU81A Terra Nova V1 (ANSI 81-key, WB32FQ95, 0x342D:0xDFA0).
 *
 * Wire protocol verified verbatim against WestberryTech/wb32-dfu-updater (Apache-2.0):
 *   USB Bulk OUT EP1 / Bulk IN EP1 (VID 0x342D, PID 0xDFA0)
 *   CMD_GET_INFO (0x01), CMD_ERASE (0x5E), CMD_WRITE_PAGE (0x6A), CMD_READ (0x72), CMD_RESET (0x83).
 *
 * Hard Safety Invariants:
 *   - Verifies Chip ID (chipId & 0x3FFF === 0x2980) before touching flash.
 *   - NEVER touches Option Bytes (0x1FFFF800) or INFO4/5/6 read-protection pages.
 *   - Validates Cortex-M3 Initial MSP (0x20000004..0x20007000) & Thumb Reset Handler before flashing.
 *   - Read-back verifies EVERY 256-byte page byte-for-byte before resetting.
 */

export const WB32_VID = 0x342d;
export const WB32_DFU_PID = 0xdfa0;

export const WB32_FLASH_BASE = 0x08000000;
export const WB32_FLASH_LIMIT = 0x08020000; // 128 KB safe firmware partition (256 KB die)
export const WB32_SRAM_BASE = 0x20000000;
export const WB32_SRAM_LIMIT = 0x20007000;  // 28 KB safe SRAM ceiling
export const WB32_MIN_BIN_BYTES = 4096;
export const WB32_MAX_BIN_BYTES = 126976;   // 124 KB max (4 KB safety margin below 128 KB)
export const FLASH_PAGE_SIZE = 256;
export const READ_DATA_SIZE = 1024;

export const CMD_GET_INFO = 0x01;
export const CMD_ERASE = 0x5e;
export const CMD_WRITE_PAGE = 0x6a;
export const CMD_READ = 0x72;
export const CMD_RESET = 0x83;

export const CMD_BACK_SUCCESS = 0x00;
export const CMD_BACK_READ_PROTECT = 0x1a;

export function formatHex32(val) {
  return "0x" + (val >>> 0).toString(16).toUpperCase().padStart(8, "0");
}

export async function sha256Hex(bytes) {
  const buf = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
  if (globalThis.crypto && globalThis.crypto.subtle) {
    const digest = await globalThis.crypto.subtle.digest("SHA-256", buf);
    return Array.from(new Uint8Array(digest))
      .map((b) => b.toString(16).padStart(2, "0"))
      .join("");
  }
  return "(SHA-256 requires HTTPS / WebCrypto)";
}

/**
 * Validate a Cortex-M3 / WB32FQ95 binary before permitting flash.
 */
export function validateWb32Binary(bytes) {
  const data = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
  const size = data.byteLength;
  if (size < WB32_MIN_BIN_BYTES) {
    return { valid: false, size, message: `Binary too small (${size} B < ${WB32_MIN_BIN_BYTES} B)` };
  }
  if (size > WB32_MAX_BIN_BYTES) {
    return { valid: false, size, message: `Binary too large (${size} B > ${WB32_MAX_BIN_BYTES} B safety ceiling)` };
  }

  const dv = new DataView(data.buffer, data.byteOffset, data.byteLength);
  const msp = dv.getUint32(0, true);
  const resetVec = dv.getUint32(4, true);

  if (!(msp > WB32_SRAM_BASE && msp <= WB32_SRAM_LIMIT) || (msp & 0x3) !== 0) {
    return {
      valid: false,
      size,
      msp,
      resetVec,
      message: `Invalid Cortex-M3 Initial MSP ${formatHex32(msp)} (expected 4-byte aligned in 0x20000004..0x20007000)`,
    };
  }
  if (!(resetVec > WB32_FLASH_BASE && resetVec < WB32_FLASH_LIMIT) || (resetVec & 0x1) === 0) {
    return {
      valid: false,
      size,
      msp,
      resetVec,
      message: `Invalid Thumb Reset Handler ${formatHex32(resetVec)} (expected odd addr in 0x08000001..0x0801FFFF)`,
    };
  }

  return {
    valid: true,
    size,
    msp,
    resetVec,
    message: `Valid WB32FQ95 Cortex-M3 image (${size.toLocaleString()} B · MSP=${formatHex32(msp)} · Reset=${formatHex32(resetVec)})`,
  };
}

/** Pure packet builders (unit-tested independently of WebUSB). */
export function buildGetInfoCmd(infoId = 0x00) {
  return new Uint8Array([CMD_GET_INFO, infoId & 0xff]);
}

export function buildReadCmd(addr, count) {
  if (count <= 0 || count > FLASH_PAGE_SIZE) {
    throw new Error(`Invalid read length: ${count}`);
  }
  const buf = new Uint8Array(10);
  const dv = new DataView(buf.buffer);
  buf[0] = CMD_READ;
  dv.setUint32(4, addr >>> 0, true);
  dv.setUint16(8, count & 0xffff, true);
  return buf;
}

export function buildErasePagesCmd(pageAddr, numPages) {
  assertSafeFlashRange(pageAddr, numPages * FLASH_PAGE_SIZE);
  const buf = new Uint8Array(12);
  const dv = new DataView(buf.buffer);
  buf[0] = CMD_ERASE;
  buf[1] = 0x00; // Page erase only (never chip erase / option bytes)
  dv.setUint32(4, pageAddr >>> 0, true);
  dv.setUint32(8, numPages >>> 0, true);
  return buf;
}

export function buildProgramPageCmd(pageAddr, pageData) {
  if (pageData.byteLength !== FLASH_PAGE_SIZE) {
    throw new Error(`Page data must be exactly ${FLASH_PAGE_SIZE} bytes`);
  }
  assertSafeFlashRange(pageAddr, FLASH_PAGE_SIZE);
  const buf = new Uint8Array(12 + FLASH_PAGE_SIZE);
  const dv = new DataView(buf.buffer);
  buf[0] = CMD_WRITE_PAGE;
  dv.setUint32(4, pageAddr >>> 0, true);
  dv.setUint32(8, FLASH_PAGE_SIZE, true);
  buf.set(pageData, 12);
  return buf;
}

export function buildResetCmd(delayMs = 1000) {
  const buf = new Uint8Array(8);
  const dv = new DataView(buf.buffer);
  buf[0] = CMD_RESET;
  dv.setUint32(4, delayMs >>> 0, true);
  return buf;
}

export function assertSafeFlashRange(addr, length) {
  const uAddr = addr >>> 0;
  const end = uAddr + (length >>> 0);
  if (uAddr < WB32_FLASH_BASE || end > WB32_FLASH_LIMIT || (uAddr % FLASH_PAGE_SIZE) !== 0) {
    throw new Error(
      `Refused unsafe flash address range ${formatHex32(uAddr)}..${formatHex32(end)} (strictly restricted to 0x08000000..0x0801FFFF)`
    );
  }
}

export function parseChipInfoResponse(resp) {
  if (!resp || resp.byteLength < 16) {
    throw new Error(`GET_INFO reply too short (${resp ? resp.byteLength : 0} B)`);
  }
  if (resp[1] !== CMD_BACK_SUCCESS) {
    throw new Error(`GET_INFO failed (error code 0x${resp[1].toString(16).toUpperCase().padStart(2, "0")})`);
  }
  const len = resp[2];
  if (len < 13 || resp.byteLength < 3 + len) {
    throw new Error(`GET_INFO payload length invalid (${len})`);
  }
  const dv = new DataView(resp.buffer, resp.byteOffset + 3, len);
  const btVerByte = dv.getUint8(0);
  const chipId = dv.getUint32(1, true);
  const flashSize = dv.getUint32(5, true);
  const sramSize = dv.getUint32(9, true);
  const wb32Match = (chipId & 0x3fff) === 0x2980;
  return {
    bootloaderVersion: `${btVerByte >> 4}.${btVerByte & 0x0f}`,
    chipId,
    flashSize,
    sramSize,
    wb32Match,
  };
}

export class Wb32WebUsbDfu {
  constructor() {
    this.device = null;
    this.epOut = 1;
    this.epIn = 1;
    this.maxPacketOut = 64;
  }

  static isSupported() {
    return typeof navigator !== "undefined" && "usb" in navigator;
  }

  async requestAndOpen() {
    if (!Wb32WebUsbDfu.isSupported()) {
      throw new Error("WebUSB is not supported in this browser. Use Google Chrome, Microsoft Edge, Brave, or Opera.");
    }
    const dev = await navigator.usb.requestDevice({
      filters: [{ vendorId: WB32_VID, productId: WB32_DFU_PID }],
    });
    await this.openDevice(dev);
    return dev;
  }

  async openDevice(dev) {
    if (this.device && this.device !== dev) {
      await this.close();
    }
    if (!dev.opened) {
      await dev.open();
    }
    if (dev.configuration === null) {
      await dev.selectConfiguration(1);
    }
    const intf = dev.configuration.interfaces[0];
    await dev.claimInterface(intf.interfaceNumber);

    this.epOut = 1;
    this.epIn = 1;
    this.maxPacketOut = 64;
    for (const ep of intf.alternate.endpoints) {
      if (ep.direction === "out" && ep.type === "bulk") {
        this.epOut = ep.endpointNumber;
        this.maxPacketOut = ep.packetSize || 64;
      } else if (ep.direction === "in" && ep.type === "bulk") {
        this.epIn = ep.endpointNumber;
      }
    }
    this.device = dev;
  }

  async close() {
    if (!this.device) return;
    try {
      if (this.device.opened) {
        await this.device.close();
      }
    } catch {
      // ignore disconnect errors
    }
    this.device = null;
  }

  async _commandTransfer(cmdBytes) {
    if (!this.device || !this.device.opened) {
      throw new Error("WB32 DFU device is not connected.");
    }
    const outRes = await this.device.transferOut(this.epOut, cmdBytes);
    if (outRes.status !== "ok" || outRes.bytesWritten !== cmdBytes.byteLength) {
      throw new Error(`USB bulk write failed (status=${outRes.status}, written=${outRes.bytesWritten}/${cmdBytes.byteLength})`);
    }
    if (cmdBytes.byteLength > 0 && cmdBytes.byteLength % this.maxPacketOut === 0) {
      const zlp = await this.device.transferOut(this.epOut, new Uint8Array(0));
      if (zlp.status !== "ok") {
        throw new Error(`USB ZLP write failed (status=${zlp.status})`);
      }
    }
    const inRes = await this.device.transferIn(this.epIn, READ_DATA_SIZE);
    if (inRes.status !== "ok" || !inRes.data) {
      throw new Error(`USB bulk read failed (status=${inRes.status})`);
    }
    return new Uint8Array(inRes.data.buffer, inRes.data.byteOffset, inRes.data.byteLength);
  }

  async getChipInfo() {
    const resp = await this._commandTransfer(buildGetInfoCmd(0x00));
    return parseChipInfoResponse(resp);
  }

  async readFlash(startAddr, totalBytes, onProgress = null) {
    const out = new Uint8Array(totalBytes);
    let offset = 0;
    while (offset < totalBytes) {
      const chunk = Math.min(FLASH_PAGE_SIZE, totalBytes - offset);
      const resp = await this._commandTransfer(buildReadCmd(startAddr + offset, chunk));
      if (resp.byteLength < 2 + chunk) {
        throw new Error(`DFU READ response short at ${formatHex32(startAddr + offset)}`);
      }
      if (resp[1] === CMD_BACK_READ_PROTECT) {
        throw new Error(
          "MCU is in Read Protection mode (0x1A). Browser flasher will not touch Option Bytes/INFO pages — use wb32-dfu-updater_cli."
        );
      }
      if (resp[1] !== CMD_BACK_SUCCESS) {
        throw new Error(`DFU READ failed at ${formatHex32(startAddr + offset)} (code 0x${resp[1].toString(16)})`);
      }
      out.set(resp.subarray(2, 2 + chunk), offset);
      offset += chunk;
      if (onProgress) onProgress(offset, totalBytes);
    }
    return out;
  }

  async erasePage(pageAddr) {
    const resp = await this._commandTransfer(buildErasePagesCmd(pageAddr, 1));
    if (resp.byteLength !== 2) {
      throw new Error(`DFU ERASE response length error (${resp.byteLength})`);
    }
    if (resp[1] === CMD_BACK_READ_PROTECT) {
      throw new Error(
        "MCU is in Read Protection mode (0x1A). Browser flasher refuses to modify INFO/Option pages — use wb32-dfu-updater_cli."
      );
    }
    if (resp[1] !== CMD_BACK_SUCCESS) {
      throw new Error(`DFU ERASE failed at ${formatHex32(pageAddr)} (code 0x${resp[1].toString(16)})`);
    }
  }

  async programPage(pageAddr, pageBuf) {
    const resp = await this._commandTransfer(buildProgramPageCmd(pageAddr, pageBuf));
    if (resp.byteLength !== 2) {
      throw new Error(`DFU WRITE_PAGE response length error (${resp.byteLength})`);
    }
    if (resp[1] !== CMD_BACK_SUCCESS) {
      throw new Error(`DFU WRITE_PAGE failed at ${formatHex32(pageAddr)} (code 0x${resp[1].toString(16)})`);
    }
  }

  async resetDevice(delayMs = 1000) {
    const resp = await this._commandTransfer(buildResetCmd(delayMs));
    if (resp.byteLength !== 2 || resp[1] !== CMD_BACK_SUCCESS) {
      throw new Error(`DFU RESET failed (len=${resp.byteLength}, code=0x${(resp[1] ?? 0xff).toString(16)})`);
    }
  }

  /**
   * Safe full-firmware flash matching wb32-dfu-updater write_fm_to_flash():
   *   1. Verify WB32 chip ID (0x2980 mask) & flash bounds.
   *   2. For each 256-byte page: read existing -> erase -> merge -> write -> read-back verify.
   *   3. Only after 100% of pages verify cleanly, execute separate RESET command.
   */
  async flashAndVerify(firmwareBytes, { onLog = null, onProgress = null, autoReset = true } = {}) {
    const log = (m) => onLog && onLog(m);
    const val = validateWb32Binary(firmwareBytes);
    if (!val.valid) {
      throw new Error(`Pre-flash validation failed: ${val.message}`);
    }

    const info = await this.getChipInfo();
    log(
      `Bootloader v${info.bootloaderVersion} · Chip ID ${formatHex32(info.chipId)} · ` +
        `Flash ${info.flashSize >> 10} KB · SRAM ${info.sramSize >> 10} KB`
    );
    if (!info.wb32Match) {
      throw new Error(`Unsupported MCU Chip ID ${formatHex32(info.chipId)} (expected WB32FQ95 mask 0x2980). Aborted!`);
    }
    if (firmwareBytes.byteLength > info.flashSize) {
      throw new Error("Firmware exceeds reported MCU flash size.");
    }

    const total = firmwareBytes.byteLength;
    const totalPages = Math.ceil(total / FLASH_PAGE_SIZE);
    log(`Flashing ${total.toLocaleString()} bytes (${totalPages} pages) starting at 0x08000000 with per-page read-back verify...`);

    for (let pageIdx = 0; pageIdx < totalPages; pageIdx++) {
      const pageAddr = WB32_FLASH_BASE + pageIdx * FLASH_PAGE_SIZE;
      const offset = pageIdx * FLASH_PAGE_SIZE;
      const chunkLen = Math.min(FLASH_PAGE_SIZE, total - offset);

      const pageBuf =
        chunkLen < FLASH_PAGE_SIZE
          ? await this.readFlash(pageAddr, FLASH_PAGE_SIZE)
          : new Uint8Array(FLASH_PAGE_SIZE);
      pageBuf.set(firmwareBytes.subarray(offset, offset + chunkLen), 0);

      await this.erasePage(pageAddr);
      await this.programPage(pageAddr, pageBuf);

      const verifyBuf = await this.readFlash(pageAddr, FLASH_PAGE_SIZE);
      for (let i = 0; i < FLASH_PAGE_SIZE; i++) {
        if (verifyBuf[i] !== pageBuf[i]) {
          throw new Error(
            `Read-back verify mismatch at ${formatHex32(pageAddr + i)} (expected 0x${pageBuf[i].toString(16)}, got 0x${verifyBuf[i].toString(16)})`
          );
        }
      }

      if (onProgress) {
        onProgress(pageIdx + 1, totalPages);
      }
    }

    log(`All ${totalPages}/${totalPages} pages programmed and verified byte-for-byte!`);
    if (autoReset) {
      log("Sending separate DFU RESET command...");
      await this.resetDevice(1000);
      log("Reset complete! Keyboard is rebooting into new firmware.");
      await this.close();
    }
  }
}
