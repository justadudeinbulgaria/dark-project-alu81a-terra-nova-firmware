# Terra Nova Native OS Apps, Standard-Mode Visualizations, Control API & Installers Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Deliver `v1.2.0` firmware Standard-Mode Hardware OSD Bars (`0xFC 0x0D`), a two-mode native Rust desktop app (`terra-nova`: ultra-lean headless tray daemon with Deep Dormant disconnected mode + ephemeral GPU `egui` Control Center UI + `--send` macro CLI), native OS visualizations (Volume/Mute OSD, macOS CoreAudio Process Taps / Windows WASAPI / Linux PipeWire audio FFT, CPU/RAM meters, Windows SMTC / Linux MPRIS2 media flashes), CS2/Dota 2/LoL/G HUB integrations, a loopback REST+SSE Control API (`127.0.0.1:27182`), native installers for macOS (`.dmg` + `.pkg`), Windows (`Setup.exe` + `.zip`), and Linux (`.deb` + `.tar.gz`), and full Python/Web protocol parity.

**Architecture:** One Cargo workspace under `native/` builds `terra-nova-core` (zero-UI native library with vendored `hidapi`, vendored `rusb` WB32 DFU, OS-native audio/volume/window/media backends, visualization arbiter, game bridges, and synchronous `tiny_http` REST+SSE API) and `terra-nova-app` (two-mode single binary: headless tray daemon that loads zero GPU libs and sleeps at ~6–10 MB RSS / ~0% CPU when disconnected, spawning `terra-nova --ui` on demand and reclaiming 100% of GPU memory on window close). Firmware gains a 16-byte RAM-only `0xFC 0x0D` OSD bar rendered inside `rgb_shaders.c` across both Standard and Game Modes while respecting Hardware Safe Mode (`Fn + S`) and keeping SOCD permanently disabled in Standard Mode.

**Tech Stack:** C11 (QMK/Vial ChibiOS WB32FQ95), Rust 1.99 (`hidapi`, `rusb` vendored, `cpal`, `rustfft`, `tiny_http`, `eframe`/`egui`, `tray-icon`, `sysinfo`, `serde`, `sha2`), Objective-C (`CoreAudio` Process Taps `AudioHardwareCreateProcessTap` on macOS 14.2+), Python 3.9+ / PySide6 / pytest, Node.js ES modules, Inno Setup / `pkgbuild` / `hdiutil` / `dpkg-deb`, GitHub Actions.

**Spec:** `docs/superpowers/specs/2026-12-05-terra-nova-native-design.md`

## Global Constraints

- **Target Hardware (Exclusive):** Dark Project ALU81A Terra Nova — V1 (ANSI 81-key, 6×15, WB32FQ95, USB `0x342D:0xE40B`, RawHID `0xFF60`, ROM DFU `0x342D:0xDFA0`, Chip ID mask `0x2980`).
- **Firmware Safety & Memory:** Static SRAM growth `< 32 B` (currently `5,260 B` free below `0x20007000`); flash growth `< 1.5 KB` (ceiling `131,072 B`); zero hot-path EEPROM writes; zero Option Bytes (`0x1FFFF800`) or INFO4/5/6 access; `tools/safety_audit.py` must pass on both `firmware/darkproject/terra_nova` and `firmware/westberry/wireless`; 0 IRQ diffs vs `backups/stock_backup.bin`.
- **Single-Threaded HID:** 100% of `hidapi` open/read/write/close calls happen on a single dedicated OS thread (`HidActor`).
- **Security Invariants:** Hardware Safe Mode (`Fn + S`) blocks `0xFC 0x0D` and all USB writes; SOCD stays permanently disabled in Standard Mode even when Standard-Mode game mirroring is enabled; Local API binds strictly to `127.0.0.1` (never `0.0.0.0`).
- **Keep Existing Apps Intact:** `host/terra_nova_gui.py`, `host/terra_nova_ctl.py`, and `docs/` GitHub Pages Web App remain intact and gain `0xFC 0x0D` parity.
- **License Compatibility:** GPL-2.0-or-later project; all Rust crates must use GPL-2.0-compatible licenses (MIT / Apache-2.0 / BSD / Zlib / LGPL-2.1).

## Review Focus

1. **Disconnect / Dormant transition under active load:** Disconnecting USB/2.4 GHz while Audio FFT, Volume OSD, and CPU metrics are running must immediately drop active streams/workers, enter `Dormant`, return `503 {"dormant":true}` on API writes without blocking, and restore configured RAM visuals on reconnect. (Pinned in Task 2 & Task 4 tests.)
2. **Safe Mode active while host visualizations/API fire:** `0xFC 0x0D` must be rejected by `__wrap_raw_hid_receive`, and the visualization arbiter must suppress ambient traffic while `safe_mode == true`. (Pinned in Task 1 & Task 4 tests.)
3. **Concurrent visualization priority preemption:** A Volume/Mute OSD (`P1`) or Game/API flash (`P2`) arriving while Audio VU (`P3`) or CPU bar (`P4`) is active must win immediately and block lower-priority overwrites until its hold expires. (Pinned in Task 4 tests.)
4. **DFU handoff from `--ui` while daemon owns `0xFF60`:** `POST /api/v1/dfu/pause` must release the HID device and pause reconnect polling before `rusb` opens `0x342D:0xDFA0`, and `/dfu/resume` must restore normal operation even if flashing aborts. (Pinned in Task 3 & Task 5 tests.)
5. **Hostile / malformed Local API, GSI, and DFU inputs:** Invalid RGB/level values, oversized HTTP payloads, unauthorized requests when Bearer token is enabled, and unsafe DFU flash addresses (`0x1FFFF800`) must return clean errors without panicking or writing invalid state. (Pinned in Task 3 & Task 5 tests.)

---

### Task 1: Firmware `v1.2.0` Hardware OSD Bar (`0xFC 0x0D`) + Python & Web Protocol Parity

**Files:**
- Modify: `firmware/darkproject/terra_nova/keymaps/vial/rawhid_vendor.h`
- Modify: `firmware/darkproject/terra_nova/keymaps/vial/rawhid_vendor.c`
- Modify: `firmware/darkproject/terra_nova/keymaps/vial/rgb_shaders.c`
- Create: `tests/test_osd_bar.c`
- Modify: `scripts/build_firmware.sh`
- Modify: `host/terra_nova_ctl.py`
- Modify: `host/terra_nova_gui.py`
- Modify: `docs/assets/terranova_hid.js`
- Modify: `tests/test_rawhid_protocol.py`
- Modify: `tests/test_web_modules.mjs`

**Interfaces:**
- Produces (Firmware C):
  - `TN_CMD_SET_OSD_BAR = 0x0D` in `enum tn_rawhid_cmd`
  - `typedef struct { bool active; uint8_t style; uint8_t row_sel; uint8_t level; uint8_t r; uint8_t g; uint8_t b; uint8_t flags; uint32_t elapsed_ms; uint32_t dur_ms; } rawhid_osd_t;`
  - `rawhid_osd_t rawhid_get_osd_state(void);` and `void rawhid_clear_osd(void);`
  - Pure math helper `static inline uint8_t tn_osd_segment_scale(uint8_t idx, uint8_t count, uint8_t level)` in `rawhid_vendor.h` (directly unit-tested in `tests/test_osd_bar.c`)
- Produces (Python / JS):
  - `CMD_SET_OSD_BAR = 0x0D`, `build_set_osd_bar_packet(style, row_sel, level, r, g, b, dur_100ms, trough=True, fade=True)`, `TerraNovaHID.set_osd_bar(...)`, CLI `osd` subcommand
  - `CMD_SET_OSD_BAR = 0x0D`, `buildSetOsdBarPacket(...)`, `TerraNovaWebHid.setOsdBar(...)`

- [ ] **Step 1: Write failing C, Python, and JS unit tests for `0xFC 0x0D` OSD Bar**
  - Create `tests/test_osd_bar.c` asserting `tn_osd_segment_scale(idx, 10, level)`: `level=0` -> all `0`; `level=50` -> keys `0..4 == 255`, `5..9 == 0`; `level=55` -> key `5 == 127` (fractional leading LED); `level=100` -> all `255`; clamping `level > 100` to `100`.
  - Add `test_osd_bar_packet_encoding()` to `tests/test_rawhid_protocol.py` asserting `[0xFC, 0x0D, 0, 1, 65, 56, 189, 248, 15, 0x03]` and clear packet `[0xFC, 0x0D, 0xFF, ...]`.
  - Add `buildSetOsdBarPacket` assertions in `tests/test_web_modules.mjs`.

- [ ] **Step 2: Run tests to verify failure**
  - Run: `cc -std=c11 -I firmware/darkproject/terra_nova/keymaps/vial tests/test_osd_bar.c -o .build_tests/tn_test_osd` (Expected: FAIL missing `tn_osd_segment_scale`).
  - Run: `.venv/bin/python -m pytest -q tests/test_rawhid_protocol.py` (Expected: FAIL missing `build_set_osd_bar_packet`).

- [ ] **Step 3: Implement firmware `TN_CMD_SET_OSD_BAR = 0x0D` and `rgb_shaders.c` overlay**
  - In `rawhid_vendor.h`: add `TN_CMD_SET_OSD_BAR = 0x0D`, style/row/flag constants (`TN_OSD_STYLE_BAR=0`, `PULSE=1`, `EDGE_FLASH=2`, `VU=3`, `CLEAR=0xFF`; `TN_OSD_ROW_FN=0`, `NUMBERS=1`, `EDGES=2`; `TN_OSD_FLAG_TROUGH=0x01`, `TN_OSD_FLAG_FADE=0x02`), `rawhid_osd_t`, and `tn_osd_segment_scale()`.
  - In `rawhid_vendor.c`: add 16-byte static OSD state struct (no dynamic allocation, zero EEPROM), handle `TN_CMD_SET_OSD_BAR` (clearing on `style == 0xFF || dur_100ms == 0`, clamping `level <= 100`, `dur_100ms <= 250`, echoing `[0xFC, 0x0D, active, style, level]`), and implement `rawhid_get_osd_state()` / `rawhid_clear_osd()`.
  - In `rgb_shaders.c`: render OSD bar right after `1. Transient RawHID host alert overlay` (supporting `BAR` fractional fill + optional dim trough + 250 ms tail fade-out, `PULSE` breathing bar, `EDGE_FLASH` col 0 + right edge fade, `VU` zero-lag bar; respecting battery/eco scaling; overridden by `_FN` hold, Battery/WPM holds, and Safe Mode pulse).
  - Add `tests/test_osd_bar.c` execution to `scripts/build_firmware.sh`.

- [ ] **Step 4: Add Python & Web `0xFC 0x0D` parity**
  - Add `CMD_SET_OSD_BAR`, `build_set_osd_bar_packet()`, `TerraNovaHID.set_osd_bar()`, and `osd` CLI subcommand to `host/terra_nova_ctl.py`; add quick OSD test button to `host/terra_nova_gui.py`.
  - Add `CMD_SET_OSD_BAR`, `buildSetOsdBarPacket()`, and `setOsdBar()` to `docs/assets/terranova_hid.js`.

- [ ] **Step 5: Compile firmware, verify SRAM/IRQ/SafeMode disassembly, and run all C/Python/JS tests + `safety_audit.py`**
  - Run: `./scripts/build_firmware.sh`
  - Verify: exit 0, flash `< 72,000 B`, `.heap` free SRAM `>= 5,220 B`, 0 IRQ diffs vs `backups/stock_backup.bin`, `__wrap_raw_hid_receive` still rejects `0xFC 0x0D` when `tn_safe_mode != 0`, both `safety_audit.py` runs PASS, all 7 C tests + pytest + node tests PASS.

- [ ] **Step 6: Commit Task 1**
  - Commit firmware `v1.2.0` OSD bar, unit tests, and Python/Web parity (do not overwrite `docs/firmware/releases/v1.1.0` — stage `v1.2.0` cleanly at release time in Task 7).

---

### Task 2: Rust Workspace (`native/`), RawHID v3 Protocol, Config & Single-Threaded `HidActor` with Deep Dormant Standby

**Files:**
- Create: `native/Cargo.toml`
- Create: `native/crates/terra-nova-core/Cargo.toml`
- Create: `native/crates/terra-nova-core/src/lib.rs`
- Create: `native/crates/terra-nova-core/src/protocol.rs`
- Create: `native/crates/terra-nova-core/src/config.rs`
- Create: `native/crates/terra-nova-core/src/hid_actor.rs`

**Interfaces:**
- Produces (`terra_nova_core::protocol`):
  - Constants: `VENDOR_ID = 0x342D`, `DFU_PID = 0xDFA0`, `RAWHID_USAGE_PAGE = 0xFF60`, `REPORT_SIZE = 32`, `VENDOR_PREFIX = 0xFC`, `CMD_*` (`0x01..0x0D`)
  - Structs (`Serialize, Deserialize, Clone, Debug, PartialEq`): `KeyboardStatus`, `TrainerStats`, `SwitchHealthReport`, `CustomThemePalette`, `OsdBarRequest`, `TacticalState`, `RuntimeFlagsPatch`, `KeyDef`
  - `pub const TERRA_NOVA_81_LAYOUT: [KeyDef; 81]` and `pub fn fn_shortcut_info(row: u8, col: u8) -> Option<(&'static str, &'static str)>`
  - `pub fn custom_theme_presets() -> &'static [(&'static str, CustomThemePalette)]`
  - Packet builders `build_get_status()`, `build_set_theme(u8)`, `build_set_custom_theme(&CustomThemePalette, bool)`, `build_set_alert(u8,u8,u8,u8)`, `build_set_osd_bar(&OsdBarRequest)`, `build_audio_pulse(u8, bool, u8)`, `build_set_tactical(&TacticalState)`, `build_set_runtime_flags(&RuntimeFlagsPatch)`, `build_set_app_layer(Option<u8>)`
  - Parsers `parse_status_reply(&[u8]) -> Option<KeyboardStatus>`, `parse_trainer_stats_reply(&[u8]) -> Option<TrainerStats>`, `parse_health_reply(&[u8]) -> Option<SwitchHealthReport>`
- Produces (`terra_nova_core::config`):
  - `AppConfig` (JSON load/save in OS config dir, auto-generated 32-hex API token, visualization toggles, audio mode/device/sensitivity, game bridge toggles, per-app layer rules, saved custom palette, launch-at-login flag)
- Produces (`terra_nova_core::hid_actor`):
  - `pub enum ConnectionState { Dormant, Active, DfuPaused }`
  - `pub struct HidHandle` (thread-safe channel handle): `connection_state() -> ConnectionState`, `latest_status() -> Option<KeyboardStatus>`, `send_command(HidCommand) -> Result<HidResponse, HidError>`, `pause_for_dfu() -> Result<(), HidError>`, `resume_from_dfu()`, `set_ui_active(bool)`, `shutdown()`
  - `pub trait HidTransport: Send`: abstraction allowing deterministic mock unit tests of `Dormant` ↔ `Active` ↔ `DfuPaused` transitions without real USB hardware

- [ ] **Step 1: Scaffold Cargo workspace and write unit tests in `protocol.rs`, `config.rs`, and `hid_actor.rs`**
  - Tests in `protocol.rs`: byte-exact match against Python/JS packets for all `0x01..0x0D` commands, v3 status decode (battery, Safe Mode, WPM, rain, strict, SOCD modes), 81 unique `[r,c]` keys in `TERRA_NOVA_81_LAYOUT`, preset round-trip JSON compatibility with Python/Web `{ "sun": [r,g,b], ... }`.
  - Tests in `config.rs`: default config creation, temp-dir save/reload round-trip, bearer token auto-generation.
  - Tests in `hid_actor.rs` (using mock `HidTransport`): starts `Dormant` when no device present -> detects device and transitions to `Active` firing state-change callback -> loses device mid-write and transitions back to `Dormant` cleanly -> `pause_for_dfu()` closes device and rejects writes with `DfuPaused` until `resume_from_dfu()`.

- [ ] **Step 2: Implement `protocol.rs`, `config.rs`, and `hid_actor.rs`**
  - Configure `hidapi` with `default-features = false, features = ["macos-shared-device"]` on macOS (or vendored C source cleanly across macOS/Windows/Linux) so zero external `.dylib`/`.dll`/`.so` is needed.
  - Ensure `HidActor` runs strictly on ONE spawned OS thread, sleeps `4000 ms` between presence scans when `Dormant`, `2000 ms` when `Active` + headless tray, `500 ms` when `Active` + `--ui` open, and drops the device handle immediately on `Dormant` or `DfuPaused`.

- [ ] **Step 3: Run `cargo test -p terra-nova-core`**
  - Run: `cargo test --manifest-path native/Cargo.toml -p terra-nova-core`
  - Expected: All protocol, config, and Dormant/Active/DFU-pause actor tests PASS.

- [ ] **Step 4: Commit Task 2**

---

### Task 3: Native USB WB32 DFU Flasher (`rusb` Vendored) & Release Manifest Verifier

**Files:**
- Create: `native/crates/terra-nova-core/src/dfu.rs`
- Create: `native/crates/terra-nova-core/src/manifest.rs`
- Modify: `native/crates/terra-nova-core/src/lib.rs`

**Interfaces:**
- Consumes: `protocol::DFU_PID`, `protocol::VENDOR_ID`
- Produces (`terra_nova_core::dfu`):
  - `pub const WB32_FLASH_BASE: u32 = 0x0800_0000; pub const WB32_FLASH_MAX_END: u32 = 0x0802_0000; pub const FLASH_PAGE_SIZE: usize = 256;`
  - `pub struct Wb32ChipInfo { pub bootloader_version: String, pub chip_id: u32, pub flash_size: u32, pub sram_size: u32, pub wb32_match: bool }`
  - `pub fn assert_safe_flash_range(addr: u32, len: usize) -> Result<(), DfuError>`
  - `pub trait DfuBulkTransport` (real `RusbDfuTransport` using `rusb` with `features = ["vendored"]` + mock transport in unit tests)
  - `pub struct Wb32Dfu<T: DfuBulkTransport>`: `get_chip_info()`, `read_flash(addr, len, on_progress)`, `flash_and_verify(image, on_progress, on_log)` (erase -> 256 B page write -> per-page readback byte-compare -> separate `reset_device(1000)`), `reset_device(delay_ms)`
- Produces (`terra_nova_core::manifest`):
  - `pub struct FirmwareValidation { pub valid: bool, pub size_bytes: usize, pub msp: u32, pub reset_handler: u32, pub sha256: String, pub message: String }`
  - `pub fn validate_wb32_binary(bytes: &[u8]) -> FirmwareValidation`
  - `pub struct ReleaseManifest` / `pub struct ReleaseEntry`, `fetch_release_manifest(url) -> Result<ReleaseManifest, String>`, `download_and_verify_release(base_url, entry) -> Result<Vec<u8>, String>`

- [ ] **Step 1: Write failing unit tests in `dfu.rs` and `manifest.rs`**
  - Reject Option Bytes (`0x1FFFF800`), INFO4 (`0x1FFFF400`), below flash, past `0x08020000`, unaligned page address.
  - Parse `0x3A50E980` (`wb32_match == true`) and reject unknown Chip ID `0x12345678`.
  - End-to-end mock `DfuBulkTransport` flash + non-256-multiple tail merge + per-page readback verify + separate `CMD_RESET` assertion + corrupted readback detection test.
  - Validate real `prebuilt/darkproject_terra_nova_vial.bin`, reject bad MSP/even reset/undersized/oversized binaries, and verify SHA-256 mismatch rejection in `manifest.rs`.

- [ ] **Step 2: Implement `dfu.rs` and `manifest.rs`**
  - Implement exact Westberry WB32 wire commands (`0x01 GET_INFO`, `0x5E ERASE`, `0x6A WRITE_PAGE`, `0x72 READ`, `0x83 RESET`, ZLP on `cmd.len() % max_packet_out == 0`).
  - Use `ureq` (sync, rustls/native-tls, tiny footprint) for fetching `manifest.json` and verifying release `.bin` SHA-256 against `sha2::Sha256`.

- [ ] **Step 3: Run `cargo test -p terra-nova-core`**
  - Expected: All DFU & manifest tests PASS.

- [ ] **Step 4: Commit Task 3**

---

### Task 4: Cross-OS Platform Backends (macOS CoreAudio Process Taps / Windows WASAPI+SMTC / Linux PipeWire+MPRIS2) & Standard-Mode Visualization Arbiter

**Files:**
- Create: `native/crates/terra-nova-core/build.rs`
- Create: `native/crates/terra-nova-core/src/platform/mod.rs`
- Create: `native/crates/terra-nova-core/src/platform/macos.rs`
- Create: `native/crates/terra-nova-core/src/platform/macos_tap.m`
- Create: `native/crates/terra-nova-core/src/platform/windows.rs`
- Create: `native/crates/terra-nova-core/src/platform/linux.rs`
- Create: `native/crates/terra-nova-core/src/visualizations/mod.rs`
- Create: `native/crates/terra-nova-core/src/visualizations/volume_osd.rs`
- Create: `native/crates/terra-nova-core/src/visualizations/audio_fft.rs`
- Create: `native/crates/terra-nova-core/src/visualizations/system_metrics.rs`
- Create: `native/crates/terra-nova-core/src/visualizations/media_osd.rs`
- Create: `native/crates/terra-nova-core/src/visualizations/focus_watcher.rs`

**Interfaces:**
- Consumes: `HidHandle`, `AppConfig`, `protocol::{OsdBarRequest, ...}`
- Produces (`terra_nova_core::platform`):
  - `pub struct VolumeState { pub pct: u8, pub muted: bool }`
  - `pub struct AudioSourceInfo { pub id: String, pub name: String, pub is_loopback: bool }`
  - `pub fn get_system_volume() -> Option<VolumeState>`
  - `pub fn get_foreground_app() -> Option<String>`
  - `pub fn list_audio_sources() -> Vec<AudioSourceInfo>`
  - `pub fn detect_steam_roots() -> Vec<PathBuf>`
  - `pub fn set_launch_at_login(enabled: bool, exe_path: &Path) -> Result<(), String>` and `pub fn is_launch_at_login_enabled() -> bool`
  - `pub fn os_media_session_title() -> Option<String>` (Windows SMTC, Linux MPRIS2; `None` on macOS)
  - `pub fn start_system_audio_capture(source_id: &str, on_samples: Box<dyn FnMut(&[f32], u32) + Send>) -> Result<AudioCaptureGuard, String>` (macOS 14.2+ CoreAudio Process Tap via `macos_tap.m` when `source_id == "system_loopback"`, Windows WASAPI loopback via `cpal`, Linux PipeWire/PulseAudio monitor via `cpal`, plus any selected `cpal` input device fallback)
- Produces (`terra_nova_core::visualizations`):
  - `pub enum VizPriority { Volume = 1, Event = 2, Audio = 3, Ambient = 4 }`
  - `pub struct FftSnapshot { pub active: bool, pub source: String, pub energy: u8, pub beat: bool, pub col_hint: u8, pub bands: [u8; 32], pub hz: u8, pub status_note: String }`
  - `pub struct VisualizationEngine`: `new(hid, config)`, `set_dormant(bool)` (tears down ALL capture streams & polling loops immediately when `true`!), `apply_config(AppConfig)`, `submit_osd(VizPriority, OsdBarRequest, hold_ms)`, `fft_snapshot() -> FftSnapshot`, `shutdown()`

- [ ] **Step 1: Write failing unit tests for `VisualizationArbiter` priority, Safe Mode suppression, Dormant teardown, and FFT beat math**
  - Test `P1 Volume` preempts `P4 CPU` and blocks `P3 Audio VU` until Volume hold expires.
  - Test `safe_mode == true` suppresses all outbound OSD/Audio packets.
  - Test `set_dormant(true)` drops active audio/metrics/volume state cleanly and restores on `set_dormant(false)`.
  - Test 256-point `rustfft` sine wave at 120 Hz produces strong sub-bass energy and beat trigger; silence produces `0`.

- [ ] **Step 2: Implement OS platform modules & macOS CoreAudio Process Tap (`macos_tap.m` + `build.rs`)**
  - `macos_tap.m`: compiles with `-fobjc-arc` linking `CoreAudio`, `AudioToolbox`, `Foundation`; uses `@available(macOS 14.2, *)` runtime check with `CATapDescription` + `AudioHardwareCreateProcessTap` + aggregate device IOProc pushing interleaved mono float PCM to Rust callback, with clean teardown (`AudioDeviceStop`, `AudioHardwareDestroyAggregateDevice`, `AudioHardwareDestroyProcessTap`) on drop so macOS releases the audio indicator immediately when stopped or dormant!
  - `macos.rs`: CoreAudio `kAudioHardwarePropertyDefaultOutputDevice` + `kAudioHardwareServiceDeviceProperty_VirtualMainVolume` + `kAudioDevicePropertyMute` (zero subprocesses! instant, ~0% CPU!), `NSWorkspace` / fallback active app, Steam path, `~/Library/LaunchAgents/io.terranova.daemon.plist`.
  - `windows.rs`: `windows` crate (`IAudioEndpointVolume` for volume/mute, `GetForegroundWindow` + process name, WASAPI loopback audio via `cpal`, `GlobalSystemMediaTransportControlsSessionManager` media title, `libraryfolders.vdf` Steam roots, `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`).
  - `linux.rs`: `wpctl`/`pactl` volume/mute, `cpal` monitor/input audio, Hyprland/Sway/i3/KDE/X11 active app, `playerctl`/D-Bus MPRIS2 media title, `~/.config/autostart/terra-nova.desktop`, `/etc/udev/rules.d/99-terra-nova.rules` check.

- [ ] **Step 3: Implement `VisualizationEngine` & workers (`volume_osd`, `audio_fft`, `system_metrics`, `media_osd`, `focus_watcher`)**
  - Ensure workers are only spawned when `connected && !dormant` AND their respective feature toggle is enabled, and every worker exits cleanly within `< 100 ms` on `set_dormant(true)` or `shutdown()`.

- [ ] **Step 4: Run `cargo test --manifest-path native/Cargo.toml -p terra-nova-core` (including live macOS `get_system_volume()` check)**
  - Expected: All visualization, FFT, arbiter, and platform tests PASS; `macos_tap.m` compiles cleanly with zero warnings.

- [ ] **Step 5: Commit Task 4**

---

### Task 5: Multi-Game Bridges (CS2 GSI, Dota 2 GSI, LoL Live Client Data), Logitech G HUB Bridge & Local REST+SSE Control API (`127.0.0.1:27182`)

**Files:**
- Create: `native/crates/terra-nova-core/src/games/mod.rs`
- Create: `native/crates/terra-nova-core/src/games/cs2_gsi.rs`
- Create: `native/crates/terra-nova-core/src/games/dota2_gsi.rs`
- Create: `native/crates/terra-nova-core/src/games/lol_live.rs`
- Create: `native/crates/terra-nova-core/src/games/ghub.rs`
- Create: `native/crates/terra-nova-core/src/api_server.rs`
- Create: `host/ghub_terra_nova_bridge.lua`
- Create: `docs/api/openapi.json`

**Interfaces:**
- Consumes: `HidHandle`, `VisualizationEngine`, `AppConfig`, `platform::detect_steam_roots`
- Produces (`terra_nova_core::games`):
  - `pub struct GameBridgeManager`: `new(hid, viz, config)`, `set_dormant(bool)`, `on_foreground_app(Option<&str>)`, `install_cs2_cfg() -> Result<PathBuf, String>`, `install_dota2_cfg() -> Result<PathBuf, String>`, `ghub_lua_script() -> &'static str`, `ghub_macro_recipes(exe_path: &str) -> Vec<(String, String)>`, `shutdown()`
  - Pure payload parsers (`parse_cs2_payload`, `parse_dota2_payload`, `parse_lol_payload`) for deterministic unit testing
- Produces (`terra_nova_core::api_server`):
  - `pub struct LocalApiServer`: binds `127.0.0.1:<port>` (default `27182`, `0` for ephemeral test port), exposes all `/api/v1/*` REST routes + `GET /api/v1/events` SSE stream + request ring log (`recent_requests()`) for the UI API tab, enforces optional Bearer token & `64 KiB` max body size, returns `503 {"error":"keyboard_disconnected","dormant":true}` when `Dormant`

- [ ] **Step 1: Write failing unit tests for CS2/Dota2/LoL payload parsers and Local API endpoints**
  - CS2 parser tests: bomb planted countdown (with/without defuse kit), low ammo, flashbang, kill increment pulse, Standard-Mode mirror emits `OsdBarRequest` (`EDGE_FLASH` / `BAR`) without ever touching SOCD.
  - Dota 2 parser tests: HP %, kill increment flash, buyback ready / low HP alert.
  - LoL parser tests: active player HP %, kill event increment flash, low HP alert.
  - Local API tests (real ephemeral `127.0.0.1:0` server + mock `HidHandle`):
    - `GET /api/v1/info` and `GET /api/v1/status` return valid JSON.
    - `POST /api/v1/osd`, `/theme`, `/custom-theme`, `/alert`, `/flags`, `/layer`, `/clear` dispatch expected `HidCommand`.
    - When `require_auth == true`: missing/wrong `Authorization: Bearer` returns `401`; valid token returns `200`.
    - Oversized body (`> 64 KiB`) returns `413`; malformed JSON returns `400`.
    - When `Dormant`: `GET /api/v1/status` returns `200 {"connected":false,"dormant":true}`; `POST /api/v1/osd` returns `503 {"dormant":true}`.
    - `POST /api/v1/dfu/pause` & `/dfu/resume` toggle `HidHandle` cleanly.

- [ ] **Step 2: Implement `games/*`, `host/ghub_terra_nova_bridge.lua`, `api_server.rs`, and `docs/api/openapi.json`**
  - Keep `api_server.rs` on `tiny_http` (synchronous, tiny RSS, supports streaming `text/event-stream` SSE cleanly).
  - Ensure CS2 (`59873`) and Dota 2 (`59874`) listeners accept cleanly with short shutdown timeouts and ignore payloads cleanly when `Dormant`.
  - LoL poller (`https://127.0.0.1:2999/liveclientdata/allgamedata`) stays completely asleep unless foreground app matches `league of legends` / `leagueclient`.

- [ ] **Step 3: Run `cargo test --manifest-path native/Cargo.toml -p terra-nova-core`**
  - Expected: All game parser, Steam VDF parser, G HUB generator, and Local API HTTP/auth/dormant tests PASS.

- [ ] **Step 4: Commit Task 5**

---

### Task 6: Two-Mode Single Native Binary (`terra-nova-app`: Headless Tray Daemon + Ephemeral Kanagawa `egui` `--ui` + `--send` CLI)

**Files:**
- Create: `native/crates/terra-nova-app/Cargo.toml`
- Create: `native/crates/terra-nova-app/src/main.rs`
- Create: `native/crates/terra-nova-app/src/daemon.rs`
- Create: `native/crates/terra-nova-app/src/tray.rs`
- Create: `native/crates/terra-nova-app/src/ipc_client.rs`
- Create: `native/crates/terra-nova-app/src/theme.rs`
- Create: `native/crates/terra-nova-app/src/ui/mod.rs`
- Create: `native/crates/terra-nova-app/src/ui/visuals_tab.rs`
- Create: `native/crates/terra-nova-app/src/ui/viz_tab.rs`
- Create: `native/crates/terra-nova-app/src/ui/gaming_tab.rs`
- Create: `native/crates/terra-nova-app/src/ui/board_tab.rs`
- Create: `native/crates/terra-nova-app/src/ui/api_tab.rs`
- Create: `native/crates/terra-nova-app/src/ui/flasher_tab.rs`

**Interfaces:**
- Consumes: `terra_nova_core` (`HidHandle`, `VisualizationEngine`, `GameBridgeManager`, `LocalApiServer`, `Wb32Dfu`, `manifest`, `protocol`, `config`, `platform`)
- Produces (`terra-nova` native executable):
  - `terra-nova` (default): starts single-instance headless tray daemon + opens `--ui` child process (if daemon already running, triggers existing daemon to open `--ui` and exits)
  - `terra-nova --minimized`: starts headless tray daemon silently (0 GPU memory)
  - `terra-nova --ui`: ephemeral Kanagawa `egui` Control Center connected to daemon API `127.0.0.1:27182` (exits cleanly on close)
  - `terra-nova --send <cmd>`: fast one-shot macro sender (`theme:synthwave`, `osd:bar:numbers:75:56,189,248`, `osd:edge_flash:20,255,140`, `alert:0,220,255,15`, `layer:4`, `clear`)
  - `terra-nova --smoke-test` / `terra-nova --ui --smoke-test`: deterministic CI/local verification flags exiting 0 after verifying init & teardown

- [ ] **Step 1: Build `ipc_client.rs`, `daemon.rs`, `tray.rs`, and `main.rs` with unit tests for `--send` command parsing**
  - Single-instance lock file in OS runtime/temp dir (`terra-nova.lock`) + daemon `POST /api/v1/ui/open` endpoint so launching the app icon a second time opens the window instead of spawning a second daemon.
  - Native OS tray (`tray-icon` with proper macOS `NSApplication` main-thread event pump in headless daemon mode; Windows Win32 message loop; Linux GTK/StatusNotifier loop) showing: Status (`Connected (USB · 81%)` or `Dormant (No Keyboard)`), `Open Control Center`, Quick Themes (`Sunset`, `Night`, `Dawn`, `Custom`), `Toggle Audio-Reactive`, `Quit Terra Nova`.
  - When `HidHandle` transitions `Dormant` ↔ `Active`, `daemon.rs` immediately calls `viz.set_dormant(...)`, `games.set_dormant(...)`, and updates the tray tooltip.

- [ ] **Step 2: Build the 6-tab Kanagawa Deep Indigo `egui` Control Center (`src/ui/*`)**
  - **Shared chrome (`ui/mod.rs`):** Hardware Compatibility Warning banner, live Hardware Safe Mode banner (auto-shown when `safe_mode == true`), Connection/Dormant badge, 7 live telemetry pills (`Battery`, `Mode`, `SOCD`, `Debounce`, `Seascape`, `WPM`, `Layer`).
  - **Tab 1 (`visuals_tab.rs`):** 4 Seascape themes (`Sunset`, `Night`, `Dawn`, `Custom`, `Auto`), Gentle Rain toggle, 7-swatch Custom Seascape Theme Editor (5 presets, native `egui` color pickers, live gradient preview bar, Apply Live, JSON Export/Import compatible with Python & Web), Top-Row RGB Alert presets + custom RGB/duration, Per-App Profile Layers (`_USER0.._USER5`), link to `vial.rocks`.
  - **Tab 2 (`viz_tab.rs`):** Native Standard-Mode Visualizations — Volume/Mute OSD toggle + test button, Audio-Reactive Engine (source dropdown incl. `macOS System Audio (Process Tap)` / `WASAPI Loopback` / `PipeWire Monitor` / Mic, Seascape Ripples vs Hardware VU Meter mode, sensitivity slider, live 32-bar Kanagawa FFT canvas + beat dot), CPU/RAM Load Meter toggle (`F1–F12`), OS Media Track-Change Flash toggle (with honest macOS note), Focus Layer Switcher rules editor, Launch-at-Login toggle, Deep Dormant status indicator.
  - **Tab 3 (`gaming_tab.rs`):** Sparse Debounce (`Asym`/`Sym`, `3/5/8 ms`), 3-Mode Game-Mode SOCD (`A+D`, `W+S` — disabled with explanation in Standard Mode), Live CS2 Movement Trainer (`Counter-Strafe`, `Bhop`, `CJ`, `Jumpbug` + progress bars + `Strict` toggle + Reset), CS2 Tactical preview, and 1-click Game Bridge setup cards (CS2 GSI install, Dota 2 GSI install, LoL Live Client toggle, Standard-Mode Game Mirror toggle).
  - **Tab 4 (`board_tab.rs`):** Interactive 81-Key ANSI 6×15 `egui::Painter` keyboard with 3 live modes (`_FN Explorer` matching real firmware colors, `Switch Health Heatmap`, `Live Key / NKRO / SOCD / Rapid-Interval Tester` with A/D/W/S live chips) + Switch Health table & Reset Counters.
  - **Tab 5 (`api_tab.rs`):** Local REST+SSE API (`127.0.0.1:27182`) toggle, optional Bearer token display/regenerate/copy, live recent API request log, one-click Copy `ghub_terra_nova_bridge.lua` & G HUB `terra-nova --send` macro commands, Stream Deck / OBS / Home Assistant curl examples.
  - **Tab 6 (`flasher_tab.rs`):** Strict Pre-Flash Hardware Warning banner, Release Version Picker (fetches GitHub Pages `manifest.json`, upgrades or rolls back with SHA-256 verification) + Choose Custom `.bin`, Connect WB32 DFU (`rusb`, Chip ID `0x2980` check), 128 KB Flash Backup, confirmation checkbox, two-step page-verified Flash & Reset (automatically pausing/resuming daemon HID via `/api/v1/dfu/pause` & `/resume`), and live scrolling console log.

- [ ] **Step 3: Compile & run unit tests + live macOS smoke tests (daemon + UI + RSS measurement)**
  - Run: `cargo test --manifest-path native/Cargo.toml --workspace`
  - Run: `cargo build --manifest-path native/Cargo.toml --release`
  - Run daemon `--smoke-test` AND UI `--ui --smoke-test` (both exit `0`), and measure live headless daemon RSS via `ps -o rss,pcpu -p <pid>`!

- [ ] **Step 4: Commit Task 6**

---

### Task 7: Native OS Installers (macOS `.dmg`/`.pkg`, Windows `Setup.exe`/`.zip`, Linux `.deb`/`.tar.gz`), GitHub Actions Cross-OS CI, Live Hardware Flash/Verify & `v1.2.0` Release

**Files:**
- Create: `native/packaging/macos/build_dmg.sh`
- Create: `native/packaging/windows/terra_nova_setup.iss`
- Create: `native/packaging/windows/package_windows.ps1`
- Create: `native/packaging/linux/build_linux_pkg.sh`
- Create: `.github/workflows/build-native.yml`
- Modify: `docs/firmware/manifest.json` (+ archive `docs/firmware/releases/v1.2.0/darkproject_terra_nova_vial.bin`)
- Modify: `README.md`, `docs/hardware_map.md`

- [ ] **Step 1: Write all 3 OS installer scripts + `.github/workflows/build-native.yml`**
  - **macOS (`native/packaging/macos/build_dmg.sh`):** Generates high-res Kanagawa `.icns` icon, assembles `TerraNova.app` (`Info.plist` with `LSUIElement=false`, `NSAudioCaptureUsageDescription`, `NSMicrophoneUsageDescription`), ad-hoc `codesign --force --deep -s -`, builds drag-to-Applications **`TerraNova-<ver>-macos-arm64.dmg`** (`hdiutil`), AND builds **`TerraNova-<ver>-macos-arm64.pkg`** (`pkgbuild` + `productbuild` installing `/Applications/TerraNova.app`).
  - **Windows (`terra_nova_setup.iss` + `package_windows.ps1`):** Inno Setup script producing **`TerraNova-<ver>-windows-x64-Setup.exe`** (Program Files install, Start Menu & optional Desktop shortcuts, optional Launch-at-Login `--minimized`, clean Windows Add/Remove Programs uninstaller) + portable **`TerraNova-<ver>-windows-x64.zip`**.
  - **Linux (`build_linux_pkg.sh`):** Builds **`terra-nova_<ver>_amd64.deb`** (`/usr/bin/terra-nova`, `.desktop` file, PNG icon, `/etc/udev/rules.d/99-terra-nova.rules` + `postinst` reloading udev rules!) + portable **`TerraNova-<ver>-linux-x64.tar.gz`** with `install.sh` / `uninstall.sh`.
  - **GitHub Actions (`.github/workflows/build-native.yml`):** Matrix on `macos-14`, `windows-latest`, `ubuntu-22.04` running `cargo test --workspace`, building all installers, generating `SHA256SUMS.txt`, uploading build artifacts, and auto-attaching installers to tagged GitHub Releases (`v*`).

- [ ] **Step 2: Build and verify local macOS `.app`, `.dmg`, and `.pkg` installers**
  - Run: `VERSION=1.2.0 ./native/packaging/macos/build_dmg.sh`
  - Verify: `.app` passes `codesign --verify`, `.dmg` mounts cleanly via `hdiutil verify`, `.pkg` passes `pkgutil --check-signature` / payload inspection via `pkgutil --payload-files`.

- [ ] **Step 3: Flash `v1.2.0` firmware to live Terra Nova hardware & live-verify native Rust daemon + Local API + Visualizations**
  - Ask user to enter DFU (`Fn + Backspace` 1.5 s); flash `-D` and `-R` as two separate commands.
  - Run live end-to-end verification against hardware:
    - Firmware `0xFC 0x0D` volume OSD bar (`1–0` 65% smooth bar, muted pulse, edge flash, clear)
    - Native Rust daemon live connected (`GET http://127.0.0.1:27182/api/v1/status`, `POST /api/v1/osd`, `POST /api/v1/theme`, `GET /api/v1/health`, `terra-nova --send ...`)
    - Verify live daemon RSS and CPU footprint!

- [ ] **Step 4: Stage `v1.2.0` in `docs/firmware/releases/v1.2.0/` & `manifest.json`, update `README.md` & `docs/hardware_map.md`, run full verification suite, push, tag `v1.2.0`, and verify GitHub Actions + Release + Pages**
  - Verify GitHub Actions builds macOS `.dmg`/`.pkg`, Windows `Setup.exe`/`.zip`, and Linux `.deb`/`.tar.gz` green and attaches them to Release `v1.2.0` with real expanded `SHA256SUMS.txt`!
