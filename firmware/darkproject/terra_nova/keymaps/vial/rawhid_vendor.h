// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Vendor RawHID command prefixes on Usage Page 0xFF60 (free alongside VIA 0x01..0x13 & Vial 0xFE) */
#define TN_RAWHID_VENDOR_PREFIX   0xFC
#define TN_RAWHID_TACTICAL_PREFIX 0xAB

enum tn_rawhid_cmd {
    TN_CMD_GET_STATUS        = 0x01,
    TN_CMD_SET_APP_LAYER     = 0x02,
    TN_CMD_SET_ALERT         = 0x03,
    TN_CMD_SET_RUNTIME_FLAGS = 0x04,
    TN_CMD_SET_TACTICAL      = 0x05,
};

typedef struct {
    bool    active;
    uint8_t r;
    uint8_t g;
    uint8_t b;
} rawhid_alert_t;

/* Returns true if handled (buffer updated with reply); false if unhandled. Strictly RAM-only. */
bool           rawhid_vendor_handle(uint8_t *data, uint8_t length);
rawhid_alert_t rawhid_get_alert_state(void);
