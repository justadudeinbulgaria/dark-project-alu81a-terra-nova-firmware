// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "quantum.h"
#include "wireless.h"

typedef enum {
    TN_MODE_USB = 0,
    TN_MODE_BT,
    TN_MODE_2G4,
} tn_mode_switch_t;

/* Verified hardware LED indices from stock g_led_config (0x080107CD) */
#define TN_LED_SPACE  0
#define TN_LED_LGUI   2
#define TN_LED_D      33
#define TN_LED_S      34
#define TN_LED_A      35
#define TN_LED_CAPS   36
#define TN_LED_W      39
#define TN_LED_ESC    67

/* Number row 1..0 LED indices in left-to-right order (10%..100%) */
extern const uint8_t tn_bat_bar_leds[10];

tn_mode_switch_t terra_nova_read_mode_switch(void);
bool             terra_nova_read_os_switch_mac_detent(void);
bool             terra_nova_is_usb_powered(void);
bool             terra_nova_is_charging(void);
uint8_t          terra_nova_get_battery_pct(void);
void             terra_nova_set_rgb_power(bool on);
void             terra_nova_set_last_bt_channel(uint8_t bt_dev);
uint8_t          terra_nova_get_last_bt_channel(void);
