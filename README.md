# Dark Project ALU81A Terra Nova (V1) — Custom QMK/Vial Firmware, Native Apps & Web Control Center

> [!CAUTION]
> **STRICT HARDWARE COMPATIBILITY — READ BEFORE FLASHING**
>
> This firmware is built **EXCLUSIVELY** for:
> - **Keyboard Model:** **Dark Project ALU81A Terra Nova — V1 (ANSI 81-key, 6×15 matrix, g3ms Moonstone linear switches)**
> - **MCU:** **Westberry Tech WB32FQ95** (ARM Cortex-M3, 36 KB physical SRAM / 28 KB linker-addressable below `0x20007000`, 256 KB internal Flash + 512 KB external SPI NOR)
> - **USB Identifiers:** Normal / 2.4 GHz Dongle **`0x342D:0xE40B`** (RawHID `0xFF60`) · ROM DFU Bootloader **`0x342D:0xDFA0`**
>
> **DO NOT flash this onto ISO variants, V2 / newer PCB revisions, different MCUs, or any other Dark Project keyboard.** Always verify your DFU VID:PID (`0x342D:0xDFA0`) and back up your stock flash first!

Unofficial, open-source community **QMK / Vial** firmware, **Native Compiled Desktop Apps & OS Installers** (macOS `.dmg`/`.pkg`, Windows `Setup.exe`/`.zip`, Linux `.deb`/`.tar.gz`), **Browser WebHID Configurator & WebUSB WB32 Flasher**, and portable **Python Qt6 (`PySide6` / `PyQt6`)** Control Center for **macOS, Windows, and Linux**.

> [!TIP]
> **Live Web Configurator & WB32 WebUSB Flasher (No Install Needed — Chrome / Edge / Brave / Opera):**
> **https://justadudeinbulgaria.github.io/dark-project-alu81a-terra-nova-firmware/**
> Configure Seascape themes (including Live Custom Slot & Web Audio Beat Sync), Rain, Alerts, Debounce, Game-Mode SOCD, CS2 Movement Trainer telemetry, Interactive 81-Key Visual Map / NKRO / SOCD Tester & Switch Health, and upgrade/rollback WB32FQ95 firmware directly from your browser!

---

## Key Features

### Performance & Memory Architecture
- **Dynamic Mode-Exclusive RAM Overlay (`union tn_mode_ram_t`)**: Standard Mode Seascape physics and Game Mode (SOCD + Win-Lock + CS2 Movement Trainer + GSI) share a single static RAM overlay loaded on demand when flipping the physical top-edge switch — zero `malloc`, zero fragmentation, and **0 CPU cycles** spent on the inactive mode (`5,244 B` free SRAM).
- **Partitioned 0 B-SRAM `.rodata` 128-bit Bloom Filters**: Rejects **100%** of normal typing keys (`< 0x7800`) in Standard Mode (~2 CPU cycles), **97%** of non-WASD/Space/Ctrl/Win basic keys in Game Mode (~6 cycles), and **84%** of quantum keys with **0% false negatives**.
- **Sparse Bitmask Per-Key Debounce (`__builtin_ctz`)**: Iterates only active/bouncing matrix columns instead of scanning all 90 cells every cycle (~15–60× less debounce work). Includes **Auto Mode Debounce Profile** (**5 ms** `asym_eager_defer_pk` in Standard Mode for zero-chatter typing; **3 ms** in Game Mode), plus live **`Fn + V`** (`5 / 3 / 8 ms`) and **`Fn + C`** (`Asym` / `Sym Eager`) toggles.
- **Per-Key Switch Health / Chatter Monitor (RAM-only)**: Automatically detects suspicious `< 25 ms` mechanical re-triggers per key so you can spot a degrading switch early (`terra_nova_ctl.py health` or Qt GUI *Switch Health* tab).

### Hardware Security
- **Hardware Safe Mode (`Fn + S` — USB Write-Lock)**:
  - Physical-only toggle (**both enable and disable require physically pressing `Fn + S`**) persisted in bit 31 of `eeconfig` so a malicious host process cannot bypass it via USB reset or replug.
  - Linker-wraps `raw_hid_receive` (`-Wl,--wrap=raw_hid_receive`) across both wired USB and 2.4 GHz wireless: hard-blocks **100%** of VIA, Vial, keymap edits, macro writes, RGB writes, EEPROM resets, USB matrix-state keylogger snooping, USB bootloader jumps, vendor writes, and ScrollLock LED injection — allowing only strictly read-only status (`0xFC 0x01`).
  - **Physical DFU flashing still works anytime** (`Fn + Backspace` held 1.5 s, or replug USB-C holding `Esc`).

### Living Seascape Visuals (Standard Mode)
- **4 RAM-Switchable Themes (`Fn + J`) with 350 ms Smooth Cross-Fade**:
  - **Sunset**: Golden pulsing `Esc` sun, warm apricot/coral/plum sky, 3 parallax clouds, golden sun reflections on dark Prussian-blue waves.
  - **Moonlit Night**: Silver `Esc` moon, twinkling stars, subtle idle **Aurora Borealis** ribbons, silver moonlight glitter.
  - **Sakura Dawn**: Rose-gold dawn horizon, sakura-pink & lavender sky.
  - **Custom Slot (`0xFC 0x0B`)**: 7 editable live colors (`sun`, `sky_left`, `sky_right`, `cloud`, `ocean_top`, `ocean_deep`, `glint`), 5 built-in presets (*Bioluminescent Lagoon*, *Synthwave*, *Emerald Fjord*, *Volcanic Ember*, *Arctic Ice*), and `.json` export/import shared between the Web App, Qt6 GUI, and CLI.
- **Audio-Reactive Seascape Wave Sync (`0xFC 0x0C`) & Standard-Mode Hardware OSD Bar (`0xFC 0x0D`)**: Zero extra MCU SRAM for audio ripples and just `16 B` static RAM for hardware OSD bars (`0` EEPROM wear, Safe Mode protected). Supports live **1–0 System Volume & Mute OSD bars**, **F1–F12 Audio VU / CPU / RAM / C4 meters**, and **outer-edge kill / media / API notification flashes** even in Standard Mode (while SOCD stays permanently locked OFF in Standard Mode).

### Native Compiled Desktop Apps, Deep Dormant Standby & Local Control API
- **Two-Mode Native Rust Binary (`terra-nova`, ~6 MB):** Runs as a headless OS menu-bar/tray daemon (zero GPU context in memory when window is closed; opening Control Center spawns an ephemeral `--ui` process whose GPU RAM returns to the OS immediately on close).
- **Deep Dormant Low-Power Standby:** Automatically tears down all audio capture streams, volume/metrics pollers, active-window watchers, and game workers whenever no Terra Nova keyboard/dongle is plugged in, sleeping in a single 4-second presence check until reconnect.
- **Native OS Audio & Visualizations:** **macOS 14.2+ CoreAudio Process Taps** (native desktop audio with zero virtual driver + `cpal`/BlackHole fallback), **Windows WASAPI loopback + SMTC**, and **Linux PipeWire/PulseAudio monitor + MPRIS2**.
- **Game Integrations & Logitech G HUB:** 1-click Steam config installers for **Counter-Strike 2 (CS2)** and **Dota 2** GSI, **League of Legends** Live Client Data support, Standard-Mode game visual mirroring, upgraded [`host/ghub_terra_nova_bridge.lua`](host/ghub_terra_nova_bridge.lua) + zero-permission `terra-nova --send ...` G HUB macro recipes.
- **Loopback Local Control REST + SSE API (`http://127.0.0.1:27182/api/v1/`):** Optional Bearer token, full OpenAPI 3.0 spec ([`docs/api/openapi.json`](docs/api/openapi.json)), and SSE live push stream (`/api/v1/events`) for OBS, Stream Deck, Home Assistant, and custom game mods.
- **Native Direct USB WB32 DFU Flasher:** Vendored `libusb` (`rusb`) — zero external `wb32-dfu-updater_cli` required, with Release Version Picker (`v1.2.0` / `v1.1.0` / `v1.0.0`), SHA-256 verification, 128 KB backup, Option Bytes protection, and per-page readback verification.
- **Reactive Ocean & Gentle Rain (`Fn + R`)**: Small travelling waves & tactile keypress splashes (O(1) 16-bit column bitmask) on typing, towering whitecap Great Waves on `Space` or fast typing, plus optional falling rain droplets (`Fn + R`).
- **Live Typing WPM Bar (`Fn + Tab` hold)**: Rolling 6-second WPM bar across `1–0` (10–100+ WPM, color-graded cyan → emerald → gold → magenta) stored inside the Seascape RAM overlay (0 B in Game Mode).

### Interactive 81-Key Visual Map, Key Tester & Release Version Picker
- **Interactive 81-Key Visual Map** (Web App & Qt6 GUI): Full ANSI 6×15 board with **`_FN` Layer Explorer** (matching real firmware LED colors), live **Switch Health Chatter Heatmap**, and (in the Web App) **Live Key / NKRO / SOCD / Rapid-Interval Tester**.
- **WebUSB Flasher Release Version Picker**: Switch between verified official firmware releases (upgrade to latest or roll back to `v1.0.0`) with automatic same-origin SHA-256 verification against [`docs/firmware/manifest.json`](docs/firmware/manifest.json).

### Competitive / CS2 & Movement Trainer (Game Mode — Physical Top-Edge Switch)
- **SOCD Permanently Disabled in Standard Mode**: Active **only** in Game Mode (`Fn + Z` for `A+D`, `Fn + X` for `W+S`), cycling **OFF → Neutral (CS2/Valve-legal default) → Last-Input (Snap-Tap)**.
- **Unified CS2 Movement Trainer (`Home` arms, `Home + End` toggles Tactical HUD)**:
  - Counter-strafe overlap/gap judge (`PgUp`), Crouch-Jump & Jumpbug sync (`PgDn`), and left-to-right color-coded `F1–F12` bhop timing progress bar + `Space` judge with 3+ streak flash.
  - Live session stats (`Counter-Strafe %`, overlaps, avg gap ms, `Bhop %` & best streak, `CJ %`, `Jumpbug hits`), configurable **Normal (`<= 14 ms`) / Strict Pro (`<= 8 ms`)** tolerance, and real-time GUI / CLI (`trainer-live`) dashboards.
- **Expanded CS2 GSI Lighting**: Active weapon slot (`1–5`), `F1–F12` C4 countdown bar with split defuse-kit danger threshold (`5 s` with kit / `10 s` without), low magazine `< 25%` pulse on `R`, low HP `<= 25%` pulse on `Esc`/`~`, flashbang white wash on rows `0–1`, and 400 ms emerald kill-confirmation edge flash.

### Vial, Productivity & Wireless QoL
- **Expanded External SPI NOR EEPROM**: **10 dynamic layers** (`_WIN`, `_MAC`, `_GAME`, `_FN`, `_USER0.._USER5`), **32 Vial macros (~5.1 KB)**, **32 Tap Dance / Combos / Key Overrides** (`Shift + Backspace = Delete` seeded in slot 0), **Caps Word**, **Repeat Key**, **Chordal Hold**, **Layer Lock (`Fn + L`, 60 s auto-unlock)**, and **On-the-Fly RAM Dynamic Macros (`Fn + F4 / F5 / F6`)**.
- **Smart Battery & Wireless**: Auto ~60% brightness on battery, **Eco Step (`<= 25%` unplugged: ~40% + 30 FPS)**, **3 s smooth fade-out** before Stage 1 wireless idle sleep (2 min, zero dropped first keypress), **0.8 s radio switch confirmation pulse**, **0.6 s `F1–F6` app-layer badge**, **100% charge-complete emerald wave**, `<= 15%` low-battery red pulse on `1`, and a fix for the upstream Westberry wireless UART `smsg` infinite-retry ring-buffer wedge (`module.c`).

---

## On-Board Hardware Shortcuts

| Shortcut | Action |
|---|---|
| **`Fn + S`** | **Toggle Hardware Safe Mode** (persisted USB write-lock; emerald pulse = ON, amber = OFF) |
| **`Fn + J`** | Cycle Seascape theme (**Sunset → Moonlit Night → Sakura Dawn → Custom**) |
| **`Fn + R`** | Toggle **Gentle Rain** droplets in Seascape |
| **`Fn + Tab`** (hold) | Show live **Typing WPM Bar** across `1–0` |
| **`Fn + Esc`** (hold) | Show live **Battery % Bar** across `1–0` (with charging breath) |
| **`Fn + Home`** | Soft RGB backlight off (keeps `_FN`, battery, Safe Mode, and wireless indicators alive) |
| **`Fn + V`** | Cycle debounce timing (**5 ms / 3 ms / 8 ms**, remembered separately for Standard & Game Mode) |
| **`Fn + C`** | Toggle debounce algorithm (**Asym Moonstone** vs **Sym Eager**) |
| **`Fn + Z` / `Fn + X`** | Cycle 3-Mode SOCD `A+D` / `W+S` (**Game Mode only**: OFF → Neutral → Last-Input) |
| **`Fn + L`** | **Layer Lock** (locks active layer hands-free; tap `L`, tap `Fn`, or wait 60 s to unlock) |
| **`Fn + F4 / F5 / F6`** | On-the-fly RAM Dynamic Macro: **Record / Play / Stop** (`F4` pulses crimson while recording) |
| **`Fn + 1–3, 6–7` / `4` / `5`** | Switch **BT1–5** / **2.4 GHz** / **USB** (hold 3 s to pair wireless channel) |
| **`Fn + M`** | Toggle persistent Windows / macOS base layer |
| **`Fn + K`** | Return to Kanagawa Living Seascape shader |
| **`Home` / `Home + End`** *(Game Mode)* | Arm/disarm **CS2 Movement Trainer** · Toggle **Tactical Mode A** HUD on-board |
| **`Fn + Backspace`** *(hold 1.5 s)* | Enter **WB32 ROM DFU Bootloader** (`0x342D:0xDFA0` — works even in Safe Mode) |
| **`Fn + Del`** *(hold 3.0 s)* | Factory EEPROM Reset (`EE_CLR`) |

---

## Installing the Native Desktop App (Recommended — Zero Python Required)

Download the installer for your OS from [GitHub Releases](https://github.com/justadudeinbulgaria/dark-project-alu81a-terra-nova-firmware/releases):

- **macOS (Apple Silicon):** Install **`TerraNova-v1.2.0-macos-arm64.pkg`** (guided installer into `/Applications/TerraNova.app`) or drag from **`TerraNova-v1.2.0-macos-arm64.dmg`**. *(Ad-hoc signed community build: on first launch, right-click → Open or allow in System Settings → Privacy & Security.)*
- **Windows (x64):** Run **`TerraNova-v1.2.0-windows-x64-Setup.exe`** (Start Menu, optional launch-at-login `--minimized`, clean uninstaller) or extract portable **`TerraNova-v1.2.0-windows-x64.zip`**.
- **Linux (x64):** Install **`terra-nova_1.2.0_amd64.deb`** (`sudo apt install ./terra-nova_1.2.0_amd64.deb` — automatically installs & reloads `/etc/udev/rules.d/99-terra-nova.rules`!) or extract **`TerraNova-v1.2.0-linux-x64.tar.gz`** and run `./install.sh`.

```bash
# Build native app & macOS installers from source (Rust 1.80+):
cargo test --manifest-path native/Cargo.toml --workspace
VERSION=1.2.0 ./native/packaging/macos/build_dmg.sh
```

---

## Installing & Running the Portable Python Qt6 Control Center (Alternative)

### 1. Clone & Install Python Dependencies (Python 3.9+)

```bash
git clone https://github.com/justadudeinbulgaria/dark-project-alu81a-terra-nova-firmware.git
cd dark-project-alu81a-terra-nova-firmware
python3 -m venv .venv
```

- **macOS / Linux:**
  ```bash
  source .venv/bin/activate
  pip install -r host/requirements.txt
  ```
- **Windows (PowerShell):**
  ```powershell
  .\.venv\Scripts\Activate.ps1
  pip install -r host\requirements.txt
  ```

### 2. OS-Specific DFU Tool & USB Permissions

- **macOS:**
  ```bash
  brew install hidapi wb32-dfu-updater
  ```
  *(If macOS blocks RawHID `0xFF60`, grant Terminal / Python permission under **System Settings → Privacy & Security → Input Monitoring**.)*

- **Windows:**
  - RawHID (`0xFF60`) works driverless out of the box (`hidapi` bundles `hidapi.dll`).
  - Download `wb32-dfu-updater_cli.exe` from [WestberryTech/wb32-dfu-updater Releases](https://github.com/WestberryTech/wb32-dfu-updater/releases) and place it on `PATH` (or select it inside the GUI Flasher tab).
  - If `wb32-dfu-updater_cli.exe -l` cannot open the DFU device (`0x342D:0xDFA0`), use [Zadig](https://zadig.akeo.ie/) while in DFU mode to bind **WinUSB** to `WB Device in DFU Mode`.

- **Linux:**
  - Install `hidapi` (`libhidapi-hidraw0` / `hidapi`) and `wb32-dfu-updater_cli` from [WestberryTech/wb32-dfu-updater](https://github.com/WestberryTech/wb32-dfu-updater).
  - Install the included non-root udev rules (also copyable with one click inside the GUI):
    ```bash
    sudo cp host/99-terra-nova.rules /etc/udev/rules.d/
    sudo udevadm control --reload-rules && sudo udevadm trigger
    ```
    Then unplug and replug the keyboard / 2.4 GHz dongle.
  - For active-window app switching on Linux, the daemon automatically supports **Hyprland (`hyprctl`)**, **Sway / i3 (`swaymsg` / `i3-msg`)**, **KDE Wayland (`kdotool`)**, and **X11 (`xdotool` / `xprop`)**.

### 3. Launch the Qt6 GUI

```bash
python3 host/terra_nova_gui.py
```

*(Headless CLI is also available via `python3 host/terra_nova_ctl.py --help` — supports `status`, `theme`, `custom-theme`, `audio-pulse`, `osd`, `flags`, `health`, `trainer-stats`, `trainer-live`, `tactical`, `alert`, `layer`, and `daemon`.)*

---

## Flashing Firmware Safely (GUI or CLI)

1. **Verify your keyboard is a Dark Project ALU81A Terra Nova V1 ANSI (`0x342D:0xE40B` / DFU `0x342D:0xDFA0`).**
2. **Enter WB32 ROM DFU mode:**
   - On custom firmware: hold **`Fn + Backspace`** for **1.5 s**, **or**
   - On stock or any firmware: unplug USB-C, hold **`Esc`**, and replug USB-C.
3. **Recommended — Flash via Qt6 GUI (*WB32 Firmware Flasher* tab):**
   - Click **Check DFU Device (-l)** and confirm `Found DFU: [0x342D:0xDFA0]`.
   - Click **Backup Current Flash (128 KB)** first and store your stock backup safely.
   - The bundled verified binary `prebuilt/darkproject_terra_nova_vial.bin` is auto-selected and pre-validated (size, Cortex-M3 MSP, Thumb Reset Handler, SHA-256).
   - Click **Flash Firmware & Reboot** (runs `-D` download first, then `-R` reset as two separate commands).
4. **Alternative — Flash via CLI (ALWAYS run `-D` and `-R` as two separate commands on WB32):**
   ```bash
   wb32-dfu-updater_cli -l
   wb32-dfu-updater_cli -s 0x08000000 -Z 131072 -U stock_backup.bin          # Optional backup first
   wb32-dfu-updater_cli -s 0x08000000 -D prebuilt/darkproject_terra_nova_vial.bin
   wb32-dfu-updater_cli -R
   ```

Verify checksums against [`prebuilt/SHA256SUMS.txt`](prebuilt/SHA256SUMS.txt) before flashing.

---

## Building from Source

Requires the **Arm GNU Toolchain (`arm-none-eabi-gcc`)**, `make`, `cc`, and Python 3.9+ (`pytest`, `qmk`).

```bash
./scripts/build_firmware.sh
```

The script automatically:
1. Clones `vial-kb/vial-qmk` at exact verified commit `dd43959ae5c08d8a28d38a1acf7b04e86b14a344`.
2. Symlinks `firmware/darkproject/terra_nova` and `firmware/westberry/wireless`.
3. Compiles `darkproject/terra_nova:vial`.
4. Runs all 7 C unit test suites (`test_bloom_filter`, `test_socd`, `test_movement_trainer`, `test_debounce`, `test_wls_nkro_opt`, `test_smsg_retry`, `test_osd_bar`), all 27 Python tests, and the JS WebUSB/WebHID/manifest tests.
5. Runs the static anti-brick hardware safety auditor (`tools/safety_audit.py`) across both firmware directories (enforcing verified output pins from [`docs/hardware_map.md`](docs/hardware_map.md), zero Option Bytes writes, zero hot-path EEPROM writes, and valid WB32 Cortex-M3 flash/SRAM bounds).
6. Outputs `prebuilt/darkproject_terra_nova_vial.bin`, `.hex`, and `SHA256SUMS.txt`.

---

## CS2 Game State Integration (Optional)

Copy [`host/gamestate_integration_terranova.cfg`](host/gamestate_integration_terranova.cfg) into your CS2 `game/csgo/cfg/` folder, then click **Start Daemon** in the Qt6 GUI (or run `python3 host/terra_nova_ctl.py daemon --auto-theme`).

---

## License & Attributions

- **License:** [GNU General Public License v2.0 or later (`GPL-2.0-or-later`)](LICENSE)
- **Full Upstream Licenses & Trademark Notices:** See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) (QMK Firmware, Vial / `vial-qmk`, Westberry Tech wireless stack & `wb32-dfu-updater`, ChibiOS, Qt6 / PySide6 LGPL-3.0, and `hidapi`).
