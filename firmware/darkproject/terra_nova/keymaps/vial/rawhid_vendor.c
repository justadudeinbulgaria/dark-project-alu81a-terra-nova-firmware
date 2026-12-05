// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Secondary RawHID (0xFF60) vendor router for Terra Nova.
 * Handles 0xFC vendor commands and 0xAB CS2 tactical shortcut in RAM only (zero EEPROM writes).
 * VIA/Vial packets never reach here (via.c routes only unknown command IDs to raw_hid_receive_kb).
 */

#include QMK_KEYBOARD_H
#include "terra_nova.h"
#include "tn_state.h"
#include "rawhid_vendor.h"

static bool     g_alert_active      = false;
static uint8_t  g_alert_r           = 0;
static uint8_t  g_alert_g           = 0;
static uint8_t  g_alert_b           = 0;
static uint32_t g_alert_start_ms    = 0;
static uint32_t g_alert_duration_ms = 0;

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

bool rawhid_vendor_handle(uint8_t *data, uint8_t length) {
    if (!data || length < 4) {
        return false;
    }

    /* Compatibility shortcut for CS2 tactical GSI scripts: [0xAB, game_active, slot, c4_leds] */
    if (data[0] == TN_RAWHID_TACTICAL_PREFIX) {
        tn_set_tactical_state(data[1] != 0, data[2], data[3]);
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
            uint8_t active_layer = get_highest_layer(layer_state | default_layer_state);
            uint8_t default_os   = (get_highest_layer(default_layer_state) == _MAC) ? 1 : 0;
            data[2]              = active_layer;
            data[3]              = default_os;
            data[4]              = wireless_get_current_devs();
            data[5]              = terra_nova_get_battery_pct();
            data[6]              = terra_nova_is_charging() ? 1 : 0;
            data[7]              = tn_is_gaming_mode() ? 1 : 0;
            data[8]              = tn_get_socd_flags();
            data[9]              = tn_get_debounce_mode();
            data[10]             = tn_is_tactical_active() ? 1 : 0;
            data[11]             = vis_active_slot;
            data[12]             = vis_c4_leds_lit;
            data[13]             = tn_get_app_layer();
            data[14]             = *md_getp_state();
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
            uint8_t cur_flags = tn_get_socd_flags();
            bool    ad_en     = (data[2] == 0xFF) ? ((cur_flags & 0x01U) != 0) : (data[2] != 0);
            bool    ws_en     = (data[3] == 0xFF) ? ((cur_flags & 0x02U) != 0) : (data[3] != 0);
            tn_set_socd_flags(ad_en, ws_en);
            if (data[4] != 0xFF) {
                tn_set_debounce_mode(data[4]);
            }
            data[2] = tn_get_socd_flags();
            data[3] = tn_get_debounce_mode();
            return true;
        }

        case TN_CMD_SET_TACTICAL: {
            if (length < 5) {
                return false;
            }
            tn_set_tactical_state(data[2] != 0, data[3], data[4]);
            data[2] = tn_is_tactical_active() ? 1 : 0;
            data[3] = vis_active_slot;
            data[4] = vis_c4_leds_lit;
            return true;
        }

        default:
            return false;
    }
}
