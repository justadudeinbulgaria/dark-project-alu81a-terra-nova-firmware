// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

/* Bootloader jump on reset */
#define EARLY_INIT_PERFORM_BOOTLOADER_JUMP TRUE

/* External 512 KB SPI NOR Flash (verified: QSPI A5/A6/A7, CS B14, div 8) */
#define SPI_DRIVER SPIDQ
#define SPI_SCK_PIN A5
#define SPI_SCK_PAL_MODE 5
#define SPI_MOSI_PIN A7
#define SPI_MOSI_PAL_MODE 5
#define SPI_MISO_PIN A6
#define SPI_MISO_PAL_MODE 5
#define EXTERNAL_FLASH_SPI_SLAVE_SELECT_PIN B14
#define EXTERNAL_FLASH_SPI_CLOCK_DIVISOR 8

/* WS2812 RGB Matrix over hardware SPIM2 (verified: B15 AF5, 96 MHz / 32 = 3.0 MHz, 81 LEDs) */
#define WS2812_SPI_DRIVER SPIDM2
#define WS2812_SPI_MOSI_PAL_MODE 5
#define WS2812_SPI_DIVISOR 32
#define RGB_MATRIX_LED_COUNT 81
#define RGB_MATRIX_KEYPRESSES

/* Wireless transceiver UART3 (verified: C10 TX / C11 RX, AF7, 115200 baud) */
#define UART_DRIVER SD3
#define UART_TX_PIN C10
#define UART_RX_PIN C11
#define UART_TX_PAL_MODE 7
#define UART_RX_PAL_MODE 7
#define MD_BAUD_RATE 115200
#define MD_DONGLE_PRODUCT "Terra Nova 2.4G"
#define MD_BT1_NAME "Terra Nova BT1"
#define MD_BT2_NAME "Terra Nova BT2"
#define MD_BT3_NAME "Terra Nova BT3"
#define MD_BT4_NAME "Terra Nova BT4"
#define MD_BT5_NAME "Terra Nova BT5"

/* Verified board control & sensing GPIOs (docs/hardware_map.md) */
#define TN_RGB_POWER_PIN         B13 /* Output: HIGH = LED rail ON, LOW = OFF */
#define TN_USB_DP_DISCONNECT_PIN C13 /* Output: LOW = USB D+ connected, HIGH = disconnected */
#define TN_USB_VBUS_PIN          B9  /* Input:  HIGH = USB cable powered */
#define TN_BAT_CHARGING_PIN      C7  /* Input Pull-Up: LOW = charging */
#define TN_OS_SWITCH_PIN         C9  /* Input Pull-Up: LOW = Mac detent (Gaming Mode), HIGH = Win detent */
#define TN_MODE_BT_PIN           C15 /* Input Pull-Up: LOW = Bluetooth */
#define TN_MODE_2G4_PIN          C14 /* Input Pull-Up: LOW = 2.4 GHz Dongle */

/* Default wear-leveling sizing (can be overridden by keymap config.h) */
#ifndef WEAR_LEVELING_LOGICAL_SIZE
#    define WEAR_LEVELING_LOGICAL_SIZE 2048
#endif
#ifndef WEAR_LEVELING_BACKING_SIZE
#    define WEAR_LEVELING_BACKING_SIZE 4096
#endif
