// SPDX-License-Identifier: GPL-2.0-or-later

#include QMK_KEYBOARD_H
#include "terra_nova.h"

enum bringup_layers {
    _WIN = 0,
    _MAC,
    _FN,
    _EXTRA,
};

enum bringup_keycodes {
    TN_USB = QK_KB_0,
    TN_2G4,
    TN_BT1,
    TN_BT2,
    TN_BT3,
    TN_BT4,
    TN_BT5,
    TN_BAT_BAR,
};

static bool           bat_bar_active = false;
static deferred_token pair_token     = INVALID_DEFERRED_TOKEN;
static uint8_t        pair_target    = DEVS_USB;

static uint32_t pair_timeout_cb(uint32_t trigger_time, void *cb_arg) {
    (void)trigger_time;
    (void)cb_arg;
    pair_token = INVALID_DEFERRED_TOKEN;
    wireless_devs_change(wireless_get_current_devs(), pair_target, true);
    return 0;
}

const uint16_t PROGMEM keymaps[][MATRIX_ROWS][MATRIX_COLS] = {
    [_WIN] = LAYOUT_ansi_81(
        KC_ESC,  KC_F1,   KC_F2,   KC_F3,   KC_F4,   KC_F5,   KC_F6,   KC_F7,   KC_F8,   KC_F9,   KC_F10,  KC_F11,  KC_F12,  KC_DEL,
        KC_GRV,  KC_1,    KC_2,    KC_3,    KC_4,    KC_5,    KC_6,    KC_7,    KC_8,    KC_9,    KC_0,    KC_MINS, KC_EQL,  KC_BSPC, KC_HOME,
        KC_TAB,  KC_Q,    KC_W,    KC_E,    KC_R,    KC_T,    KC_Y,    KC_U,    KC_I,    KC_O,    KC_P,    KC_LBRC, KC_RBRC, KC_BSLS, KC_END,
        KC_CAPS, KC_A,    KC_S,    KC_D,    KC_F,    KC_G,    KC_H,    KC_J,    KC_K,    KC_L,    KC_SCLN, KC_QUOT, KC_ENT,  KC_PGUP,
        KC_LSFT, KC_Z,    KC_X,    KC_C,    KC_V,    KC_B,    KC_N,    KC_M,    KC_COMM, KC_DOT,  KC_SLSH, KC_RSFT, KC_UP,   KC_PGDN,
        KC_LCTL, KC_LGUI, KC_LALT, KC_SPC,           KC_RALT, MO(_FN), KC_LEFT, KC_DOWN, KC_RGHT
    ),

    [_MAC] = LAYOUT_ansi_81(
        KC_ESC,  KC_F1,   KC_F2,   KC_F3,   KC_F4,   KC_F5,   KC_F6,   KC_F7,   KC_F8,   KC_F9,   KC_F10,  KC_F11,  KC_F12,  KC_DEL,
        KC_GRV,  KC_1,    KC_2,    KC_3,    KC_4,    KC_5,    KC_6,    KC_7,    KC_8,    KC_9,    KC_0,    KC_MINS, KC_EQL,  KC_BSPC, KC_HOME,
        KC_TAB,  KC_Q,    KC_W,    KC_E,    KC_R,    KC_T,    KC_Y,    KC_U,    KC_I,    KC_O,    KC_P,    KC_LBRC, KC_RBRC, KC_BSLS, KC_END,
        KC_CAPS, KC_A,    KC_S,    KC_D,    KC_F,    KC_G,    KC_H,    KC_J,    KC_K,    KC_L,    KC_SCLN, KC_QUOT, KC_ENT,  KC_PGUP,
        KC_LSFT, KC_Z,    KC_X,    KC_C,    KC_V,    KC_B,    KC_N,    KC_M,    KC_COMM, KC_DOT,  KC_SLSH, KC_RSFT, KC_UP,   KC_PGDN,
        KC_LCTL, KC_LALT, KC_LGUI, KC_SPC,           KC_RGUI, MO(_FN), KC_LEFT, KC_DOWN, KC_RGHT
    ),

    [_FN] = LAYOUT_ansi_81(
        TN_BAT_BAR, KC_BRID, KC_BRIU, _______, _______, _______, _______, KC_MPRV, KC_MPLY, KC_MNXT, KC_MUTE, KC_VOLD, KC_VOLU, EE_CLR,
        _______,    TN_BT1,  TN_BT2,  TN_BT3,  TN_2G4,  TN_USB,  TN_BT4,  TN_BT5,  _______, _______, _______, _______, _______, QK_BOOT, RM_TOGG,
        _______,    _______, _______, _______, _______, _______, _______, _______, _______, _______, KC_PSCR, KC_SCRL, KC_PAUS, _______, RM_NEXT,
        _______,    _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______,    _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, RM_VALU, _______,
        _______,    GU_TOGG, _______, _______,          _______, _______, RM_SPDD, RM_VALD, RM_SPDU
    ),

    [_EXTRA] = LAYOUT_ansi_81(
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______,          _______, _______, _______, _______, _______
    ),
};

static bool handle_wireless_channel_key(uint8_t dev, bool pressed) {
    if (pressed) {
        if (dev >= DEVS_BT1 && dev <= DEVS_BT5) {
            terra_nova_set_last_bt_channel(dev);
        }
        wireless_devs_change(wireless_get_current_devs(), dev, false);
        if (dev != DEVS_USB) {
            if (pair_token != INVALID_DEFERRED_TOKEN) {
                cancel_deferred_exec(pair_token);
            }
            pair_target = dev;
            pair_token  = defer_exec(3000, pair_timeout_cb, NULL);
        }
    } else {
        if (pair_token != INVALID_DEFERRED_TOKEN) {
            cancel_deferred_exec(pair_token);
            pair_token = INVALID_DEFERRED_TOKEN;
        }
    }
    return false;
}

bool process_record_user(uint16_t keycode, keyrecord_t *record) {
    switch (keycode) {
        case TN_USB:
            return handle_wireless_channel_key(DEVS_USB, record->event.pressed);
        case TN_2G4:
            return handle_wireless_channel_key(DEVS_2G4, record->event.pressed);
        case TN_BT1:
            return handle_wireless_channel_key(DEVS_BT1, record->event.pressed);
        case TN_BT2:
            return handle_wireless_channel_key(DEVS_BT2, record->event.pressed);
        case TN_BT3:
            return handle_wireless_channel_key(DEVS_BT3, record->event.pressed);
        case TN_BT4:
            return handle_wireless_channel_key(DEVS_BT4, record->event.pressed);
        case TN_BT5:
            return handle_wireless_channel_key(DEVS_BT5, record->event.pressed);
        case TN_BAT_BAR:
            bat_bar_active = record->event.pressed;
            if (bat_bar_active) {
                md_inquire_bat();
            }
            return false;
        default:
            return true;
    }
}

#ifdef RGB_MATRIX_ENABLE
bool rgb_matrix_indicators_advanced_user(uint8_t led_min, uint8_t led_max) {
    if (bat_bar_active) {
        uint8_t pct = terra_nova_get_battery_pct();
        uint8_t lit = (pct == 0) ? 1 : (uint8_t)((pct + 9) / 10);
        if (lit > 10) lit = 10;
        uint8_t r = (pct > 50) ? 0 : 255;
        uint8_t g = (pct > 20) ? 255 : 0;
        uint8_t b = 0;

        for (uint8_t i = led_min; i < led_max; i++) {
            rgb_matrix_set_color(i, 0, 0, 0);
        }
        for (uint8_t k = 0; k < lit; k++) {
            RGB_MATRIX_INDICATOR_SET_COLOR(tn_bat_bar_leds[k], r, g, b);
        }
        return false;
    }
    if (host_keyboard_led_state().caps_lock) {
        RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_CAPS, 255, 255, 255);
    }
    /* Show blinking connection/pairing status on key 1-4 when wireless is not yet connected */
    uint8_t devs  = wireless_get_current_devs();
    uint8_t state = *md_getp_state();
    if (devs != DEVS_USB && state != MD_STATE_CONNECTED) {
        uint16_t period = (state == MD_STATE_PAIRING) ? 200 : 500;
        bool     on     = ((sync_timer_read32() / period) & 1U) == 0;
        uint8_t  led    = (devs == DEVS_2G4) ? tn_bat_bar_leds[3] : tn_bat_bar_leds[(devs - DEVS_BT1) % 5];
        if (on) {
            if (devs == DEVS_2G4) {
                RGB_MATRIX_INDICATOR_SET_COLOR(led, 0, 255, 0);
            } else {
                RGB_MATRIX_INDICATOR_SET_COLOR(led, 0, 128, 255);
            }
        } else {
            RGB_MATRIX_INDICATOR_SET_COLOR(led, 0, 0, 0);
        }
    }
    return false;
}
#endif
