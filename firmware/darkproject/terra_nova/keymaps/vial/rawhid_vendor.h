// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Secondary RawHID protocol constants (guaranteed free of VIA 0x01..0x13 and Vial 0xFE/0xFF) */
#define TN_RAWHID_VENDOR_PREFIX   0xFCU
#define TN_RAWHID_TACTICAL_PREFIX 0xABU /* Optional CS2 GSI direct shortcut */

enum tn_rawhid_cmd {
    TN_CMD_GET_STATUS          = 0x01,
    TN_CMD_SET_APP_LAYER       = 0x02,
    TN_CMD_SET_ALERT           = 0x03,
    TN_CMD_SET_RUNTIME_FLAGS   = 0x04,
    TN_CMD_SET_TACTICAL        = 0x05,
    TN_CMD_GET_TRAINER_STATS   = 0x06,
    TN_CMD_RESET_TRAINER_STATS = 0x07,
    TN_CMD_SET_THEME           = 0x08,
    TN_CMD_GET_HEALTH          = 0x09,
    TN_CMD_RESET_HEALTH        = 0x0A,
    TN_CMD_SET_CUSTOM_THEME    = 0x0B,
    TN_CMD_AUDIO_PULSE         = 0x0C,
};

typedef struct {
    bool    active;
    uint8_t r;
    uint8_t g;
    uint8_t b;
} rawhid_alert_t;

bool           rawhid_vendor_handle(uint8_t *data, uint8_t length);
rawhid_alert_t rawhid_get_alert_state(void);
void           rawhid_clear_alert(void);
