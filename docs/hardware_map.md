# Dark Project ALU81A Terra Nova (V1 / WB32) — Verified Hardware Map

**Source Analyzed:** `backups/stock_backup.bin` (live 256 KB board dump, V0020 `bcdDevice=0x0020`, SHA-256 `5176a807224eb37dad0936757342771238c48e63f2c15adb7afae619cc87bfa2`), cross-checked against official Dark Project ANSI archive `backups/Terra Nova_ansi_vial_V0017_20250218.hex` (`bcdDevice=0x0017`).

---

## 1. MCU, Memory, Bootloader & USB Identity

| Parameter | Verified Value | Proof (Flash Address) |
|---|---|---|
| MCU / QMK Processor | `WB32FQ95` (`WB32FQ95xB` linker profile) | Vector table `0x08000000` (`SP=0x20000400`, `Reset=0x080001B9`), `0x0800E65A` (`CACHE=0x03000013` 96 MHz PLL), `0x0800C0CC` (`__ram0_end__=0x20007000` -> **28 KB SRAM**) |
| Internal Flash (safe target) | **128 KB** (`0x08000000`–`0x0801FFFF`) — board uploaded 256 KB (`0x08000000`–`0x0803FFFF`), stock binary is 69,184 B (`0x08010E40`) | Live dump & `WB32FQ95xB.ld` (keeping firmware `< 124 KB` guarantees safety on both `xB` 128 KB and `xC` 256 KB silicon while matching exact `0x20007000` SRAM magic address!) |
| SRAM | **28 KB** (`0x20000000`–`0x20007000`), bootloader jump magic `0xDEADBEEF` @ `0x20006FFC` | `0x0800C0BA`–`0x0800C0DC` |
| Mask ROM DFU | `0x1FFFE000` (SP) / `0x1FFFE004` (Reset), USB ID `0x342D:0xDFA0` | `0x0800C0E4`–`0x0800C0F2` |
| USB VID / PID | `0x342D` / `0xE40B` (`bMaxPower = 500 mA`, `bInterval = 1 ms`) | `0x080103FA` (DevDesc), `0x0801039F` (ConfigDesc, 3 HID interfaces: Boot KB EP 0x81, RawHID 32B EP 0x82/0x02, Shared/Extra/NKRO EP 0x83) |
| Wireless Names | `Terra Nova`, `Terra Nova 2.4G`, `Terra Nova BT1`..`BT5` | `0x0800F8BC`–`0x0800F913`, UTF-16 `0x0800F920`–`0x0800F938` |
| Bootmagic | Row `0`, Col `0` (`Esc`, satisfied by `Ctrl + Esc` on power-on) | `0x0800A150`–`0x0800A17E` |
| Stock Debounce | `sym_defer_g` (global defer), **5 ms** (`elapsed > 4`) | `0x08006060`–`0x080060B4` |

---

## 2. Key Matrix (ANSI 6×15)

- **Diode Direction:** `ROW2COL` (columns driven output LOW one at a time, rows read Input Pull-Up) — verified at `0x08005F20`–`0x08005F9A`.
- **Row Pins (6):** `A0`, `A1`, `A2`, `A3`, `A4`, `A8` — rodata array at `0x0800F9F0` & `0x0800FDA0`.
- **Col Pins (15):** `B0`, `B1`, `B2`, `B3`, `B4`, `B5`, `B6`, `B7`, `C12`, `A15`, `B10`, `B11`, `A10`, `A9`, `C8` — rodata array at `0x0800F958` & `0x0800FD64`.
- **Vial Unlock Coordinates:**
  - `Esc`: Row `0`, Col `0` (stock layer 0 `0x0029` at `0x0800FA1E`).
  - `Enter`: Row `3`, Col `12` (stock layer 0 `0x0028` at `0x0800FA1E + 3*30 + 12*2`).
  - `LCtrl`: Row `5`, Col `0` (`0x00E0`).
  - `Backspace`: Row `1`, Col `13` (`0x002A`).
  - `Fn`: Row `5`, Col `11` (`MO` layer key).

---

## 3. External SPI NOR Flash (Wear-Leveling EEPROM)

**CRITICAL FINDING:** Emulated EEPROM does **NOT** use internal WB32 flash (`FMC` is unused). The PCB has a dedicated **512 KB External SPI NOR Flash** wired to `QSPI` (`SPIDQ`).

| Parameter | Verified Value | Proof (Flash Address) |
|---|---|---|
| Driver | `wear_leveling` -> `spi_flash` (`QSPI` / `SPIDQ` @ `0x40003000`) | `0x0800654C`–`0x080067F6`, `0x0800C110`–`0x0800C2C2`, IRQ 26 (`0x0800ED99`) |
| SPI Pins | `A5` (SCK, AF5 `0x1A82`), `A6` (MISO, AF5 `0x282`), `A7` (MOSI, AF5 `0x282`) | `0x0800C118`–`0x0800C172` |
| Chip Select (`EXTERNAL_FLASH_SPI_SLAVE_SELECT_PIN`) | `B14` (`0x4000040E`), clock divisor `8` | `0x0800662C`–`0x08006634` |
| Flash Geometry | `EXTERNAL_FLASH_SIZE = 524288` (`0x80000`, 512 KB), `BLOCK_SIZE = 65536` (`0x10000`, erase cmd `0xD8`), `PAGE_SIZE = 256` | `0x0800671C`–`0x08006742`, `0x080067BE` |
| Stock Wear-Leveling | `LOGICAL_SIZE = 2048` (`0x800`), `BACKING_SIZE = 4096` (`0x1000`) | `0x08006494`–`0x08006508` |
| Custom Target Note | Remember `wear_leveling` allocates a **RAM cache of `WEAR_LEVELING_LOGICAL_SIZE`** inside 28 KB SRAM! Target `LOGICAL_SIZE = 8192` (8 KB) / `BACKING_SIZE = 16384` (or `32768`) on the 512 KB external SPI flash — verified against `arm-none-eabi-size` RAM headroom. | `0x0800647C` & `0x0800C0CC` |

---

## 4. RGB Matrix Driver & LED Map

| Parameter | Verified Value | Proof (Flash Address) |
|---|---|---|
| Driver | `ws2812` **SPI** (`WS2812_SPI_DRIVER = SPIDM2` @ `0x40009000`) | `0x08009BE0`–`0x08009CC4`, `0x0801029C` (`SPIConfig`), IRQ 27 (`0x0800EDAD`) |
| Data Pin (`WS2812_DI_PIN`) | `B15` (`SPIM2_MOSI`, AF5 mode `0x282`), SPI CR/divisor word `0x20` (`WS2812_SPI_DIVISOR = 32` -> `96 MHz / 32 = 3.0 MHz` verified in `SPIDM2`) | `0x08009BE4`–`0x08009BFC`, `0x0801029C` |
| LED Power Gate MOSFET | `B13` — Output Push-Pull, **ACTIVE HIGH = ON** (`writePinHigh(B13)` at boot/wake, `writePinLow(B13)` at presleep) | `0x08003D04`–`0x08003D18`, `0x0800318C` (wake), `0x080031B0` (presleep) |
| LED Count | **81** (`0x51`), byte order GRB | `0x08009C38`, `0x08009CAA` |
| Stock Brightness Cap | **100** (`0x64` out of 255 — `<40%`!) | `0x08008D8A` (`cmp r2, #0x64; movhs r2, #0x64`) |
| `g_led_config` Table | Extracted verbatim from `0x080107CD` (81 LEDs, all flag `4` = `LED_FLAG_KEYLIGHT`) | `0x080107CD`–`0x08010919` |
| Key LED Indices | `Esc = 67`, `1..0 = [65, 64, 63, 62, 61, 60, 59, 58, 57, 56]`, `W = 39`, `A = 35`, `S = 34`, `D = 33`, `Caps = 36`, `LGUI = 2`, `Space = 0` | `0x080107CD` & `0x0800F747`, `0x08003836`, `0x0800384A`, `0x080038C8` |

---

## 5. Wireless Transceiver UART (`UART3` / `SD3`)

| Parameter | Verified Value | Proof (Flash Address) |
|---|---|---|
| Peripheral | `UART3` (`SD3` @ `0x40008400`), IRQ 32 (`0x0800EAFD`) | `0x0800EAEC`, `0x0800C302` |
| TX / RX Pins | `C10` (TX, AF7 `0x382`), `C11` (RX, AF7 `0x382`, also EXTI11 wakeup in STOP mode) | `0x0800C2E0`–`0x0800C2F8`, `0x08002DCE`–`0x08002E16` |
| Baud Rate | **`115200`** (`0x1C200`) | `0x08002712` |
| Protocol Match | 100% opcode match with `WestberryTech/qmk_westberry` `keyboards/westberry/wireless/module.h`: ACK `{0x61, 0x0D, 0x0A}` (`0x0800F744`), RX `0x5A`/`0x5B`/`0x5C`/`0x5D`/`0x60`/`0xAF` (`0x080027DE`), TX `0x70`/`0x55`/`0x57` (`0x08003D9C`–`0x08003DAA`), TX `0xA1`/`0xA2`/`0xA6`/`0xAF` | `0x080026EC`–`0x08002B00`, `0x08003D9C` |
| Sleep Power Gate (`C13`) | `C13` — Output Push-Pull, **LOW when awake**, **HIGH when entering disconnected STOP sleep** | `0x08003D1A`–`0x08003D26`, `0x08003014` (LOW), `0x08003024` & `0x08003DF2` (HIGH) |

---

## 6. Switches, Power Sense & Battery Telemetry

| Signal | Pin | Mode | Verified Polarity / Meaning | Proof (Flash Address) |
|---|---|---|---|---|
| **Win / Mac Physical Switch** | `C9` | Input Pull-Up (`0x20`) | **`C9 == LOW (0)` -> `Mac` detent (Gaming Mode ON)**; **`C9 == HIGH (1)` -> `Win` detent (Normal Mode)** | `0x0800A338`–`0x0800A342`, `0x0800A2F8`–`0x0800A31E`, `0x08003320`–`0x08003338` |
| **Tri-Mode Switch Pin 1** | `C15` | Input Pull-Up (`0x20`) + EXTI15 | `C15=1, C14=1` -> **USB**; `C15=0, C14=1` -> **Bluetooth**; `C15=1, C14=0` -> **2.4 GHz Dongle** | `0x08003D34`–`0x08003D48`, `0x08003BC0`–`0x08003CF4`, `0x080030A6`–`0x08003142` |
| **Tri-Mode Switch Pin 2** | `C14` | Input Pull-Up (`0x20`) + EXTI14 | See above | `0x08003D40`–`0x08003D48`, `0x08003BC0`–`0x08003CF4` |
| **USB VBUS Power Sense** | `B9` | Input (`0x00`) + EXTI9 | **`B9 == HIGH (1)` -> USB cable powered/connected**; **`B9 == LOW (0)` -> Battery only** | `0x08003052`–`0x0800309C`, `0x0800314E`–`0x08003154`, `0x080031E4`–`0x080031F0`, `0x08003DCC` |
| **Battery Charging Detect** | `C7` | Input Pull-Up (`0x20`) | **`C7 == LOW (0)` -> Charging** (`!readPin(C7)` stored to charging flag) | `0x08003D2A`, `0x08003E40`–`0x08003E4E` |
| **Battery Percentage** | UART3 (`MD_REV_CMD_BATVOL`) | RF Module telemetry | `0..100` reported by RF sub-MCU via `md_inquire_bat()` -> `*md_getp_bat()` (no WB32 ADC peripheral enabled) | `0x08002738`, `0x080037A4`–`0x080037E8`, `0x08003E34`–`0x08003E3E` |

---

## 7. Machine-Readable Safety Allowlist (`tools/safety_audit.py`)

**Toolchain / Base Tree:**
- `vial-qmk` commit: `dd43959ae5c08d8a28d38a1acf7b04e86b14a344`
- VIA/Vial RawHID command IDs verified in `quantum/via.h`: `0x01..0x13` (VIA), `0xFE` (`id_vial_prefix`), `0xFF` (`id_unhandled`) -> **`0xFC`** is confirmed free for vendor RawHID routing via `raw_hid_receive_kb()`.
- `vial-qmk` dispatches `raw_hid_send()` natively via `host_driver_t.send_raw_hid`, so `wireless_driver.send_raw_hid = wireless_send_raw_hid` replaces `md_raw.h`'s legacy `__LINE__` macro hack cleanly.

Every pin below is **explicitly proven** as an Output or Alternate-Function Output in `backups/stock_backup.bin`. All other GPIO pins MUST remain Input (floating or weak pull-up).

```json
{
  "mcu": "WB32FQ95",
  "flash_size_bytes": 131072,
  "ram_size_bytes": 28672,
  "eeprom_on_external_spi_flash": true,
  "allowed_output_pins": [
    "B0", "B1", "B2", "B3", "B4", "B5", "B6", "B7",
    "C12", "A15", "B10", "B11", "A10", "A9", "C8",
    "B13", "C13",
    "B14", "A5", "A7",
    "B15",
    "C10"
  ],
  "verified_input_pins": [
    "A0", "A1", "A2", "A3", "A4", "A8",
    "A6",
    "B9",
    "C7", "C9", "C11", "C14", "C15"
  ]
}
```

---

## 8. Final Release (`v1.2.0` — `darkproject/terra_nova:vial`) Build Metrics & Live Verification

| Metric | Stock V0020 | Flash 1 (`bringup`) | `v1.2.0` (`vial` Full Custom + Hardware OSD Bar, Safe Mode, Custom Seascape, Audio Waves & Native Apps) |
|---|---|---|---|
| Binary Size (Flash) | 69,184 B | 38,532 B | **71,232 B** (`54.3%` of 128 KB target / `27.2%` of 256 KB die) |
| SRAM Static (`.data`+`.bss`+stacks) | ~13 KB | 12,856 B (`15,816 B` free) | **23,428 B** (`5,244 B` free below `0x20007000`; shared Seascape/Game RAM overlay + `21 B` Custom Theme + `16 B` Hardware OSD Bar + 0 B Audio Pulse + 0 B SRAM Bloom filters) |
| External SPI NOR EEPROM Logical / Backing | 2,048 B / 4,096 B | 2,048 B / 4,096 B | **8,192 B / 65,536 B** (1× 64 KB block, 8× wear leveling) |
| Dynamic Layers | 4 | 4 | **10** (`_WIN`, `_MAC`, `_GAME`, `_FN`, `_USER0.._USER5`) + Layer Lock (`Fn+L`) |
| Vial Macro Slots / Buffer Size | 16 / ~783 B | 16 / ~1,100 B | **32 / 5,159 B** + On-the-fly RAM Dynamic Macros (`Fn+F4/F5/F6`, 64-event ring) |
| Tap Dance / Combos / Key Overrides | Limited | Default | **32 / 32 / 32** (`Shift+Backspace=Delete` seeded in slot 0) |
| RGB Peak Brightness Cap | 100 / 255 | 200 / 255 | **200 / 255** USB (~60% bat, ~40%/30 FPS eco `<=25%`, 3 s sleep fade-out) + **4-Theme Seascape** (`0x0B` Custom) + **Audio-Reactive Waves (`0x0C`)** + **Standard/Game Hardware OSD Bar (`0x0D`)** + Night Aurora + Rain (`Fn+R`) + 350 ms Cross-Fade + 100% Charge Pulse + WPM Bar (`Fn+Tab`) |
| Competitive Controls | — | — | **3-Mode SOCD** (`OFF`/`Neutral`/`Last-Input`, **Game Mode only** — permanently disabled in Standard Mode) + Movement Trainer (`Normal`/`Strict <=8 ms`, live dashboard `trainer-live`) + CS2/Dota2/LoL integrations |
| Safety & USB Security | — | — | **Hardware Safe Mode (`Fn+S`, persisted)**: linker-wrapped `raw_hid_receive` hard-blocks all USB/2.4G writes (VIA/Vial/EEPROM/RGB/macros/matrix/bootloader/vendor incl. `0x0B`/`0x0C`/`0x0D`) and purges active alerts/OSD bars immediately; physical DFU (`Fn+Bspc` 1.5 s / `Esc` bootmagic) remains active |
| Wireless & Debounce Reliability | `sym_defer_g` (5 ms) | `sym_defer_g` (5 ms) | **Sparse bitmask (`__builtin_ctz`) `asym_eager_defer_pk` / `sym_eager_pk` (`Fn+C`)** + auto mode profile (**5 ms Std / 3 ms Game**, `Fn+V` cycles 5/3/8 ms) + RAM **Per-Key Chatter Health Monitor** (`0xFC 0x09`) + **UART `smsg` infinite-retry wedge fix** (`module.c`) |
| IRQ Vector Parity vs Stock | Baseline | 100% (0 diffs) | **100% (0 diffs)** |
| `tools/safety_audit.py` | — | PASS | **PASS** (`terra_nova` + `westberry/wireless`) |
| Live Verification | Stock dump | Wired USB + 2.4G typing + 2.4G Vial `0xFF60` | **Wired USB + live `0xFC 0x0D` Hardware OSD Bar/EdgeFlash/Clear + Native Rust Daemon Local API (`127.0.0.1:27182`) + `--send` CLI + Vial v6 (`924 B`, 19 custom keycodes) + Hardware Safe Mode 10/10 pen-test** |
