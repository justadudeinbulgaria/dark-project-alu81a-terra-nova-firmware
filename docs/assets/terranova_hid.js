// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Cross-platform WebHID client for Dark Project ALU81A Terra Nova (V1 / WB32FQ95)
 * Works over BOTH wired USB and the 2.4 GHz wireless dongle (VID 0x342D, Usage Page 0xFF60).
 * All host settings changes are RAM-only (zero EEPROM wear) and respect Hardware Safe Mode (Fn + S).
 */

export const VENDOR_ID = 0x342d;
export const RAWHID_USAGE_PAGE = 0xff60;
export const REPORT_SIZE = 32;

export const VENDOR_PREFIX = 0xfc;
export const CMD_GET_STATUS = 0x01;
export const CMD_SET_APP_LAYER = 0x02;
export const CMD_SET_ALERT = 0x03;
export const CMD_SET_RUNTIME_FLAGS = 0x04;
export const CMD_SET_TACTICAL = 0x05;
export const CMD_GET_TRAINER_STATS = 0x06;
export const CMD_RESET_TRAINER_STATS = 0x07;
export const CMD_SET_THEME = 0x08;
export const CMD_GET_HEALTH = 0x09;
export const CMD_RESET_HEALTH = 0x0a;
export const CMD_SET_CUSTOM_THEME = 0x0b;
export const CMD_AUDIO_PULSE = 0x0c;
export const CMD_SET_OSD_BAR = 0x0d;

export const DEV_NAMES = {
  0: "USB",
  1: "BT1",
  2: "BT2",
  3: "BT3",
  4: "BT4",
  5: "BT5",
  6: "2.4G",
};

export const SOCD_MODE_NAMES = { 0: "OFF", 1: "NEUTRAL", 2: "LAST" };
export const THEME_NAMES = { 0: "sunset", 1: "night", 2: "dawn", 3: "custom" };
export const THEME_IDS = { sunset: 0, night: 1, dawn: 2, custom: 3 };

export const CUSTOM_THEME_PRESETS = {
  bioluminescent: {
    sun: [80, 255, 235],
    sky_left: [52, 24, 96],
    sky_right: [14, 18, 52],
    cloud: [160, 240, 255],
    ocean_top: [16, 138, 168],
    ocean_deep: [2, 14, 42],
    glint: [80, 255, 215],
  },
  synthwave: {
    sun: [255, 195, 30],
    sky_left: [195, 32, 120],
    sky_right: [36, 14, 92],
    cloud: [255, 140, 235],
    ocean_top: [16, 175, 215],
    ocean_deep: [18, 6, 48],
    glint: [255, 80, 190],
  },
  emerald_fjord: {
    sun: [180, 255, 215],
    sky_left: [16, 86, 74],
    sky_right: [10, 24, 42],
    cloud: [140, 245, 200],
    ocean_top: [14, 120, 110],
    ocean_deep: [2, 20, 28],
    glint: [105, 255, 180],
  },
  volcanic_ember: {
    sun: [255, 125, 20],
    sky_left: [140, 26, 18],
    sky_right: [32, 10, 22],
    cloud: [255, 175, 110],
    ocean_top: [165, 48, 22],
    ocean_deep: [26, 6, 10],
    glint: [255, 190, 50],
  },
  arctic_ice: {
    sun: [235, 248, 255],
    sky_left: [58, 115, 165],
    sky_right: [18, 34, 68],
    cloud: [225, 242, 255],
    ocean_top: [36, 145, 210],
    ocean_deep: [4, 22, 54],
    glint: [210, 245, 255],
  },
};

export const MATRIX_KEY_NAMES = {
  "0,0": "Esc", "0,1": "F1", "0,2": "F2", "0,3": "F3", "0,4": "F4",
  "0,5": "F5", "0,6": "F6", "0,7": "F7", "0,8": "F8", "0,9": "F9",
  "0,10": "F10", "0,11": "F11", "0,12": "F12", "0,13": "Del",
  "1,0": "~", "1,1": "1", "1,2": "2", "1,3": "3", "1,4": "4",
  "1,5": "5", "1,6": "6", "1,7": "7", "1,8": "8", "1,9": "9",
  "1,10": "0", "1,11": "-", "1,12": "=", "1,13": "Backspace", "1,14": "Home",
  "2,0": "Tab", "2,1": "Q", "2,2": "W", "2,3": "E", "2,4": "R",
  "2,5": "T", "2,6": "Y", "2,7": "U", "2,8": "I", "2,9": "O",
  "2,10": "P", "2,11": "[", "2,12": "]", "2,13": "\\", "2,14": "End",
  "3,0": "Caps", "3,1": "A", "3,2": "S", "3,3": "D", "3,4": "F",
  "3,5": "G", "3,6": "H", "3,7": "J", "3,8": "K", "3,9": "L",
  "3,10": ";", "3,11": "'", "3,12": "Enter", "3,13": "PgUp",
  "4,0": "LShift", "4,1": "Z", "4,2": "X", "4,3": "C", "4,4": "V",
  "4,5": "B", "4,6": "N", "4,7": "M", "4,8": ",", "4,9": ".",
  "4,10": "/", "4,11": "RShift", "4,12": "Up", "4,13": "PgDn",
  "5,0": "LCtrl", "5,1": "LWin", "5,2": "LAlt", "5,3": "Space",
  "5,10": "RAlt", "5,11": "Fn", "5,12": "Left", "5,13": "Down", "5,14": "Right",
};

function pad32(arr) {
  const out = new Uint8Array(REPORT_SIZE);
  out.set(arr.slice(0, REPORT_SIZE), 0);
  return out;
}

export function themeForHour(hour) {
  const h = ((hour % 24) + 24) % 24;
  if (h >= 5 && h <= 10) return 2; // dawn
  if (h >= 11 && h <= 19) return 0; // sunset
  return 1; // night
}

export function buildGetStatusPacket() {
  return pad32([VENDOR_PREFIX, CMD_GET_STATUS]);
}

export function buildSetThemePacket(theme) {
  let tid = 0;
  if (typeof theme === "string") {
    const k = theme.toLowerCase();
    tid = k === "auto" ? themeForHour(new Date().getHours()) : (THEME_IDS[k] ?? 0);
  } else {
    tid = Math.abs(theme) % 4;
  }
  return pad32([VENDOR_PREFIX, CMD_SET_THEME, tid]);
}

export function buildSetCustomThemePacket(palette, applyNow = true) {
  const keys = ["sun", "sky_left", "sky_right", "cloud", "ocean_top", "ocean_deep", "glint"];
  const arr = [VENDOR_PREFIX, CMD_SET_CUSTOM_THEME, applyNow ? 1 : 0];
  for (const k of keys) {
    const rgb = palette[k] || [0, 0, 0];
    arr.push(
      Math.max(0, Math.min(255, rgb[0] | 0)),
      Math.max(0, Math.min(255, rgb[1] | 0)),
      Math.max(0, Math.min(255, rgb[2] | 0))
    );
  }
  return pad32(arr);
}

export function buildAudioPulsePacket(energy, beat = false, colHint = 0xff) {
  const e = Math.max(0, Math.min(255, energy | 0));
  const c = colHint >= 0 && colHint < 15 ? colHint | 0 : 0xff;
  return pad32([VENDOR_PREFIX, CMD_AUDIO_PULSE, e, beat ? 1 : 0, c]);
}

export function buildSetOsdBarPacket({
  style = 0,
  rowSel = 1,
  level = 50,
  r = 56,
  g = 189,
  b = 248,
  dur100ms = 15,
  trough = true,
  fade = true,
} = {}) {
  const styleMap = { bar: 0, pulse: 1, edge_flash: 2, vu: 3, clear: 0xff };
  const rowMap = { fn: 0, numbers: 1, edges: 2 };
  const st = typeof style === "string" ? (styleMap[style.toLowerCase()] ?? 0) : style & 0xff;
  const rw = typeof rowSel === "string" ? (rowMap[rowSel.toLowerCase()] ?? 1) : Math.max(0, Math.min(2, rowSel | 0));
  const flags = (trough ? 0x01 : 0) | (fade ? 0x02 : 0);
  return pad32([
    VENDOR_PREFIX,
    CMD_SET_OSD_BAR,
    st,
    rw,
    Math.max(0, Math.min(100, level | 0)),
    Math.max(0, Math.min(255, r | 0)),
    Math.max(0, Math.min(255, g | 0)),
    Math.max(0, Math.min(255, b | 0)),
    Math.max(0, Math.min(250, dur100ms | 0)),
    flags,
  ]);
}

export function buildSetAlertPacket(r, g, b, dur100ms) {
  return pad32([
    VENDOR_PREFIX,
    CMD_SET_ALERT,
    Math.max(0, Math.min(255, r | 0)),
    Math.max(0, Math.min(255, g | 0)),
    Math.max(0, Math.min(255, b | 0)),
    Math.max(0, Math.min(250, dur100ms | 0)),
  ]);
}

export function buildSetAppLayerPacket(layer) {
  const v = layer === null || layer === undefined ? 0xff : Math.max(0, Math.min(255, layer | 0));
  return pad32([VENDOR_PREFIX, CMD_SET_APP_LAYER, v]);
}

export function buildSetRuntimeFlagsPacket({
  socdAd = null,
  socdWs = null,
  debounceMode = null,
  debounceMs = null,
  trainerStrict = null,
  rain = null,
} = {}) {
  const encSocd = (v) => {
    if (v === null || v === undefined) return 0xff;
    if (typeof v === "string") {
      const m = { off: 0, neutral: 1, last: 2 };
      return m[v.toLowerCase()] ?? 0xff;
    }
    return Math.max(0, Math.min(2, v | 0));
  };
  return pad32([
    VENDOR_PREFIX,
    CMD_SET_RUNTIME_FLAGS,
    encSocd(socdAd),
    encSocd(socdWs),
    debounceMode === null || debounceMode === undefined ? 0xff : debounceMode === 1 ? 1 : 0,
    debounceMs === null || debounceMs === undefined ? 0xff : Math.max(3, Math.min(15, debounceMs | 0)),
    trainerStrict === null || trainerStrict === undefined ? 0xff : trainerStrict ? 2 : 1,
    rain === null || rain === undefined ? 0xff : rain ? 2 : 1,
  ]);
}

export function buildSetTacticalPacket({
  active = false,
  slot = 0,
  c4 = 0,
  ammoLow = false,
  hpPct = 0,
  flashLvl = 0,
  defuseKit = false,
  killPulse = false,
} = {}) {
  const flags = (ammoLow ? 0x01 : 0) | (defuseKit ? 0x02 : 0) | (killPulse ? 0x04 : 0);
  return pad32([
    VENDOR_PREFIX,
    CMD_SET_TACTICAL,
    active ? 1 : 0,
    Math.max(0, Math.min(5, slot | 0)),
    Math.max(0, Math.min(12, c4 | 0)),
    flags,
    Math.max(0, Math.min(100, hpPct | 0)),
    Math.max(0, Math.min(255, flashLvl | 0)),
  ]);
}

export function parseStatusReply(bytes) {
  if (!bytes || bytes.byteLength < 13 || bytes[0] !== VENDOR_PREFIX || bytes[1] !== CMD_GET_STATUS) {
    return null;
  }
  const sf = bytes[8];
  const socdAd = (sf & 0x01) !== 0;
  const socdWs = (sf & 0x02) !== 0;
  let adMode = (sf >> 2) & 0x03;
  let wsMode = (sf >> 4) & 0x03;
  if (adMode === 0 && socdAd) adMode = 2;
  if (wsMode === 0 && socdWs) wsMode = 2;

  const hasExt = bytes.byteLength >= 21 && bytes[20] !== 0;
  const hasV3 = bytes.byteLength >= 26 && hasExt;

  return {
    activeLayer: bytes[2],
    defaultOs: bytes[3],
    transportDev: bytes[4],
    batteryPct: bytes[5],
    charging: bytes[6] !== 0,
    gamingMode: bytes[7] !== 0,
    socdAd,
    socdWs,
    socdAdMode: adMode,
    socdWsMode: wsMode,
    debounceMode: bytes[9],
    tacticalActive: bytes[10] !== 0,
    activeSlot: bytes[11],
    c4Leds: bytes[12],
    appLayer: bytes.byteLength > 13 ? bytes[13] : 0xff,
    rfState: bytes.byteLength > 14 ? bytes[14] : 0,
    usbPowered: hasExt ? bytes[15] !== 0 : bytes[4] === 0,
    rgbUserOff: hasExt ? bytes[16] !== 0 : false,
    trainerOn: hasExt ? bytes[17] !== 0 : false,
    bhopStreak: hasExt ? bytes[18] : 0,
    seascapeTheme: hasExt ? bytes[19] : 0,
    debounceMs: hasExt ? bytes[20] : 5,
    safeMode: hasV3 ? bytes[21] !== 0 : false,
    wpmLive: hasV3 ? bytes[22] : 0,
    wpmPeak: hasV3 ? bytes[23] : 0,
    rainEnabled: hasV3 ? bytes[24] !== 0 : false,
    trainerStrict: hasV3 ? bytes[25] !== 0 : false,
  };
}

export function parseTrainerStatsReply(bytes) {
  if (!bytes || bytes.byteLength < 25 || bytes[0] !== VENDOR_PREFIX || bytes[1] !== CMD_GET_TRAINER_STATS) {
    return null;
  }
  const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const strafeTotal = dv.getUint16(2, true);
  const strafePerf = dv.getUint16(4, true);
  const strafeOverlaps = dv.getUint16(6, true);
  const strafeGapSumMs = dv.getUint32(8, true);
  const bhopAttempts = dv.getUint16(12, true);
  const bhopPerf = dv.getUint16(14, true);
  const bhopBestStreak = dv.getUint8(16);
  const cjAttempts = dv.getUint16(17, true);
  const cjPerf = dv.getUint16(19, true);
  const jbAttempts = dv.getUint16(21, true);
  const jbHits = dv.getUint16(23, true);
  return {
    strafeTotal,
    strafePerf,
    strafeOverlaps,
    strafeGapSumMs,
    strafePerfPct: strafeTotal ? (100 * strafePerf) / strafeTotal : 0,
    strafeAvgGapMs: strafeTotal ? strafeGapSumMs / strafeTotal : 0,
    bhopAttempts,
    bhopPerf,
    bhopBestStreak,
    bhopPerfPct: bhopAttempts ? (100 * bhopPerf) / bhopAttempts : 0,
    cjAttempts,
    cjPerf,
    cjPerfPct: cjAttempts ? (100 * cjPerf) / cjAttempts : 0,
    jbAttempts,
    jbHits,
  };
}

export function parseHealthReply(bytes) {
  if (!bytes || bytes.byteLength < 29 || bytes[0] !== VENDOR_PREFIX || bytes[1] !== CMD_GET_HEALTH) {
    return null;
  }
  const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const totalChatter = dv.getUint16(2, true);
  const count = Math.min(8, bytes[4]);
  const topKeys = [];
  for (let i = 0; i < count; i++) {
    const base = 5 + i * 3;
    topKeys.push({ row: bytes[base], col: bytes[base + 1], count: bytes[base + 2] });
  }
  return { totalChatter, topKeys };
}

export class TerraNovaWebHid {
  constructor() {
    this.device = null;
    this._queue = Promise.resolve();
    this._pendingResolve = null;
    this._onReport = (ev) => {
      if (this._pendingResolve) {
        const res = this._pendingResolve;
        this._pendingResolve = null;
        res(new Uint8Array(ev.data.buffer, ev.data.byteOffset, ev.data.byteLength));
      }
    };
  }

  static isSupported() {
    return typeof navigator !== "undefined" && "hid" in navigator;
  }

  get connected() {
    return Boolean(this.device && this.device.opened);
  }

  async connect() {
    if (!TerraNovaWebHid.isSupported()) {
      throw new Error("WebHID is not supported in this browser. Use Google Chrome, Microsoft Edge, Brave, or Opera.");
    }
    const devs = await navigator.hid.requestDevice({
      filters: [{ vendorId: VENDOR_ID, usagePage: RAWHID_USAGE_PAGE }],
    });
    if (!devs || devs.length === 0) {
      return false;
    }
    await this.openDevice(devs[0]);
    return true;
  }

  async autoReconnect() {
    if (!TerraNovaWebHid.isSupported()) return false;
    const devs = await navigator.hid.getDevices();
    const match = devs.find(
      (d) =>
        d.vendorId === VENDOR_ID &&
        d.collections &&
        d.collections.some((c) => c.usagePage === RAWHID_USAGE_PAGE)
    );
    if (!match) return false;
    await this.openDevice(match);
    return true;
  }

  async openDevice(dev) {
    await this.disconnect();
    if (!dev.opened) {
      await dev.open();
    }
    dev.addEventListener("inputreport", this._onReport);
    this.device = dev;
  }

  async disconnect() {
    if (!this.device) return;
    try {
      this.device.removeEventListener("inputreport", this._onReport);
      if (this.device.opened) {
        await this.device.close();
      }
    } catch {
      // ignore
    }
    this.device = null;
  }

  exchange(packet, timeoutMs = 600) {
    const task = async () => {
      if (!this.device || !this.device.opened) return null;
      return new Promise(async (resolve) => {
        const timer = setTimeout(() => {
          if (this._pendingResolve) {
            this._pendingResolve = null;
            resolve(null);
          }
        }, timeoutMs);
        this._pendingResolve = (bytes) => {
          clearTimeout(timer);
          resolve(bytes);
        };
        try {
          await this.device.sendReport(0, packet);
        } catch {
          clearTimeout(timer);
          this._pendingResolve = null;
          resolve(null);
        }
      });
    };
    const next = this._queue.then(task, task);
    this._queue = next.catch(() => {});
    return next;
  }

  async getStatus() {
    const r = await this.exchange(buildGetStatusPacket());
    return parseStatusReply(r);
  }

  async setTheme(theme) {
    const r = await this.exchange(buildSetThemePacket(theme));
    return Boolean(r && r[0] === VENDOR_PREFIX && r[1] === CMD_SET_THEME);
  }

  async setAlert(r, g, b, dur100ms) {
    const resp = await this.exchange(buildSetAlertPacket(r, g, b, dur100ms));
    return Boolean(resp && resp[0] === VENDOR_PREFIX && resp[1] === CMD_SET_ALERT);
  }

  async setAppLayer(layer) {
    const resp = await this.exchange(buildSetAppLayerPacket(layer));
    return Boolean(resp && resp[0] === VENDOR_PREFIX && resp[1] === CMD_SET_APP_LAYER);
  }

  async setRuntimeFlags(opts) {
    const resp = await this.exchange(buildSetRuntimeFlagsPacket(opts));
    return Boolean(resp && resp[0] === VENDOR_PREFIX && resp[1] === CMD_SET_RUNTIME_FLAGS);
  }

  async setTactical(opts) {
    const resp = await this.exchange(buildSetTacticalPacket(opts));
    return Boolean(resp && resp[0] === VENDOR_PREFIX && resp[1] === CMD_SET_TACTICAL);
  }

  async getTrainerStats() {
    const r = await this.exchange(pad32([VENDOR_PREFIX, CMD_GET_TRAINER_STATS]));
    return parseTrainerStatsReply(r);
  }

  async resetTrainerStats() {
    const r = await this.exchange(pad32([VENDOR_PREFIX, CMD_RESET_TRAINER_STATS]));
    return Boolean(r && r[0] === VENDOR_PREFIX && r[1] === CMD_RESET_TRAINER_STATS);
  }

  async getHealth() {
    const r = await this.exchange(pad32([VENDOR_PREFIX, CMD_GET_HEALTH]));
    return parseHealthReply(r);
  }

  async resetHealth() {
    const r = await this.exchange(pad32([VENDOR_PREFIX, CMD_RESET_HEALTH]));
    return Boolean(r && r[0] === VENDOR_PREFIX && r[1] === CMD_RESET_HEALTH);
  }

  async setCustomTheme(palette, applyNow = true) {
    const r = await this.exchange(buildSetCustomThemePacket(palette, applyNow));
    return Boolean(r && r[0] === VENDOR_PREFIX && r[1] === CMD_SET_CUSTOM_THEME);
  }

  async sendAudioPulse(energy, beat = false, colHint = 0xff) {
    const r = await this.exchange(buildAudioPulsePacket(energy, beat, colHint), 180);
    return Boolean(r && r[0] === VENDOR_PREFIX && r[1] === CMD_AUDIO_PULSE);
  }

  async setOsdBar(opts) {
    const r = await this.exchange(buildSetOsdBarPacket(opts), 220);
    return Boolean(r && r[0] === VENDOR_PREFIX && r[1] === CMD_SET_OSD_BAR);
  }
}
