// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Priority per-key RGB indicator overlays for Dark Project ALU81A Terra Nova.
 * Strictly RAM-only (zero EEPROM writes).
 *
 * Priority order:
 *   0. Soft backlight off (Fn + Home) & automatic battery/eco dimming on non-Kanagawa VialRGB modes
 *   1. Transient RawHID alert overlay (host daemon notification)
 *   2. Fn + Esc live 1..0 battery percentage bar + clean charging breath
 *   3. _FN active-bind layer masking (unmapped keys off, active binds color-coded, hold-guard blink)
 *   4. Fallback _GAME WASD/SOCD/Win-lock cluster (when not running KANAGAWA_TACTICAL)
 *   5. Caps Lock / Caps Word + Layer Lock indicator
 *   6. Wireless reconnecting/pairing blink + 0.8s radio switch pulse + 0.6s app-layer badge + <=15% low-bat pulse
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

static inline uint8_t tn_dev_to_led(uint8_t dev) {
    static const uint8_t bt_led_slot[5] = {0, 1, 2, 5, 6};
    if (dev == DEVS_2G4) return tn_bat_bar_leds[3]; /* Key '4' */
    if (dev == DEVS_USB) return tn_bat_bar_leds[4]; /* Key '5' */
    if (dev >= DEVS_BT1 && dev <= DEVS_BT5) {
        return tn_bat_bar_leds[bt_led_slot[(dev - DEVS_BT1) % 5U]];
    }
    return tn_bat_bar_leds[4];
}

static void tn_render_fn_mask(uint8_t led_min, uint8_t led_max, uint8_t bright) {
    uint8_t             active_devs  = wireless_get_current_devs();
    const socd_state_t *socd         = tn_get_socd_state();
    const mt_state_t   *mt           = tn_get_mt_state();
    bool                hold_blink   = ((sync_timer_read32() / 120U) & 1U) == 0;
    bool                boot_holding = tn_is_boot_holding();
    bool                eeclr_hold   = tn_is_eeclr_holding();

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

            uint8_t cr = 40, cg = 220, cb = 140;

            switch (kc) {
                case QK_BOOT:
                    if (boot_holding && hold_blink) { cr = 255; cg = 255; cb = 255; }
                    else                            { cr = 255; cg = 28;  cb = 28;  }
                    break;
                case EE_CLR:
                    if (eeclr_hold && hold_blink)   { cr = 255; cg = 255; cb = 255; }
                    else                            { cr = 255; cg = 28;  cb = 28;  }
                    break;

                case TN_BAT_BAR:
                    cr = 20; cg = 255; cb = 90;
                    break;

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

                /* 3-Mode SOCD color coding (Game Mode only; locked dim in Standard Mode) */
                case TN_SOCD_TOG:
                    if (socd == NULL)                               { cr = 28;  cg = 22;  cb = 16;  }
                    else if (socd->ad_mode == SOCD_MODE_NEUTRAL)    { cr = 0;   cg = 235; cb = 255; }
                    else if (socd->ad_mode == SOCD_MODE_LAST_INPUT) { cr = 255; cg = 185; cb = 20;  }
                    else                                            { cr = 80;  cg = 55;  cb = 12;  }
                    break;
                case TN_SOCD_WS_TOG:
                    if (socd == NULL)                               { cr = 28;  cg = 22;  cb = 16;  }
                    else if (socd->ws_mode == SOCD_MODE_NEUTRAL)    { cr = 0;   cg = 235; cb = 255; }
                    else if (socd->ws_mode == SOCD_MODE_LAST_INPUT) { cr = 255; cg = 185; cb = 20;  }
                    else                                            { cr = 80;  cg = 55;  cb = 12;  }
                    break;

                case TN_DEB_TOG:
                    if (tn_get_debounce_mode() == TN_DEB_SYM_EAGER) { cr = 255; cg = 160; cb = 20; }
                    else                                            { cr = 180; cg = 130; cb = 50; }
                    break;
                case TN_DEB_MS: {
                    uint8_t ms = tn_get_debounce_ms();
                    if (ms == 3U)      { cr = 40;  cg = 255; cb = 160; } /* 3 ms ultra-fast */
                    else if (ms == 8U) { cr = 255; cg = 100; cb = 30;  } /* 8 ms anti-chatter */
                    else               { cr = 220; cg = 175; cb = 50;  } /* 5 ms Moonstone default */
                } break;

                case CS_TRAINER_TOG:
                    if (mt != NULL && mt->trainer_on) { cr = 165; cg = 70; cb = 255; }
                    else                              { cr = 90;  cg = 30; cb = 140; }
                    break;
                case GU_TOGG:
                    cr = 255; cg = 150; cb = 20;
                    break;

                case TN_THEME_NEXT: {
                    tn_seascape_theme_t th = tn_get_seascape_theme();
                    if (th == TN_THEME_NIGHT)       { cr = 160; cg = 195; cb = 255; } /* Moonlit silver-blue */
                    else if (th == TN_THEME_DAWN)   { cr = 255; cg = 130; cb = 180; } /* Sakura pink */
                    else if (th == TN_THEME_CUSTOM) {
                        const tn_custom_theme_t *ct = tn_get_custom_theme();
                        cr = ct->sun[0]; cg = ct->sun[1]; cb = ct->sun[2];
                    } else                          { cr = 255; cg = 165; cb = 40;  } /* Sunset gold */
                } break;
                case TN_RAIN_TOG:
                    if (tn_is_rain_enabled()) { cr = 80; cg = 195; cb = 255; }
                    else                      { cr = 30; cg = 65;  cb = 110; }
                    break;
                case TN_WPM_BAR:
                    cr = 40; cg = 235; cb = 255;
                    break;
                case TN_SAFE_MODE:
                    if (tn_is_safe_mode()) { cr = 0;  cg = 255; cb = 140; } /* Bright shield emerald when locked */
                    else                   { cr = 45; cg = 75;  cb = 95;  } /* Dim slate when unlocked */
                    break;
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

                case QK_LLCK:
#ifdef LAYER_LOCK_ENABLE
                    if (is_layer_locked(_FN)) { cr = 255; cg = 255; cb = 255; }
                    else
#endif
                    { cr = 130; cg = 215; cb = 255; }
                    break;

                case DM_REC1:
                case DM_REC2:
                    if (tn_is_macro_recording() && hold_blink) { cr = 255; cg = 255; cb = 255; }
                    else                                       { cr = 255; cg = 45;  cb = 70;  }
                    break;
                case DM_PLY1:
                case DM_PLY2:
                    cr = 50; cg = 255; cb = 140;
                    break;
                case DM_RSTP:
                    cr = 255; cg = 175; cb = 35;
                    break;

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
    uint8_t floor_b     = usb_powered ? 64U : 40U;
    if (bright < floor_b) {
        bright = floor_b;
    }

    /* 0. Handle soft backlight off (Fn + Home) OR automatic battery/eco dimming on built-in VialRGB effects */
    if (tn_is_rgb_user_off()) {
        for (uint8_t i = led_min; i < led_max; i++) {
            rgb_matrix_set_color(i, 0, 0, 0);
        }
    } else if (!usb_powered && rgb_matrix_get_mode() != RGB_MATRIX_CUSTOM_KANAGAWA_TACTICAL) {
        uint8_t bscale = tn_is_eco_battery() ? TN_BATTERY_ECO_SCALE : TN_BATTERY_BRIGHTNESS_SCALE;
        for (uint8_t i = led_min; i < led_max && i < WS2812_LED_COUNT; i++) {
            ws2812_leds[i].r = tn_scale_u8(ws2812_leds[i].r, bscale);
            ws2812_leds[i].g = tn_scale_u8(ws2812_leds[i].g, bscale);
            ws2812_leds[i].b = tn_scale_u8(ws2812_leds[i].b, bscale);
        }
    }

    /* 1. Transient RawHID host alert overlay */
    rawhid_alert_t alert = rawhid_get_alert_state();
    if (alert.active) {
        uint8_t pulse = sin8((uint8_t)(sync_timer_read32() >> 2));
        uint8_t scale = (uint8_t)(96U + (pulse >> 1));
        if (!usb_powered) {
            scale = tn_scale_u8(scale, tn_is_eco_battery() ? TN_BATTERY_ECO_SCALE : TN_BATTERY_BRIGHTNESS_SCALE);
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

    /* 1b. Transient RawHID Standard/Game Hardware OSD Bar (0xFC 0x0D) */
    rawhid_osd_t osd = rawhid_get_osd_state();
    if (osd.active) {
        uint8_t master = bright;
        if ((osd.flags & TN_OSD_FLAG_FADE) && osd.style != TN_OSD_STYLE_VU && osd.dur_ms > 250U) {
            uint32_t rem = (osd.dur_ms > osd.elapsed_ms) ? (osd.dur_ms - osd.elapsed_ms) : 0U;
            if (rem < 250U) {
                master = (uint8_t)(((uint32_t)master * rem) / 250U);
            }
        }
        if (osd.style == TN_OSD_STYLE_PULSE) {
            uint8_t p = sin8((uint8_t)(sync_timer_read32() >> 2));
            master    = tn_scale_u8(master, (uint8_t)(90U + ((uint16_t)p * 165U) / 255U));
        }
        if (osd.style == TN_OSD_STYLE_EDGE_FLASH || osd.row_sel == TN_OSD_ROW_EDGES) {
            uint32_t rem = (osd.dur_ms > osd.elapsed_ms) ? (osd.dur_ms - osd.elapsed_ms) : 0U;
            uint8_t  ef  = (osd.dur_ms > 0U) ? (uint8_t)(((uint32_t)master * rem) / osd.dur_ms) : master;
            uint8_t  er  = tn_scale_u8(osd.r, ef);
            uint8_t  eg  = tn_scale_u8(osd.g, ef);
            uint8_t  eb  = tn_scale_u8(osd.b, ef);
            static const uint8_t edge_rc[][2] = {
                {0, 0}, {1, 0}, {2, 0}, {3, 0}, {4, 0}, {5, 0},
                {0, 13}, {1, 14}, {2, 14}, {3, 13}, {4, 13}, {5, 14},
            };
            for (uint8_t k = 0; k < (uint8_t)(sizeof(edge_rc) / sizeof(edge_rc[0])); k++) {
                uint8_t led = g_led_config.matrix_co[edge_rc[k][0]][edge_rc[k][1]];
                if (led != NO_LED && led >= led_min && led < led_max) {
                    rgb_matrix_set_color(led, er, eg, eb);
                }
            }
        } else {
            uint8_t row    = (osd.row_sel == TN_OSD_ROW_NUMBERS) ? 1U : 0U;
            uint8_t count  = (osd.row_sel == TN_OSD_ROW_NUMBERS) ? 10U : 12U;
            bool    trough = (osd.flags & TN_OSD_FLAG_TROUGH) != 0U;
            for (uint8_t i = 0; i < count; i++) {
                uint8_t led = g_led_config.matrix_co[row][1U + i];
                if (led == NO_LED || led < led_min || led >= led_max) {
                    continue;
                }
                uint8_t seg = (osd.style == TN_OSD_STYLE_PULSE && osd.level == 0U)
                                  ? 255U
                                  : tn_osd_segment_scale(i, count, osd.level);
                if (seg > 0U) {
                    uint8_t sc = tn_scale_u8(master, seg);
                    rgb_matrix_set_color(led, tn_scale_u8(osd.r, sc), tn_scale_u8(osd.g, sc), tn_scale_u8(osd.b, sc));
                } else if (trough) {
                    uint8_t tr = tn_scale_u8(master, 28U);
                    rgb_matrix_set_color(led, tn_scale_u8(osd.r, tr) >> 1, tn_scale_u8(osd.g, tr) >> 1, tn_scale_u8(osd.b, tr));
                }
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

    /* 2b. Fn + Tab live typing WPM bar across 1..0 (10 WPM per LED, color-graded) */
    if (tn_is_wpm_bar_active()) {
        uint8_t wpm_live = 0, wpm_peak = 0;
        tn_get_wpm_stats(&wpm_live, &wpm_peak);
        uint8_t lit = (wpm_live == 0U) ? 0U : (uint8_t)((wpm_live + 9U) / 10U);
        if (lit > 10U) lit = 10U;

        uint8_t cr = 40, cg = 200, cb = 255;
        if      (wpm_live >= 110U) { cr = 255; cg = 60;  cb = 220; } /* 110+ WPM: Neon Magenta */
        else if (wpm_live >= 80U)  { cr = 255; cg = 195; cb = 35;  } /* 80-109 WPM: Gold */
        else if (wpm_live >= 40U)  { cr = 30;  cg = 255; cb = 120; } /* 40-79 WPM: Emerald */

        for (uint8_t i = led_min; i < led_max; i++) {
            rgb_matrix_set_color(i, 0, 0, 0);
        }
        for (uint8_t k = 0; k < lit; k++) {
            RGB_MATRIX_INDICATOR_SET_COLOR(tn_bat_bar_leds[k], tn_scale_u8(cr, bright), tn_scale_u8(cg, bright), tn_scale_u8(cb, bright));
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
            } else if (vis_last_ws == 2) {
                RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_S, 0, tn_scale_u8(235, bright), tn_scale_u8(255, bright));
                RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_W, tn_scale_u8(10, bright), tn_scale_u8(35, bright), tn_scale_u8(70, bright));
            } else {
                RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_W, tn_scale_u8(10, bright), tn_scale_u8(35, bright), tn_scale_u8(70, bright));
                RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_S, tn_scale_u8(10, bright), tn_scale_u8(35, bright), tn_scale_u8(70, bright));
            }
        } else {
            RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_W, w_r, w_g, w_b);
            RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_S, w_r, w_g, w_b);
        }

        if (vis_key_a_held && vis_key_d_held) {
            if (vis_last_strafe == 1) {
                RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_A, 0, tn_scale_u8(235, bright), tn_scale_u8(255, bright));
                RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_D, tn_scale_u8(10, bright), tn_scale_u8(35, bright), tn_scale_u8(70, bright));
            } else if (vis_last_strafe == 2) {
                RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_D, 0, tn_scale_u8(235, bright), tn_scale_u8(255, bright));
                RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_A, tn_scale_u8(10, bright), tn_scale_u8(35, bright), tn_scale_u8(70, bright));
            } else {
                RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_A, tn_scale_u8(10, bright), tn_scale_u8(35, bright), tn_scale_u8(70, bright));
                RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_D, tn_scale_u8(10, bright), tn_scale_u8(35, bright), tn_scale_u8(70, bright));
            }
        } else {
            RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_A, w_r, w_g, w_b);
            RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_D, w_r, w_g, w_b);
        }

        RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_LGUI, tn_scale_u8(90, bright), 0, 0);
    }

    /* 5. Caps Lock, Caps Word & Layer Lock indicators */
    if (is_caps_word_on()) {
        RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_CAPS, 0, tn_scale_u8(230, bright), tn_scale_u8(255, bright));
    } else if (host_keyboard_led_state().caps_lock) {
        RGB_MATRIX_INDICATOR_SET_COLOR(TN_LED_CAPS, bright, bright, bright);
    }
#ifdef LAYER_LOCK_ENABLE
    if (layer_state != 0 && is_layer_locked(get_highest_layer(layer_state))) {
        uint8_t l_led = g_led_config.matrix_co[3][9]; /* 'L' key subtle cyan lock pip */
        RGB_MATRIX_INDICATOR_SET_COLOR(l_led, tn_scale_u8(110, bright), tn_scale_u8(220, bright), bright);
    }
#endif
    if (tn_is_macro_recording() && ((sync_timer_read32() / 250U) & 1U) == 0U) {
        uint8_t rec_led = g_led_config.matrix_co[0][4]; /* F4 pulses crimson while recording live RAM macro */
        RGB_MATRIX_INDICATOR_SET_COLOR(rec_led, tn_scale_u8(255, bright), tn_scale_u8(30, bright), tn_scale_u8(45, bright));
    }

    /* 6. Per-app profile layer activation badge (0.6s color-coded flash on F1..F6 for _USER0.._USER5) */
    uint8_t app_l = 0;
    if (tn_get_app_layer_pulse(&app_l) && app_l >= _USER0 && app_l <= _USER5) {
        static const uint8_t badge_rgb[6][3] = {
            {0, 220, 255},   /* _USER0: Cyan */
            {120, 255, 100}, /* _USER1: Emerald */
            {255, 190, 40},  /* _USER2: Gold */
            {220, 90, 255},  /* _USER3: Violet */
            {255, 100, 140}, /* _USER4: Rose */
            {255, 255, 255}, /* _USER5: White */
        };
        uint8_t slot = (uint8_t)(app_l - _USER0);
        uint8_t led  = g_led_config.matrix_co[0][1U + slot]; /* F1..F6 */
        RGB_MATRIX_INDICATOR_SET_COLOR(led,
                                       tn_scale_u8(badge_rgb[slot][0], bright),
                                       tn_scale_u8(badge_rgb[slot][1], bright),
                                       tn_scale_u8(badge_rgb[slot][2], bright));
    }

    /* 6b. Hardware Safe Mode toggle confirmation pulse (0.8s emerald=LOCKED, amber=UNLOCKED on 'S') */
    bool safe_locked = false;
    if (tn_get_safe_pulse(&safe_locked)) {
        uint8_t s_led = g_led_config.matrix_co[3][2]; /* 'S' key */
        if (safe_locked) {
            RGB_MATRIX_INDICATOR_SET_COLOR(s_led, 0, bright, tn_scale_u8(140, bright));
        } else {
            RGB_MATRIX_INDICATOR_SET_COLOR(s_led, bright, tn_scale_u8(170, bright), tn_scale_u8(25, bright));
        }
    }

    /* 6c. 100% Battery charge-complete 3 s emerald wave across 1..0 */
    if (tn_get_charge_done_pulse()) {
        uint8_t phase = (uint8_t)(sync_timer_read32() >> 2);
        for (uint8_t k = 0; k < 10U; k++) {
            uint8_t w = (uint8_t)(80U + (sin8((uint8_t)(phase - k * 24U)) * 175U >> 8));
            uint8_t s = tn_scale_u8(bright, w);
            RGB_MATRIX_INDICATOR_SET_COLOR(tn_bat_bar_leds[k], 0, s, tn_scale_u8(110, s));
        }
    }

    /* 7. Wireless reconnecting/pairing blink, OR 0.8s radio switch confirmation pulse, OR <=15% low-bat pulse */
    uint8_t devs      = wireless_get_current_devs();
    uint8_t state     = *md_getp_state();
    uint8_t pulse_dev = DEVS_USB;
    if (devs != DEVS_USB && state != MD_STATE_CONNECTED) {
        uint16_t period = (state == MD_STATE_PAIRING) ? 200 : 500;
        bool     on     = ((sync_timer_read32() / period) & 1U) == 0;
        uint8_t  led    = tn_dev_to_led(devs);
        if (on) {
            if (devs == DEVS_2G4) {
                RGB_MATRIX_INDICATOR_SET_COLOR(led, 0, bright, 0);
            } else {
                RGB_MATRIX_INDICATOR_SET_COLOR(led, 0, bright >> 1, bright);
            }
        } else {
            RGB_MATRIX_INDICATOR_SET_COLOR(led, 0, 0, 0);
        }
    } else if (tn_get_radio_pulse(&pulse_dev)) {
        uint8_t led = tn_dev_to_led(pulse_dev);
        if (pulse_dev == DEVS_USB) {
            RGB_MATRIX_INDICATOR_SET_COLOR(led, bright, bright, bright);
        } else if (pulse_dev == DEVS_2G4) {
            RGB_MATRIX_INDICATOR_SET_COLOR(led, 0, bright, tn_scale_u8(90, bright));
        } else {
            RGB_MATRIX_INDICATOR_SET_COLOR(led, tn_scale_u8(60, bright), tn_scale_u8(170, bright), bright);
        }
    } else if (!usb_powered && !terra_nova_is_charging()) {
        uint8_t pct = terra_nova_get_battery_pct();
        if (pct > 0U && pct <= 15U && ((sync_timer_read32() / 1000U) & 1U) == 0U) {
            RGB_MATRIX_INDICATOR_SET_COLOR(tn_bat_bar_leds[0], tn_scale_u8(255, bright), 0, 0);
        }
    }
}
