# Dark Project ALU81A Terra Nova (V1 / WB32) Custom Firmware Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Safely back up, reverse-engineer, build, audit, and flash custom QMK/Vial + tri-mode wireless firmware (plus a cross-platform Windows/macOS RawHID daemon) for the Dark Project ALU81A Terra Nova (V1, ANSI, WB32) via a 2-flash staged bring-up.

**Architecture:** Extract ground-truth pinouts, matrix, RGB, switch polarities, and UART wireless opcodes from the user's 256 KB stock flash dump (with approved fallback to Dark Project's official ANSI `.hex`). Port `WestberryTech/qmk_westberry` (`tri-mode`) `keyboards/westberry/wireless/` onto `vial-kb/vial-qmk`, prove hardware parity on a minimal **Flash 1 (`bringup`)**, then ship **Flash 2 (`vial`)** with all Part 2 features, WB32-side 2.4 GHz latency optimizations, `Fn + Esc` 1–0 battery bar, Gaming Mode switch repurposing, per-key RGB shaders, and `host/terra_nova_ctl.py`.

**Tech Stack:** C (QMK/Vial, ChibiOS WB32), Python 3 (`hidapi`, `pytest`, Binary Ninja / struct disassembly), ARM GCC (`arm-none-eabi-gcc`), `wb32-dfu-updater_cli`, `qmk` CLI.

**Spec:** [2026-12-05-terra-nova-firmware-design.md](file:///Users/sk/Documents/firmware/docs/superpowers/specs/2026-12-05-terra-nova-firmware-design.md)

## Global Constraints

- Target MCU: Westberry Tech WB32F3G71 / WB32FQ95 (exact variant confirmed in Task 2), ARM Cortex-M3, 256 KB Flash (`0x08000000`–`0x0803FFFF`), ROM DFU `0x342D:0xDFA0`.
- Physical layout: ANSI (6×15 matrix).
- NEVER write to WB32 Option Bytes (`0x1FFFF800`) or set RDP Level 2.
- NEVER drive unverified GPIO pins as Push-Pull HIGH; unknown pins stay Input (floating or weak pull-up).
- NEVER fuzz or send unverified packets over the wireless UART bus; keep stock baud rate and opcodes verbatim.
- NEVER call persistent EEPROM/RGB writes (`eeconfig_update_*`, `dynamic_keymap_set_*`, `rgb_matrix_mode`, `rgb_matrix_sethsv`) inside matrix loops, housekeeping, RGB callbacks, RawHID handlers, or Gaming Mode switch handlers—use `*_noeeprom()` and RAM variables only. (Single exception: explicit user tap of `Fn + M` may call `set_single_persistent_default_layer()` once.)
- Keep `Ctrl + Esc` bootmagic intact at power-on and `QK_BOOT` on `Fn + Backspace`; reserve `Fn + Esc` exclusively for the `1–0` (10%–100%) battery bar.
- Fixed layer stack: Layer 0 `_WIN` (default base), Layer 1 `_MAC` (`Fn + M` toggle), Layer 2 `_GAME` (opaque gaming layer activated by physical `Mac` detent), Layer 3 `_FN` (momentary), Layers 4..N (free dynamic Vial/RawHID layers).
- Always run `tools/safety_audit.py` and confirm PASS before any `wb32-dfu-updater_cli` flash command.

## Review Focus

1. **SOCD stuck-key release on disable or Gaming-switch flip-off while holding `A + D`:** Turning off SOCD or flipping the physical switch from `Mac` to `Win` while both keys are held must release synthetic state cleanly so neither `A` nor `D` stays stuck pressed. *(Pinned in Task 6 `tests/test_socd.c`.)*
2. **Stuck `LGUI`/`RGUI` when flipping Gaming Mode ON while holding `Win`/`Cmd`:** Blocking GUI press events must still allow an already-held GUI release to pass through so `Win`/`Cmd` never locks down. *(Pinned in Task 6 `tests/test_socd.c`.)*
3. **2.4 GHz NKRO overflow clear transition (7 keys -> 6 keys):** Skipping redundant unchanged all-zero `0xA2` packets must still emit one clearing all-zero `0xA2` packet whenever the overflow bitmap transitions from non-zero to zero. *(Pinned in Task 6 `tests/test_wls_nkro_opt.c`.)*
4. **Flash/EEPROM overlap or accidental hot-path EEPROM write:** Any build whose `.bin` collides with the wear-leveling backing sector or introduces non-`_noeeprom` / `eeconfig_update_*` calls in hot paths must fail pre-flash audit before DFU flashing. *(Pinned in Task 3 `tools/test_safety_audit.py`.)*
5. **Vial RawHID opcode collision or missing/non-RawHID 2.4 GHz dongle:** Vendor RawHID command prefix (`0xFC`) must never shadow VIA/Vial opcodes (`0x00..0x1F`, `0xFE`), and `host/terra_nova_ctl.py` must reconnect/exit cleanly without crashing if the dongle does not expose `0xFF60`. *(Pinned in Task 9 `tests/test_rawhid_protocol.py`.)*

---

### Task 1: Phase 0 — Repo Init, Toolchain Install, Stock Flash Backup & Official ANSI Archive

**Files:**
- Create: `.gitignore`
- Create: `backups/Terra Nova_ansi_vial_V0017_20250218.hex`
- Create: `backups/stock_backup.bin` *(unless live `-U` readback is blocked by RDP)*
- Create: `backups/SHA256SUMS.txt`
- Create: `backups/dongle_usb_report.txt`

**Interfaces:**
- Consumes: Connected keyboard in DFU (`0x342D:0xDFA0`) and optional connected 2.4 GHz dongle.
- Produces: Verified stock binary (`backups/stock_backup.bin` or fallback `backups/Terra Nova_ansi_vial_V0017_20250218.hex`) and installed toolchain (`wb32-dfu-updater_cli`, `arm-none-eabi-gcc`, `qmk`, `pytest`).

- [ ] **Step 1: Initialize git repo in `/Users/sk/Documents/firmware` and add `.gitignore`**

Create `.gitignore` ignoring `vial-qmk/`, `.venv/`, `__pycache__/`, `*.bin`, `*.elf`, and `backups/stock_backup.bin` (keep checksums, official `.hex` reference optional/local, docs, `tools/`, `tests/`, `host/`, and `firmware/` natively git-tracked). Initialize git (`git init`) and commit the design doc and plan.

- [ ] **Step 2: Install required CLI tools via Homebrew and Python venv**

Run:
```bash
brew install wb32-dfu-updater_cli arm-none-eabi-gcc
python3 -m venv .venv
.venv/bin/pip install qmk pytest hidapi capstone
```
Verify: `which wb32-dfu-updater_cli arm-none-eabi-gcc && .venv/bin/qmk --version && .venv/bin/pytest --version` exits 0.

- [ ] **Step 3: Archive official Dark Project ANSI `.hex`**

Download `https://darkproject.eu/api/files/55dd60e5-839c-409e-a4ba-5092b24dcc1a` (or copy from scratch), unzip `Terra Nova_ansi_vial_V0017_20250218.hex` into `backups/`, and record its SHA-256 in `backups/SHA256SUMS.txt`.

- [ ] **Step 4: Attempt live 256 KB stock dump from connected DFU board**

Run:
```bash
wb32-dfu-updater_cli -s 0x08000000 -U backups/stock_backup.bin --upload-size 262144
```
Check with Python:
- Size is `262144` bytes.
- Vector 0 (`SP`) is in `0x20000000..0x20010000` and Vector 1 (`Reset_Handler`) is in `0x08000000..0x0803FFFF` (odd Thumb address).
- If valid: append SHA-256 of `backups/stock_backup.bin` to `backups/SHA256SUMS.txt`.
- If blocked by RDP / blank `0xFF` / non-zero error: log exact output in `backups/SHA256SUMS.txt` and mark official `backups/Terra Nova_ansi_vial_V0017_20250218.hex` as Phase 1 analysis and recovery source per user-approved fallback policy.

- [ ] **Step 5: Snapshot live USB / HID descriptors of any connected 2.4 GHz dongle**

Run `ioreg -c IOUSBHostDevice -r -l -w 0` and `ioreg -c IOHIDDevice -r -l -w 0` filtered for non-Apple USB devices and save to `backups/dongle_usb_report.txt` (recording whether `UsagePage 0xFF60` is present on the dongle if enumerated).

- [ ] **Step 6: Commit Phase 0 metadata**

```bash
git add .gitignore docs/ backups/SHA256SUMS.txt backups/dongle_usb_report.txt
git commit -m "chore: init workspace, design doc, plan, and Phase 0 backup verification"
```

---

### Task 2: Phase 1 — Reverse-Engineer Stock Binary -> `docs/hardware_map.md`

**Files:**
- Create: `tools/analyze_stock.py`
- Create: `docs/hardware_map.md`

**Interfaces:**
- Consumes: `backups/stock_backup.bin` (and/or `backups/Terra Nova_ansi_vial_V0017_20250218.hex`).
- Produces: `docs/hardware_map.md` with verified constants for Tasks 3, 4, 5, 7, 8:
  - `MCU`, `FLASH_SIZE`, `EEPROM_BACKING_ADDR`, `EEPROM_SIZE`
  - `MATRIX_ROW_PINS[6]`, `MATRIX_COL_PINS[15]`, `DIODE_DIRECTION`, `BOOTMAGIC_COORDS`
  - `RGB_DRIVER`, `RGB_DATA_PIN`, `RGB_POWER_PIN`, `RGB_POWER_ACTIVE_LEVEL`, `RGB_MAX_BRIGHTNESS`, `LED_COUNT`, `g_led_config` table
  - `UART_PERIPH`, `UART_TX_PIN`, `UART_RX_PIN`, `UART_AF`, `UART_BAUD`, `WLS_WAKE_PINS`, verified opcode table
  - `BAT_SOURCE` (module UART vs ADC pin), `USB_VBUS_PIN`, `CHG_STAT_PIN`, `MODE_SW_PINS`, `OS_SW_PIN` + `WIN_DETENT_LEVEL` / `MAC_DETENT_LEVEL`
  - `USB_VID`, `USB_PID`, `STOCK_DEBOUNCE_TYPE`, `STOCK_DEBOUNCE_MS`

- [ ] **Step 1: Write `tools/analyze_stock.py` using `capstone` (and Binary Ninja CLI/Python if helpful) to inspect the stock Cortex-M3 image**

Script accepts `--bin` or `--hex`, converts to flat `0x08000000` image, and extracts:
1. Vector table, IRQ handlers enabled (identifying which USART/UART/SPI/TIM/EXTI/ADC peripherals are active!).
2. XZ-compressed Vial JSON (`0xFD 0x37 0x7A 0x58 0x5A 0x00`), USB device/HID descriptors (`VID`, `PID`, `bInterval`, `MaxPacketSize`), and `Terra Nova BT1..BT5` / `Dongle` strings.
3. Disassembly around WB32 peripheral base addresses (`GPIOA..D`, `RCC`/`ANCTL`, `UART1..3`, `SPI`, `ADC`, `EXTI`) to locate exact `palSetPadMode` / `setPinOutput` / `writePin` / matrix row & col pin tables (`pal_line_t` encoded as `(port << 4) | pin` or ChibiOS `WB32` line encoding), LED matrix lookup table (`g_led_config`), UART init baud/pins, wireless command dispatcher (`0xA1..0xAF`, `0x5A..0x61`), bootmagic scan, and switch/charging GPIO reads.

- [ ] **Step 2: Run `tools/analyze_stock.py` against `backups/stock_backup.bin` and cross-check with `backups/Terra Nova_ansi_vial_V0017_20250218.hex`**

Run: `.venv/bin/python tools/analyze_stock.py --hex "backups/Terra Nova_ansi_vial_V0017_20250218.hex"` (and `--bin backups/stock_backup.bin` if dumped).
Use Binary Ninja (`/Applications/Binary Ninja.app`) or targeted Capstone disassembly scripts to confirm any ambiguous GPIO init, switch polarity, charging LED logic, or `g_led_config` array with 100% certainty.

- [ ] **Step 3: Write `docs/hardware_map.md` with exact addresses/evidence for every verified pin and protocol detail**

Every pin listed in `docs/hardware_map.md` MUST cite the exact flash address (`0x0800xxxx`) from the stock binary proving its function and active level. Explicitly list an `ALLOWED_OUTPUT_PINS` machine-readable section (YAML/JSON fenced block) that `tools/safety_audit.py` will parse.

- [ ] **Step 4: Commit Phase 1 tools and hardware map**

```bash
git add tools/analyze_stock.py docs/hardware_map.md
git commit -m "docs: add stock binary analyzer and verified Terra Nova hardware map"
```

---

### Task 3: Pre-Flash Static Safety Auditor (`tools/safety_audit.py`)

**Files:**
- Create: `tools/safety_audit.py`
- Create: `tools/test_safety_audit.py`

**Interfaces:**
- Consumes: `docs/hardware_map.md` (`ALLOWED_OUTPUT_PINS`, `FLASH_SIZE`), compiled firmware `.bin`, and keyboard C source directory.
- Produces: CLI `safety_audit.py --hardware-map docs/hardware_map.md --bin <path> --src-dir <dir> --eeprom-backing <bytes>` exiting `0` on full pass and non-zero with specific violation list on failure.

- [ ] **Step 1: Write failing unit tests in `tools/test_safety_audit.py`**

```python
def test_rejects_binary_overlapping_eeprom_backing(tmp_path):
    # 256 KB flash, 16 KB backing -> max binary = 240 KB - 4 KB margin = 236 KB
    res = audit_flash_bounds(bin_size=242 * 1024, flash_size=256 * 1024, eeprom_backing=16 * 1024)
    assert not res.ok and "EEPROM" in res.errors[0]

def test_rejects_option_bytes_address_in_source(tmp_path):
    src = tmp_path / "bad.c"
    src.write_text("volatile uint32_t *ob = (uint32_t *)0x1FFFF800;\n")
    res = audit_sources(tmp_path, allowed_output_pins={"A0", "B13"})
    assert not res.ok and "0x1FFFF800" in res.errors[0]

def test_rejects_unverified_gpio_push_pull_output(tmp_path):
    src = tmp_path / "bad_gpio.c"
    src.write_text("void init(void) { setPinOutput(C15); writePinHigh(C15); }\n")
    res = audit_sources(tmp_path, allowed_output_pins={"A0", "B13"})
    assert not res.ok and "C15" in res.errors[0]

def test_rejects_persistent_eeprom_write_in_hot_path(tmp_path):
    src = tmp_path / "bad_rgb.c"
    src.write_text(
        "bool rgb_matrix_indicators_advanced_user(uint8_t a, uint8_t b) {\n"
        "    rgb_matrix_sethsv(0, 255, 255);\n"
        "    return false;\n"
        "}\n"
    )
    res = audit_sources(tmp_path, allowed_output_pins={"A0", "B13"})
    assert not res.ok and "rgb_matrix_sethsv" in res.errors[0]

def test_accepts_noeeprom_in_hot_path_and_verified_output_pin(tmp_path):
    src = tmp_path / "good.c"
    src.write_text(
        "void keyboard_post_init_kb(void) { setPinOutput(B13); writePinHigh(B13); }\n"
        "bool rgb_matrix_indicators_advanced_user(uint8_t a, uint8_t b) {\n"
        "    rgb_matrix_sethsv_noeeprom(0, 255, 255);\n"
        "    return false;\n"
        "}\n"
    )
    res = audit_sources(tmp_path, allowed_output_pins={"B13"})
    assert res.ok
```

- [ ] **Step 2: Run tests to verify failure**

Run: `.venv/bin/pytest tools/test_safety_audit.py -v`
Expected: FAIL (`ImportError` / module not found).

- [ ] **Step 3: Implement `tools/safety_audit.py`**

Implement `AuditResult`, `parse_allowed_output_pins(hw_map_path)`, `audit_flash_bounds(bin_size, flash_size, eeprom_backing, min_margin=4096)`, `audit_sources(src_dir, allowed_output_pins)`, and `main()` CLI:
- Verifies binary size + `eeprom_backing` + `min_margin` <= `flash_size` (`262144`) and verifies ARM vector table (`SP` in `0x2000xxxx`, `Reset_Handler` in `0x0800xxxx`).
- Scans all `.c`/`.h` files under `src_dir` for forbidden Option Bytes / RDP tokens (`0x1FFFF800`, `FLASH_OB`, `OB_RDP`, `RDP_Level_2`).
- Extracts all `setPinOutput*`/`writePinHigh`/`palSetPadMode(..., PAL_MODE_OUTPUT_PUSHPULL)` pin arguments and rejects any pin not in `allowed_output_pins` (with comments stripped).
- Parses hot-path function bodies (`matrix_scan_*`, `housekeeping_task_*`, `rgb_matrix_indicators_*`, `raw_hid_receive_*`, `gaming_mode_*`, `wireless_*_task`) and flags any calls to `eeconfig_update_*`, `dynamic_keymap_set_*`, `rgb_matrix_mode(`, `rgb_matrix_sethsv(`, `rgb_matrix_enable(`, `rgb_matrix_disable(`, `set_single_persistent_default_layer(`.

- [ ] **Step 4: Run tests to verify pass**

Run: `.venv/bin/pytest tools/test_safety_audit.py -v`
Expected: 5/5 PASS.

- [ ] **Step 5: Commit safety auditor**

```bash
git add tools/safety_audit.py tools/test_safety_audit.py
git commit -m "feat: add pre-flash static safety auditor and unit tests"
```

---

### Task 4: Phase 2a — Set Up `vial-qmk` & Port `WestberryTech/qmk_westberry` Wireless Stack

**Files:**
- Create: `firmware/westberry/wireless/{wireless.mk,wireless.c,wireless.h,module.c,module.h,smsg.c,smsg.h,transport.c,transport.h,lowpower.c,lowpower.h,lpwr_wb32.c,md_raw.c,md_raw.h}`
- Create: `vial-qmk/` *(gitignored shallow clone of `vial-kb/vial-qmk`, with `vial-qmk/keyboards/westberry/wireless` symlinked to `firmware/westberry/wireless`)*

**Interfaces:**
- Consumes: `docs/hardware_map.md` (verified UART opcodes, baud rate, WB32 MCU/ChibiOS details).
- Produces: Compilable `westberry/wireless` subsystem tracked in `firmware/westberry/wireless/` and symlinked into `vial-qmk/keyboards/westberry/wireless`, exporting `wireless_init()`, `wireless_devs_change()`, `wireless_get_current_devs()`, `wireless_task()`, `md_getp_state()`, `md_getp_bat()`, `md_inquire_bat()`, `lpwr_*()`, and `md_raw` RawHID forwarding bridge.

- [ ] **Step 1: Clone `vial-kb/vial-qmk` into `vial-qmk/` and initialize required submodules**

Run:
```bash
git clone --depth 1 https://github.com/vial-kb/vial-qmk.git vial-qmk
cd vial-qmk && git submodule update --init --depth 1 lib/chibios lib/chibios-contrib lib/printf
```
Verify WB32 platform support exists in `vial-qmk/platforms/chibios/boards/` (`WB32_FQ95` / `WB32_F3G71`). If `vial-qmk`'s `lib/chibios-contrib` lacks any WB32 low-power symbol required by `lpwr_wb32.c`, check `WestberryTech/ChibiOS-Contrib` (`chibios-21.11.x-wb`) and reconcile cleanly.

- [ ] **Step 2: Fetch `keyboards/westberry/wireless/*` into `firmware/westberry/wireless/` and symlink into `vial-qmk/`**

Copy all 14 files from `WestberryTech/qmk_westberry@tri-mode:keyboards/westberry/wireless/` into `firmware/westberry/wireless/`, then create symlink `ln -sfn /Users/sk/Documents/firmware/firmware/westberry/wireless vial-qmk/keyboards/westberry/wireless`.

- [ ] **Step 3: Reconcile `westberry/wireless` with `vial-qmk` APIs & `docs/hardware_map.md`**

- Verify `uart.h` / `uart_init` / `uart_transmit` / `uart_available` / `uart_read` signatures against `vial-qmk/drivers/uart.h` and WB32 ChibiOS `SERIAL_DRIVER` (`SD1`/`SD2`/`SD3` matching `docs/hardware_map.md`).
- Reconcile `md_raw.c` / `md_raw.h` with `vial-qmk`'s `raw_hid_send()` / `raw_hid_receive()` so Vial & vendor RawHID work over USB and (when supported) over 2.4 GHz `MD_SND_CMD_RAW`/`MD_REV_CMD_RAW`.
- Cross-check every opcode constant in `module.h` (`0xA1..0xAF`, `0x5A..0x61`) and default `MD_BAUD_RATE` against `docs/hardware_map.md` (keeping stock protocol 100% verbatim for Flash 1).
- Check `vial-qmk/quantum/via.h` and `vial-qmk/quantum/vial.h` to confirm `0xFC` is unused as the vendor RawHID command prefix for Task 9.

- [ ] **Step 4: Commit the ported wireless driver**

Record the exact `vial-qmk` commit SHA in `docs/hardware_map.md`, then:
```bash
git add firmware/westberry/wireless/ docs/hardware_map.md
git commit -m "feat: port Westberry tri-mode wireless stack for vial-qmk"
```

---

### Task 5: Phase 2b — Board Definition (`darkproject/terra_nova`) & Flash 1 Hardware Bring-Up

**Files:**
- Create: `firmware/darkproject/terra_nova/keyboard.json`
- Create: `firmware/darkproject/terra_nova/config.h`
- Create: `firmware/darkproject/terra_nova/halconf.h`
- Create: `firmware/darkproject/terra_nova/mcuconf.h`
- Create: `firmware/darkproject/terra_nova/rules.mk`
- Create: `firmware/darkproject/terra_nova/terra_nova.h`
- Create: `firmware/darkproject/terra_nova/terra_nova.c`
- Create: `firmware/darkproject/terra_nova/keymaps/bringup/{config.h,rules.mk,vial.json,keymap.c}`
- Symlink: `vial-qmk/keyboards/darkproject/terra_nova` -> `firmware/darkproject/terra_nova`

**Interfaces:**
- Consumes: `docs/hardware_map.md`, `firmware/westberry/wireless/*` (Task 4), `tools/safety_audit.py` (Task 3).
- Produces: Audited Flash 1 binary `vial-qmk/darkproject_terra_nova_bringup.bin` and verified board HAL hooks (`terra_nova_read_os_switch()`, `terra_nova_read_mode_switch()`, `terra_nova_is_charging()`, `terra_nova_get_battery_pct()`, `terra_nova_set_rgb_power(bool)`).

- [ ] **Step 1: Create board definition files in `firmware/darkproject/terra_nova/` and symlink into `vial-qmk/`**

- `keyboard.json`: Verified `processor` (`WB32F3G71` or `WB32FQ95`), `bootloader: "wb32-dfu"`, `usb` (`0x342D` / `0xE40B`), exact ANSI 6×15 `matrix_pins` & `diode_direction`, `ws2812`/`rgb_matrix` driver & LED count, `wear_leveling` `embedded_flash` EEPROM, and `LAYOUT_ansi_81` layout.
- `halconf.h` & `mcuconf.h`: Enable exact WB32 serial/UART peripheral (and SPI/ADC if used by stock) from `docs/hardware_map.md`.
- `terra_nova.c` / `terra_nova.h`:
  - `bootmagic_scan()` override checking exact **`Ctrl + Esc`** matrix coordinates so user's DFU muscle memory stays 100% intact.
  - `keyboard_pre_init_kb()` / `keyboard_post_init_kb()`: Configure ONLY verified output pins (e.g., LED power gate MOSFET), leave all unverified pins Input, initialize `wireless_init()`, poll physical tri-mode switch (`USB` / `2.4G` / `BT`) and call `wireless_devs_change()`.
  - Export clean board helper functions: `terra_nova_read_os_switch(void)`, `terra_nova_read_mode_switch(void)`, `terra_nova_is_charging(void)`, `terra_nova_get_battery_pct(void)`, `terra_nova_set_rgb_power(bool on)` (and `g_led_config` verified from stock).
- Create symlink `ln -sfn /Users/sk/Documents/firmware/firmware/darkproject/terra_nova vial-qmk/keyboards/darkproject/terra_nova`.

- [ ] **Step 2: Create minimal Flash 1 bring-up keymap (`firmware/darkproject/terra_nova/keymaps/bringup/`)**

- `vial.json`: ANSI 81-key layout matching `keyboard.json` with `lighting: "vialrgb"`.
- `config.h`: `VIAL_KEYBOARD_UID`, `VIAL_UNLOCK_COMBO_ROWS/COLS` for **`Esc + Enter`**, `DYNAMIC_KEYMAP_LAYER_COUNT 4`, conservative stock-parity debounce & wireless timeouts, NO SOCD / NO Gaming Mode on boot.
- `keymap.c`: Plain ANSI Windows Layer 0, basic `Fn` layer with `BT1–BT5` / `2.4G` / `USB`, RGB toggle, and `Fn + Backspace = QK_BOOT`.

- [ ] **Step 3: Compile Flash 1 and run `tools/safety_audit.py`**

Run:
```bash
QMK_HOME=/Users/sk/Documents/firmware/vial-qmk .venv/bin/qmk compile -kb darkproject/terra_nova -km bringup
.venv/bin/python tools/safety_audit.py \
  --hardware-map docs/hardware_map.md \
  --bin vial-qmk/darkproject_terra_nova_bringup.bin \
  --src-dir firmware/darkproject/terra_nova \
  --eeprom-backing <backing_bytes_from_config>
```
Expected: Clean compile (zero warnings in `terra_nova/`), `safety_audit.py` exits `0` (`PASS`).

- [ ] **Step 4: Flash 1 to connected DFU board and run user hardware bring-up checklist**

Run:
```bash
wb32-dfu-updater_cli -t -s 0x08000000 -D vial-qmk/darkproject_terra_nova_bringup.bin
```
Ask the user to test and report on:
1. Wired USB typing (all rows/cols + modifiers).
2. Vial Web/App recognition & `Esc + Enter` unlock.
3. Basic RGB matrix lighting & brightness.
4. 2.4 GHz dongle wireless typing (and reconnect) + Bluetooth pairing/typing.
5. Physical Win/Mac switch & battery readout check (if visible) + `Fn + Backspace` (`QK_BOOT`) / `Ctrl + Esc` DFU re-entry confirmation.
Fix any pin/polarity discrepancy found on real hardware before starting Task 6.

- [ ] **Step 5: Commit Flash 1 board definition and bring-up keymap**

```bash
git add docs/ firmware/darkproject/terra_nova/
git commit -m "feat: add verified Terra Nova board definition and Flash 1 bring-up keymap"
```

---

### Task 6: Phase 3a — Pure Testable Logic: SOCD Cleaner & 2.4 GHz Wireless Latency Optimizations

**Files:**
- Create: `firmware/darkproject/terra_nova/keymaps/vial/socd.h`
- Create: `firmware/darkproject/terra_nova/keymaps/vial/socd.c`
- Create: `tests/test_socd.c`
- Modify: `firmware/westberry/wireless/wireless.c`
- Modify: `firmware/westberry/wireless/wireless.h`
- Modify: `firmware/westberry/wireless/module.c`
- Create: `tests/test_wls_nkro_opt.c`

**Interfaces:**
- Consumes: Standard C99/stdint types (host-testable without QMK runtime via thin callback/mock seam).
- Produces:
  - `socd_state_t`, `socd_init(socd_state_t *s)`, `socd_set_enabled(socd_state_t *s, bool ad_en, bool ws_en, socd_emit_fn emit)`, `socd_process_key(socd_state_t *s, uint16_t keycode, bool pressed, socd_emit_fn emit) -> bool`
  - `gui_lock_state_t`, `gui_lock_process(gui_lock_state_t *g, uint16_t keycode, bool pressed) -> bool`
  - `wls_nkro_should_send_overflow(uint8_t prev[14], const uint8_t curr[14]) -> bool`
  - `wireless_set_gaming_mode(bool active)`, `wireless_is_gaming_mode(void) -> bool`

- [ ] **Step 1: Write failing host C unit tests in `tests/test_socd.c`**

Cover:
1. `A` down -> `D` down -> emits `A` up + `D` down (last-input priority); `D` up while `A` still physically held -> re-emits `A` down.
2. Same behavior for `W` + `S` only when `ws_en == true`; ignored when `ws_en == false`.
3. **Review Focus #1:** Hold `A` then hold `D` (so `A` is suppressed, `D` is emitted), then call `socd_set_enabled(s, false, false, emit)` -> cleanly reconciles active keys and resets internal held tracking so releasing `A`/`D` leaves zero stuck keys.
4. **Review Focus #2:** Hold `LGUI` (`pressed=true`) BEFORE Gaming Mode activates (`gui_lock = true`), then release `LGUI` (`pressed=false`) -> release MUST pass through (`returns true`) so `Win`/`Cmd` never gets stuck; subsequent `LGUI` presses while locked MUST be dropped (`returns false`).

- [ ] **Step 2: Run `tests/test_socd.c` to verify failure**

Run: `cc -Wall -Wextra -Werror -Itests -Ifirmware/darkproject/terra_nova/keymaps/vial tests/test_socd.c firmware/darkproject/terra_nova/keymaps/vial/socd.c -o /tmp/test_socd && /tmp/test_socd`
Expected: FAIL (files not created yet).

- [ ] **Step 3: Implement `socd.h` and `socd.c` and verify tests pass**

Implement both `socd_*` and `gui_lock_*` cleanly in `socd.h`/`socd.c`. Re-run host compiler + `/tmp/test_socd`.
Expected: All assertions PASS with zero warnings.

- [ ] **Step 4: Write failing host C unit tests in `tests/test_wls_nkro_opt.c`**

Cover:
1. All-zero `prev` and all-zero `curr` (normal ≤6-key press) -> `wls_nkro_should_send_overflow()` returns `false` (skips useless 16-byte `0xA2` packet!).
2. All-zero `prev` -> non-zero `curr` (7th key pressed) -> returns `true` and updates `prev`.
3. Same non-zero `prev` -> identical non-zero `curr` (e.g., 1st key changed, 7th key unchanged) -> returns `false`.
4. **Review Focus #3:** Non-zero `prev` -> all-zero `curr` (7th key released back to ≤6 keys) -> MUST return `true` (sends clearing `0xA2` packet) and update `prev` to zero; subsequent all-zero -> returns `false`.

- [ ] **Step 5: Implement 2.4 GHz WB32-side optimizations in `firmware/westberry/wireless/{wireless.h,wireless.c,module.c}`**

1. In `wireless.c`: use `wls_nkro_should_send_overflow()` inside `wireless_send_nkro()` to skip unchanged overflow `0xA2` frames (reset cached `prev` on `wireless_devs_change()` / disconnect).
2. In `module.c`:
   - In `md_main_task()`: call `md_receive_msg_task()` **before** `md_send_pkt_task()`.
   - In `md_send_kb()` / `md_send_nkro()` / `md_send_mouse()` / `md_send_consumer()`: after `smsg_push()`, call `md_send_pkt_task()` immediately if `smsg_get_state() == smsg_state_free` so packets transmit without waiting for housekeeping/RGB.
3. In `wireless.c` / `wireless.h`: expose `wireless_set_gaming_mode(bool active)` and `wireless_is_gaming_mode(void)`, and defer periodic `md_inquire_bat()` while `last_input_activity_elapsed() < 500` or `wireless_is_gaming_mode()` is true.

- [ ] **Step 6: Run both C test suites**

Run `test_socd` and `test_wls_nkro_opt`.
Expected: 100% PASS with `-Wall -Wextra -Werror`.

- [ ] **Step 7: Commit SOCD and 2.4 GHz wireless optimizations**

```bash
git add tests/test_socd.c tests/test_wls_nkro_opt.c \
  firmware/darkproject/terra_nova/keymaps/vial/socd.* \
  firmware/westberry/wireless/{wireless.h,wireless.c,module.c}
git commit -m "feat: add unit-tested SOCD/GUI-lock and WB32 2.4GHz UART latency optimizations"
```

---

### Task 7: Phase 3b — Full `vial` Keymap: Unlocks, 1000 Hz, g3ms Moonstone Debounce, Fixed Layers, Gaming Switch & Two-Stage Sleep

**Files:**
- Create: `firmware/darkproject/terra_nova/keymaps/vial/config.h`
- Create: `firmware/darkproject/terra_nova/keymaps/vial/rules.mk`
- Create: `firmware/darkproject/terra_nova/keymaps/vial/vial.json`
- Create: `firmware/darkproject/terra_nova/keymaps/vial/custom_debounce.c`
- Create: `firmware/darkproject/terra_nova/keymaps/vial/keymap.c`

**Interfaces:**
- Consumes: `terra_nova.h` (Task 5), `socd.h` (Task 6), `rgb_shaders.h` (Task 8), `rawhid_vendor.h` (Task 9).
- Produces:
  - Fixed layer enum: `_WIN = 0`, `_MAC = 1`, `_GAME = 2`, `_FN = 3`, `_USER0..N` (total `DYNAMIC_KEYMAP_LAYER_COUNT` 8–12).
  - Custom keycodes (also declared in `vial.json` `customKeycodes`): `TN_BAT_BAR` (`Fn + Esc`), `TN_OS_TOG` (`Fn + M`), `TN_SOCD_TOG`, `TN_SOCD_WS_TOG`, `TN_DEB_TOG`, `TN_USB`, `TN_2G4`, `TN_BT1..TN_BT5`.
  - Runtime getters/setters in RAM for `rawhid_vendor.c` and `rgb_shaders.c`: `tn_is_gaming_mode()`, `tn_is_bat_bar_active()`, `tn_get_socd_flags()`, `tn_set_socd_flags(bool ad, bool ws)`, `tn_get_debounce_mode()`, `tn_set_debounce_mode(uint8_t mode)`.

- [ ] **Step 1: Configure `keymaps/vial/config.h`, `rules.mk`, and `vial.json`**

- **Vial unlocks & EEPROM:** `VIAL_UNLOCK_COMBO` = `Esc + Enter`; `DYNAMIC_KEYMAP_LAYER_COUNT 8` (or up to 12 if EEPROM fits ≥4 KB macros); `DYNAMIC_KEYMAP_MACRO_EEPROM_SIZE` maximized in 4,096–8,192+ byte range via sized `WEAR_LEVELING_LOGICAL_SIZE` / `WEAR_LEVELING_BACKING_SIZE`; `VIAL_TAP_DANCE_ENTRIES 32`, `VIAL_COMBO_ENTRIES 32`, `VIAL_KEY_OVERRIDE_ENTRIES 32`; `VIALRGB_ENABLE = yes`; restored safe `RGB_MATRIX_MAXIMUM_BRIGHTNESS` verified from Task 2.
- **Polling & scan:** `USB_POLLING_INTERVAL_MS 1`, `QMK_KEYS_PER_SCAN 12`, tuned `MATRIX_IO_DELAY` (verified against Task 5 hardware scan), `FORCE_NKRO` default on USB while preserving standard 6KRO boot protocol fallback.
- **Programmable logic:** Enable `TAP_DANCE_ENABLE`, `COMBO_ENABLE`, `KEY_OVERRIDE_ENABLE`, `CAPS_WORD_ENABLE`, `REPEAT_KEY_ENABLE`, `QMK_SETTINGS`, `PERMISSIVE_HOLD`, `CHORDAL_HOLD`, `LTO_ENABLE`.
- **Two-stage sleep:** Configure Stage 1 RGB auto-off at `120000` ms (2 min, RAM-only `rgb_matrix_disable_noeeprom()`) and Stage 2 MCU/RF STOP deep sleep at `2700000` ms (45 min) using verified `MD_SND_CMD_DEVCTRL_SLEEP_*` commands from Task 2.
- Declare all custom keycodes cleanly in `vial.json` so they show readable labels (`BAT%`, `OS SW`, `SOCD`, `SOCD WS`, `DEBOUNCE`, `USB`, `2.4G`, `BT1..BT5`) inside Vial GUI.

- [ ] **Step 2: Implement `custom_debounce.c` (`DEBOUNCE_TYPE = custom`)**

Implement a minimal, fast per-key debounce engine (5 ms default) supporting two runtime RAM modes:
- Mode `0` (default, optimized for **g3ms Moonstone**): **`asym_eager_defer_pk`** (0 ms actuation press latency + 5 ms deferred release to reject Moonstone leaf-bounce/chatter).
- Mode `1` (selectable via `TN_DEB_TOG` or RawHID): **`sym_eager_pk`** (0 ms press + 0 ms release with 5 ms lockout).
Export `tn_get_debounce_mode(void)` and `tn_set_debounce_mode(uint8_t mode)` (RAM-only, resets per-key timers cleanly on switch).

- [ ] **Step 3: Implement `keymaps/vial/keymap.c`**

- Populate layers:
  - `_WIN` (Layer 0): Clean ANSI Windows base layer.
  - `_MAC` (Layer 1): Clean ANSI macOS base layer (`LALT`/`LGUI` swapped).
  - `_GAME` (Layer 2): **Opaque** standard ANSI alphas & Windows bottom-row modifiers (explicit keycodes, no `KC_TRNS` on typing/modifier keys, `MO(_FN)` preserved on `Fn`).
  - `_FN` (Layer 3): `Esc` -> `TN_BAT_BAR`, `Backspace` -> `QK_BOOT`, `M` -> `TN_OS_TOG`, `1–5` -> `TN_BT1..TN_BT5`, `6`/`R` -> `TN_2G4`, `7`/`T` -> `TN_USB`, media keys, RGB controls, `CAPS_WORD`, `QK_REP`/`QK_AREP`, `TN_SOCD_TOG`, `TN_SOCD_WS_TOG`, `TN_DEB_TOG`, and guarded `EE_CLR`.
  - `_USER0.._USER3` (Layers 4..7): All `_______` (`KC_TRNS`), ready for Vial / RawHID app profiles.
- Pre-wire default `Shift + Backspace = Delete` Key Override (editable in Vial).
- Poll physical Win/Mac switch in `housekeeping_task_user()` (and read once in `keyboard_post_init_user()` so cold boot honors physical detent):
  - **`Mac` detent -> Gaming Mode ON:** `layer_on(_GAME)`, enable `A+D` SOCD, enable `gui_lock`, `wireless_set_gaming_mode(true)` (all RAM-only!).
  - **`Win` detent -> Gaming Mode OFF:** `socd_set_enabled(..., false, ...)` (clean release!), disable `gui_lock`, `layer_off(_GAME)`, `wireless_set_gaming_mode(false)`.
- `TN_OS_TOG` (`Fn + M`): toggles between `_WIN` and `_MAC` with one single `set_single_persistent_default_layer()` call on press.
- `TN_BAT_BAR` (`Fn + Esc`): on press sets `bat_bar_active = true` and triggers immediate `md_inquire_bat()`; on release sets `bat_bar_active = false`.
- Stage 1 idle timer: tracks `last_input_activity_elapsed()`; turns RGB off with `rgb_matrix_disable_noeeprom()` (and optional verified LED power gate) at 2 min without sleeping radio, restores immediately on next keypress (`process_record_user()`) without dropping the key.

- [ ] **Step 4: Commit `keymaps/vial/` core configuration and keymap**

```bash
git add firmware/darkproject/terra_nova/keymaps/vial/{config.h,rules.mk,vial.json,custom_debounce.c,keymap.c}
git commit -m "feat: add full vial keymap with layers, g3ms Moonstone debounce, Gaming switch, and two-stage sleep"
```

---

### Task 8: Phase 3c — Per-Key RGB Shaders, `Fn + Esc` 1–0 Battery Bar & Clean Charging Telemetry

**Files:**
- Create: `firmware/darkproject/terra_nova/keymaps/vial/rgb_shaders.h`
- Create: `firmware/darkproject/terra_nova/keymaps/vial/rgb_shaders.c`
- Modify: `firmware/darkproject/terra_nova/keymaps/vial/config.h` *(enable compiled-in reactive RGB Matrix effects)*
- Modify: `firmware/darkproject/terra_nova/keymaps/vial/keymap.c` *(hook `rgb_matrix_indicators_advanced_user`)*

**Interfaces:**
- Consumes: `terra_nova_get_battery_pct()`, `terra_nova_is_charging()`, `tn_is_gaming_mode()`, `tn_is_bat_bar_active()`, `rawhid_get_alert_state()` (Task 9), verified `g_led_config` indices (`1..0` number row LEDs, `WASD`, `Esc`, `Caps Lock`).
- Produces: `rgb_shaders_render(uint8_t led_min, uint8_t led_max)` (strictly RAM-only, zero EEPROM writes) and optional custom reactive effect header `rgb_matrix_user.inc`.

- [ ] **Step 1: Enable compiled-in QMK RGB Matrix reactive effects in `keymaps/vial/config.h`**

Enable `ENABLE_RGB_MATRIX_SOLID_REACTIVE_SIMPLE`, `ENABLE_RGB_MATRIX_SOLID_REACTIVE_MULTIWIDE`, `ENABLE_RGB_MATRIX_SPLASH`, `ENABLE_RGB_MATRIX_MULTISPLASH`, `ENABLE_RGB_MATRIX_TYPING_HEATMAP` (and `RGB_MATRIX_KEYPRESSES` / `RGB_MATRIX_FRAMEBUFFER_EFFECTS`), checking flash headroom.

- [ ] **Step 2: Implement `rgb_shaders.c` & `rgb_shaders.h`**

Render priority order inside `rgb_shaders_render(led_min, led_max)` (all via `RGB_MATRIX_INDICATOR_SET_COLOR` — zero EEPROM writes):
1. **Transient RawHID Alert Overlay** (highest priority while active timer hasn't expired): subtle pulse/border color pushed by host daemon.
2. **`Fn + Esc` Battery Bar (`tn_is_bat_bar_active()`):** Clear all keys to off, then light number-row keys `1` through `0` (`lit = clamp((pct + 9) / 10, 1, 10)` so 1–10% lights `1`, ..., 91–100% lights `1..0`) in green (`>50%`), amber (`21–50%`), or red (`<=20%`). If `terra_nova_is_charging()`, gently breathe the topmost lit key so charging status is unmistakable without ever clobbering normal static themes!
3. **Active-Bind Layer Masking (when `_FN` is active):** Iterate matrix coordinates on active layer; turn off LEDs whose keycode is `KC_TRNS` or `KC_NO`, and color-code active binds by category (wireless blue, media cyan, RGB magenta, gaming/SOCD/debounce amber, system/`QK_BOOT`/`EE_CLR` red, nav/utility green).
4. **Per-Layer Clusters:**
   - When `_GAME` is active (`tn_is_gaming_mode()`): highlight `WASD` (and SOCD indicator on `A`/`D` when SOCD active, plus `GUI` dimmed red to show Win-lock).
   - When Caps Lock or Caps Word is active: highlight `Caps Lock` key cleanly.
5. **Clean Charging Telemetry:** Never overwrite `Esc` while the user's RGB theme is on; surface charging cleanly via the `Fn + Esc` bar (plus optional soft breathing on `Esc` only when RGB is turned off).

- [ ] **Step 3: Wire `rgb_shaders_render()` into `keymap.c` and commit**

```bash
git add firmware/darkproject/terra_nova/keymaps/vial/rgb_shaders.* \
  firmware/darkproject/terra_nova/keymaps/vial/{config.h,keymap.c}
git commit -m "feat: add per-key RGB shaders, Fn+Esc 1-0 battery bar, and clean charging indicator"
```

---

### Task 9: Phase 3d — Bidirectional RawHID (`0xFF60`) Router & Cross-Platform Windows/macOS Companion (`host/`)

**Files:**
- Create: `firmware/darkproject/terra_nova/keymaps/vial/rawhid_vendor.h`
- Create: `firmware/darkproject/terra_nova/keymaps/vial/rawhid_vendor.c`
- Modify: `firmware/darkproject/terra_nova/keymaps/vial/keymap.c` *(hook `raw_hid_receive_kb` / Vial raw hook)*
- Create: `host/terra_nova_ctl.py`
- Create: `host/config.example.json`
- Create: `host/requirements.txt`
- Create: `tests/test_rawhid_protocol.py`

**Interfaces:**
- Consumes: Runtime getters/setters from Task 7, `backups/dongle_usb_report.txt` (Task 1).
- Produces:
  - `typedef struct { bool active; uint8_t r, g, b; } rawhid_alert_t; rawhid_alert_t rawhid_get_alert_state(void);`
  - `bool rawhid_vendor_handle(uint8_t *data, uint8_t length);`
  - 32-byte RawHID vendor protocol on Usage Page `0xFF60`, command prefix `0xFC` (verified unused by VIA/Vial):
    - `[0xFC, 0x01]` `GET_STATUS` -> reply `[0xFC, 0x01, active_layer, default_os, transport, bat_pct, charging, gaming_mode, socd_flags, deb_mode, ...]`
    - `[0xFC, 0x02, layer_idx]` `SET_APP_LAYER` (RAM-only overlay for layers 4..N, `0xFF` clears app overlay)
    - `[0xFC, 0x03, r, g, b, duration_100ms]` `SET_ALERT` (RAM-only transient RGB alert)
    - `[0xFC, 0x04, socd_ad, socd_ws, deb_mode]` `SET_RUNTIME_FLAGS` (RAM-only)
  - Cross-platform `host/terra_nova_ctl.py` supporting `status`, `layer`, `alert`, `flags`, and `daemon --config <json>` on both Windows and macOS.

- [ ] **Step 1: Write failing protocol & host daemon unit tests in `tests/test_rawhid_protocol.py`**

```python
def test_vendor_prefix_does_not_collide_with_via_or_vial():
    assert VENDOR_PREFIX == 0xFC
    assert VENDOR_PREFIX not in range(0x00, 0x20)
    assert VENDOR_PREFIX != 0xFE  # Vial prefix

def test_encode_decode_status_roundtrip():
    pkt = build_get_status_packet()
    assert len(pkt) == 32 and pkt[0] == 0xFC and pkt[1] == 0x01
    st = parse_status_reply(bytes([0xFC, 0x01, 2, 0, 1, 85, 1, 1, 0x01, 0]) + bytes(22))
    assert st.active_layer == 2 and st.battery_pct == 85 and st.gaming_mode is True

def test_daemon_handles_missing_rawhid_device_gracefully():
    # Review Focus #5: dongle without 0xFF60 or unplugged USB must not crash
    client = TerraNovaHID(enumerator=lambda: [])
    assert client.connect() is False
    assert client.get_status() is None

def test_app_matcher_maps_windows_and_macos_process_names():
    rules = {"code.exe": 4, "Visual Studio Code": 4, "cs2.exe": 2}
    assert match_app_layer("Code.exe", rules) == 4
    assert match_app_layer("Visual Studio Code", rules) == 4
    assert match_app_layer("notepad.exe", rules) is None
```

- [ ] **Step 2: Run tests to verify failure**

Run: `.venv/bin/pytest tests/test_rawhid_protocol.py -v`
Expected: FAIL (module not found).

- [ ] **Step 3: Implement `rawhid_vendor.c`/`rawhid_vendor.h` and `host/terra_nova_ctl.py`**

- In firmware (`rawhid_vendor.c`): intercept ONLY `data[0] == 0xFC` in `raw_hid_receive_kb()` before Vial processes the packet; return `false` (handled) for `0xFC` and `true` (pass through untouched to VIA/Vial!) for everything else. Strictly RAM-only state mutations.
- In `host/terra_nova_ctl.py`:
  - Enumerate `hid.enumerate(0x342D, 0)` filtering `usage_page == 0xFF60` across both wired USB (`0xE40B`) and 2.4 GHz dongle PID (if it exposes `0xFF60`).
  - Auto-detect OS (`sys.platform == "win32"` -> `ctypes` `GetForegroundWindow` + `QueryFullProcessImageNameW`; `sys.platform == "darwin"` -> `osascript` / AppKit frontmost app name).
  - Reconnect smoothly on USB disconnect / dongle sleep without throwing uncaught exceptions.
- Add `host/config.example.json` and `host/requirements.txt`.

- [ ] **Step 4: Run `tests/test_rawhid_protocol.py` to verify pass**

Run: `.venv/bin/pytest tests/test_rawhid_protocol.py -v`
Expected: 4/4 PASS.

- [ ] **Step 5: Commit RawHID router and host companion**

```bash
git add tests/test_rawhid_protocol.py host/ \
  firmware/darkproject/terra_nova/keymaps/vial/rawhid_vendor.* \
  firmware/darkproject/terra_nova/keymaps/vial/keymap.c
git commit -m "feat: add 0xFF60 vendor RawHID router and cross-platform Windows/macOS daemon"
```

---

### Task 10: Phase 3e — Full Compile, Safety Audit, Flash 2 & End-to-End Verification

**Files:**
- Verify: `vial-qmk/darkproject_terra_nova_vial.bin`
- Modify: `docs/hardware_map.md` *(append final flash/EEPROM budget table & verification results)*

**Interfaces:**
- Consumes: All code from Tasks 3–9.
- Produces: Flashed, verified full custom firmware on the user's ALU81A Terra Nova + passing test/audit log.

- [ ] **Step 1: Compile `darkproject/terra_nova:vial` and verify flash/RAM/EEPROM budget**

Run:
```bash
QMK_HOME=/Users/sk/Documents/firmware/vial-qmk .venv/bin/qmk compile -kb darkproject/terra_nova -km vial
arm-none-eabi-size vial-qmk/.build/darkproject_terra_nova_vial.elf
```
Confirm binary size + wear-leveling `backing_size` fits cleanly inside 256 KB (`262144` bytes) with ≥4 KB safety margin; maximize macro buffer (4–8 KB+) within the remaining EEPROM budget if space allows.

- [ ] **Step 2: Run full host test suite and `tools/safety_audit.py`**

Run:
```bash
.venv/bin/pytest tools/test_safety_audit.py tests/test_rawhid_protocol.py -v
/tmp/test_socd && /tmp/test_wls_nkro_opt
.venv/bin/python tools/safety_audit.py \
  --hardware-map docs/hardware_map.md \
  --bin vial-qmk/darkproject_terra_nova_vial.bin \
  --src-dir firmware/darkproject/terra_nova \
  --eeprom-backing <backing_bytes>
```
Expected: Every test and audit check exits `0`.

- [ ] **Step 3: Prompt user to put board in DFU (`Fn + Backspace` or `Ctrl + Esc`) and flash Flash 2**

Wait for `0x342D:0xDFA0` in `ioreg`, then run:
```bash
wb32-dfu-updater_cli -t -s 0x08000000 -D vial-qmk/darkproject_terra_nova_vial.bin
```

- [ ] **Step 4: Run end-to-end verification with user (wired + 2.4 GHz dongle + RawHID CLI)**

1. Run `.venv/bin/python host/terra_nova_ctl.py status` over wired USB (and over 2.4 GHz dongle if `0xFF60` is exposed) and verify live telemetry reply + RAM-only RGB alert test (`host/terra_nova_ctl.py alert 0 255 128 10`).
2. User confirms on hardware:
   - Wired 1000 Hz + NKRO + Vial (`Esc + Enter` unlock, expanded macros/layers/TD/Combos/Overrides).
   - 2.4 GHz dongle wireless typing + snappier latency feel + no wake drop after 2-min RGB shutoff.
   - `Fn + Esc` 1–0 battery percentage bar + non-clashing charging behavior.
   - Physical switch `Mac` detent -> Gaming Mode (`WASD` cluster, Win-key locked, `A+D` SOCD active, flips off cleanly without stuck keys).
   - `Fn + M` Windows/macOS base switch + `Shift + Backspace = Delete` + `CAPS_WORD` + `Fn + Backspace` DFU recovery.

- [ ] **Step 5: Record final build metrics and commit**

```bash
git add docs/hardware_map.md
git commit -m "docs: record final Flash 2 build metrics and verification results"
```
