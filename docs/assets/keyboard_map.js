// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Interactive 81-Key Dark Project ALU81A Terra Nova (V1 ANSI 6x15) Visual Keyboard Map
 * Supports 3 live modes:
 *   1) "fn"     — _FN Layer Explorer matching real firmware LED colors & shortcuts
 *   2) "health" — Per-key Switch Chatter Heatmap (0xFC 0x09 telemetry)
 *   3) "tester" — Live Key / NKRO / SOCD / Rapid-Interval Tester
 */

// [row, col, label, x_u, y_u, w_u, KeyboardEvent.code]
export const TERRA_NOVA_81_LAYOUT = [
  // Row 0
  [0, 0, "Esc", 0.0, 0, 1.0, "Escape"], [0, 1, "F1", 1.5, 0, 1.0, "F1"], [0, 2, "F2", 2.5, 0, 1.0, "F2"],
  [0, 3, "F3", 3.5, 0, 1.0, "F3"], [0, 4, "F4", 4.5, 0, 1.0, "F4"], [0, 5, "F5", 6.0, 0, 1.0, "F5"],
  [0, 6, "F6", 7.0, 0, 1.0, "F6"], [0, 7, "F7", 8.0, 0, 1.0, "F7"], [0, 8, "F8", 9.0, 0, 1.0, "F8"],
  [0, 9, "F9", 10.5, 0, 1.0, "F9"], [0, 10, "F10", 11.5, 0, 1.0, "F10"], [0, 11, "F11", 12.5, 0, 1.0, "F11"],
  [0, 12, "F12", 13.5, 0, 1.0, "F12"], [0, 13, "Del", 15.0, 0, 1.0, "Delete"],
  // Row 1
  [1, 0, "~", 0.0, 1, 1.0, "Backquote"], [1, 1, "1", 1.0, 1, 1.0, "Digit1"], [1, 2, "2", 2.0, 1, 1.0, "Digit2"],
  [1, 3, "3", 3.0, 1, 1.0, "Digit3"], [1, 4, "4", 4.0, 1, 1.0, "Digit4"], [1, 5, "5", 5.0, 1, 1.0, "Digit5"],
  [1, 6, "6", 6.0, 1, 1.0, "Digit6"], [1, 7, "7", 7.0, 1, 1.0, "Digit7"], [1, 8, "8", 8.0, 1, 1.0, "Digit8"],
  [1, 9, "9", 9.0, 1, 1.0, "Digit9"], [1, 10, "0", 10.0, 1, 1.0, "Digit0"], [1, 11, "-", 11.0, 1, 1.0, "Minus"],
  [1, 12, "=", 12.0, 1, 1.0, "Equal"], [1, 13, "Bspc", 13.0, 1, 2.0, "Backspace"], [1, 14, "Home", 15.0, 1, 1.0, "Home"],
  // Row 2
  [2, 0, "Tab", 0.0, 2, 1.5, "Tab"], [2, 1, "Q", 1.5, 2, 1.0, "KeyQ"], [2, 2, "W", 2.5, 2, 1.0, "KeyW"],
  [2, 3, "E", 3.5, 2, 1.0, "KeyE"], [2, 4, "R", 4.5, 2, 1.0, "KeyR"], [2, 5, "T", 5.5, 2, 1.0, "KeyT"],
  [2, 6, "Y", 6.5, 2, 1.0, "KeyY"], [2, 7, "U", 7.5, 2, 1.0, "KeyU"], [2, 8, "I", 8.5, 2, 1.0, "KeyI"],
  [2, 9, "O", 9.5, 2, 1.0, "KeyO"], [2, 10, "P", 10.5, 2, 1.0, "KeyP"], [2, 11, "[", 11.5, 2, 1.0, "BracketLeft"],
  [2, 12, "]", 12.5, 2, 1.0, "BracketRight"], [2, 13, "\\", 13.5, 2, 1.5, "Backslash"], [2, 14, "End", 15.0, 2, 1.0, "End"],
  // Row 3
  [3, 0, "Caps", 0.0, 3, 1.75, "CapsLock"], [3, 1, "A", 1.75, 3, 1.0, "KeyA"], [3, 2, "S", 2.75, 3, 1.0, "KeyS"],
  [3, 3, "D", 3.75, 3, 1.0, "KeyD"], [3, 4, "F", 4.75, 3, 1.0, "KeyF"], [3, 5, "G", 5.75, 3, 1.0, "KeyG"],
  [3, 6, "H", 6.75, 3, 1.0, "KeyH"], [3, 7, "J", 7.75, 3, 1.0, "KeyJ"], [3, 8, "K", 8.75, 3, 1.0, "KeyK"],
  [3, 9, "L", 9.75, 3, 1.0, "KeyL"], [3, 10, ";", 10.75, 3, 1.0, "Semicolon"], [3, 11, "'", 11.75, 3, 1.0, "Quote"],
  [3, 12, "Enter", 12.75, 3, 2.25, "Enter"], [3, 13, "PgUp", 15.0, 3, 1.0, "PageUp"],
  // Row 4
  [4, 0, "LShift", 0.0, 4, 2.25, "ShiftLeft"], [4, 1, "Z", 2.25, 4, 1.0, "KeyZ"], [4, 2, "X", 3.25, 4, 1.0, "KeyX"],
  [4, 3, "C", 4.25, 4, 1.0, "KeyC"], [4, 4, "V", 5.25, 4, 1.0, "KeyV"], [4, 5, "B", 6.25, 4, 1.0, "KeyB"],
  [4, 6, "N", 7.25, 4, 1.0, "KeyN"], [4, 7, "M", 8.25, 4, 1.0, "KeyM"], [4, 8, ",", 9.25, 4, 1.0, "Comma"],
  [4, 9, ".", 10.25, 4, 1.0, "Period"], [4, 10, "/", 11.25, 4, 1.0, "Slash"], [4, 11, "RShift", 12.25, 4, 1.75, "ShiftRight"],
  [4, 12, "Up", 14.0, 4, 1.0, "ArrowUp"], [4, 13, "PgDn", 15.0, 4, 1.0, "PageDown"],
  // Row 5
  [5, 0, "LCtrl", 0.0, 5, 1.25, "ControlLeft"], [5, 1, "Win", 1.25, 5, 1.25, "MetaLeft"], [5, 2, "Alt", 2.5, 5, 1.25, "AltLeft"],
  [5, 3, "Space", 3.75, 5, 6.25, "Space"], [5, 10, "RAlt", 10.0, 5, 1.0, "AltRight"], [5, 11, "Fn", 11.0, 5, 1.0, ""],
  [5, 12, "Left", 13.0, 5, 1.0, "ArrowLeft"], [5, 13, "Down", 14.0, 5, 1.0, "ArrowDown"], [5, 14, "Right", 15.0, 5, 1.0, "ArrowRight"],
];

export const FN_MAP = {
  "0,0": ["#14e85a", "Fn + Esc (hold): Live Battery % Bar (1–0)"],
  "0,1": ["#28dcff", "Fn + F1: Screen Brightness Down"],
  "0,2": ["#28dcff", "Fn + F2: Screen Brightness Up"],
  "0,4": ["#ff2d46", "Fn + F4: Record Dynamic Macro 1 (RAM)"],
  "0,5": ["#32ff8c", "Fn + F5: Play Dynamic Macro 1 (RAM)"],
  "0,6": ["#ffaf23", "Fn + F6: Stop Dynamic Macro Recording"],
  "0,7": ["#28dcff", "Fn + F7: Media Previous"],
  "0,8": ["#28dcff", "Fn + F8: Media Play / Pause"],
  "0,9": ["#28dcff", "Fn + F9: Media Next"],
  "0,10": ["#28dcff", "Fn + F10: Mute"],
  "0,11": ["#28dcff", "Fn + F11: Volume Down"],
  "0,12": ["#28dcff", "Fn + F12: Volume Up"],
  "0,13": ["#ff2424", "Fn + Del (hold 3.0 s): Factory EEPROM Reset (EE_CLR)"],
  "1,1": ["#287bff", "Fn + 1: Bluetooth 1 (hold 3 s pair)"],
  "1,2": ["#287bff", "Fn + 2: Bluetooth 2 (hold 3 s pair)"],
  "1,3": ["#287bff", "Fn + 3: Bluetooth 3 (hold 3 s pair)"],
  "1,4": ["#00dc46", "Fn + 4: 2.4 GHz Dongle (hold 3 s pair)"],
  "1,5": ["#e2f0ff", "Fn + 5: Wired USB Mode"],
  "1,6": ["#287bff", "Fn + 6: Bluetooth 4 (hold 3 s pair)"],
  "1,7": ["#287bff", "Fn + 7: Bluetooth 5 (hold 3 s pair)"],
  "1,13": ["#ff2424", "Fn + Backspace (hold 1.5 s): Enter WB32 DFU Bootloader"],
  "1,14": ["#dc46ff", "Fn + Home: Soft RGB Off (keeps indicators alive)"],
  "2,0": ["#28ebff", "Fn + Tab (hold): Live Typing WPM Bar (1–0)"],
  "2,1": ["#28dc8c", "Fn + Q: Repeat Key (QK_REP)"],
  "2,2": ["#28dc8c", "Fn + W: Alternate Repeat Key (QK_AREP)"],
  "2,4": ["#50c3ff", "Fn + R: Toggle Gentle Rain in Seascape"],
  "2,10": ["#28dc8c", "Fn + P: Print Screen"],
  "2,11": ["#28dc8c", "Fn + [: Scroll Lock"],
  "2,12": ["#28dc8c", "Fn + ]: Pause"],
  "2,14": ["#dc46ff", "Fn + End: Next RGB Mode (RAM)"],
  "3,0": ["#28dc8c", "Fn + Caps: Caps Word Toggle"],
  "3,2": ["#00ff8c", "Fn + S: Hardware Safe Mode (persisted USB write-lock)"],
  "3,7": ["#ffa528", "Fn + J: Cycle Seascape Theme (Sunset / Night / Dawn / Custom)"],
  "3,8": ["#dc46ff", "Fn + K: Activate Kanagawa Seascape Shader"],
  "3,9": ["#82d7ff", "Fn + L: Layer Lock (60 s auto-unlock)"],
  "3,13": ["#dc46ff", "Fn + PgUp: Previous RGB Mode"],
  "4,1": ["#00ebff", "Fn + Z: Cycle A+D 3-Mode SOCD (Game Mode only)"],
  "4,2": ["#00ebff", "Fn + X: Cycle W+S 3-Mode SOCD (Game Mode only)"],
  "4,3": ["#b48232", "Fn + C: Toggle Debounce (Asym Moonstone / Sym Eager)"],
  "4,4": ["#dca832", "Fn + V: Cycle Debounce Window (5 / 3 / 8 ms)"],
  "4,7": ["#f0dc9e", "Fn + M: Toggle Windows / macOS Base Layer (persistent)"],
  "4,12": ["#dc46ff", "Fn + Up: RGB Brightness Up"],
  "5,1": ["#ff9614", "Fn + Win: Toggle GUI/Win Lock"],
  "5,12": ["#dc46ff", "Fn + Left: RGB Speed Down"],
  "5,13": ["#dc46ff", "Fn + Down: RGB Brightness Down"],
  "5,14": ["#dc46ff", "Fn + Right: RGB Speed Up"],
};

export class TerraNovaBoardUI {
  constructor(containerEl, { onInspect = null, onTesterUpdate = null } = {}) {
    this.container = containerEl;
    this.onInspect = onInspect;
    this.onTesterUpdate = onTesterUpdate;
    this.mode = "fn";
    this.chatter = new Map();
    this.heldCodes = new Set();
    this.testedCodes = new Set();
    this.maxNkro = 0;
    this.lastEventTs = 0;
    this.minIntervalMs = null;
    this.intervalSumMs = 0;
    this.intervalCount = 0;
    this.keyEls = new Map();
    this.codeToKey = new Map();

    this._buildDom();
    this._bindKeyTester();
  }

  _buildDom() {
    this.container.innerHTML = "";
    const board = document.createElement("div");
    board.className = "kb-board";
    for (const [r, c, label, x, y, w, code] of TERRA_NOVA_81_LAYOUT) {
      const el = document.createElement("button");
      el.type = "button";
      el.className = "kb-key";
      el.textContent = label;
      el.style.left = `${(x / 16) * 100}%`;
      el.style.top = `${(y / 6) * 100}%`;
      el.style.width = `calc(${(w / 16) * 100}% - 4px)`;
      el.style.height = `calc(${100 / 6}% - 4px)`;
      const keyId = `${r},${c}`;
      el.dataset.rc = keyId;
      el.addEventListener("mouseenter", () => this._emitInspect(r, c, label));
      el.addEventListener("click", () => this._emitInspect(r, c, label));
      board.appendChild(el);
      this.keyEls.set(keyId, el);
      if (code) this.codeToKey.set(code, keyId);
    }
    this.container.appendChild(board);
    this.render();
  }

  _emitInspect(r, c, label) {
    if (!this.onInspect) return;
    const keyId = `${r},${c}`;
    const cnt = this.chatter.get(keyId) || 0;
    const fn = FN_MAP[keyId];
    const fnDesc = fn ? fn[1] : "No _FN binding (transparent / customizable in Vial)";
    this.onInspect(`Key ${label} [${r},${c}]  ·  Chatter: ${cnt}  ·  ${fnDesc}`);
  }

  setMode(mode) {
    this.mode = mode;
    this.render();
  }

  setChatter(topKeys) {
    this.chatter.clear();
    for (const k of topKeys || []) {
      this.chatter.set(`${k.row},${k.col}`, k.count);
    }
    this.render();
  }

  resetTester() {
    this.heldCodes.clear();
    this.testedCodes.clear();
    this.maxNkro = 0;
    this.lastEventTs = 0;
    this.minIntervalMs = null;
    this.intervalSumMs = 0;
    this.intervalCount = 0;
    this.render();
    this._emitTesterStats();
  }

  _isVisible() {
    return Boolean(this.container && this.container.offsetParent !== null);
  }

  _bindKeyTester() {
    window.addEventListener("keydown", (ev) => {
      if (this.mode !== "tester" || !this._isVisible()) return;
      if (ev.target && ["INPUT", "TEXTAREA", "SELECT"].includes(ev.target.tagName)) return;
      ev.preventDefault();
      if (!ev.repeat) {
        const now = performance.now();
        if (this.lastEventTs > 0) {
          const dt = now - this.lastEventTs;
          if (dt > 0.2 && dt < 500) {
            this.minIntervalMs = this.minIntervalMs === null ? dt : Math.min(this.minIntervalMs, dt);
            this.intervalSumMs += dt;
            this.intervalCount++;
          }
        }
        this.lastEventTs = now;
      }
      this.heldCodes.add(ev.code);
      this.testedCodes.add(ev.code);
      if (this.heldCodes.size > this.maxNkro) this.maxNkro = this.heldCodes.size;
      this.render();
      this._emitTesterStats();
    });

    window.addEventListener("keyup", (ev) => {
      if (this.mode !== "tester" || !this._isVisible()) return;
      this.heldCodes.delete(ev.code);
      this.render();
      this._emitTesterStats();
    });

    window.addEventListener("blur", () => {
      if (this.heldCodes.size > 0) {
        this.heldCodes.clear();
        this.render();
        this._emitTesterStats();
      }
    });
  }

  _emitTesterStats() {
    if (!this.onTesterUpdate) return;
    this.onTesterUpdate({
      heldCount: this.heldCodes.size,
      maxNkro: this.maxNkro,
      testedCount: this.testedCodes.size,
      minIntervalMs: this.minIntervalMs,
      avgIntervalMs: this.intervalCount ? this.intervalSumMs / this.intervalCount : null,
      socd: {
        a: this.heldCodes.has("KeyA"),
        d: this.heldCodes.has("KeyD"),
        w: this.heldCodes.has("KeyW"),
        s: this.heldCodes.has("KeyS"),
      },
    });
  }

  render() {
    for (const [keyId, el] of this.keyEls.entries()) {
      el.style.background = "";
      el.style.borderColor = "";
      el.style.color = "";
      el.classList.remove("kb-held", "kb-tested");

      if (this.mode === "fn") {
        const fn = FN_MAP[keyId];
        if (fn) {
          el.style.borderColor = fn[0];
          el.style.background = `${fn[0]}26`;
          el.style.color = "#f8fafc";
        }
      } else if (this.mode === "health") {
        const cnt = this.chatter.get(keyId) || 0;
        if (cnt >= 5) {
          el.style.borderColor = "#ef4444";
          el.style.background = "rgba(239, 68, 68, 0.42)";
          el.style.color = "#ffffff";
        } else if (cnt > 0) {
          el.style.borderColor = "#f59e0b";
          el.style.background = "rgba(245, 158, 11, 0.38)";
          el.style.color = "#ffffff";
        } else {
          el.style.borderColor = "rgba(16, 185, 129, 0.55)";
          el.style.background = "rgba(16, 185, 129, 0.12)";
        }
      } else if (this.mode === "tester") {
        const entry = TERRA_NOVA_81_LAYOUT.find(([r, c]) => `${r},${c}` === keyId);
        const code = entry ? entry[6] : "";
        if (code && this.heldCodes.has(code)) {
          el.classList.add("kb-held");
        } else if (code && this.testedCodes.has(code)) {
          el.classList.add("kb-tested");
        }
      }
    }
  }
}
