# Terra Nova Native OS Apps, Standard-Mode Visualizations & Control API — Design Document

**Date:** 2026-12-05  
**Target Hardware (Exclusive):** Dark Project ALU81A Terra Nova — V1 (ANSI 81-key, 6×15 matrix, Westberry Tech WB32FQ95, USB `0x342D:0xE40B`, RawHID `0xFF60`, ROM DFU `0x342D:0xDFA0`)  
**Status:** Approved by user (including native OS installers for macOS, Windows, and Linux)

---

## 1. Intent & Why

The Terra Nova V1 already has custom QMK/Vial firmware (`v1.1.0`), a GitHub Pages WebHID/WebUSB configurator, and a Python/Qt6 desktop Control Center (`host/terra_nova_gui.py`). While the Python app remains useful as a portable reference tool, keeping a Python + Qt6 runtime resident in the background all day is heavier than necessary, requires user environment setup (`venv`, `PySide6`, `wb32-dfu-updater_cli`), and lacks native OS audio/volume hooks and an external API for games and companion ecosystems like Logitech G HUB.

This project delivers:
1. **Ultra-lean, standalone native desktop apps** for **macOS, Windows, and Linux** built in Rust, using a **two-mode single binary** (headless background tray daemon + ephemeral GPU UI child process) so closing the window reclaims 100% of GPU memory and disconnecting the keyboard drops into a near-zero-power **Deep Dormant State**.
2. **Rich native visualizations even in Standard Mode** — system volume/mute OSD bars, native OS desktop audio-reactive FFT (macOS CoreAudio Process Taps, Windows WASAPI loopback, Linux PipeWire/PulseAudio monitor), system CPU/RAM meters, and media/focus/webhook edge flashes — powered by a compact, RAM-only `v1.2.0` firmware OSD-bar command (`0xFC 0x0D`).
3. **First-class game integration & Local Control API** — one-click config setup for **Counter-Strike 2 (CS2)** and **Dota 2** GSI, **League of Legends** Live Client Data support, an upgraded **Logitech G HUB** Lua + macro bridge (zero extra OS permissions), and a documented loopback **REST + SSE API** (`127.0.0.1:27182`) so any game, mod, Stream Deck, OBS plugin, or script can drive the keyboard safely.
4. **Full preservation of the existing Python tools** (`host/terra_nova_gui.py`, `host/terra_nova_ctl.py`) and GitHub Pages Web App (`docs/`), updated to understand `0xFC 0x0D` so every client stays protocol-compatible.

---

## 2. Goals, Non-Goals & Anti-Goals

### Goals
- **True anti-bloatware background efficiency & Deep Dormant Standby:**
  - Headless tray daemon loads **zero GPU / `winit` / `egui` libraries**: consumes **~8–15 MB RSS** and **<0.2% idle CPU** while connected in the menu bar / system tray.
  - When no Terra Nova keyboard/dongle is connected, the daemon immediately tears down all audio, volume, metrics, window-watcher, and game workers and enters **Deep Dormant Mode (~6–10 MB RSS, ~0.0% CPU)**, polling device presence once every **4 seconds** and waking automatically upon USB/2.4 GHz plug-in.
  - Opening the settings window spawns the same executable in `--ui` mode; closing the window terminates the UI child process so **100% of GPU/font/canvas memory is returned immediately to the OS**.
- **Zero-dependency user distribution & native OS installers:** Standalone **macOS `.dmg` (with Applications drag-link) + `.pkg` installer**, **Windows Inno Setup `TerraNova-Setup.exe` installer + portable `.zip`**, and **Linux `.deb` package (auto-installing `99-terra-nova.rules`) + `.tar.gz` with `install.sh`**, all shipping vendored `hidapi` and vendored `libusb` (native direct WB32 DFU flashing without external `wb32-dfu-updater_cli` or Python).
- **100% settings parity:** Every keyboard setting from both Python Qt6 and GitHub Pages Web App is available natively in the app (telemetry pills, 4-theme Seascape + Rain, 7-swatch Custom Seascape Editor + JSON export/import, Alerts, App Layers, Debounce, Game-Mode SOCD, CS2 Movement Trainer + Tactical preview, Interactive 81-key Visual Map with `_FN` Explorer / Switch Health Heatmap / Live Key+NKRO+SOCD Tester, and WB32 DFU Flasher with Release Version Picker & 128 KB backup).
- **Standard-Mode visualizations:** Volume/mute OSD bar (`1–0`), native desktop audio-reactive Seascape ripples (`0x0C`) and hardware VU meter (`0x0D`), CPU/RAM load meter (`F1–F12`), Windows/Linux OS media track-change flashes, focus/webhook edge flashes, and optional Standard-Mode game telemetry mirroring (HP/C4/kill flash).
- **Game & ecosystem integration:** CS2 GSI, Dota 2 GSI, League of Legends Live Client Data, Logitech G HUB Lua + Launch-Application macro recipes + OS active-window profile sync, and a loopback-only Local Control REST + SSE API (`127.0.0.1:27182`) with OpenAPI 3.0 spec.
- **Hardware & security invariants preserved:** Zero EEPROM wear from host visuals/API; Hardware Safe Mode (`Fn + S`) blocks `0xFC 0x0D` just like all other USB writes; SOCD remains permanently disabled in Standard Mode even when Standard-Mode game visuals are enabled; WB32 DFU flasher never touches Option Bytes (`0x1FFFF800`) or INFO4/5/6.

### Non-Goals
- **No replacement of Vial for keymap/macro/tap-dance editing:** Users still open `vial.rocks` or Vial desktop for full keymap/macro edits (linked directly from the app).
- **No paid Apple notarization or Windows EV code signing:** Local macOS builds use ad-hoc signing (`codesign -s -`); CI builds produce checksummed (`SHA256SUMS.txt`) artifacts with clear first-launch OS notes.
- **No OS Notification Center snooping or macOS private `MediaRemote` hacking:** Unpackaged Windows `.exe` cannot use MSIX-only `UserNotificationListener` and macOS blocks Notification Center & `MediaRemote` APIs; therefore notification flashes are cleanly webhook/API-driven (`POST /api/v1/osd` / `/alert`) on all OSes, and OS media session listeners run natively on Windows (SMTC) and Linux (MPRIS2).
- **No global keyboard hooks / Accessibility permissions for G HUB:** G HUB integration uses hardware ScrollLock Lua + zero-permission HTTP macro actions + OS foreground-window sync.
- **No cloud telemetry, accounts, or WAN exposure:** The Local Control API binds strictly to `127.0.0.1` by default.

### Anti-Goals (Failure Conditions)
- Spawning multiple threads that call `libhidapi` concurrently (breaks macOS IOKit runloop teardown).
- Retaining a GPU context (`eframe`/`winit`) in the background tray process when the window is closed.
- Keeping audio streams, volume timers, `sysinfo`, or game pollers alive when no Terra Nova device is connected.
- Enabling or modifying SOCD when the keyboard is in Standard Mode.
- Writing to external SPI NOR EEPROM during audio, volume, game, or API visualization updates.
- Breaking or removing `host/terra_nova_gui.py`, `host/terra_nova_ctl.py`, or the GitHub Pages Web App.

---

## 3. Constraints

- **MCU Memory (`WB32FQ95`):** `v1.1.0` uses `70,520 B / 131,072 B` flash and `23,412 B / 28,672 B` linker-addressable SRAM (`5,260 B` free below `0x20007000`). The `v1.2.0` OSD bar addition must keep static SRAM growth under `32 B` and flash growth under `1.5 KB`, pass `tools/safety_audit.py` on both `terra_nova` and `westberry/wireless`, and maintain 0 IRQ vector diffs vs `backups/stock_backup.bin`.
- **Single-Threaded HID Constraint:** All RawHID (`0xFF60`) open, read, write, and close calls happen on one dedicated OS thread (`HidActor`) inside the daemon process.
- **macOS Local Verification vs Cross-OS CI:** This machine is Apple Silicon (`arm64`) macOS (`27.2.1` / modern Darwin, `rustc 1.99.1`, `cargo 1.99.1`, `arm-none-eabi-gcc`, `hdiutil`, `codesign`, live Terra Nova hardware attached). macOS `.app` + `.dmg` will be compiled, smoke-tested, and live hardware-verified locally; Windows (`x86_64-pc-windows-msvc`) and Linux (`x86_64-unknown-linux-gnu`) builds and tests compile and run via GitHub Actions (`.github/workflows/build-native.yml`).
- **macOS Desktop Audio Capture (User Choice: Option A):** Uses **macOS 14.2+ CoreAudio Process Taps (`AudioHardwareCreateProcessTap`)** via a thin native Obj-C/C shim compiled by `cc` in `build.rs` so desktop audio captures natively with zero third-party virtual driver; falls back cleanly to `cpal` input device selection (mic or BlackHole) on older macOS or if System Audio Recording permission is declined, with an inline UI status hint noting ad-hoc builds may re-prompt after updates.
- **Licensing:** Project firmware & host apps are `GPL-2.0-or-later`; all Rust crate dependencies must be GPL-2.0-compatible (MIT / Apache-2.0 / BSD / Zlib / LGPL-2.1).

---

## 4. Approaches Considered

| Approach | Summary | Trade-offs | Verdict |
|---|---|---|---|
| **Option 1: Single Compiled Native Rust App (Two-mode single binary: Headless Tray Daemon + Ephemeral `egui` UI Child)** | One Rust workspace (`terra-nova-core` + `terra-nova-app`) using OS-native APIs (`CoreAudio Process Taps`/`NSStatusItem`, `WASAPI`/`Win32`, `PipeWire-Pulse`/`StatusNotifier`), vendored `hidapi` + `rusb` WB32 DFU, and Kanagawa `egui` UI spawned only while open. | ~8–15 MB RSS in tray (~6–10 MB & 0% CPU when dormant), 0 GPU memory retained when window closed, clean Wayland/macOS/Windows tray lifecycle, 100% UI parity across all 3 OSes. Widgets are custom Kanagawa-styled rather than SwiftUI/WinUI3/GTK4 controls. | **Selected** (user approved; two-mode process split adopted per builder check to hit true low-power RSS & Wayland reliability) |
| **Option 2: Shared Rust Daemon + 3 Separate Native UIs (SwiftUI / WinUI 3 / GTK4)** | Same Rust background core + 3 platform-specific UI frontends. | Authentic per-OS controls, but 3× UI codebases to build and keep in sync; Windows/Linux UIs cannot be visually checked locally. | Rejected |
| **Option 3: Tauri v2 (Rust Daemon + Destroy-on-Close OS WebView)** | Same Rust daemon + OS WebView reusing `docs/assets/` HTML/JS. | Fast Web parity, but ~70–100 MB RAM while open and feels like a web wrapper rather than a native compiled app. | Rejected |

---

## 5. Detailed Design

### 5.1 Firmware `v1.2.0` — Standard-Mode Hardware OSD Bar (`0xFC 0x0D`)

Add one compact RAM-only vendor command to `firmware/darkproject/terra_nova/keymaps/vial/rawhid_vendor.{h,c}` and `rgb_shaders.c`:

- **Command:** `TN_CMD_SET_OSD_BAR = 0x0D`
- **Request Packet (32 B):**
  - `data[0] = 0xFC` (`TN_RAWHID_VENDOR_PREFIX`)
  - `data[1] = 0x0D` (`TN_CMD_SET_OSD_BAR`)
  - `data[2] = style` (`0 = BAR` smooth percentage fill, `1 = PULSE_BAR` pulsing mute/warning bar, `2 = EDGE_FLASH` outer-column flash, `3 = VU_METER` fast peak bar without fade lag, `0xFF = CLEAR`)
  - `data[3] = row_sel` (`0 = F1–F12` [row 0, cols 1..12], `1 = 1–0` [row 1, cols 1..10], `2 = outer edges` [col 0 + right-edge column `Del/Home/End/PgUp/PgDn`])
  - `data[4] = level` (`0..100` percentage; ignored for `EDGE_FLASH`)
  - `data[5..7] = r, g, b` (`0..255` primary color)
  - `data[8] = dur_100ms` (`1..250` = 0.1 s..25.0 s; `0` clears immediately)
  - `data[9] = flags` (bit 0: `1` = show dim background trough on unfilled bar keys; bit 1: `1` = smooth 250 ms fade-out at tail of duration)
- **Reply Packet:** Echoes `[0xFC, 0x0D, active, style, level, ...]` on success.
- **Safe Mode Protection:** Handled automatically by existing `__wrap_raw_hid_receive` — when `tn_safe_mode` is ON, `0xFC 0x0D` returns `0xFF` and never modifies LED state.
- **SRAM Cost:** Single `static struct` (`16 B`: `bool active; uint8_t style, row_sel, level, r, g, b, flags; uint32_t start_ms, dur_ms;`). Zero EEPROM writes.
- **Rendering Priority in `rgb_shaders_render()`:** Runs right after `1. Transient RawHID host alert overlay` and **before** `_FN` live map, Battery/WPM hold bars, and Safe Mode confirmation pulse — so safety/hardware holds always win visually, while OSD bars render cleanly over **both** Living Seascape (Standard Mode) and built-in VialRGB or Game Mode shaders.
- **Fractional Leading-LED Smoothness:** For `BAR` and `VU_METER` across `N` keys (`10` for `1–0`, `12` for `F1–F12`), compute `scaled = level * N` (`0..100*N`): keys with `(i+1)*100 <= scaled` render at 100% brightness; the partial leading key renders proportionally (`(scaled % 100) * 255 / 100`), giving smooth 1%-resolution volume feedback across 10 keys.
- **Host Parity:** Add `CMD_SET_OSD_BAR = 0x0D`, `build_set_osd_bar_packet()`, `set_osd_bar()`, and CLI `osd` subcommand to `host/terra_nova_ctl.py`, `host/terra_nova_gui.py` (Quick OSD test), and `docs/assets/terranova_hid.js`, plus unit tests in `tests/test_rawhid_protocol.py` and `tests/test_web_modules.mjs`.

---

### 5.2 Two-Mode Single Binary Architecture (`native/`)

One Cargo workspace produces a single native executable (`terra-nova`) that runs in three clean modes:
1. **Default / Tray Daemon Mode (`terra-nova` / `terra-nova --minimized`):**
   - Never initializes `eframe` / `winit` / GPU libraries.
   - Acquires a single-instance lock (if another daemon is already running and `--minimized` was NOT passed, tells the existing daemon to open the UI window and exits immediately).
   - Owns `HidActor` (single dedicated OS thread), `VisualizationArbiter`, OS monitors, game bridges, Local Control REST+SSE API (`127.0.0.1:27182`), and the native OS menu bar / system tray icon.
   - Unless `--minimized` is passed, also spawns `terra-nova --ui` on startup so double-clicking the app opens the Control Center immediately; closing the window kills only the `--ui` child process while the lean daemon stays resident in the tray!
2. **Ephemeral Control Center UI Mode (`terra-nova --ui`):**
   - Pure GPU-accelerated Kanagawa `egui` window communicating with the running daemon over `127.0.0.1:27182` (fetching live status, FFT bars via `GET /api/v1/fft`, config read/write, and triggering `POST /api/v1/dfu/pause` & `/dfu/resume` during native USB WB32 DFU flashing so HID never contends with DFU).
   - Exiting/closing the window frees 100% of GPU/egui RAM back to the OS.
3. **One-Shot CLI / Macro Mode (`terra-nova --send <json-or-cmd>` / `--smoke-test`):**
   - Sends a command directly to the running daemon API (`127.0.0.1:27182`) in <20 ms — ideal for Logitech G HUB "Launch Application" macros, Stream Deck, or shell scripts with zero `curl` dependency!

```text
native/
├── Cargo.toml                         # Workspace: terra-nova-core, terra-nova-app
├── crates/
│   ├── terra-nova-core/               # Zero-UI native library (100% unit-testable headless!)
│   │   ├── build.rs                   # Compiles macOS CoreAudio Process Tap Obj-C/C shim on target_os="macos"
│   │   └── src/
│   │       ├── lib.rs
│   │       ├── protocol.rs            # Exact 32-byte RawHID v3 codec (0x01..0x0D), 81-key layout, presets
│   │       ├── hid_actor.rs           # Single dedicated OS thread owning hidapi::HidDevice + Dormant/Active state machine
│   │       ├── dfu.rs                 # Native WB32 USB DFU engine (vendored rusb/libusb: GET_INFO, ERASE, WRITE_PAGE, READ, RESET)
│   │       ├── manifest.rs            # Release manifest fetcher + SHA-256 verifier + Cortex-M3 binary validator
│   │       ├── config.rs              # Persistent JSON config (~/.config/terra-nova/ or OS app-data dir) + API token
│   │       ├── visualizations/
│   │       │   ├── mod.rs             # Visualization orchestrator & priority arbiter (auto-suspends in Dormant / Safe Mode)
│   │       │   ├── volume_osd.rs      # OS volume/mute change -> 0xFC 0x0D smooth bar / muted pulse
│   │       │   ├── audio_fft.rs       # Native audio FFT (rustfft + macOS Process Tap / WASAPI loopback / PipeWire / cpal)
│   │       │   ├── system_metrics.rs  # Low-overhead CPU / RAM load meter (sysinfo) -> 0x0D F1–F12 bar
│   │       │   ├── media_osd.rs       # OS Now-Playing track-change flash (Windows SMTC, Linux MPRIS2)
│   │       │   └── focus_watcher.rs   # Active-window per-app layer switcher + optional focus flash
│   │       ├── games/
│   │       │   ├── mod.rs             # Game integration coordinator (Game Mode full HUD + optional Standard Mode mirror)
│   │       │   ├── cs2_gsi.rs         # CS2 GSI HTTP listener (:59873) + 1-click Steam cfg auto-installer
│   │       │   ├── dota2_gsi.rs       # Dota 2 GSI HTTP listener (:59874) + 1-click Steam cfg auto-installer
│   │       │   ├── lol_live.rs        # League of Legends Live Client Data poller (127.0.0.1:2999, active only when LoL focused)
│   │       │   └── ghub.rs            # Logitech G HUB Lua generator (ScrollLock) + Launch-App macro recipes
│   │       ├── api_server.rs          # Loopback synchronous HTTP REST + SSE Local Control API (127.0.0.1:27182)
│   │       └── platform/
│   │           ├── mod.rs             # Cross-OS traits (volume, active app, Steam paths, launch-at-login, audio loopback)
│   │           ├── macos.rs           # CoreAudio volume/mute + Process Tap FFI + NSWorkspace active app + LaunchAgent
│   │           ├── macos_tap.m        # Thin macOS 14.2+ AudioHardwareCreateProcessTap Obj-C bridge (compiled via build.rs)
│   │           ├── windows.rs         # IAudioEndpointVolume, WASAPI loopback, Win32 foreground window, SMTC, HKCU Run
│   │           └── linux.rs           # wpctl/pactl volume, PipeWire/PulseAudio monitor, Hyprland/Sway/i3/KDE/X11, MPRIS2, autostart
│   └── terra-nova-app/                # Two-mode single native binary (headless tray daemon + ephemeral --ui child)
│       └── src/
│           ├── main.rs                # Mode router: daemon (tray) | --ui (egui) | --send (CLI macro) | --smoke-test
│           ├── daemon.rs              # Headless daemon supervisor, Dormant/Active lifecycle, child UI spawn/reap
│           ├── tray.rs                # Native OS menu bar / system tray (Open, Dormant/Connected badge, Quick Themes, Audio, Quit)
│           ├── ipc_client.rs          # Lightweight localhost HTTP client used by --ui & --send to talk to daemon
│           ├── theme.rs               # Kanagawa Deep Indigo egui theme + embedded icon
│           └── ui/
│               ├── mod.rs             # Header, Hardware Warning banner, Safe Mode banner, Telemetry Pills, 6-Tab Bar
│               ├── visuals_tab.rs     # 4 Seascape themes, Rain, 7-swatch Custom Theme Editor + JSON, Alerts, App Layers
│               ├── viz_tab.rs         # Standard-Mode Visualizations, live mini FFT spectrum, macOS/Win/Linux audio picker, Launch-at-Login
│               ├── gaming_tab.rs      # Debounce, Game-Mode SOCD, Live CS2 Trainer, CS2/Dota2/LoL 1-click setup, Standard-Mode mirror toggle
│               ├── board_tab.rs       # Interactive 81-key Canvas (_FN Explorer, Switch Health Heatmap, Live Key/NKRO/SOCD Tester)
│               ├── api_tab.rs         # Local REST+SSE API controls, Bearer token, G HUB Lua + Launch-App macro generator, live request log
│               └── flasher_tab.rs     # Native USB WB32 DFU Flasher, Release Version Picker, 128 KB backup, page-verified flash + reset
├── packaging/
│   ├── macos/build_dmg.sh             # Builds TerraNova.app (Info.plist, .icns, ad-hoc codesign), .dmg (w/ /Applications link) & .pkg installer
│   ├── linux/build_linux_pkg.sh       # Builds .deb package (auto-installs 99-terra-nova.rules via postinst) & portable .tar.gz with install.sh
│   └── windows/
│       ├── terra_nova_setup.iss       # Inno Setup Windows GUI installer (Start Menu, optional launch-at-login, clean uninstaller)
│       └── package_windows.ps1        # Builds TerraNova-Setup.exe (via iscc) + portable TerraNova-windows-x64.zip
└── docs/api/openapi.json              # Machine-readable OpenAPI 3.0 spec for Local Control REST + SSE API
```

#### Deep Dormant Disconnected Lifecycle (Anti-Bloatware Core)
- **State machine in `daemon.rs`:** `Dormant` ↔ `Active` (driven directly by `HidActor` connection events):
  - **On entering `Dormant` (no Terra Nova `0x342D` / `0xFF60` present):**
    1. Immediately stops audio capture thread (`CoreAudio Process Tap` / `WASAPI` / `cpal` stream dropped -> 0 DSP, 0 audio hardware hold).
    2. Stops volume monitor, CPU/RAM `sysinfo` monitor, OS media monitor, active-window foreground watcher, and LoL poller -> **0 background polling threads awake**.
    3. Pauses HID status polling; `HidActor` sleeps in a single `4000 ms` `hidapi::HidApi::refresh_devices()` presence loop (**~0.0% CPU**, **~6–10 MB RSS**).
    4. Keeps the Local Control API socket passively listening (zero CPU while idle, returning `200 {"connected":false,"dormant":true}` on `/api/v1/status` and `503 {"error":"keyboard_disconnected","dormant":true}` on hardware writes so external callers and `--ui` get instant feedback without waking any workers).
    5. Updates tray tooltip to `Terra Nova — Dormant (No Keyboard)`.
  - **On entering `Active` (keyboard or 2.4 GHz dongle detected):**
    1. Opens `0xFF60` on the single `HidActor` thread and fetches live status.
    2. Re-applies user's persisted RAM visuals (Custom Seascape palette if active, Auto-Time theme if enabled).
    3. Spins up only the user-enabled monitors (Volume OSD, Audio-Reactive if armed, System Metrics if armed, App-Layer watcher, CS2/Dota2/LoL bridges).
    4. Updates tray tooltip to `Terra Nova — Connected (USB/2.4G · XX%)`.
- **When `--ui` is closed:** Only the headless daemon process remains (~8–15 MB connected, ~6–10 MB dormant).

---

### 5.3 Standard-Mode Visualizations & Priority Arbiter

All host-driven visualizations feed through a single `VisualizationArbiter` in `terra-nova-core` so overlapping events never flicker or fight over LEDs:
1. **Priority 1 (Highest): Volume / Mute OSD (`0x0D`, row `1–0`)** — Triggered immediately when OS output volume or mute changes (0 USB traffic when unchanged):
   - Unmuted volume change: Smooth cyan-to-emerald bar (`0–100%`) across `1–0` for `1.5 s` with dim trough and 250 ms fade-out.
   - Muted: Pulsing crimson bar across `1–0` for `1.5 s`.
2. **Priority 2: Game Events / External API Alerts, Webhooks & Media Flash (`0x03` / `0x05` / `0x0D`)** — Kill-pulse edge flash (emerald 400 ms), Low-HP warning bar, C4 countdown, Windows SMTC / Linux MPRIS2 track-change cyan edge pulse, or custom Local API call (`POST /api/v1/osd` / `/alert`).
3. **Priority 3: Audio-Reactive Engine (user-toggled)** — Native desktop audio capture (**macOS 14.2+ CoreAudio Process Tap**, **Windows WASAPI loopback**, **Linux PipeWire/PulseAudio monitor**, plus `cpal` mic/device fallback) running 256-point `rustfft` with two selectable modes (~16 Hz throttled):
   - *Seascape Wave Ripples (`0x0C`)*: Sub-bass energy + adaptive beat detection + spectral column hint injected into the Living Seascape shader (Standard Mode).
   - *Hardware VU Meter (`0x0D`, style `VU_METER`)*: Live audio level bar across `F1–F12` or `1–0` (works with ANY RGB effect, including built-in VialRGB modes).
   - Live 32-band FFT spectrum is also exposed via `GET /api/v1/fft` when `--ui` is open so the UI renders a real-time mini equalizer canvas.
4. **Priority 4 (Ambient background): System Metrics Bar (`0x0D`, row `F1–F12`, user-toggled)** — Updates once per `1.5 s` with CPU or RAM utilization (`0–100%`, shifting cyan → amber → crimson above 80%), yielding cleanly whenever a higher-priority OSD or game event fires.
5. **Focus / App-Layer & Auto-Time Theme:** Automatically switches `_USER0.._USER5` on foreground app match (with optional subtle edge flash) and optional time-of-day Seascape switching (`Dawn / Sunset / Night`).

All visualizations automatically pause when `SafeMode == ON` or `Dormant` (zero wasted USB traffic) and never touch EEPROM.

---

### 5.4 Game Integrations & Logitech G HUB Bridge

1. **Counter-Strike 2 (CS2) GSI (`127.0.0.1:59873`):**
   - Full Game-Mode Tactical HUD (`0xFC 0x05`: active weapon slot `1–5`, C4 countdown with 5 s defuse-kit vs 10 s threshold, low ammo, HP %, flashbang blind wash, 400 ms kill pulse).
   - **Standard-Mode Mirror (opt-in toggle):** When the keyboard is in Standard Mode and CS2 is running, mirrors critical CS2 events via `0xFC 0x0D` (kill edge-flash, C4 countdown on `F1–F12`, low HP pulse) while keeping SOCD permanently locked OFF.
   - **1-Click Config Installer:** Auto-detects Steam's `csgo/cfg` directory on macOS, Windows (parsing `libraryfolders.vdf`), and Linux, and installs `gamestate_integration_terranova.cfg`.
2. **Dota 2 GSI (`127.0.0.1:59874`):**
   - 1-click installer for `gamestate_integration_terranova.cfg` into Steam's `dota 2 beta/game/dota/cfg/gamestate_integration/`.
   - Drives live HP % bar (`1–0` or `F1–F12`), emerald kill-streak edge flash, gold buyback-ready / low-HP crimson alert, and death/respawn indicator.
3. **League of Legends Live Client Data (`https://127.0.0.1:2999/liveclientdata/allgamedata`):**
   - Zero config file needed; polls ONLY when the League client window is active (handles Riot's self-signed loopback cert strictly on `127.0.0.1:2999`).
   - Maps champion HP % to OSD bar, takedown/multikill events to emerald/gold edge flashes, and low HP (`<= 25%`) to crimson warning pulse.
4. **Logitech G HUB Integration (User Choice: Option A — Zero Extra Permissions):**
   - **Upgraded G HUB Lua Script (`host/ghub_terra_nova_bridge.lua`, 1-click copy/export in the app):** Drives the hardware ScrollLock tactical flag reliably on CS2/game profile activation (works even without the host daemon).
   - **G HUB "Launch Application" Macro Actions:** Ready-to-copy G HUB macro commands invoking `terra-nova --send ...` (e.g., `terra-nova --send theme:synthwave`, `terra-nova --send osd:edge_flash:0,255,140`, `terra-nova --send layer:4`) so any Logitech G-key or profile action can control the Terra Nova instantaneously with zero extra OS permissions or brittle undocumented G HUB hooks.
   - **Automatic Active-Window Profile Sync:** Native OS foreground-window monitoring switches Terra Nova app layers and themes automatically alongside G HUB's own per-game profile switches.
   - **Ecosystem Recipes:** Built-in one-click copy examples for **Stream Deck / Companion**, **OBS Studio**, **Home Assistant**, and **Discord/webhook scripts** calling `127.0.0.1:27182`.

---

### 5.5 Local Control REST + SSE API (`127.0.0.1:27182`)

An embedded lightweight synchronous HTTP REST + Server-Sent Events (SSE) server inside `terra-nova-core` (enabled by default on loopback `127.0.0.1:27182` only — also serves as the internal IPC channel for `--ui` and `--send`):

- **Security:**
  - Strictly bound to `127.0.0.1` (never `0.0.0.0`).
  - Optional Bearer token (`Authorization: Bearer <token>`) auto-generated and toggleable in the API tab (always allowed for local `--ui` via the shared config token).
  - Hardware Safe Mode (`Fn + S`) remains the ultimate hardware enforce gate — even authorized local API writes are blocked by the MCU when Safe Mode is active.
- **Endpoints (`/api/v1`):**
  - `GET /api/v1/info` — App version, dormant/connected state, OS audio capabilities, firmware protocol version.
  - `GET /api/v1/status` — Live keyboard telemetry JSON (battery, mode, SOCD, debounce, theme, WPM, layer, Safe Mode, dormant flag).
  - `GET /api/v1/health` — Switch chatter health report.
  - `GET /api/v1/trainer` — CS2 Movement Trainer session metrics.
  - `GET /api/v1/fft` — Current 32-band audio spectrum + energy/beat telemetry (for UI canvas & external overlays).
  - `GET /api/v1/config` / `POST /api/v1/config` — Read/update daemon visualization, game bridge, and launch-at-login settings.
  - `POST /api/v1/theme` — `{"theme": "sunset" | "night" | "dawn" | "custom" | "auto"}`
  - `POST /api/v1/custom-theme` — `{"apply_now": true, "palette": {"sun": [r,g,b], ...}}`
  - `POST /api/v1/alert` — `{"r": 0, "g": 220, "b": 255, "duration_ms": 1500}`
  - `POST /api/v1/osd` — `{"style": "bar" | "pulse" | "edge_flash" | "vu", "row": "numbers" | "fn" | "edges", "level": 65, "rgb": [56, 189, 248], "duration_ms": 1500, "trough": true, "fade": true}`
  - `POST /api/v1/audio-pulse` — `{"energy": 180, "beat": true, "col": 5}`
  - `POST /api/v1/tactical` — Full CS2 tactical HUD payload (`active`, `slot`, `c4`, `hp_pct`, `ammo_low`, `flash_lvl`, `defuse_kit`, `kill_pulse`).
  - `POST /api/v1/flags` — Runtime flags (`socd_ad`, `socd_ws`, `debounce_mode`, `debounce_ms`, `trainer_strict`, `rain`).
  - `POST /api/v1/layer` — `{"layer": 4}` or `{"layer": null}` to clear.
  - `POST /api/v1/clear` — Clears active alert, OSD bar, and tactical HUD.
  - `POST /api/v1/dfu/pause` / `POST /api/v1/dfu/resume` — Releases/re-acquires RawHID cleanly around native USB WB32 DFU flashing.
  - `GET /api/v1/events` — Server-Sent Events (SSE) live push stream of status, dormant/wake, and visualization events.
- **Documentation:** Ship `docs/api/openapi.json` (OpenAPI 3.0) and a quick-reference section in `README.md`.

---

### 5.6 Native WB32 DFU Flasher (`rusb` Vendored)

- Implements the verified Westberry WB32FQ95 Bulk EP1 OUT/IN wire protocol directly in Rust (`native/crates/terra-nova-core/src/dfu.rs`):
  - Coordinates with the daemon via `POST /api/v1/dfu/pause` before opening `0x342D:0xDFA0` via vendored `rusb` (`libusb-1.0` statically compiled in).
  - Calls `CMD_GET_INFO (0x01)` and enforces `(chip_id & 0x3FFF) == 0x2980`.
  - Strictly enforces address bounds `0x08000000..0x08020000` (hard-rejecting Option Bytes `0x1FFFF800` and INFO4/5/6).
  - Supports **128 KB flash backup** (`CMD_READ 0x72`), **Release Version Picker** (fetching `manifest.json` from GitHub Pages with strict SHA-256 verification and offline local `.bin` loading), **Cortex-M3 MSP/Thumb Reset validation**, **per-page erase/write/readback verify**, and **separate `CMD_RESET (0x83)`**, then calls `POST /api/v1/dfu/resume`.
  - Displays the same strict hardware compatibility warning banner and confirmation checkbox before enabling the Flash button.

---

### 5.7 Cross-OS Installers, Packaging & CI Pipeline

- **Local macOS build & test (right on this machine):**
  - `cargo test --workspace` (unit tests for RawHID codec `0x01..0x0D`, DFU protocol & Option Bytes guard with mock transport, Visualization arbiter, Dormant/Active state transitions, CS2/Dota2/LoL payload parsers, Local Control REST+SSE API, 81-key layout).
  - `native/packaging/macos/build_dmg.sh` builds release binary -> `TerraNova.app` bundle (`Info.plist`, custom Kanagawa `.icns`, ad-hoc `codesign -s -`) -> **drag-to-Applications `.dmg`** (`hdiutil` with `/Applications` symlink) **AND** native **`TerraNova-v1.2.0-macos-arm64.pkg`** installer (`pkgbuild` + `productbuild`, installs `/Applications/TerraNova.app`).
  - Live smoke tests (`--smoke-test` daemon + `--ui --smoke-test`) + live hardware verification against connected Terra Nova (`0xFF60` status, `0x0D` volume OSD bar, `0x0B` custom theme, `0x0C` audio pulse, Local API `GET /api/v1/status` & `POST /api/v1/osd`, and Dormant mode memory/CPU measurement).
- **GitHub Actions CI (`.github/workflows/build-native.yml`):**
  - **macOS (`macos-14`):** Builds & tests `arm64`, produces `TerraNova-macos-arm64.dmg` + `TerraNova-macos-arm64.pkg` installer.
  - **Windows (`windows-latest`):** Builds & tests `x86_64`, runs Inno Setup (`iscc`) on `terra_nova_setup.iss` to produce **`TerraNova-windows-x64-Setup.exe`** (Start Menu shortcut, optional auto-start `--minimized`, clean Windows Add/Remove Programs uninstaller) + portable `TerraNova-windows-x64.zip`.
  - **Linux (`ubuntu-22.04`):** Builds & tests `x86_64`, builds **`terra-nova_amd64.deb`** (installs `/usr/bin/terra-nova`, desktop launcher, icon, and automatically installs & reloads `/etc/udev/rules.d/99-terra-nova.rules` in `postinst`) + portable **`TerraNova-linux-x64.tar.gz`** containing `install.sh` / `uninstall.sh` for Arch/Fedora/any distro.
  - Generates `SHA256SUMS.txt` across all installers and attaches them automatically to tagged GitHub Releases (`v*`).

---

## 6. Decisions Made by Engineering (For Review)

- **Two-mode single binary (Headless Tray Daemon + Ephemeral `--ui` Child Process):** Chosen over a single-process hidden `eframe` window so closing the settings window drops GPU/font memory completely (**~8–15 MB RSS connected, ~6–10 MB RSS & ~0.0% CPU dormant**) and avoids Linux Wayland hide-to-tray issues.
- **REST + SSE (`GET /api/v1/events`) instead of WebSocket:** Gives real-time event streaming to OBS/Stream Deck/scripts/UI on a minimal synchronous HTTP server (`tiny_http`) without pulling in an async WebSocket stack, keeping binary size and idle RAM lean.
- **OS Notification & Media Scope:** Notification flashes are webhook/Local-API driven across all OSes (since unpackaged Windows `.exe` cannot use MSIX-only `UserNotificationListener` and macOS has no public notification snooping API); OS "Now Playing" track-change flashes run natively on Windows (SMTC) and Linux (MPRIS2) while macOS uses Local API/media-key triggers (since Apple locked `MediaRemote` on macOS 15.4+).

---

## 7. What's Left to the Builder

- Exact Rust crate versions (must compile cleanly on Rust 1.99+ across macOS/Windows/Linux with GPL-2.0-compatible licenses).
- Exact `egui` widget spacing, icon pixel drawing, and FFT smoothing/beat threshold tuning.
- Linux `wpctl`/`pactl` vs `libpulse` selection (preferring zero fragile distro `.so` version coupling for AppImage portability).
- Exact macOS `NSStatusItem` / `tray-icon` runloop integration inside the headless daemon process.
