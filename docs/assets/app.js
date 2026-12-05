// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Terra Nova Web Control & WB32 WebUSB Flasher UI Controller
 */

import {
  DEV_NAMES,
  MATRIX_KEY_NAMES,
  SOCD_MODE_NAMES,
  THEME_NAMES,
  TerraNovaWebHid,
} from "./terranova_hid.js";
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

let activeTab = "visuals";
let lastStatus = null;
let loadedFwBytes = null;
let loadedFwValid = false;
let dfuConnected = false;
let flashBusy = false;
let pollTimer = null;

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
// WB32 WebUSB DFU Flasher
// ---------------------------------------------------------------------------
async function setFirmwareBinary(bytes, label) {
  loadedFwBytes = bytes;
  $("fwSource").textContent = `Source: ${label}`;
  const res = validateWb32Binary(bytes);
  loadedFwValid = res.valid;
  const el = $("fwValid");
  el.textContent = (res.valid ? "PASS: " : "REJECTED: ") + res.message;
  el.className = res.valid ? "ok-text mt-xs" : "err-text mt-xs";
  $("fwSha").textContent = res.valid ? `SHA-256: ${await sha256Hex(bytes)}` : "SHA-256: --";
  updateFlashButtonState();
}

async function loadBundledFirmware() {
  try {
    $("fwSource").textContent = "Fetching bundled v1.0.0 firmware...";
    const resp = await fetch("firmware/darkproject_terra_nova_vial.bin", { cache: "no-store" });
    if (!resp.ok) throw new Error(`HTTP ${resp.status}`);
    const bytes = new Uint8Array(await resp.arrayBuffer());
    await setFirmwareBinary(bytes, "Bundled verified release (firmware/darkproject_terra_nova_vial.bin)");
  } catch (err) {
    loadedFwBytes = null;
    loadedFwValid = false;
    $("fwSource").textContent = `Could not auto-fetch bundled binary (${err.message}). Choose a local .bin file.`;
    updateFlashButtonState();
  }
}

$("btnLoadOfficial").addEventListener("click", loadBundledFirmware);

$("fwFileInput").addEventListener("change", async (ev) => {
  const file = ev.target.files && ev.target.files[0];
  if (!file) return;
  const bytes = new Uint8Array(await file.arrayBuffer());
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
loadBundledFirmware();

if (TerraNovaWebHid.isSupported()) {
  navigator.hid.addEventListener("disconnect", (ev) => {
    if (hid.device && ev.device === hid.device) {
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
