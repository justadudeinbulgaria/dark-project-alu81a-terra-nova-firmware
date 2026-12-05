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
    TN_CMD_SET_OSD_BAR         = 0x0D,
};

#define TN_OSD_STYLE_BAR        0x00U
#define TN_OSD_STYLE_PULSE      0x01U
#define TN_OSD_STYLE_EDGE_FLASH 0x02U
#define TN_OSD_STYLE_VU         0x03U
#define TN_OSD_STYLE_CLEAR      0xFFU

#define TN_OSD_ROW_FN           0x00U
#define TN_OSD_ROW_NUMBERS      0x01U
#define TN_OSD_ROW_EDGES        0x02U

#define TN_OSD_FLAG_TROUGH      0x01U
#define TN_OSD_FLAG_FADE        0x02U

typedef struct {
    bool    active;
    uint8_t r;
    uint8_t g;
    uint8_t b;
} rawhid_alert_t;

typedef struct {
    bool     active;
    uint8_t  style;
    uint8_t  row_sel;
    uint8_t  level;
    uint8_t  r;
    uint8_t  g;
    uint8_t  b;
    uint8_t  flags;
    uint32_t elapsed_ms;
    uint32_t dur_ms;
} rawhid_osd_t;

/* Pure fractional segment brightness (0..255) for bar key idx in [0, count). */
static inline uint8_t tn_osd_segment_scale(uint8_t idx, uint8_t count, uint8_t level) {
    if (count == 0U || idx >= count || level == 0U) {
        return 0U;
    }
    if (level >= 100U) {
        return 255U;
    }
    uint16_t scaled   = (uint16_t)level * (uint16_t)count;
    uint16_t seg_low  = (uint16_t)idx * 100U;
    uint16_t seg_high = seg_low + 100U;
    if (scaled >= seg_high) {
        return 255U;
    }
    if (scaled <= seg_low) {
        return 0U;
    }
    return (uint8_t)(((uint16_t)(scaled - seg_low) * 255U) / 100U);
}

bool           rawhid_vendor_handle(uint8_t *data, uint8_t length);
rawhid_alert_t rawhid_get_alert_state(void);
void           rawhid_clear_alert(void);
rawhid_osd_t   rawhid_get_osd_state(void);
void           rawhid_clear_osd(void);
