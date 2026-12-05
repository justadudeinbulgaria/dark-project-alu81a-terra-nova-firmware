// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Unit tests for docs/assets/wb32_dfu.js and docs/assets/terranova_hid.js
 * Verifies WB32 DFU wire protocol, Option Bytes / address bounds protection,
 * chip ID validation, mock WebUSB flash+verify+reset cycle, and WebHID v3 codec.
 */

import assert from "node:assert/strict";
import crypto from "node:crypto";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

import {
  CMD_BACK_SUCCESS,
  CMD_ERASE,
  CMD_GET_INFO,
  CMD_READ,
  CMD_RESET,
  CMD_WRITE_PAGE,
  FLASH_PAGE_SIZE,
  WB32_FLASH_BASE,
  Wb32WebUsbDfu,
  assertSafeFlashRange,
  buildErasePagesCmd,
  buildProgramPageCmd,
  buildReadCmd,
  buildResetCmd,
  parseChipInfoResponse,
  validateWb32Binary,
} from "../docs/assets/wb32_dfu.js";
import {
  CMD_AUDIO_PULSE,
  CMD_SET_CUSTOM_THEME,
  CMD_SET_OSD_BAR,
  CUSTOM_THEME_PRESETS,
  VENDOR_PREFIX,
  buildAudioPulsePacket,
  buildSetCustomThemePacket,
  buildSetOsdBarPacket,
  buildSetRuntimeFlagsPacket,
  buildSetTacticalPacket,
  buildSetThemePacket,
  parseHealthReply,
  parseStatusReply,
  parseTrainerStatsReply,
  themeForHour,
} from "../docs/assets/terranova_hid.js";
import { FN_MAP, TERRA_NOVA_81_LAYOUT } from "../docs/assets/keyboard_map.js";

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(__dirname, "..");

function makeBin(msp, reset, size = 8192) {
  const b = new Uint8Array(size);
  const dv = new DataView(b.buffer);
  dv.setUint32(0, msp, true);
  dv.setUint32(4, reset, true);
  for (let i = 8; i < size; i++) b[i] = (i * 37) & 0xff;
  return b;
}

// 1. Pre-flash binary validator tests
{
  const good = makeBin(0x20000400, 0x080001b9, 65536);
  assert.equal(validateWb32Binary(good).valid, true);
  assert.equal(validateWb32Binary(makeBin(0x20009000, 0x080001b9)).valid, false); // bad MSP
  assert.equal(validateWb32Binary(makeBin(0x20000402, 0x080001b9)).valid, false); // unaligned MSP
  assert.equal(validateWb32Binary(makeBin(0x20000400, 0x080001b8)).valid, false); // even reset (no Thumb bit)
  assert.equal(validateWb32Binary(makeBin(0x20000400, 0x08030001)).valid, false); // outside 128 KB
  assert.equal(validateWb32Binary(makeBin(0x20000400, 0x080001b9, 1024)).valid, false); // too small
  assert.equal(validateWb32Binary(makeBin(0x20000400, 0x080001b9, 130000)).valid, false); // too big

  // Real packaged docs/firmware binary must pass
  const realPath = path.join(repoRoot, "docs", "firmware", "darkproject_terra_nova_vial.bin");
  if (fs.existsSync(realPath)) {
    const realBin = new Uint8Array(fs.readFileSync(realPath));
    const res = validateWb32Binary(realBin);
    assert.equal(res.valid, true, res.message);
    assert.equal(res.msp, 0x20000400);
  }
}

// 2. Option Bytes & unsafe flash address range strictly rejected
{
  assert.throws(() => assertSafeFlashRange(0x1ffff800, 256)); // Option Bytes!
  assert.throws(() => assertSafeFlashRange(0x1ffff400, 256)); // INFO4!
  assert.throws(() => assertSafeFlashRange(0x07ffff00, 256)); // below flash
  assert.throws(() => assertSafeFlashRange(0x08020000, 256)); // past 128 KB ceiling
  assert.throws(() => assertSafeFlashRange(0x08000010, 256)); // unaligned page
  assert.throws(() => buildErasePagesCmd(0x1ffff800, 1));
  assert.throws(() => buildProgramPageCmd(0x1ffff800, new Uint8Array(256)));
  assert.equal(buildErasePagesCmd(0x08000000, 1)[0], CMD_ERASE);
  assert.equal(buildReadCmd(0x08000000, 256)[0], CMD_READ);
  assert.equal(buildResetCmd(1000)[0], CMD_RESET);
}

// 3. Chip ID parsing (WB32FQ95 = 0x3A50E980 matches 0x2980 mask)
{
  const reply = new Uint8Array(16);
  const dv = new DataView(reply.buffer);
  reply[0] = CMD_GET_INFO;
  reply[1] = CMD_BACK_SUCCESS;
  reply[2] = 13;
  reply[3] = 0x04; // v0.4
  dv.setUint32(4, 0x3a50e980, true);
  dv.setUint32(8, 256 * 1024, true);
  dv.setUint32(12, 36 * 1024, true);
  const info = parseChipInfoResponse(reply);
  assert.equal(info.bootloaderVersion, "0.4");
  assert.equal(info.wb32Match, true);
  assert.equal(info.flashSize, 262144);
  assert.equal(info.sramSize, 36864);

  // Unknown chip ID must fail wb32Match
  dv.setUint32(4, 0x12345678, true);
  assert.equal(parseChipInfoResponse(reply).wb32Match, false);
}

// 4. End-to-end mock WebUSB WB32 flash + read-back verify + reset
{
  const flashMem = new Uint8Array(16384).fill(0xff);
  let lastResp = new Uint8Array(0);
  let resetCalled = false;

  const mockUsbDevice = {
    opened: false,
    configuration: {
      interfaces: [
        {
          interfaceNumber: 0,
          alternate: {
            endpoints: [
              { direction: "out", type: "bulk", endpointNumber: 1, packetSize: 64 },
              { direction: "in", type: "bulk", endpointNumber: 1, packetSize: 64 },
            ],
          },
        },
      ],
    },
    async open() { this.opened = true; },
    async close() { this.opened = false; },
    async selectConfiguration() {},
    async claimInterface() {},
    async transferOut(_ep, data) {
      const b = new Uint8Array(data.buffer, data.byteOffset, data.byteLength);
      if (b.byteLength === 0) return { status: "ok", bytesWritten: 0 };
      const dv = new DataView(b.buffer, b.byteOffset, b.byteLength);
      const cmd = b[0];
      if (cmd === CMD_GET_INFO) {
        const r = new Uint8Array(16);
        const rdv = new DataView(r.buffer);
        r[0] = CMD_GET_INFO; r[1] = CMD_BACK_SUCCESS; r[2] = 13; r[3] = 0x04;
        rdv.setUint32(4, 0x3a50e980, true);
        rdv.setUint32(8, 262144, true);
        rdv.setUint32(12, 36864, true);
        lastResp = r;
      } else if (cmd === CMD_ERASE) {
        const addr = dv.getUint32(4, true) - WB32_FLASH_BASE;
        const pages = dv.getUint32(8, true);
        flashMem.fill(0xff, addr, addr + pages * FLASH_PAGE_SIZE);
        lastResp = new Uint8Array([CMD_ERASE, CMD_BACK_SUCCESS]);
      } else if (cmd === CMD_WRITE_PAGE) {
        const addr = dv.getUint32(4, true) - WB32_FLASH_BASE;
        const cnt = dv.getUint32(8, true);
        flashMem.set(b.subarray(12, 12 + cnt), addr);
        lastResp = new Uint8Array([CMD_WRITE_PAGE, CMD_BACK_SUCCESS]);
      } else if (cmd === CMD_READ) {
        const addr = dv.getUint32(4, true) - WB32_FLASH_BASE;
        const cnt = dv.getUint16(8, true);
        const r = new Uint8Array(2 + cnt);
        r[0] = CMD_READ; r[1] = CMD_BACK_SUCCESS;
        r.set(flashMem.subarray(addr, addr + cnt), 2);
        lastResp = r;
      } else if (cmd === CMD_RESET) {
        resetCalled = true;
        lastResp = new Uint8Array([CMD_RESET, CMD_BACK_SUCCESS]);
      }
      return { status: "ok", bytesWritten: b.byteLength };
    },
    async transferIn() {
      return { status: "ok", data: new DataView(lastResp.buffer, lastResp.byteOffset, lastResp.byteLength) };
    },
  };

  const dfu = new Wb32WebUsbDfu();
  await dfu.openDevice(mockUsbDevice);
  const img = makeBin(0x20000400, 0x080001b9, 4300); // non-multiple of 256 to exercise partial tail page merge!
  await dfu.flashAndVerify(img, { autoReset: true });
  assert.equal(resetCalled, true);
  assert.deepEqual(flashMem.subarray(0, img.byteLength), img);
}

// 5. WebHID protocol codec tests
{
  const statusRaw = new Uint8Array(32);
  statusRaw.set([
    VENDOR_PREFIX, 0x01,
    2, 0, 0, 88, 1, 1, 0x01 | (1 << 2), 0, 1, 1, 4,
    0xff, 3,
    1, 0, 1, 3, 1, 3,
    1, 77, 112, 1, 1,
  ]);
  const st = parseStatusReply(statusRaw);
  assert.equal(st.gamingMode, true);
  assert.equal(st.socdAdMode, 1);
  assert.equal(st.safeMode, true);
  assert.equal(st.wpmLive, 77);
  assert.equal(st.wpmPeak, 112);
  assert.equal(st.rainEnabled, true);
  assert.equal(st.trainerStrict, true);
  assert.equal(st.debounceMs, 3);

  const pf = buildSetRuntimeFlagsPacket({ socdAd: "neutral", debounceMs: 3, trainerStrict: true, rain: true });
  assert.deepEqual(Array.from(pf.subarray(0, 8)), [0xfc, 0x04, 1, 0xff, 0xff, 3, 2, 2]);
  const pt = buildSetTacticalPacket({ active: true, slot: 1, c4: 3, ammoLow: true, hpPct: 20, flashLvl: 180, defuseKit: true, killPulse: true });
  assert.deepEqual(Array.from(pt.subarray(0, 8)), [0xfc, 0x05, 1, 1, 3, 0x07, 20, 180]);
  assert.equal(buildSetThemePacket("night")[2], 1);
  assert.equal(themeForHour(7), 2);
  assert.equal(themeForHour(15), 0);
  assert.equal(themeForHour(23), 1);

  const hRaw = new Uint8Array(32);
  hRaw.set([0xfc, 0x09, 4, 0, 1, 2, 2, 4]);
  const h = parseHealthReply(hRaw);
  assert.equal(h.totalChatter, 4);
  assert.deepEqual(h.topKeys, [{ row: 2, col: 2, count: 4 }]);

  const mtRaw = new Uint8Array(32);
  const mdv = new DataView(mtRaw.buffer);
  mtRaw[0] = 0xfc; mtRaw[1] = 0x06;
  mdv.setUint16(2, 10, true);
  mdv.setUint16(4, 8, true);
  mdv.setUint16(6, 1, true);
  mdv.setUint32(8, 120, true);
  mdv.setUint16(12, 5, true);
  mdv.setUint16(14, 4, true);
  mtRaw[16] = 3;
  const mt = parseTrainerStatsReply(mtRaw);
  assert.equal(mt.strafePerfPct, 80);
  assert.equal(mt.strafeAvgGapMs, 12);
  assert.equal(mt.bhopBestStreak, 3);

  // Custom Seascape Theme (0xFC 0x0B)
  const pct = buildSetCustomThemePacket(CUSTOM_THEME_PRESETS.synthwave, true);
  assert.equal(pct.byteLength, 32);
  assert.equal(pct[0], VENDOR_PREFIX);
  assert.equal(pct[1], CMD_SET_CUSTOM_THEME);
  assert.equal(pct[2], 1);
  assert.deepEqual(Array.from(pct.subarray(3, 6)), CUSTOM_THEME_PRESETS.synthwave.sun);
  assert.deepEqual(Array.from(pct.subarray(21, 24)), CUSTOM_THEME_PRESETS.synthwave.glint);

  // Audio-Reactive Wave Impulse (0xFC 0x0C)
  const pap = buildAudioPulsePacket(210, true, 7);
  assert.equal(pap.byteLength, 32);
  assert.deepEqual(Array.from(pap.subarray(0, 5)), [VENDOR_PREFIX, CMD_AUDIO_PULSE, 210, 1, 7]);
  const papWild = buildAudioPulsePacket(300, false, 99);
  assert.deepEqual(Array.from(papWild.subarray(0, 5)), [VENDOR_PREFIX, CMD_AUDIO_PULSE, 255, 0, 0xff]);

  // Hardware OSD Bar (0xFC 0x0D)
  const posd = buildSetOsdBarPacket({ style: 0, rowSel: 1, level: 65, r: 56, g: 189, b: 248, dur100ms: 15, trough: true, fade: true });
  assert.equal(posd.byteLength, 32);
  assert.deepEqual(Array.from(posd.subarray(0, 10)), [VENDOR_PREFIX, CMD_SET_OSD_BAR, 0, 1, 65, 56, 189, 248, 15, 0x03]);
}

// 6. 81-key Visual Map layout & FN_MAP integrity
{
  assert.equal(TERRA_NOVA_81_LAYOUT.length, 81, "Terra Nova ANSI layout must have exactly 81 keys");
  const seen = new Set();
  for (const [r, c, label, x, y, w] of TERRA_NOVA_81_LAYOUT) {
    assert.ok(r >= 0 && r < 6, `Invalid row ${r} on ${label}`);
    assert.ok(c >= 0 && c < 15, `Invalid col ${c} on ${label}`);
    assert.ok(x >= 0 && x + w <= 16.01, `Key ${label} exceeds 16u width`);
    assert.ok(y >= 0 && y < 6, `Invalid y ${y} on ${label}`);
    const key = `${r},${c}`;
    assert.equal(seen.has(key), false, `Duplicate matrix entry ${key}`);
    seen.add(key);
  }
  for (const key of Object.keys(FN_MAP)) {
    assert.equal(seen.has(key), true, `FN_MAP key ${key} missing from 81-key layout`);
  }
}

// 7. Same-origin Release Version Picker manifest.json integrity (when present)
{
  const manifestPath = path.join(repoRoot, "docs", "firmware", "manifest.json");
  if (fs.existsSync(manifestPath)) {
    const manifest = JSON.parse(fs.readFileSync(manifestPath, "utf-8"));
    assert.ok(Array.isArray(manifest.releases) && manifest.releases.length >= 2, "manifest.json must list releases");
    for (const rel of manifest.releases) {
      const binPath = path.join(repoRoot, "docs", rel.path);
      assert.equal(fs.existsSync(binPath), true, `Missing release binary ${rel.path}`);
      const buf = fs.readFileSync(binPath);
      assert.equal(buf.byteLength, rel.size, `Size mismatch for ${rel.tag}`);
      const sha = crypto.createHash("sha256").update(buf).digest("hex");
      assert.equal(sha, rel.sha256, `SHA-256 mismatch for ${rel.tag}`);
      const val = validateWb32Binary(new Uint8Array(buf));
      assert.equal(val.valid, true, `${rel.tag} failed WB32 validation: ${val.message}`);
    }
  }
}

console.log("test_web_modules: ALL WB32 WebUSB DFU, WebHID, 81-Key Map & Manifest TESTS PASSED!");
