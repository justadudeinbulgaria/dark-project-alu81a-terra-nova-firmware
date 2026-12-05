// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Priority per-key RGB indicator overlays for Dark Project ALU81A Terra Nova.
 * Strictly RAM-only (zero EEPROM writes).
 *
 * Priority order:
 *   0. Soft backlight off (Fn + Home) & automatic battery brightness scaling on non-Kanagawa VialRGB modes
 *   1. Transient RawHID alert overlay (host daemon notification)
 *   2. Fn + Esc live 1..0 battery percentage bar + clean charging breath
 *   3. _FN active-bind layer masking (unmapped keys off, active binds color-coded, hold-guard blink)
 *   4. Fallback _GAME WASD/SOCD/Win-lock cluster (when not running KANAGAWA_TACTICAL)
 *   5. Caps Lock / Caps Word + wireless reconnecting/pairing channel blink
 */

#include QMK_KEYBOARD_H
#include "ws2812.h"
#include "lib/lib8tion/lib8tion.h"
#include "dynamic_keymap.h"
#include "terra_nova.h"
#include "tn_state.h"
#include "rawhid_vendor.h"
#include "rgb_shaders.h"

extern ws2812_led_t ws2812_leds[WS2812_LED_COUNT];

static inline uint8_t tn_scale_u8(uint8_t v, uint8_t scale) {
    return (uint8_t)(((uint16_t)v * scale) >> 8);
}

static void tn_render_fn_mask(uint8_t led_min, uint8_t led_max, uint8_t bright) {
    uint8_t active_devs  = wireless_get_current_devs();
    uint8_t socd_flags   = tn_get_socd_flags();
    bool    hold_blink   = ((sync_timer_read32() / 120U) & 1U) == 0;
    bool    boot_holding = tn_is_boot_holding();
    bool    eeclr_hold   = tn_is_eeclr_holding();

    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        for (uint8_t c = 0; c < MATRIX_COLS; c++) {
            uint8_t led = g_led_config.matrix_co[r][c];
            if (led == NO_LED || led < led_min || led >= led_max) {
                continue;
            }

            uint16_t kc = dynamic_keymap_get_keycode(_FN, r, c);
            if (kc == KC_TRNS || kc == KC_NO) {
                rgb_matrix_set_color(led, 0, 0, 0);
                continue;
            }

            uint8_t cr = 40, cg = 220, cb = 140; /* Default active utility bind: soft teal */

            switch (kc) {
                /* Danger / System: Red (fast white/red strobe while holding 1.5s/3s confirmation) */
                case QK_BOOT:
                    if (boot_holding && hold_blink) { cr = 255; cg = 255; cb = 255; }
                    else                            { cr = 255; cg = 28;  cb = 28;  }
                    break;
                case EE_CLR:
                    if (eeclr_hold && hold_blink)   { cr = 255; cg = 255; cb = 255; }
                    else                            { cr = 255; cg = 28;  cb = 28;  }
                    break;

                /* Battery bar trigger: Emerald */
                case TN_BAT_BAR:
                    cr = 20; cg = 255; cb = 90;
                    break;

                /* Wireless channels */
                case TN_2G4:
                    if (active_devs == DEVS_2G4) { cr = 180; cg = 255; cb = 180; }
                    else                         { cr = 0;   cg = 220; cb = 70;  }
                    break;
                case TN_USB:
                    if (active_devs == DEVS_USB) { cr = 255; cg = 255; cb = 255; }
                    else                         { cr = 120; cg = 190; cb = 255; }
                    break;
                case TN_BT1:
                case TN_BT2:
                case TN_BT3:
                case TN_BT4:
                case TN_BT5: {
                    uint8_t dev = (uint8_t)(DEVS_BT1 + (kc - TN_BT1));
                    if (active_devs == dev) { cr = 180; cg = 230; cb = 255; }
                    else                    { cr = 20;  cg = 110; cb = 255; }
                } break;

                /* Gaming / SOCD / Debounce / Movement Trainer toggles: Amber/Violet */
                case TN_SOCD_TOG:
                    if (socd_flags & 0x01U) { cr = 255; cg = 190; cb = 30; }
                    else                    { cr = 90;  cg = 60;  cb = 10; }
                    break;
                case TN_SOCD_WS_TOG:
                    if (socd_flags & 0x02U) { cr = 255; cg = 190; cb = 30; }
                    else                    { cr = 90;  cg = 60;  cb = 10; }
                    break;
                case TN_DEB_TOG:
                    if (tn_get_debounce_mode() == TN_DEB_SYM_EAGER) { cr = 255; cg = 160; cb = 20; }
                    else                                            { cr = 180; cg = 130; cb = 50; }
                    break;
                case CS_TRAINER_TOG:
                    if (tn_get_mt_state()->trainer_on) { cr = 165; cg = 70; cb = 255; }
                    else                               { cr = 90;  cg = 30; cb = 140; }
                    break;
                case GU_TOGG:
                    cr = 255; cg = 150; cb = 20;
                    break;

                /* RGB / Kanagawa controls: Magenta (RM_TOGG dims when user toggled backlight off) */
                case RM_TOGG:
                    if (tn_is_rgb_user_off()) { cr = 95;  cg = 30; cb = 110; }
                    else                      { cr = 220; cg = 70; cb = 255; }
                    break;
                case RM_NEXT:
                case RM_PREV:
                case RM_VALU:
                case RM_VALD:
                case RM_SPDU:
                case RM_SPDD:
                case TN_KANAGAWA:
                    cr = 220; cg = 70; cb = 255;
                    break;

                /* Media & Brightness: Cyan */
                case KC_BRID:
                case KC_BRIU:
                case KC_MPRV:
                case KC_MPLY:
                case KC_MNXT:
                case KC_MUTE:
                case KC_VOLD:
                case KC_VOLU:
                    cr = 40; cg = 220; cb = 255;
                    break;

                /* Persistent OS toggle: Warm white (Win) / Sky blue (Mac) */
                case TN_OS_TOG:
                    if (get_highest_layer(default_layer_state) == _MAC) {
                        cr = 120; cg = 180; cb = 255;
                    } else {
                        cr = 240; cg = 220; cb = 160;
                    }
                    break;

                default:
                    break;
            }

            rgb_matrix_set_color(led, tn_scale_u8(cr, bright), tn_scale_u8(cg, bright), tn_scale_u8(cb, bright));
        }
    }
}

void rgb_shaders_render(uint8_t led_min, uint8_t led_max) {
    bool    usb_powered = terra_nova_is_usb_powered();
    uint8_t bright      = tn_get_effective_brightness();
    uint8_t floor_b     = usb_powered ? 64U : 44U;
    if (bright < floor_b) {
        bright = floor_b; /* Keep indicators legible even at dim user brightness */
    }

    /* 0. Handle soft backlight off (Fn + Home) OR automatic battery dimming on built-in VialRGB effects */
    if (tn_is_rgb_user_off()) {
        for (uint8_t i = led_min; i < led_max; i++) {
            rgb_matrix_set_color(i, 0, 0, 0);
        }
    } else if (!usb_powered && rgb_matrix_get_mode() != RGB_MATRIX_CUSTOM_KANAGAWA_TACTICAL) {
        for (uint8_t i = led_min; i < led_max && i < WS2812_LED_COUNT; i++) {
            ws2812_leds[i].r = tn_scale_u8(ws2812_leds[i].r, TN_BATTERY_BRIGHTNESS_SCALE);
            ws2812_leds[i].g = tn_scale_u8(ws2812_leds[i].g, TN_BATTERY_BRIGHTNESS_SCALE);
            ws2812_leds[i].b = tn_scale_u8(ws2812_leds[i].b, TN_BATTERY_BRIGHTNESS_SCALE);
        }
    }

    /* 1. Transient RawHID host alert overlay (pulsed across function row F1..F12 + Esc + Del) */
    rawhid_alert_t alert = rawhid_get_alert_state();
    if (alert.active) {
        uint8_t pulse = sin8((uint8_t)(sync_timer_read32() >> 2));
        uint8_t scale = (uint8_t)(96U + (pulse >> 1));
        if (!usb_powered) {
            scale = tn_scale_u8(scale, TN_BATTERY_BRIGHTNESS_SCALE);
        }
        uint8_t ar = tn_scale_u8(alert.r, scale);
        uint8_t ag = tn_scale_u8(alert.g, scale);
        uint8_t ab = tn_scale_u8(alert.b, scale);
        for (uint8_t c = 0; c <= 13; c++) {
            uint8_t led = g_led_config.matrix_co[0][c];
            if (led != NO_LED && led >= led_min && led < led_max) {
                rgb_matrix_set_color(led, ar, ag, ab);
            }
        }
    }

    /* 2. Fn + Esc live 1..0 battery percentage bar (highest interactive priority) */
    if (tn_is_bat_bar_active()) {
        uint8_t pct = terra_nova_get_battery_pct();
        uint8_t lit = (pct == 0) ? 1 : (uint8_t)((pct + 9U) / 10U);
        if (lit > 10) {
            lit = 10;
        }

        uint8_t cr = (pct > 50) ? 0 : 255;
        uint8_t cg = (pct > 20) ? 255 : 0;
        uint8_t cb = 0;

        for (uint8_t i = led_min; i < led_max; i++) {
            rgb_matrix_set_color(i, 0, 0, 0);
        }

        bool    charging = terra_nova_is_charging();
        uint8_t breath   = charging ? (uint8_t)(64U + (sin8((uint8_t)(sync_timer_read32() >> 3)) * 3U / 4U)) : bright;

        for (uint8_t k = 0; k < lit; k++) {
            uint8_t led   = tn_bat_bar_leds[k];
            uint8_t scale = (charging && (k == (lit - 1U))) ? breath : bright;
            RGB_MATRIX_INDICATOR_SET_COLOR(led, tn_scale_u8(cr, scale), tn_scale_u8(cg, scale), tn_scale_u8(cb, scale));
        }
        return;
    }

    /* 3. Active-bind layer masking while holding Fn */
    if (IS_LAYER_ON(_FN)) {
        tn_render_fn_mask(led_min, led_max, bright);
        return;
    }

    /* 4. Fallback per-layer Gaming cluster when user selected a non-Kanagawa VialRGB effect */
    if (!tn_is_rgb_user_off() && tn_is_gaming_mode() && rgb_matrix_get_mode() != RGB_MATRIX_CUSTOM_KANAGAWA_TACTICAL) {
        uint8_t w_r = tn_scale_u8(195, bright), w_g = tn_scale_u8(225, bright), w_b = tn_scale_u8(235, bright);
        if (vis_key_w_held && vis_key_s_held) {
            if (vis_last_ws == 1) {
                RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_W, 0, tn_scale_u8(235, bright), tn_scale_u8(255, bright));
                RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_S, tn_scale_u8(10, bright), tn_scale_u8(35, bright), tn_scale_u8(70, bright));
            } else {
                RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_S, 0, tn_scale_u8(235, bright), tn_scale_u8(255, bright));
                RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_W, tn_scale_u8(10, bright), tn_scale_u8(35, bright), tn_scale_u8(70, bright));
            }
        } else {
            RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_W, w_r, w_g, w_b);
            RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_S, w_r, w_g, w_b);
        }

        if (vis_key_a_held && vis_key_d_held) {
            if (vis_last_strafe == 1) {
                RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_A, 0, tn_scale_u8(235, bright), tn_scale_u8(255, bright));
                RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_D, tn_scale_u8(10, bright), tn_scale_u8(35, bright), tn_scale_u8(70, bright));
            } else {
                RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_D, 0, tn_scale_u8(235, bright), tn_scale_u8(255, bright));
                RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_A, tn_scale_u8(10, bright), tn_scale_u8(35, bright), tn_scale_u8(70, bright));
            }
        } else {
            RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_A, w_r, w_g, w_b);
            RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_D, w_r, w_g, w_b);
        }

        /* Dim red Win key to indicate GUI lock */
        RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_LGUI, tn_scale_u8(90, bright), 0, 0);
    }

    /* 5. Caps Lock & Caps Word indicators */
    if (is_caps_word_on()) {
        RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_CAPS, 0, tn_scale_u8(230, bright), tn_scale_u8(255, bright));
    } else if (host_keyboard_led_state().caps_lock) {
        RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_CAPS, bright, bright, bright);
    }

    /* 6. Wireless reconnecting / pairing channel blink on keys 1,2,3 (BT1-3), 4 (2.4G), 6,7 (BT4-5) */
    uint8_t devs  = wireless_get_current_devs();
    uint8_t state = *md_getp_state();
    if (devs != DEVS_USB && state != MD_STATE_CONNECTED) {
        static const uint8_t bt_led_slot[5] = {0, 1, 2, 5, 6};
        uint16_t             period         = (state == MD_STATE_PAIRING) ? 200 : 500;
        bool                 on             = ((sync_timer_read32() / period) & 1U) == 0;
        uint8_t              led            = (devs == DEVS_2G4) ? tn_bat_bar_leds[3] : tn_bat_bar_leds[bt_led_slot[(devs - DEVS_BT1) % 5U]];
        if (on) {
            if (devs == DEVS_2G4) {
                RGB_MATRIX_INDICATOR_SET_COLOR(led, 0, bright, 0);
            } else {
                RGB_MATRIX_INDICATOR_SET_COLOR(led, 0, bright >> 1, bright);
            }
        } else {
            RGB_MATRIX_INDICATOR_SET_COLOR(led, 0, 0, 0);
        }
    } else if (!usb_powered && !terra_nova_is_charging()) {
        /* 7. Non-intrusive low-battery pulse on key '1' (LED 65) when unplugged and battery <= 15% */
        uint8_t pct = terra_nova_get_battery_pct();
        if (pct > 0U && pct <= 15U && ((sync_timer_read32() / 1000U) & 1U) == 0U) {
            RGB_MATRIX_INDICATOR_SET_COLOR(tn_bat_bar_leds[0], tn_scale_u8(255, bright), 0, 0);
        }
    }
}
