// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

/* Unique Vial UID for Terra Nova Full Custom Firmware (distinct from bring-up) */
#define VIAL_KEYBOARD_UID {0x54, 0x4E, 0x4F, 0x56, 0x41, 0x38, 0x31, 0x02}

/* Reliable two-key Vial security unlock: Esc (0,0) + Enter (3,12) */
#define VIAL_UNLOCK_COMBO_ROWS {0, 3}
#define VIAL_UNLOCK_COMBO_COLS {0, 12}

/* Expanded EEPROM on 512 KB external SPI NOR flash (8 KB logical RAM cache, 64 KB backing block = 8x wear leveling) */
#undef WEAR_LEVELING_LOGICAL_SIZE
#define WEAR_LEVELING_LOGICAL_SIZE 8192
#undef WEAR_LEVELING_BACKING_SIZE
#define WEAR_LEVELING_BACKING_SIZE 65536

/* Expanded Vial dynamic slots: 10 layers, 32 macros (~6.9 KB buffer), 32 TD / Combos / Overrides */
#define DYNAMIC_KEYMAP_LAYER_COUNT 10
#define DYNAMIC_KEYMAP_MACRO_COUNT 32
#define VIAL_TAP_DANCE_ENTRIES 32
#define VIAL_COMBO_ENTRIES 32
#define VIAL_KEY_OVERRIDE_ENTRIES 32

/* Competitive input, 1000 Hz USB polling, fast matrix scan, default NKRO + 6KRO boot fallback */
#define USB_POLLING_INTERVAL_MS 1
#define QMK_KEYS_PER_SCAN 12
#define MATRIX_IO_DELAY 10
#define NKRO_DEFAULT_ON true
#define DEBOUNCE 5

/* Programmable key logic: home-row mods, permissive/chordal hold, caps word, dynamic macros */
#define TAPPING_TERM 200
#ifndef PERMISSIVE_HOLD
#    define PERMISSIVE_HOLD
#endif
#ifndef CHORDAL_HOLD
#    define CHORDAL_HOLD
#endif
#define BOTH_SHIFTS_TURNS_ON_CAPS_WORD
#define DYNAMIC_MACRO_SIZE 64
#define LAYER_LOCK_IDLE_TIMEOUT 60000

/* Two-stage idle & deep sleep (no dropped first keypress after short pauses) */
#define TN_RGB_IDLE_TIMEOUT_MS 120000  /* Stage 1: RGB & LED MOSFET off at 2 min */
#define LPWR_TIMEOUT           2700000 /* Stage 2: MCU STOP deep sleep at 45 min */
#define TN_DISABLE_RF_SHORT_SLEEP      /* Keep 2.4GHz / BT radio awake during short pauses */

/* Kanagawa Tactical custom RGB Matrix shader + restored brightness + sliced zero-lag rendering */
#define RGB_MATRIX_FRAMEBUFFER_EFFECTS
#define RGB_MATRIX_KEYPRESSES
#undef RGB_MATRIX_MAXIMUM_BRIGHTNESS
#define RGB_MATRIX_MAXIMUM_BRIGHTNESS 200
#define RGB_MATRIX_LED_PROCESS_LIMIT 16
#define RGB_MATRIX_LED_FLUSH_LIMIT 16
#define RGB_MATRIX_DEFAULT_MODE RGB_MATRIX_CUSTOM_KANAGAWA_TACTICAL

/* Hardware reactive & heatmap effects compiled in alongside Kanagawa Tactical */
#define ENABLE_RGB_MATRIX_SOLID_REACTIVE_SIMPLE
#define ENABLE_RGB_MATRIX_SOLID_REACTIVE_MULTIWIDE
#define ENABLE_RGB_MATRIX_SPLASH
#define ENABLE_RGB_MATRIX_MULTISPLASH
#define ENABLE_RGB_MATRIX_TYPING_HEATMAP
