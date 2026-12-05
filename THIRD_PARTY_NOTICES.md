# Third-Party Notices & Attributions

This repository is distributed under the **GNU General Public License v2.0 or later (`GPL-2.0-or-later`)** — see [LICENSE](LICENSE).

This project is an **unofficial, independent open-source community firmware and desktop companion** for the **Dark Project ALU81A Terra Nova (V1, ANSI 81-key, Westberry Tech WB32FQ95)**. It is **not affiliated with, endorsed by, or sponsored by Dark Project or Westberry Tech**. All trademarks and product names belong to their respective owners.

---

## Upstream Firmware, Libraries & Tools

### 1. QMK Firmware
- **Upstream:** https://github.com/qmk/qmk_firmware
- **License:** GNU General Public License v2.0 or later (`GPL-2.0-or-later`)
- **Usage:** Core keyboard firmware framework, matrix scanning, RGB Matrix engine, wear-leveling EEPROM driver, Caps Word, Repeat Key, Layer Lock, Dynamic Macros, and USB/HID stack.

### 2. Vial (`vial-qmk`)
- **Upstream:** https://github.com/vial-kb/vial-qmk
- **Verified Build Pin:** commit `dd43959ae5c08d8a28d38a1acf7b04e86b14a344`
- **License:** GNU General Public License v2.0 or later (`GPL-2.0-or-later`)
- **Usage:** Real-time GUI keymap, macro, tap-dance, combo, key-override, and VialRGB configuration protocol over RawHID (`0xFF60`).

### 3. Westberry Tech Wireless QMK Stack & WB32 DFU Updater
- **Upstream Wireless Stack:** https://github.com/WestberryTech/qmk_westberry (`tri-mode` branch, `keyboards/westberry/wireless/`)
- **Upstream DFU Tool:** https://github.com/WestberryTech/wb32-dfu-updater
- **License:** `GPL-2.0-or-later` (QMK wireless driver in `firmware/westberry/wireless/`) · `Apache-2.0` (`wb32-dfu-updater`)
- **Usage:** Tri-mode wireless radio/UART transport (`USB` / `2.4 GHz` / `BT1–BT5`), WB32 STOP deep-sleep support, and ROM DFU flashing tool (`wb32-dfu-updater_cli`).

### 4. ChibiOS & ChibiOS-Contrib (WB32 HAL)
- **Upstream:** https://www.chibios.org · https://github.com/ChibiOS/ChibiOS-Contrib
- **License:** `GPL-3.0-or-later` / `Apache-2.0` (bundled by `vial-qmk`)
- **Usage:** Real-time OS kernel and WB32FQ95 peripheral HAL (USB, SPI, UART, EXTI, timers).

### 5. Qt6 & PySide6 (Qt for Python) / Optional PyQt6
- **Upstream:** https://doc.qt.io/qtforpython-6/ (The Qt Company Ltd.)
- **License:** GNU Lesser General Public License v3.0 (`LGPL-3.0-only`) for PySide6 / Qt6 (`PySide6-Essentials`); `GPL-3.0` if run with optional `PyQt6` fallback.
- **Usage:** Cross-platform desktop GUI (`host/terra_nova_gui.py`) for macOS, Windows, and Linux. Users may dynamically replace or relink the LGPLv3 Qt/PySide6 packages in their Python environment at any time.

### 6. `hidapi` / `cython-hidapi`
- **Upstream:** https://github.com/libusb/hidapi · https://github.com/trezor/cython-hidapi
- **License:** Dual-licensed under `GPL-3.0`, `BSD-3-Clause`, or the original HIDAPI license.
- **Usage:** Cross-platform USB & 2.4 GHz dongle RawHID (`0xFF60`) communication in `host/terra_nova_ctl.py` and `host/terra_nova_gui.py`.

### 7. Visual Inspiration
- The Living Seascape & Kanagawa Tactical RGB shader palette is artistically inspired by *The Great Wave off Kanagawa* (Katsushika Hokusai, c. 1831 — Public Domain).
