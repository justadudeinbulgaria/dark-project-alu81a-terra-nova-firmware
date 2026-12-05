// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Terra Nova Web Control & WB32 WebUSB Flasher UI Controller
 */

import {
  CUSTOM_THEME_PRESETS,
  DEV_NAMES,
  MATRIX_KEY_NAMES,
  SOCD_MODE_NAMES,
  THEME_NAMES,
  TerraNovaWebHid,
} from "./terranova_hid.js";
import { TerraNovaBoardUI } from "./keyboard_map.js";
import {
  WB32_FLASH_BASE,
  Wb32WebUsbDfu,
  formatHex32,
  sha256Hex,
  validateWb32Binary,
} from "./wb32_dfu.js";

const $ = (id) => document.getElementById(id);

const hid = new TerraNovaWebHid();
const dfu = new Wb32WebUsbDfu();

const CUSTOM_STORAGE_KEY = "tn_custom_seascape_v1";
const CUSTOM_KEYS = ["sun", "sky_left", "sky_right", "cloud", "ocean_top", "ocean_deep", "glint"];
const CUSTOM_INPUT_IDS = {
  sun: "ctSun",
  sky_left: "ctSkyLeft",
  sky_right: "ctSkyRight",
  cloud: "ctCloud",
  ocean_top: "ctOceanTop",
  ocean_deep: "ctOceanDeep",
  glint: "ctGlint",
};

let activeTab = "visuals";
let lastStatus = null;
let loadedFwBytes = null;
let loadedFwValid = false;
let dfuConnected = false;
let flashBusy = false;
let pollTimer = null;
let manifestReleases = [];
let boardUI = null;

// Audio-Reactive Seascape state
let audioCtx = null;
let audioAnalyser = null;
let audioStream = null;
let audioRafId = 0;
let audioFreqBins = null;
let audioLastSendMs = 0;
let audioEnergyAvg = 0;
let audioLastBeatMs = 0;
let audioInFlight = false;
let audioSentInSec = 0;
let audioRateWindowMs = 0;
let audioCurrentHz = 0;

function setStatus(msg) {
  $("statusMsg").textContent = msg;
}

function logFlash(line) {
  const el = $("flashLog");
  el.textContent += (el.textContent ? "\n" : "") + line;
  el.scrollTop = el.scrollHeight;
}

function updateFlashButtonState() {
  const confirmed = $("chkModelConfirm").checked;
  $("btnFlashDfu").disabled = flashBusy || !dfuConnected || !loadedFwValid || !confirmed;
  $("btnBackupDfu").disabled = flashBusy || !dfuConnected;
  $("btnResetDfu").disabled = flashBusy || !dfuConnected;
}

// ---------------------------------------------------------------------------
// Browser Capability Detection
// ---------------------------------------------------------------------------
function checkBrowserSupport() {
  const missing = [];
  if (!TerraNovaWebHid.isSupported()) missing.push("WebHID (live configuration)");
  if (!Wb32WebUsbDfu.isSupported()) missing.push("WebUSB (in-browser WB32 flashing)");
  if (missing.length > 0) {
    const b = $("browserBanner");
    b.innerHTML =
      `<strong>Browser API Notice:</strong> This browser does not support ${missing.join(" and ")}. ` +
      `Open this page in <strong>Google Chrome, Microsoft Edge, Brave, or Opera</strong> over HTTPS, ` +
      `or use the native cross-platform <strong>Qt6 Desktop App</strong> from the GitHub repository.`;
    b.classList.remove("hidden");
  }
}

// ---------------------------------------------------------------------------
// Tabs
// ---------------------------------------------------------------------------
document.querySelectorAll(".tab").forEach((btn) => {
  btn.addEventListener("click", () => {
    activeTab = btn.dataset.tab;
    document.querySelectorAll(".tab").forEach((b) => {
      b.classList.toggle("active", b === btn);
      b.setAttribute("aria-selected", b === btn ? "true" : "false");
    });
    document.querySelectorAll(".panel").forEach((p) => {
      p.classList.toggle("active", p.id === `tab-${activeTab}`);
    });
    if (hid.connected) {
      pollOnce();
    }
  });
});

// ---------------------------------------------------------------------------
// Custom Seascape Theme Editor (Slot #4 — 0xFC 0x0B)
// ---------------------------------------------------------------------------
function rgbToHex([r, g, b]) {
  return (
    "#" +
    [r, g, b]
      .map((v) => Math.max(0, Math.min(255, v | 0)).toString(16).padStart(2, "0"))
      .join("")
  );
}

function hexToRgb(hex) {
  const clean = String(hex || "#000000").replace("#", "");
  const n = parseInt(clean.length === 6 ? clean : "000000", 16);
  return [(n >> 16) & 0xff, (n >> 8) & 0xff, n & 0xff];
}

function getCurrentCustomPalette() {
  const pal = {};
  for (const k of CUSTOM_KEYS) {
    pal[k] = hexToRgb($(CUSTOM_INPUT_IDS[k]).value);
  }
  return pal;
}

function updateCustomPreview() {
  const sun = $("ctSun").value;
  const skyL = $("ctSkyLeft").value;
  const skyR = $("ctSkyRight").value;
  const oceanT = $("ctOceanTop").value;
  const oceanD = $("ctOceanDeep").value;
  const glint = $("ctGlint").value;
  $("customPreviewBar").style.background =
    `linear-gradient(90deg, ${sun} 0%, ${skyL} 22%, ${skyR} 44%, ${oceanT} 68%, ${glint} 82%, ${oceanD} 100%)`;
}

function setCustomPaletteInputs(pal) {
  for (const k of CUSTOM_KEYS) {
    if (Array.isArray(pal[k]) && pal[k].length >= 3) {
      $(CUSTOM_INPUT_IDS[k]).value = rgbToHex(pal[k]);
    }
  }
  updateCustomPreview();
}

function initCustomThemeEditor() {
  let initial = CUSTOM_THEME_PRESETS.bioluminescent;
  try {
    const saved = localStorage.getItem(CUSTOM_STORAGE_KEY);
    if (saved) {
      const parsed = JSON.parse(saved);
      const pal = parsed && parsed.palette ? parsed.palette : parsed;
      if (pal && CUSTOM_KEYS.every((k) => Array.isArray(pal[k]) && pal[k].length >= 3)) {
        initial = pal;
      }
    }
  } catch {
    // ignore corrupt localStorage
  }
  setCustomPaletteInputs(initial);

  for (const k of CUSTOM_KEYS) {
    $(CUSTOM_INPUT_IDS[k]).addEventListener("input", updateCustomPreview);
  }

  const applyPresetSelection = () => {
    const name = $("customPresetSelect").value;
    if (CUSTOM_THEME_PRESETS[name]) {
      setCustomPaletteInputs(CUSTOM_THEME_PRESETS[name]);
      setStatus(`Loaded preset "${name}" into editor (click Apply Live to send to keyboard).`);
    }
  };
  $("btnLoadPreset").addEventListener("click", applyPresetSelection);
  $("customPresetSelect").addEventListener("change", applyPresetSelection);

  $("btnApplyCustom").addEventListener("click", () => {
    const pal = getCurrentCustomPalette();
    runHidAction("Custom Seascape Theme", () => hid.setCustomTheme(pal, true));
  });

  $("btnSaveCustomLocal").addEventListener("click", () => {
    try {
      localStorage.setItem(CUSTOM_STORAGE_KEY, JSON.stringify(getCurrentCustomPalette()));
      setStatus("Saved Custom Seascape palette in browser storage.");
    } catch (err) {
      setStatus(`Browser storage error: ${err.message}`);
    }
  });

  $("btnExportCustom").addEventListener("click", () => {
    const json = JSON.stringify(getCurrentCustomPalette(), null, 2);
    const blob = new Blob([json], { type: "application/json" });
    const url = URL.createObjectURL(blob);
    const a = document.createElement("a");
    a.href = url;
    a.download = "terra_nova_theme.json";
    document.body.appendChild(a);
    a.click();
    a.remove();
    URL.revokeObjectURL(url);
    setStatus("Exported terra_nova_theme.json (compatible with Desktop Qt6 App).");
  });

  $("customThemeFile").addEventListener("change", async (ev) => {
    const file = ev.target.files && ev.target.files[0];
    if (!file) return;
    try {
      const parsed = JSON.parse(await file.text());
      const raw = parsed && parsed.palette ? parsed.palette : parsed;
      const clean = {};
      for (const k of CUSTOM_KEYS) {
        if (!Array.isArray(raw[k]) || raw[k].length < 3) {
          throw new Error(`Missing RGB triplet for "${k}"`);
        }
        clean[k] = raw[k].slice(0, 3).map((v) => Math.max(0, Math.min(255, Number(v) | 0)));
      }
      setCustomPaletteInputs(clean);
      setStatus(`Imported ${file.name}.`);
      if (hid.connected) {
        runHidAction("Custom Seascape Theme", () => hid.setCustomTheme(clean, true));
      }
    } catch (err) {
      setStatus(`Invalid theme JSON: ${err.message}`);
    } finally {
      ev.target.value = "";
    }
  });
}

// ---------------------------------------------------------------------------
// Audio-Reactive Seascape Wave Sync (Web Audio FFT -> 0xFC 0x0C)
// ---------------------------------------------------------------------------
function drawIdleAudioCanvas() {
  const canvas = $("audioCanvas");
  if (!canvas) return;
  const ctx = canvas.getContext("2d");
  ctx.fillStyle = "#09101d";
  ctx.fillRect(0, 0, canvas.width, canvas.height);
  ctx.strokeStyle = "#1e2e49";
  ctx.beginPath();
  ctx.moveTo(0, canvas.height - 12);
  ctx.lineTo(canvas.width, canvas.height - 12);
  ctx.stroke();
}

function stopAudioSync(reason = "") {
  if (audioRafId) {
    cancelAnimationFrame(audioRafId);
    audioRafId = 0;
  }
  if (audioStream) {
    audioStream.getTracks().forEach((t) => {
      try {
        t.stop();
      } catch {
        // ignore
      }
    });
    audioStream = null;
  }
  if (audioCtx) {
    audioCtx.close().catch(() => {});
    audioCtx = null;
  }
  audioAnalyser = null;
  audioFreqBins = null;
  audioInFlight = false;
  audioEnergyAvg = 0;
  audioCurrentHz = 0;
  $("btnAudioMic").disabled = false;
  $("btnAudioTab").disabled = false;
  $("btnAudioStop").disabled = true;
  $("beatDot").classList.remove("beat-hit");
  $("audioTelemetry").textContent = reason || "Idle · 0 Hz";
  drawIdleAudioCanvas();
}

function runAudioFrame() {
  if (!audioAnalyser || !audioFreqBins) return;
  audioRafId = requestAnimationFrame(runAudioFrame);

  audioAnalyser.getByteFrequencyData(audioFreqBins);
  const sens = Number($("audioSens").value) || 1.2;

  // Sub-bass + bass average across bins 0..4
  let bassSum = 0;
  for (let i = 0; i < 5; i++) bassSum += audioFreqBins[i];
  const rawBass = Math.min(255, (bassSum / 5) * sens);

  // Peak musical bin across bins 1..30 mapped to keyboard column 0..14
  let peakBin = 1;
  let peakVal = 0;
  for (let i = 1; i <= 30; i++) {
    if (audioFreqBins[i] > peakVal) {
      peakVal = audioFreqBins[i];
      peakBin = i;
    }
  }
  const colHint = Math.min(14, Math.floor(((peakBin - 1) / 30) * 15));

  const now = performance.now();
  audioEnergyAvg = audioEnergyAvg * 0.88 + rawBass * 0.12;
  const beat = rawBass > Math.max(42, audioEnergyAvg * 1.35) && now - audioLastBeatMs > 180;
  if (beat) audioLastBeatMs = now;
  const energy = Math.max(0, Math.min(255, Math.round(rawBass)));

  // Render mini FFT bar spectrum
  const canvas = $("audioCanvas");
  const ctx = canvas.getContext("2d");
  const w = canvas.width;
  const h = canvas.height;
  ctx.fillStyle = "#09101d";
  ctx.fillRect(0, 0, w, h);
  const bars = 32;
  const barW = w / bars;
  for (let i = 0; i < bars; i++) {
    const mag = Math.min(255, audioFreqBins[i] * sens);
    const bh = Math.max(2, (mag / 255) * (h - 6));
    ctx.fillStyle = i < 5 ? (beat ? "#7dd3fc" : "#38bdf8") : "#10b981";
    ctx.fillRect(i * barW + 2, h - bh, Math.max(2, barW - 4), bh);
  }

  $("beatDot").classList.toggle("beat-hit", now - audioLastBeatMs < 130);

  if (now - audioRateWindowMs >= 1000) {
    audioCurrentHz = audioSentInSec;
    audioSentInSec = 0;
    audioRateWindowMs = now;
  }

  let stateNote = `${audioCurrentHz} Hz`;
  if (!hid.connected) stateNote = "HID disconnected (preview only)";
  else if (lastStatus && lastStatus.safeMode) stateNote = "Paused (Safe Mode)";
  else if (lastStatus && lastStatus.gamingMode) stateNote = "Paused (Game Mode)";
  $("audioTelemetry").textContent = `Energy ${String(energy).padStart(3)} · Col ${colHint} · ${stateNote}`;

  if (
    hid.connected &&
    !flashBusy &&
    !audioInFlight &&
    (!lastStatus || (!lastStatus.safeMode && !lastStatus.gamingMode)) &&
    now - audioLastSendMs >= 62
  ) {
    audioLastSendMs = now;
    audioInFlight = true;
    hid
      .sendAudioPulse(energy, beat, colHint)
      .then((ok) => {
        if (ok) audioSentInSec++;
      })
      .catch(() => {})
      .finally(() => {
        audioInFlight = false;
      });
  }
}

async function startAudioSync(sourceKind) {
  stopAudioSync();
  if (!navigator.mediaDevices) {
    setStatus("Web Audio capture is unavailable in this browser context (requires HTTPS).");
    return;
  }
  try {
    let stream;
    if (sourceKind === "mic") {
      stream = await navigator.mediaDevices.getUserMedia({
        audio: { echoCancellation: false, noiseSuppression: false, autoGainControl: false },
      });
    } else {
      stream = await navigator.mediaDevices.getDisplayMedia({ audio: true, video: true });
      if (stream.getAudioTracks().length === 0) {
        stream.getTracks().forEach((t) => t.stop());
        setStatus("No audio track shared — check 'Share tab audio' / 'Share system audio' in the picker.");
        return;
      }
    }

    const AudioContextCtor = window.AudioContext || window.webkitAudioContext;
    audioCtx = new AudioContextCtor();
    const src = audioCtx.createMediaStreamSource(stream);
    audioAnalyser = audioCtx.createAnalyser();
    audioAnalyser.fftSize = 256;
    audioAnalyser.smoothingTimeConstant = 0.65;
    src.connect(audioAnalyser);

    audioStream = stream;
    audioFreqBins = new Uint8Array(audioAnalyser.frequencyBinCount);
    audioRateWindowMs = performance.now();
    audioSentInSec = 0;

    stream.getTracks().forEach((t) => {
      t.addEventListener("ended", () => stopAudioSync("Audio stream ended"));
    });

    $("btnAudioMic").disabled = true;
    $("btnAudioTab").disabled = true;
    $("btnAudioStop").disabled = false;
    setStatus(`Audio-Reactive Seascape started (${sourceKind === "mic" ? "Microphone" : "Tab/System Audio"}).`);
    runAudioFrame();
  } catch (err) {
    stopAudioSync();
    setStatus(`Audio capture cancelled or denied: ${err.message}`);
  }
}

$("btnAudioMic").addEventListener("click", () => startAudioSync("mic"));
$("btnAudioTab").addEventListener("click", () => startAudioSync("tab"));
$("btnAudioStop").addEventListener("click", () => {
  stopAudioSync();
  setStatus("Audio-Reactive Seascape stopped.");
});
$("audioSens").addEventListener("input", () => {
  $("audioSensVal").textContent = `${Number($("audioSens").value).toFixed(1)}×`;
});

// ---------------------------------------------------------------------------
// Interactive 81-Key Visual Map & Live Tester (Tab 3)
// ---------------------------------------------------------------------------
function initVisualBoard() {
  boardUI = new TerraNovaBoardUI($("boardContainer"), {
    onInspect: (text) => {
      $("boardInspect").textContent = text;
    },
    onTesterUpdate: (stats) => {
      $("tstHeld").textContent = `Held NKRO: ${stats.heldCount}`;
      $("tstMax").textContent = `Max NKRO: ${stats.maxNkro}`;
      $("tstCoverage").textContent = `Tested: ${stats.testedCount} / 81`;
      if (stats.minIntervalMs !== null && stats.avgIntervalMs !== null) {
        $("tstInterval").textContent = `Interval: min ${stats.minIntervalMs.toFixed(1)} ms · avg ${stats.avgIntervalMs.toFixed(1)} ms`;
      } else {
        $("tstInterval").textContent = "Interval: --";
      }
      $("socdKeyA").classList.toggle("socd-on", stats.socd.a);
      $("socdKeyD").classList.toggle("socd-on", stats.socd.d);
      $("socdKeyW").classList.toggle("socd-on", stats.socd.w);
      $("socdKeyS").classList.toggle("socd-on", stats.socd.s);
    },
  });

  document.querySelectorAll(".board-mode-btn").forEach((btn) => {
    btn.addEventListener("click", () => {
      const mode = btn.dataset.boardMode;
      boardUI.setMode(mode);
      document.querySelectorAll(".board-mode-btn").forEach((b) => {
        b.classList.toggle("is-active", b === btn);
      });
      $("testerPanel").classList.toggle("hidden", mode !== "tester");
      if (mode === "tester") {
        $("boardInspect").textContent =
          "Live Tester active — press keys on your keyboard to verify NKRO, coverage (0–81), rapid interval, and A+D / W+S SOCD behavior.";
      } else if (mode === "health") {
        $("boardInspect").textContent =
          "Switch Health Heatmap — green = 0 chatter, amber = 1–4 bounces, red = 5+ sub-25 ms chatter events.";
      } else {
        $("boardInspect").textContent =
          "Hover or click any key to inspect its matrix [row, col], _FN shortcut, and switch chatter count.";
      }
    });
  });

  $("btnResetTester").addEventListener("click", () => {
    boardUI.resetTester();
    setStatus("Key tester counters reset.");
  });
}

// ---------------------------------------------------------------------------
// WebHID Live Telemetry & Controls
// ---------------------------------------------------------------------------
function renderDisconnected() {
  lastStatus = null;
  const badge = $("connBadge");
  badge.textContent = "○ DISCONNECTED";
  badge.className = "badge badge-off";
  $("btnConnectHid").classList.remove("hidden");
  $("btnDisconnectHid").classList.add("hidden");
  $("safeBanner").classList.add("hidden");

  $("pillBattery").textContent = "Battery: --";
  $("pillMode").textContent = "Mode: --";
  $("pillSocd").textContent = "SOCD: --";
  $("pillDebounce").textContent = "Debounce: --";
  $("pillTheme").textContent = "Seascape: --";
  $("pillWpm").textContent = "WPM: --";
  $("pillLayer").textContent = "Layer: --";
}

function renderStatus(st) {
  lastStatus = st;
  const dev = DEV_NAMES[st.transportDev] ?? `DEV${st.transportDev}`;
  const badge = $("connBadge");
  badge.textContent = `● CONNECTED (${dev})`;
  badge.className = "badge badge-on";
  $("btnConnectHid").classList.add("hidden");
  $("btnDisconnectHid").classList.remove("hidden");

  $("safeBanner").classList.toggle("hidden", !st.safeMode);

  const chg = st.charging ? " ⚡" : !st.usbPowered && st.batteryPct > 0 && st.batteryPct <= 25 ? " ECO" : "";
  $("pillBattery").textContent = `Battery: ${st.batteryPct}%${chg}`;
  $("pillMode").textContent = `Mode: ${st.gamingMode ? "GAME" : "Standard"}`;
  const adN = SOCD_MODE_NAMES[st.socdAdMode] ?? "OFF";
  const wsN = SOCD_MODE_NAMES[st.socdWsMode] ?? "OFF";
  $("pillSocd").textContent = `SOCD: A+D=${adN} W+S=${wsN}`;
  $("pillDebounce").textContent = `Debounce: ${st.debounceMode === 0 ? "Asym" : "Sym"} ${st.debounceMs}ms`;
  const thN = THEME_NAMES[st.seascapeTheme] ?? String(st.seascapeTheme);
  $("pillTheme").textContent = `Seascape: ${thN[0].toUpperCase() + thN.slice(1)}${st.rainEnabled ? " +Rain" : ""}`;
  $("pillWpm").textContent = `WPM: ${st.wpmLive} (pk ${st.wpmPeak})`;
  $("pillLayer").textContent = `Layer: ${st.activeLayer} (${st.defaultOs ? "Mac" : "Win"})`;

  document.querySelectorAll(".theme-btn").forEach((b) => {
    b.classList.toggle("is-active", Number(b.dataset.theme) === st.seascapeTheme);
  });
  document.querySelectorAll(".deb-ms-btn").forEach((b) => {
    b.classList.toggle("is-active", Number(b.dataset.ms) === st.debounceMs);
  });

  $("chkRain").checked = st.rainEnabled;
  $("rbAsym").checked = st.debounceMode === 0;
  $("rbSym").checked = st.debounceMode === 1;
  $("chkStrict").checked = st.trainerStrict;

  const socdEditable = st.gamingMode && !st.safeMode;
  document.querySelectorAll(".socd-btn").forEach((b) => {
    b.disabled = !socdEditable;
    const cur = b.dataset.axis === "ad" ? st.socdAdMode : st.socdWsMode;
    b.classList.toggle("is-active", st.gamingMode && Number(b.dataset.mode) === cur);
  });
  $("socdNote").textContent = st.gamingMode
    ? `Game Mode active — A+D=${adN}, W+S=${wsN} (Fn+Z / Fn+X)`
    : "Permanently disabled in Standard Mode — flip the top-edge switch to Game Mode to configure.";
}

function renderTrainer(mt, st) {
  $("mtStrafe").textContent =
    `Counter-Strafe: ${String(mt.strafePerf).padStart(4)}/${String(mt.strafeTotal).padEnd(4)} ` +
    `(${mt.strafePerfPct.toFixed(1).padStart(5)}%)  Overlaps=${mt.strafeOverlaps}  AvgGap=${mt.strafeAvgGapMs.toFixed(1)}ms`;
  $("mtBhop").textContent =
    `Bhop Rhythm:    ${String(mt.bhopPerf).padStart(4)}/${String(mt.bhopAttempts).padEnd(4)} ` +
    `(${mt.bhopPerfPct.toFixed(1).padStart(5)}%)  Streak=${st ? st.bhopStreak : 0}  Best=${mt.bhopBestStreak}`;
  $("mtCj").textContent =
    `Crouch-Jump:    ${String(mt.cjPerf).padStart(4)}/${String(mt.cjAttempts).padEnd(4)} (${mt.cjPerfPct.toFixed(1).padStart(5)}%)`;
  $("mtJb").textContent = `Jumpbug:        ${String(mt.jbHits).padStart(4)}/${String(mt.jbAttempts).padEnd(4)}`;
  $("pbStrafe").style.width = `${Math.min(100, mt.strafePerfPct)}%`;
  $("pbBhop").style.width = `${Math.min(100, mt.bhopPerfPct)}%`;
  $("pbCj").style.width = `${Math.min(100, mt.cjPerfPct)}%`;
}

function renderHealth(rep) {
  if (boardUI) {
    boardUI.setChatter(rep.topKeys);
  }
  $("healthSummary").textContent =
    `Total detected sub-25 ms mechanical chatter events: ${rep.totalChatter}` +
    (rep.totalChatter === 0 ? " — All 81 switches clean!" : "");
  const tbody = $("healthBody");
  if (rep.topKeys.length === 0) {
    tbody.innerHTML = `<tr><td colspan="4" class="muted center">All 81 switches clean (0 chatter events)</td></tr>`;
    return;
  }
  tbody.innerHTML = rep.topKeys
    .map((k) => {
      const name = MATRIX_KEY_NAMES[`${k.row},${k.col}`] || `R${k.row}C${k.col}`;
      const assess = k.count >= 5 ? "Monitor / try 8 ms debounce" : "Occasional bounce";
      return `<tr><td><strong>${name}</strong></td><td class="mono">[${k.row}, ${k.col}]</td><td class="mono">${k.count}</td><td>${assess}</td></tr>`;
    })
    .join("");
}

async function pollOnce() {
  if (!hid.connected || flashBusy) return;
  const st = await hid.getStatus();
  if (!st) {
    if (!hid.connected) renderDisconnected();
    return;
  }
  renderStatus(st);
  if (!st.safeMode) {
    if (activeTab === "gaming") {
      const mt = await hid.getTrainerStats();
      if (mt) renderTrainer(mt, st);
    } else if (activeTab === "health") {
      const rep = await hid.getHealth();
      if (rep) renderHealth(rep);
    }
  }
}

function startPolling() {
  stopPolling();
  pollOnce();
  pollTimer = setInterval(pollOnce, 650);
}

function stopPolling() {
  if (pollTimer) {
    clearInterval(pollTimer);
    pollTimer = null;
  }
}

async function runHidAction(label, fn) {
  if (!hid.connected) {
    setStatus(`${label}: Connect keyboard via WebHID first.`);
    return;
  }
  try {
    const ok = await fn();
    if (ok) {
      setStatus(`${label}: OK`);
      pollOnce();
    } else if (lastStatus && lastStatus.safeMode) {
      setStatus(`${label}: BLOCKED by Hardware Safe Mode (press Fn + S on keyboard to unlock)`);
    } else {
      setStatus(`${label}: FAILED (check connection)`);
    }
  } catch (err) {
    setStatus(`${label} error: ${err.message}`);
  }
}

$("btnConnectHid").addEventListener("click", async () => {
  try {
    const ok = await hid.connect();
    if (ok) {
      setStatus("Connected to Terra Nova RawHID (0xFF60).");
      startPolling();
    }
  } catch (err) {
    setStatus(`WebHID connect error: ${err.message}`);
  }
});

$("btnDisconnectHid").addEventListener("click", async () => {
  stopAudioSync();
  stopPolling();
  await hid.disconnect();
  renderDisconnected();
  setStatus("Disconnected.");
});

// Visuals controls
document.querySelectorAll(".theme-btn").forEach((b) => {
  b.addEventListener("click", () => runHidAction(`Theme -> ${b.dataset.themeName}`, () => hid.setTheme(b.dataset.themeName)));
});
$("btnThemeAuto").addEventListener("click", () => runHidAction("Theme -> auto", () => hid.setTheme("auto")));
$("chkRain").addEventListener("change", () =>
  runHidAction(`Rain -> ${$("chkRain").checked ? "ON" : "OFF"}`, () => hid.setRuntimeFlags({ rain: $("chkRain").checked }))
);

document.querySelectorAll(".alert-preset").forEach((b) => {
  b.addEventListener("click", () => {
    const [r, g, bl] = b.dataset.rgb.split(",").map(Number);
    $("alertR").value = r;
    $("alertG").value = g;
    $("alertB").value = bl;
  });
});
$("btnSendAlert").addEventListener("click", () =>
  runHidAction("Send RGB Alert", () =>
    hid.setAlert(Number($("alertR").value), Number($("alertG").value), Number($("alertB").value), Number($("alertDur").value))
  )
);
$("btnClearAlert").addEventListener("click", () => runHidAction("Clear RGB Alert", () => hid.setAlert(0, 0, 0, 0)));

document.querySelectorAll(".app-layer-btn").forEach((b) => {
  b.addEventListener("click", () => {
    const val = b.dataset.layer === "" ? null : Number(b.dataset.layer);
    runHidAction(val === null ? "Clear App Layer" : `App Layer ${val}`, () => hid.setAppLayer(val));
  });
});

// Gaming / SOCD / Trainer controls
$("rbAsym").addEventListener("change", () => runHidAction("Debounce Asym", () => hid.setRuntimeFlags({ debounceMode: 0 })));
$("rbSym").addEventListener("change", () => runHidAction("Debounce Sym", () => hid.setRuntimeFlags({ debounceMode: 1 })));
document.querySelectorAll(".deb-ms-btn").forEach((b) => {
  b.addEventListener("click", () => runHidAction(`Debounce ${b.dataset.ms}ms`, () => hid.setRuntimeFlags({ debounceMs: Number(b.dataset.ms) })));
});
document.querySelectorAll(".socd-btn").forEach((b) => {
  b.addEventListener("click", () => {
    const mode = Number(b.dataset.mode);
    const opts = b.dataset.axis === "ad" ? { socdAd: mode } : { socdWs: mode };
    runHidAction(`SOCD ${b.dataset.axis.toUpperCase()} -> ${SOCD_MODE_NAMES[mode]}`, () => hid.setRuntimeFlags(opts));
  });
});
$("chkStrict").addEventListener("change", () =>
  runHidAction(`Trainer Strict -> ${$("chkStrict").checked ? "ON" : "OFF"}`, () =>
    hid.setRuntimeFlags({ trainerStrict: $("chkStrict").checked })
  )
);
$("btnResetTrainer").addEventListener("click", () => runHidAction("Reset Trainer Stats", () => hid.resetTrainerStats()));

function sendTactical(killPulse) {
  runHidAction(killPulse ? "CS2 Kill Pulse" : "CS2 Tactical Update", () =>
    hid.setTactical({
      active: $("tacActive").checked,
      slot: Number($("tacSlot").value),
      c4: Number($("tacC4").value),
      ammoLow: $("tacAmmoLow").checked,
      hpPct: Number($("tacHp").value),
      flashLvl: Number($("tacFlash").value),
      defuseKit: $("tacKit").checked,
      killPulse,
    })
  );
}
$("btnApplyTactical").addEventListener("click", () => sendTactical(false));
$("btnKillPulse").addEventListener("click", () => sendTactical(true));
$("btnClearTactical").addEventListener("click", () => runHidAction("Clear Tactical", () => hid.setTactical({ active: false })));

// Switch Health
$("btnRefreshHealth").addEventListener("click", async () => {
  if (!hid.connected) {
    setStatus("Connect keyboard via WebHID first.");
    return;
  }
  const rep = await hid.getHealth();
  if (rep) {
    renderHealth(rep);
    setStatus("Switch health refreshed.");
  } else {
    setStatus("Health query blocked (check Hardware Safe Mode).");
  }
});
$("btnResetHealth").addEventListener("click", () => runHidAction("Reset Switch Health", () => hid.resetHealth()));

// ---------------------------------------------------------------------------
// WB32 WebUSB DFU Flasher & Release Version Picker
// ---------------------------------------------------------------------------
async function setFirmwareBinary(bytes, label, expectedSha256 = null) {
  loadedFwBytes = bytes;
  $("fwSource").textContent = `Source: ${label}`;
  const res = validateWb32Binary(bytes);
  const sha = await sha256Hex(bytes);

  let shaOk = true;
  if (expectedSha256 && sha.toLowerCase() !== expectedSha256.toLowerCase()) {
    shaOk = false;
  }

  loadedFwValid = res.valid && shaOk;
  const el = $("fwValid");
  if (!res.valid) {
    el.textContent = `REJECTED: ${res.message}`;
    el.className = "err-text mt-xs";
  } else if (!shaOk) {
    el.textContent = `REJECTED: SHA-256 mismatch! Expected ${expectedSha256}, got ${sha}.`;
    el.className = "err-text mt-xs";
  } else {
    const suffix = expectedSha256 ? " · SHA-256 VERIFIED against release manifest" : "";
    el.textContent = `PASS: ${res.message}${suffix}`;
    el.className = "ok-text mt-xs";
  }
  $("fwSha").textContent = `SHA-256: ${sha}`;
  updateFlashButtonState();
}

async function loadSelectedRelease() {
  const tag = $("fwVersionSelect").value;
  const rel = manifestReleases.find((r) => r.tag === tag);
  if (!rel) {
    return loadFallbackBundledFirmware();
  }
  try {
    $("fwReleaseNotes").innerHTML =
      `<strong>${rel.tag}</strong> (${rel.date}) — ${rel.notes} ` +
      `(<a href="https://github.com/justadudeinbulgaria/dark-project-alu81a-terra-nova-firmware/releases/tag/${encodeURIComponent(rel.tag)}" target="_blank" rel="noopener">Release notes</a>)`;
    $("fwSource").textContent = `Fetching verified ${rel.tag} binary (${rel.path})...`;
    const resp = await fetch(rel.path, { cache: "no-store" });
    if (!resp.ok) throw new Error(`HTTP ${resp.status}`);
    const bytes = new Uint8Array(await resp.arrayBuffer());
    await setFirmwareBinary(bytes, `Official ${rel.tag} (${rel.path})`, rel.sha256);
  } catch (err) {
    loadedFwBytes = null;
    loadedFwValid = false;
    $("fwSource").textContent = `Could not fetch ${rel.tag} (${err.message}). Choose a local .bin file.`;
    updateFlashButtonState();
  }
}

async function loadFallbackBundledFirmware() {
  try {
    $("fwSource").textContent = "Fetching bundled firmware...";
    const resp = await fetch("firmware/darkproject_terra_nova_vial.bin", { cache: "no-store" });
    if (!resp.ok) throw new Error(`HTTP ${resp.status}`);
    const bytes = new Uint8Array(await resp.arrayBuffer());
    await setFirmwareBinary(bytes, "Bundled release (firmware/darkproject_terra_nova_vial.bin)");
  } catch (err) {
    loadedFwBytes = null;
    loadedFwValid = false;
    $("fwSource").textContent = `Could not auto-fetch bundled binary (${err.message}). Choose a local .bin file.`;
    updateFlashButtonState();
  }
}

async function loadReleaseManifest() {
  const sel = $("fwVersionSelect");
  try {
    const resp = await fetch("firmware/manifest.json", { cache: "no-store" });
    if (!resp.ok) throw new Error(`HTTP ${resp.status}`);
    const data = await resp.json();
    if (!Array.isArray(data.releases) || data.releases.length === 0) {
      throw new Error("Empty release manifest");
    }
    manifestReleases = data.releases;
    sel.innerHTML = "";
    for (const r of manifestReleases) {
      const opt = document.createElement("option");
      opt.value = r.tag;
      const badge = r.latest ? " (Latest)" : " (Rollback)";
      opt.textContent = `${r.tag}${badge} — ${r.date} · ${(r.size / 1024).toFixed(1)} KB`;
      sel.appendChild(opt);
    }
    await loadSelectedRelease();
  } catch {
    manifestReleases = [];
    sel.innerHTML = `<option value="">Bundled firmware (latest)</option>`;
    await loadFallbackBundledFirmware();
  }
}

$("btnLoadOfficial").addEventListener("click", loadSelectedRelease);
$("fwVersionSelect").addEventListener("change", loadSelectedRelease);

$("fwFileInput").addEventListener("change", async (ev) => {
  const file = ev.target.files && ev.target.files[0];
  if (!file) return;
  const bytes = new Uint8Array(await file.arrayBuffer());
  $("fwReleaseNotes").textContent = "Local custom firmware binary selected (verify origin before flashing).";
  await setFirmwareBinary(bytes, `Local file: ${file.name}`);
});

$("chkModelConfirm").addEventListener("change", updateFlashButtonState);

$("btnConnectDfu").addEventListener("click", async () => {
  try {
    await dfu.requestAndOpen();
    const info = await dfu.getChipInfo();
    dfuConnected = true;
    const okTxt = info.wb32Match ? "VERIFIED WB32FQ95" : "UNEXPECTED CHIP ID!";
    $("dfuInfo").textContent =
      `DFU Connected (0x342D:0xDFA0) · Bootloader v${info.bootloaderVersion} · ` +
      `Chip ${formatHex32(info.chipId)} (${okTxt}) · Flash ${info.flashSize >> 10} KB · SRAM ${info.sramSize >> 10} KB`;
    $("dfuInfo").className = info.wb32Match ? "mono ok-text mt-sm" : "mono err-text mt-sm";
    logFlash(`Connected to WB32 DFU: ${$("dfuInfo").textContent}`);
    if (!info.wb32Match) {
      dfuConnected = false;
      logFlash("ABORT: Chip ID does not match WB32FQ95 (0x2980 mask). Refusing flash.");
    }
    updateFlashButtonState();
  } catch (err) {
    dfuConnected = false;
    $("dfuInfo").textContent = `DFU connect error: ${err.message}`;
    $("dfuInfo").className = "mono err-text mt-sm";
    logFlash(`ERROR: ${err.message}`);
    updateFlashButtonState();
  }
});

$("btnBackupDfu").addEventListener("click", async () => {
  if (!dfuConnected || flashBusy) return;
  flashBusy = true;
  updateFlashButtonState();
  try {
    logFlash("Reading 128 KB flash backup starting at 0x08000000...");
    const data = await dfu.readFlash(WB32_FLASH_BASE, 131072, (done, total) => {
      const pct = Math.round((done * 100) / total);
      $("flashBar").style.width = `${pct}%`;
      $("flashPct").textContent = `${pct}%`;
    });
    const sha = await sha256Hex(data);
    const stamp = new Date().toISOString().replace(/[:.]/g, "-").slice(0, 19);
    const filename = `terra_nova_backup_${stamp}.bin`;
    const blob = new Blob([data], { type: "application/octet-stream" });
    const url = URL.createObjectURL(blob);
    const a = document.createElement("a");
    a.href = url;
    a.download = filename;
    document.body.appendChild(a);
    a.click();
    a.remove();
    URL.revokeObjectURL(url);
    logFlash(`BACKUP SAVED: ${filename} (131,072 B · SHA-256: ${sha})`);
    setStatus("128 KB flash backup downloaded.");
  } catch (err) {
    logFlash(`BACKUP ERROR: ${err.message}`);
    setStatus(`Backup error: ${err.message}`);
  } finally {
    flashBusy = false;
    updateFlashButtonState();
  }
});

$("btnFlashDfu").addEventListener("click", async () => {
  if (!dfuConnected || !loadedFwValid || !loadedFwBytes || flashBusy) return;
  const ok = window.confirm(
    `Flash ${loadedFwBytes.byteLength.toLocaleString()} bytes to Dark Project ALU81A Terra Nova V1 (WB32FQ95)?\n\n` +
      `DO NOT unplug USB-C until page verification and Reset complete!`
  );
  if (!ok) return;

  flashBusy = true;
  stopAudioSync();
  stopPolling();
  await hid.disconnect();
  renderDisconnected();
  updateFlashButtonState();

  try {
    $("flashBar").style.width = "0%";
    $("flashPct").textContent = "0%";
    await dfu.flashAndVerify(loadedFwBytes, {
      onLog: logFlash,
      onProgress: (page, totalPages) => {
        const pct = Math.round((page * 100) / totalPages);
        $("flashBar").style.width = `${pct}%`;
        $("flashPct").textContent = `${pct}% (${page}/${totalPages} pages)`;
      },
      autoReset: true,
    });
    dfuConnected = false;
    $("dfuInfo").textContent = "Flash & reboot complete! Click 'Connect Keyboard (WebHID)' above.";
    setStatus("Firmware flashed & verified! Keyboard rebooting...");
  } catch (err) {
    logFlash(`FLASH ERROR: ${err.message}\nNote: Keyboard remains safely in ROM DFU — you can retry or restore backup.`);
    setStatus(`Flash error: ${err.message}`);
  } finally {
    flashBusy = false;
    updateFlashButtonState();
  }
});

$("btnResetDfu").addEventListener("click", async () => {
  if (!dfuConnected || flashBusy) return;
  flashBusy = true;
  updateFlashButtonState();
  try {
    logFlash("Sending DFU RESET command...");
    await dfu.resetDevice(1000);
    await dfu.close();
    dfuConnected = false;
    $("dfuInfo").textContent = "Reset sent! Keyboard rebooting...";
    logFlash("Reset complete.");
    setStatus("DFU reset complete.");
  } catch (err) {
    logFlash(`RESET ERROR: ${err.message}`);
  } finally {
    flashBusy = false;
    updateFlashButtonState();
  }
});

// ---------------------------------------------------------------------------
// Init
// ---------------------------------------------------------------------------
checkBrowserSupport();
initCustomThemeEditor();
drawIdleAudioCanvas();
initVisualBoard();
loadReleaseManifest();

if (TerraNovaWebHid.isSupported()) {
  navigator.hid.addEventListener("disconnect", (ev) => {
    if (hid.device && ev.device === hid.device) {
      stopAudioSync("Keyboard disconnected");
      stopPolling();
      hid.disconnect();
      renderDisconnected();
      setStatus("Keyboard disconnected.");
    }
  });
  hid.autoReconnect().then((ok) => {
    if (ok) {
      setStatus("Reconnected to Terra Nova RawHID (0xFF60).");
      startPolling();
    }
  });
}
