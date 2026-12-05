# Dark Project ALU81A Terra Nova (V1 / WB32) — Custom Firmware Design

**Date:** 2026-12-05  
**Target Hardware:** Dark Project ALU81A Terra Nova (V1, ANSI layout, Westberry Tech WB32F3G71 / WB32FQ95, ARM Cortex-M3, 256 KB Flash, ROM DFU `0x342D:0xDFA0`)  
**Workspace:** `/Users/sk/Documents/firmware`

---

## 1. Intent & Why

The stock Dark Project ALU81A Terra Nova QMK/Vial firmware ships as closed-source `.hex` binaries with severe usability and performance limits: a broken `F6` Vial unlock, tiny ~783-byte macro storage, limited dynamic slots, defer debounce + unoptimized wireless UART report handling that adds avoidable 2.4 GHz latency, aggressive sleep behavior that drops wake keypresses, and an intrusive `Esc` charging LED.

The user uses this keyboard **primarily wirelessly over the 2.4 GHz dongle** (plus Bluetooth), and also wants competitive low-latency gaming performance (wired 1000 Hz + fastest safe 2.4 GHz dongle response), full Vial customization, programmable key logic + macOS RawHID integration, per-key RGB shaders, an on-demand `Fn + Esc` battery bar across `1–0`, and strict anti-perma-brick engineering discipline.

---

## 2. Goals, Non-Goals, and Anti-Goals

### Goals
1. **Zero-loss backup & ground-truth hardware verification:** Dump the full 256 KB flash (`stock_backup.bin`) from the board (currently connected in DFU mode) and archive Dark Project's official ANSI `.hex` fallback before modifying anything. Disassemble the live stock dump (Python / Binary Ninja) to verify every GPIO pin, ANSI matrix coordinate, LED driver/power-gate/index map, UART peripheral/baud/opcodes, battery/charging pin, and physical switch polarity before writing board code.
2. **Staged 2-flash bring-up:** Prove hardware parity (matrix, `Ctrl + Esc` bootmagic, Vial, RGB, 2.4 GHz dongle, Bluetooth, battery) on a minimal bring-up flash (**Flash 1**) before shipping the full feature build (**Flash 2**).
3. **Full Part 2 feature set:**
   - Vial unlocks (`Esc + Enter`), expanded macro buffer (4–8 KB+), expanded dynamic layers (8–16) and 32 slots each for Tap Dance, Combos, and Key Overrides, and full safe RGB brightness ceiling.
   - Competitive input: 1000 Hz wired USB polling, fast matrix scan, g3ms Moonstone-appropriate eager-press debounce, hardware `A+D` (+ optional `W+S`) SOCD cleaner with toggle, and default NKRO with 6KRO boot fallback.
   - Measurably faster 2.4 GHz dongle latency via WB32-side UART/queue/debounce optimizations without touching or risking the RF sub-MCU/dongle firmware.
   - Programmable key logic (`PERMISSIVE_HOLD`, `CHORDAL_HOLD`, Key Overrides including `Shift + Backspace = Delete`, `CAPS_WORD`, `QK_REP` / `QK_AREP`) and bidirectional RawHID (`0xFF60`) + cross-platform Windows/macOS Python host daemon/CLI.
   - Per-key RGB shaders (active-bind `Fn` layer masking, per-layer clusters, compiled-in reactive/heatmap effects, `Fn + Esc` 10%–100% battery bar across keys `1–0`, non-intrusive charging indicator).
   - Two-stage wireless sleep (RGB off at 2 min, deep sleep at 45 min) and hardware Gaming Mode repurposing of the physical Win/Mac switch.

### Non-Goals
- Modifying, dumping, or reflashing the secondary wireless RF transceiver (CH582F / OEM RF sub-MCU) or the USB 2.4 GHz receiver dongle.
- Supporting V2 / R2 non-WB32 PCB revisions.
- Changing the physical actuation distance of g3ms Moonstone switches (they are fixed 2.0 mm mechanical contact-leaf linear switches, not Hall-effect/analog).
- Upstream PR submission to `qmk/qmk_firmware` or `vial-kb/vial-qmk`.

### Anti-Goals (Failure Conditions)
- **Perma-bricking or losing DFU recovery:** Writing to WB32 Option Bytes (`0x1FFFF800`), setting RDP, flashing outside `0x08000000`–`0x0803FFFF`, or breaking `Ctrl + Esc` bootmagic without a tested fallback.
- **Electrical pin contention:** Driving any unverified GPIO pin as Push-Pull HIGH against a physical switch or secondary RF chip pulled to GND.
- **RF bus corruption:** Sending unverified or fuzzed UART frames over the internal wireless bus (risking RF DFU or erased dongle pairing).
- **Flash/EEPROM wear-out:** Calling persistent `eeconfig_update_*()`, `dynamic_keymap_set_*()`, `rgb_matrix_mode()`, or `rgb_matrix_sethsv()` inside matrix loops, RGB indicator callbacks, switch handlers, or RawHID handlers. All live/transient state MUST stay in RAM and use `*_noeeprom()`.
- **Disrupting normal typing on first boot:** Leaving Home-Row Mods or SOCD active by default on Layer 0.

---

## 3. Hardware & Safety Constraints

1. **Flash bounds:** Strict user flash range `0x08000000`–`0x0803FFFF` (256 KB). Never write Option Bytes (`0x1FFFF800`).
2. **Mandatory pre-flash backup & RDP fallback:** The keyboard is ANSI, has already been updated once with Dark Project's official site firmware, and is currently in Mask ROM DFU mode (`0x342D:0xDFA0`). First action during execution is installing `wb32-dfu-updater_cli`, archiving Dark Project's official ANSI `.hex` (`Terra Nova_ansi_vial_V0017_20250218.hex`), and running:
   `wb32-dfu-updater_cli -s 0x08000000 -U stock_backup.bin --upload-size 262144`
   Verify valid ARM Cortex-M3 vector table (`SP` in `0x2000xxxx`, `Reset_Handler` in `0x0800xxxx`) and record SHA-256. This 256 KB dump also preserves the board's current emulated EEPROM sectors. **Fallback policy (user-approved):** if live readback (`-U`) fails due to RDP or blank readback, proceed using the archived official Dark Project ANSI `.hex` for both Phase 1 reverse engineering and recovery (accepting loss of the current onboard EEPROM).
3. **Unknown GPIOs:** Any pin not explicitly identified and confirmed in stock disassembly remains configured as Input (floating or weak pull-up).
4. **EEPROM endurance:** Zero persistent EEPROM writes in hot paths (`matrix_scan_*`, `housekeeping_task_*`, `rgb_matrix_indicators_*`, `raw_hid_receive_*`, Gaming Mode switch handler).
5. **Hardware safety:** Do not instruct probing the PCB while the internal 8,000 mAh LiPo JST is connected; software-only reverse engineering via `stock_backup.bin` avoids opening the case unless recovery requires physical BOOT0.
6. **Bootmagic preservation:** Inspect how stock firmware implements `Ctrl + Esc` bootmagic (standard QMK bootmagic checks only `[0,0]` Esc) and replicate `Ctrl + Esc` behavior faithfully in `bootmagic_scan()`, plus include a dedicated `QK_BOOT` keycode on the `Fn` layer.

---

## 4. Approaches Considered & Chosen

Two weak approaches were dropped early: binary-patching Dark Project's stock `.hex` (too fragile for Vial unlocks, SOCD, shaders, and queue rewrites) and building wired-only on `pog5/vial-qmk`'s `terra_nostra` port (incompatible with the user's primary wireless use and likely conflicting on UART/matrix pins).

Three viable approaches were evaluated:

1. **Staged 2-flash build on `vial-qmk` + ported `WestberryTech/qmk_westberry` (`tri-mode`) wireless stack *(Selected)***
   - Fork/clone `vial-qmk` and port Westberry's self-contained ~1,200-line `keyboards/westberry/wireless/` driver (`wireless.c`, `module.c`, `smsg.c`, `transport.c`, `lowpower.c`, `lpwr_wb32.c`, `md_raw.c`), verified byte-for-byte against the disassembled stock dump.
   - **Flash 1 (Hardware Bring-Up):** Minimal parity build proving matrix, `Ctrl + Esc` bootmagic, `QK_BOOT`, Vial `Esc + Enter` unlock, basic RGB, 2.4 GHz dongle, BT, and battery reading.
   - **Flash 2 (Full Feature Release):** Layers on all Part 2 features, 2.4 GHz latency optimizations, `Fn + Esc` battery bar, RGB shaders, SOCD, Gaming Mode switch, and macOS RawHID daemon.
   - *Trade-off:* One extra DFU cycle (triggered via `QK_BOOT`), in exchange for clean hardware fault isolation and maximum safety.
2. **Single-shot full build on `vial-qmk` + ported `westberry/wireless`**
   - Same stack, single flash. Saves one DFU cycle but couples hardware bring-up bugs with complex custom feature bugs.
3. **`WestberryTech/qmk_westberry` (`tri-mode`) base + backported Vial**
   - Avoids porting `lpwr_wb32.c`, but backporting Vial's deep quantum hooks onto a newer QMK tree is significantly heavier and higher-risk than porting `westberry/wireless/` into `vial-qmk`.

The user selected **Approach 1**.

---

## 5. System Architecture & Feature Design

### 5.1 Reverse Engineering & Hardware Map (Phase 1 Output)
Disassemble `stock_backup.bin` (and cross-check Dark Project's official `.hex`) using Python and Binary Ninja to produce a verified `docs/hardware_map.md` before coding Flash 1:
- Exact MCU part (`WB32F3G71` vs `WB32FQ95`), clock tree, flash/RAM layout, and emulated EEPROM address range.
- Confirmed ANSI 6×15 matrix row/col pins, and diode direction.
- RGB LED driver IC/protocol (WS2812 bitbang/SPI vs I2C/IS31FL), LED power-enable MOSFET pin, brightness scaling/current limit, and 81/82-key `g_led_config` index table.
- Wireless UART peripheral, TX/RX pins, alternate functions, baud rate, wake/interrupt pins, and exact `0xA1..0xAF` / `0x5A..0x61` opcode table (confirming parity with `WestberryTech/qmk_westberry/keyboards/westberry/wireless/module.h`), plus live USB HID descriptor inspection of the 2.4 GHz dongle (when connected) to verify whether `0xFF60` RawHID is exposed over 2.4 GHz.
- Battery measurement path (RF module `MD_REV_CMD_BATVOL` vs WB32 ADC pin), USB VBUS / charging status pin(s), tri-mode physical switch pin(s), and Win/Mac physical switch pin + polarity.
- Bootmagic key check (`Ctrl + Esc` matrix coordinates) and stock debounce algorithm/timeout.

### 5.2 Vial Unlocks, Storage & Brightness (Part 2 §1)
- **Vial Security Unlock:** `Esc + Enter` (verified matrix coordinates from Phase 1).
- **Emulated EEPROM & Dynamic Slots:** Use QMK `wear_leveling` (`embedded_flash`). Maximize `WEAR_LEVELING_LOGICAL_SIZE` / `WEAR_LEVELING_BACKING_SIZE` safely within the 256 KB flash ceiling (target: **8 dynamic layers**—up to 16 if macro buffer remains ≥4 KB—**4 KB–8 KB macro buffer**, **32 Tap Dance**, **32 Combos**, **32 Key Overrides**, and `VIALRGB_ENABLE`).
- **Backlight Brightness Ceiling:** Check stock `RGB_MATRIX_MAXIMUM_BRIGHTNESS` / PWM scaling in disassembly and restore full safe brightness steps (keeping USB/battery thermal safety in mind; exact ceiling validated during Phase 1).

### 5.3 Input Latency, Polling, g3ms Moonstone Debounce & SOCD (Part 2 §2)
- **Wired USB:** `USB_POLLING_INTERVAL_MS 1` (1000 Hz), `QMK_KEYS_PER_SCAN 12`, tuned `MATRIX_IO_DELAY` (verified free of ghosting/crosstalk), `FORCE_NKRO` default on USB while preserving standard 6KRO boot protocol compatibility for BIOS/UEFI.
- **g3ms Moonstone Debounce:**
  - *Research result:* g3ms Moonstone switches are standard mechanical box-stem linear contact switches (50 g / 2.0 mm actuation / 4.0 mm travel) with no published custom electrical bounce curve, and community reports note switch-leaf bounce/double-click chatter after several months of wear.
  - *Design call:* Default to **`asym_eager_defer_pk` at 5 ms** (0 ms actuation delay on press—identical instant press and SOCD counter-strafe timing to `sym_eager_pk`—combined with a 5 ms deferred release to prevent Moonstone upstroke/chatter double-triggers). If the user wants pure `sym_eager_pk` (instant release too) for testing, we can either switch the default or expose a RAM-only debounce mode toggle (`asym_eager_defer_pk` vs `sym_eager_pk`) via a thin custom debounce driver.
- **Hardware SOCD Cleaner ("Snap Tap"):**
  - Last-input-priority on `A` + `D` (and an optional `W` + `S` enable flag stored in RAM, toggleable via RawHID) inside `process_record_user()`.
  - **Off by default on boot**; activated either by the Gaming Mode toggle or a dedicated Vial-bindable custom keycode (`SOCD_TOG`).
  - Cleanly releases synthetic held state when SOCD is disabled or transport/layer switches occur so no key can ever remain stuck.

### 5.4 2.4 GHz Dongle Wireless Stack & Speed Optimizations
Port `WestberryTech/qmk_westberry` (`tri-mode`) `keyboards/westberry/wireless/*` into `vial-qmk` and preserve 100% opcode/baud compatibility with the closed-source RF transceiver and USB dongle. Apply four safe WB32-side latency optimizations in Flash 2:
1. **Eliminate redundant NKRO overflow UART frames:** Stock `wireless_send_nkro()` unconditionally transmits a 10-byte `0xA1` 6KRO packet *and* a 16-byte `0xA2` NKRO overflow packet on every single key event even when ≤6 keys are held. Cache the previous 14-byte overflow bitmap and transmit `0xA2` only when it is non-zero or transitions from non-zero to zero (~1.5–2.5 ms saved per keystroke and removes queue stalls during fast `A`/`D` counter-strafes).
2. **RX-before-TX & immediate UART dispatch:** Process incoming UART ACKs (`md_receive_msg_task()`) before sending (`md_send_pkt_task()`), and invoke `md_send_pkt_task()` immediately after `smsg_push()` whenever `smsg` is idle so keypresses leave the UART immediately instead of waiting for the next housekeeping cycle after RGB rendering.
3. **Idle-only battery telemetry polling:** Defer periodic `md_inquire_bat()` polls while `last_input_activity_elapsed() < 500 ms` or Gaming Mode is active so half-duplex battery queries never contend with active keystrokes. Trigger an immediate battery poll on `Fn + Esc`.
4. **Shared fast scan + eager press debounce + two-stage sleep:** Removes the 5–10 ms stock defer-debounce penalty and prevents short-pause RF sleep wake drops.

*Honest hardware ceiling:* The RF transceiver's over-the-air interval, dongle USB polling interval, and fixed UART baud rate live inside the closed-source RF sub-MCU/dongle and are intentionally left untouched.

### 5.5 Fixed Layer Architecture, Programmable Key Logic & Bidirectional RawHID Host Daemon (Part 2 §3)
- **Fixed Layer Stack Contract** *(user-confirmed: ANSI, Windows default on Layer 0, `Mac` detent = Gaming Mode)*:
  - **Layer 0 (`_WIN` — Default Base):** Clean ANSI Windows modifiers (`LGUI`/`Win` next to `LCtrl`, `LAlt` next to `Space`) and standard typing—no Home-Row Mods forced out of the box.
  - **Layer 1 (`_MAC` — Secondary OS Base):** Clean ANSI macOS modifiers (`LAlt`/`Option` next to `LCtrl`, `LGUI`/`Cmd` next to `Space`). Toggled with `Fn + M`, which switches default base layer via a single explicit `set_single_persistent_default_layer()` call on keypress (persists across reboots; never called in loops or RawHID).
  - **Layer 2 (`_GAME` — Opaque Gaming Layer):** **Opaque** standard ANSI alphas and Windows-style bottom-row modifiers (so any Home-Row Mods the user later configures on Layer 0/1 in Vial are cleanly bypassed during gaming with zero tap-hold latency). Activated automatically in RAM when the physical switch is in the `Mac` detent (see §5.7).
  - **Layer 3 (`_FN` — Momentary Function Overlay):** Media, wireless channel selection (`BT1–BT5`, `2.4G`, `USB`), RGB controls, `Fn + Esc` battery bar, `Fn + M` Win/Mac toggle, `CAPS_WORD`, `QK_REP`/`QK_AREP`, `SOCD_TOG`, `SOCD_WS_TOG`, `DEB_TOG`, `Fn + Backspace` = `QK_BOOT`, and guarded `EE_CLR`.
  - **Layers 4..7+ (`_USER0..N`):** Free dynamic layers available in Vial and for RawHID app-profile switching (total 8–16 dynamic layers depending on EEPROM budget).
- **QMK/Vial features compiled in:** `TAP_DANCE_ENABLE`, `COMBO_ENABLE`, `KEY_OVERRIDE_ENABLE`, `CAPS_WORD_ENABLE`, `REPEAT_KEY_ENABLE`, `QMK_SETTINGS`, `PERMISSIVE_HOLD`, `CHORDAL_HOLD`.
- **Defaults:**
  - `Shift + Backspace = Delete` pre-wired via Key Override (editable in Vial).
  - `CAPS_WORD`, `QK_REP`, and `QK_AREP` bound on Layer 3 (`_FN`) and available in Vial.
- **Bidirectional RawHID (`0xFF60`) alongside Vial & 2.4 GHz Fallback *(designer call)*:**
  - Intercept a non-colliding vendor command prefix inside the RawHID receive path before Vial handles unknown commands (exact free opcode verified against `vial-qmk`'s `vial.c` / `via.c`). Because it shares the existing `0xFF60` RawHID interface, it works over wired USB *and* over the 2.4 GHz dongle if the dongle exposes `0xFF60` via `md_raw` (checked in Phase 1).
  - **2.4 GHz contingency:** Even if the stock dongle does not forward `0xFF60`, we still build the firmware vendor RawHID stack and `host/` macOS daemon/CLI for wired sessions (and auto-detect dongle RawHID if present), **and** expose all key runtime toggles (`SOCD_TOG`, `SOCD_WS_TOG`, debounce-profile toggle `DEB_TOG`, and manual layer switches) as Vial-bindable custom keycodes so they remain 100% usable over 2.4 GHz and Bluetooth.
  - All RawHID handlers mutate **RAM state only** (zero EEPROM writes): query keyboard telemetry (layer, transport USB/2.4G/BT, battery %, charging, Gaming Mode, SOCD state, debounce mode), switch active layer / app profile, trigger transient RGB alert overlays, and configure runtime flags.
- **Cross-Platform Companion Daemon & CLI (`host/`, Windows + macOS):**
  - Lightweight Python tool using `hidapi` (installable via venv/pip) with two modes:
    - `cli`: one-shot status query, layer switch, RGB alert trigger, SOCD/debounce toggles.
    - `daemon`: monitors the foreground application (Windows via `ctypes` Win32 `GetForegroundWindow` + process name; macOS via `NSWorkspace`/`osascript`) and sends RAM-only layer-switch or alert packets according to a local JSON config file; auto-reconnects across USB / 2.4 GHz dongle VID/PIDs if both expose `0xFF60`.

### 5.6 Per-Key RGB Matrix Shaders & Battery/Charging Telemetry (Part 2 §4 & §5)
All dynamic overlays run inside `rgb_matrix_indicators_advanced_user()` using RAM state only (`*_noeeprom()`):
- **Active-Bind Layer Masking:** While holding `Fn` (or when an overlay/utility layer is active), turn off `KC_TRNS`/`KC_NO` keys and color-code mapped keys by category (media, wireless/BT/2.4G, RGB, navigation, system/DFU, gaming/SOCD).
- **Per-Layer Clusters:** Highlight `WASD` + Gaming indicator cluster on the Gaming layer; highlight nav/arrow keys on the `Fn`/Nav layer.
- **Compiled-In Reactive Effects:** Enable QMK RGB Matrix reactive effects (reactive splash, multiwide/nexus, typing heatmap, and custom fast-decay reactive effect subject to 256 KB flash budget).
- **`Fn + Esc` Battery Bar (User-requested):**
  - Holding `Fn + Esc` triggers/displays live battery percentage across number-row keys `1` through `0` as a 10-step bar (`1` = 10%, `2` = 20%, ..., `0` = 100%), color-coded green (>50%), amber (21–50%), red (≤20%), cleanly masking other keys while held.
  - Because `Fn + Esc` is the battery bar, **`QK_BOOT` is placed on `Fn + Backspace`** (and `Ctrl + Esc` remains hardware bootmagic at power-on).
- **Clean Charging Indicator:** Remove stock permanent `Esc` color clobber over custom static themes. Charging state is instead surfaced cleanly via the `Fn + Esc` battery view (e.g., animated/pulsing top bar segment while charging) and optional subtle indicator only when RGB is otherwise turned off.

### 5.7 Two-Stage Sleep & Physical Switch Repurposing (Part 2 §5)
- **Two-Stage Idle & Deep Sleep:**
  - **Stage 1 (2 minutes idle):** Disable RGB matrix via `rgb_matrix_disable_noeeprom()` (and cut LED power MOSFET if safe/verified in Phase 1). MCU and 2.4 GHz link remain awake; any keypress transmits immediately without dropping the first key and restores RGB.
  - **Stage 2 (45 minutes idle):** Enter WB32 STOP / RF deep sleep (`lpwr_wb32.c` + verified `MD_SND_CMD_DEVCTRL_SLEEP_*` opcodes from stock disassembly).
- **Physical Win/Mac Switch -> Hardware Gaming Mode:**
  - Verified GPIO/polarity from Phase 1.
  - **Detent assignment (user-confirmed):** Physical **`Mac` detent = Gaming Mode ON**; physical **`Win` detent = Normal Mode** (macOS or Windows base layer as selected by `Fn + M`).
  - Flipping the top-edge switch to the **`Mac` detent** simultaneously (all in RAM, zero EEPROM writes): activates opaque Layer 2 (`_GAME`), enables `A+D` SOCD, blocks `LGUI`/`RGUI` (Win/Cmd) key presses in `process_record_user()`, activates the `WASD`/Gaming RGB cluster shader, and suspends background battery UART polling.
  - Flipping back to the **`Win` detent** cleanly unhooks SOCD (releasing any synthetic press), re-enables GUI/Win/Cmd, disables Layer 2 (`_GAME`), and restores the active base layer (`_WIN` or `_MAC`) and normal RGB theme.
  - **Cold-boot behavior *(designer call)*:** Flash 1 (bring-up) does not engage Gaming Mode/SOCD so first boot is always plain typing. In Flash 2, cold boot honors the physical switch position immediately (so flipping the hardware switch before power-on matches its physical state) and lights the Gaming RGB cluster so active Gaming Mode is unmistakably visible.

---

## 6. Staged Rollout & Verification Strategy

| Stage | Goal | Exit Gate Before Next Stage |
|---|---|---|
| **Phase 0: Backup & Toolchain** | Install `wb32-dfu-updater_cli`, `arm-none-eabi-gcc`, `qmk`; archive official Dark Project ANSI `.hex`; attempt 256 KB dump `stock_backup.bin` from connected DFU board. | Verified 256 KB `stock_backup.bin` (valid Cortex-M3 vector table & SHA-256), **or** confirmed RDP/unreadable fallback to archived official ANSI `.hex` per user approval. |
| **Phase 1: Reverse Engineering** | Disassemble `stock_backup.bin` (Python + Binary Ninja) and write `docs/hardware_map.md`. | Every pin, LED index, UART opcode/baud, switch polarity, and EEPROM flash region verified from stock code. |
| **Phase 2: Flash 1 (Bring-Up)** | Build minimal `vial-qmk` + `westberry/wireless` firmware, run static safety audit (flash bounds, zero Option Byte ops, zero unverified push-pull pins, zero loop EEPROM writes), flash board. | User confirms wired typing, `Esc + Enter` Vial unlock, basic RGB, 2.4 GHz dongle typing, battery read, and `QK_BOOT`/`Ctrl + Esc` DFU re-entry. |
| **Phase 3: Flash 2 (Full Build + Host Daemon)** | Implement all Part 2 features, 2.4 GHz latency optimizations, `Fn + Esc` battery bar, RGB shaders, SOCD, Gaming Mode switch, and Windows/macOS Python RawHID daemon; run static + host tests; flash board. | User confirms wired 1000 Hz + NKRO, 2.4 GHz wireless & latency feel, Vial slots/macros, `Fn + Esc` battery bar, Gaming Mode switch + SOCD, RGB shaders, and RawHID CLI/daemon. |

---

## 7. Left to the Builder

The implementation plan and build phase may settle these engineering details deterministically without coming back to the user:
- Exact MCU variant, GPIO pins, UART peripheral, charging/battery pins, switch polarities, and `g_led_config` mapping (all determined directly from Phase 1 stock disassembly; layout is confirmed ANSI).
- Exact wear-leveling EEPROM backing/logical sizes and macro buffer size (maximized in the 4–8 KB+ target range within the 256 KB flash budget after Flash 2 binary size is measured).
- Exact `MATRIX_IO_DELAY` tuning (validated against hardware without ghosting) and whether a thin custom debounce wrapper is used to allow runtime switching between `asym_eager_defer_pk` (default) and `sym_eager_pk`.
- Exact non-colliding RawHID vendor command ID and 32-byte packet framing shared between firmware and `host/`.
- Exact RGB HSV palette for active-bind categories, layer clusters, and reactive effect selection within flash limits.
- Exact `Fn` layer placement for `CAPS_WORD`, `QK_REP`/`QK_AREP`, `SOCD_TOG`, `Mac/Win` toggle, and `EE_CLR` (with `Fn + Esc` fixed as battery bar and `Fn + Backspace` fixed as `QK_BOOT`).
