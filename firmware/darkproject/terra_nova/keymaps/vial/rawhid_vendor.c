// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Secondary RawHID (0xFF60) vendor router + Hardware Safe Mode USB firewall for Terra Nova.
 * - Handles 0xFC vendor commands and 0xAB CS2 tactical shortcut in RAM only (zero EEPROM writes).
 * - When Hardware Safe Mode (Fn + S) is active, __wrap_raw_hid_receive hard-blocks ALL USB/2.4G
 *   modifications (VIA, Vial, EEPROM resets, keymap/macro/RGB writes, matrix snooping, bootloader
 *   jumps, and vendor writes) while allowing strictly read-only status (0xFC 0x01).
 */

#include QMK_KEYBOARD_H
#include "raw_hid.h"
#include "via.h"
#include "terra_nova.h"
#include "tn_state.h"
#include "rawhid_vendor.h"

extern void __real_raw_hid_receive(uint8_t *data, uint8_t length);

static bool     g_alert_active      = false;
static uint8_t  g_alert_r           = 0;
static uint8_t  g_alert_g           = 0;
static uint8_t  g_alert_b           = 0;
static uint32_t g_alert_start_ms    = 0;
static uint32_t g_alert_duration_ms = 0;

/* 16-byte packed RAM state for TN_CMD_SET_OSD_BAR (0xFC 0x0D) — zero EEPROM wear */
typedef struct {
    uint32_t start_ms;
    uint32_t dur_ms;
    uint8_t  style;
    uint8_t  row_sel;
    uint8_t  level;
    uint8_t  r;
    uint8_t  g;
    uint8_t  b;
    uint8_t  flags;
    uint8_t  active;
} rawhid_osd_ram_t;

static rawhid_osd_ram_t g_osd = {0};

static inline void put_u16_le(uint8_t *dst, uint16_t v) {
    dst[0] = (uint8_t)(v & 0xFFU);
    dst[1] = (uint8_t)((v >> 8) & 0xFFU);
}

static inline void put_u32_le(uint8_t *dst, uint32_t v) {
    dst[0] = (uint8_t)(v & 0xFFU);
    dst[1] = (uint8_t)((v >> 8) & 0xFFU);
    dst[2] = (uint8_t)((v >> 16) & 0xFFU);
    dst[3] = (uint8_t)((v >> 24) & 0xFFU);
}

void rawhid_clear_alert(void) {
    g_alert_active = false;
}

void rawhid_clear_osd(void) {
    g_osd.active = 0U;
}

rawhid_osd_t rawhid_get_osd_state(void) {
    uint32_t elapsed = 0U;
    if (g_osd.active) {
        elapsed = sync_timer_elapsed32(g_osd.start_ms);
        if (elapsed >= g_osd.dur_ms) {
            g_osd.active = 0U;
        }
    }
    rawhid_osd_t st = {
        .active     = g_osd.active != 0U,
        .style      = g_osd.style,
        .row_sel    = g_osd.row_sel,
        .level      = g_osd.level,
        .r          = g_osd.r,
        .g          = g_osd.g,
        .b          = g_osd.b,
        .flags      = g_osd.flags,
        .elapsed_ms = elapsed,
        .dur_ms     = g_osd.dur_ms,
    };
    return st;
}

rawhid_alert_t rawhid_get_alert_state(void) {
    if (g_alert_active && sync_timer_elapsed32(g_alert_start_ms) >= g_alert_duration_ms) {
        g_alert_active = false;
    }
    rawhid_alert_t st = {
        .active = g_alert_active,
        .r      = g_alert_r,
        .g      = g_alert_g,
        .b      = g_alert_b,
    };
    return st;
}

/* Linker-wrapped entry point for ALL USB & 2.4GHz RawHID packets (before via.c / vial.c).
 * Hardware Safe Mode (Fn + S) blocks every USB manipulation here — only physical DFU keys
 * or physical Fn + S can bypass/disable it. */
void __attribute__((used, noinline)) __wrap_raw_hid_receive(uint8_t *data, uint8_t length) {
    if (tn_is_safe_mode()) {
        if (data != NULL && length >= 2 && data[0] == TN_RAWHID_VENDOR_PREFIX && data[1] == TN_CMD_GET_STATUS) {
            rawhid_vendor_handle(data, length);
            raw_hid_send(data, length);
            return;
        }
        if (data != NULL && length >= 1) {
            data[0] = id_unhandled;
        }
        raw_hid_send(data, length);
        return;
    }
    __real_raw_hid_receive(data, length);
}

bool rawhid_vendor_handle(uint8_t *data, uint8_t length) {
    if (!data || length < 4) {
        return false;
    }

    /* Defense-in-depth: never accept mutations if Safe Mode is active */
    if (tn_is_safe_mode() && !(data[0] == TN_RAWHID_VENDOR_PREFIX && data[1] == TN_CMD_GET_STATUS)) {
        return false;
    }

    /* Compatibility shortcut for CS2 tactical GSI scripts:
     * [0xAB, game_active, slot, c4_leds] (optional bytes 4..6: gsi_flags, hp_pct, flash_lvl) */
    if (data[0] == TN_RAWHID_TACTICAL_PREFIX) {
        tn_set_tactical_state(data[1] != 0, data[2], data[3]);
        if (length >= 7) {
            tn_set_cs2_gsi_ext(data[4], data[5], data[6]);
        }
        data[1] = tn_is_tactical_active() ? 1 : 0;
        data[2] = vis_active_slot;
        data[3] = vis_c4_leds_lit;
        return true;
    }

    if (data[0] != TN_RAWHID_VENDOR_PREFIX) {
        return false;
    }

    uint8_t cmd = data[1];
    switch (cmd) {
        case TN_CMD_GET_STATUS: {
            uint8_t           active_layer = get_highest_layer(layer_state | default_layer_state);
            uint8_t           default_os   = (get_highest_layer(default_layer_state) == _MAC) ? 1 : 0;
            const mt_state_t *mt           = tn_get_mt_state();
            data[2]                        = active_layer;
            data[3]                        = default_os;
            data[4]                        = wireless_get_current_devs();
            data[5]                        = terra_nova_get_battery_pct();
            data[6]                        = terra_nova_is_charging() ? 1 : 0;
            data[7]                        = tn_is_gaming_mode() ? 1 : 0;
            data[8]                        = tn_get_socd_flags();
            data[9]                        = tn_get_debounce_mode();
            data[10]                       = tn_is_tactical_active() ? 1 : 0;
            data[11]                       = vis_active_slot;
            data[12]                       = vis_c4_leds_lit;
            data[13]                       = tn_get_app_layer();
            data[14]                       = *md_getp_state();
            if (length >= 21) {
                data[15] = terra_nova_is_usb_powered() ? 1 : 0;
                data[16] = tn_is_rgb_user_off() ? 1 : 0;
                data[17] = (mt != NULL && mt->trainer_on) ? 1 : 0;
                data[18] = (mt != NULL) ? mt->bhop_streak : 0;
                data[19] = (uint8_t)tn_get_seascape_theme();
                data[20] = tn_get_debounce_ms();
            }
            if (length >= 26) {
                uint8_t wpm_live = 0, wpm_peak = 0;
                tn_get_wpm_stats(&wpm_live, &wpm_peak);
                data[21] = tn_is_safe_mode() ? 1 : 0;
                data[22] = wpm_live;
                data[23] = wpm_peak;
                data[24] = tn_is_rain_enabled() ? 1 : 0;
                data[25] = tn_is_trainer_strict() ? 1 : 0;
            }
            return true;
        }

        case TN_CMD_SET_APP_LAYER: {
            tn_set_app_layer(data[2]);
            data[2] = tn_get_app_layer();
            return true;
        }

        case TN_CMD_SET_ALERT: {
            if (length < 6) {
                return false;
            }
            uint8_t dur_100ms = data[5];
            if (dur_100ms == 0) {
                g_alert_active = false;
            } else {
                if (dur_100ms > 250) {
                    dur_100ms = 250;
                }
                g_alert_r           = data[2];
                g_alert_g           = data[3];
                g_alert_b           = data[4];
                g_alert_start_ms    = sync_timer_read32();
                g_alert_duration_ms = (uint32_t)dur_100ms * 100UL;
                g_alert_active      = true;
            }
            data[2] = g_alert_active ? 1 : 0;
            return true;
        }

        case TN_CMD_SET_RUNTIME_FLAGS: {
            if (length < 5) {
                return false;
            }
            const socd_state_t *cur = tn_get_socd_state();
            if (cur != NULL) {
                socd_mode_t ad_mode = (data[2] == 0xFFU) ? cur->ad_mode : (socd_mode_t)data[2];
                socd_mode_t ws_mode = (data[3] == 0xFFU) ? cur->ws_mode : (socd_mode_t)data[3];
                tn_set_socd_modes(ad_mode, ws_mode);
            }
            if (data[4] != 0xFFU) {
                tn_set_debounce_mode(data[4]);
            }
            if (length >= 6 && data[5] != 0xFFU && data[5] != 0U) {
                tn_set_debounce_ms(data[5]);
            }
            /* Zero-pad-safe optional bytes: 1 = false/off, 2 = true/on, 0 or 0xFF = unchanged */
            if (length >= 7 && (data[6] == 1U || data[6] == 2U)) {
                tn_set_trainer_strict(data[6] == 2U);
            }
            if (length >= 8 && (data[7] == 1U || data[7] == 2U)) {
                tn_set_rain_enabled(data[7] == 2U);
            }
            data[2] = tn_get_socd_flags();
            data[3] = tn_get_debounce_mode();
            if (length >= 5) {
                data[4] = tn_get_debounce_ms();
            }
            return true;
        }

        case TN_CMD_SET_TACTICAL: {
            if (length < 5) {
                return false;
            }
            tn_set_tactical_state(data[2] != 0, data[3], data[4]);
            if (length >= 8) {
                tn_set_cs2_gsi_ext(data[5], data[6], data[7]);
            }
            data[2] = tn_is_tactical_active() ? 1 : 0;
            data[3] = vis_active_slot;
            data[4] = vis_c4_leds_lit;
            return true;
        }

        case TN_CMD_GET_TRAINER_STATS: {
            if (length < 24) {
                return false;
            }
            mt_session_stats_t st;
            tn_get_mt_session_stats(&st);
            put_u16_le(&data[2],  st.strafe_total);
            put_u16_le(&data[4],  st.strafe_perf);
            put_u16_le(&data[6],  st.strafe_overlaps);
            put_u32_le(&data[8],  st.strafe_gap_sum_ms);
            put_u16_le(&data[12], st.bhop_attempts);
            put_u16_le(&data[14], st.bhop_perf);
            data[16] = st.bhop_best_streak;
            put_u16_le(&data[17], st.cj_attempts);
            put_u16_le(&data[19], st.cj_perf);
            put_u16_le(&data[21], st.jb_attempts);
            if (length >= 25) {
                put_u16_le(&data[23], st.jb_hits);
            }
            return true;
        }

        case TN_CMD_RESET_TRAINER_STATS: {
            tn_reset_mt_session_stats();
            data[2] = 1;
            return true;
        }

        case TN_CMD_SET_THEME: {
            tn_set_seascape_theme(data[2]);
            data[2] = (uint8_t)tn_get_seascape_theme();
            return true;
        }

        case TN_CMD_GET_HEALTH: {
            if (length < 29) {
                return false;
            }
            tn_chatter_entry_t top[8];
            uint16_t           total = tn_get_chatter_report(top, 8U);
            put_u16_le(&data[2], total);
            uint8_t count = 0U;
            for (uint8_t i = 0; i < 8U; i++) {
                if (top[i].count == 0U) {
                    break;
                }
                data[5U + i * 3U]     = top[i].row;
                data[5U + i * 3U + 1] = top[i].col;
                data[5U + i * 3U + 2] = top[i].count;
                count++;
            }
            data[4] = count;
            return true;
        }

        case TN_CMD_RESET_HEALTH: {
            tn_reset_chatter_stats();
            data[2] = 1;
            return true;
        }

        case TN_CMD_SET_CUSTOM_THEME: {
            if (length < 24) {
                return false;
            }
            tn_custom_theme_t cfg;
            bool              apply_now = (data[2] != 0U);
            memcpy(cfg.sun,        &data[3],  3);
            memcpy(cfg.sky_left,   &data[6],  3);
            memcpy(cfg.sky_right,  &data[9],  3);
            memcpy(cfg.cloud,      &data[12], 3);
            memcpy(cfg.ocean_top,  &data[15], 3);
            memcpy(cfg.ocean_deep, &data[18], 3);
            memcpy(cfg.glint,      &data[21], 3);
            tn_set_custom_theme(&cfg, apply_now);
            data[2] = (uint8_t)tn_get_seascape_theme();
            return true;
        }

        case TN_CMD_AUDIO_PULSE: {
            if (length < 5) {
                return false;
            }
            kanagawa_inject_audio(data[2], data[3] != 0U, data[4]);
            data[2] = 1;
            return true;
        }

        case TN_CMD_SET_OSD_BAR: {
            if (length < 10) {
                return false;
            }
            uint8_t style     = data[2];
            uint8_t dur_100ms = data[8];
            if (style == TN_OSD_STYLE_CLEAR || dur_100ms == 0U) {
                g_osd.active = 0U;
            } else {
                if (dur_100ms > 250U) {
                    dur_100ms = 250U;
                }
                g_osd.style    = style;
                g_osd.row_sel  = data[3];
                g_osd.level    = (data[4] > 100U) ? 100U : data[4];
                g_osd.r        = data[5];
                g_osd.g        = data[6];
                g_osd.b        = data[7];
                g_osd.flags    = data[9];
                g_osd.start_ms = sync_timer_read32();
                g_osd.dur_ms   = (uint32_t)dur_100ms * 100UL;
                g_osd.active   = 1U;
            }
            data[2] = g_osd.active;
            data[3] = g_osd.style;
            data[4] = g_osd.level;
            return true;
        }

        default:
            return false;
    }
}
