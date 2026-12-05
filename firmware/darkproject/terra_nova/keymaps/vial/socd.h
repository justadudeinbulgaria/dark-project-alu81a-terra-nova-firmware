// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Standard USB HID / QMK basic keycodes */
#define SOCD_KC_A    0x0004U
#define SOCD_KC_D    0x0007U
#define SOCD_KC_S    0x0016U
#define SOCD_KC_W    0x001AU
#define SOCD_KC_LGUI 0x00E3U
#define SOCD_KC_RGUI 0x00E7U

typedef enum {
    SOCD_DIR_NONE = 0,
    SOCD_DIR_NEG  = 1, /* A or W */
    SOCD_DIR_POS  = 2, /* D or S */
} socd_dir_t;

typedef enum {
    SOCD_MODE_OFF        = 0, /* Raw passthrough */
    SOCD_MODE_NEUTRAL    = 1, /* Tournament / Valve CS2-legal: simultaneous press outputs NEITHER */
    SOCD_MODE_LAST_INPUT = 2, /* Snap-Tap: last pressed wins */
} socd_mode_t;

typedef void (*socd_emit_fn)(uint16_t keycode, bool pressed);

typedef struct {
    socd_mode_t ad_mode;
    socd_mode_t ws_mode;
    bool        ad_enabled; /* Mirrors (ad_mode != SOCD_MODE_OFF) */
    bool        ws_enabled; /* Mirrors (ws_mode != SOCD_MODE_OFF) */
    bool        a_held;
    bool        d_held;
    bool        w_held;
    bool        s_held;
    socd_dir_t  active_ad;
    socd_dir_t  active_ws;
} socd_state_t;

typedef struct {
    bool locked;
    bool lgui_passed;
    bool rgui_passed;
} gui_lock_state_t;

void socd_init(socd_state_t *s);
void socd_set_modes(socd_state_t *s, socd_mode_t ad_mode, socd_mode_t ws_mode, socd_emit_fn emit);
void socd_set_enabled(socd_state_t *s, bool ad_en, bool ws_en, socd_emit_fn emit);
bool socd_process_key(socd_state_t *s, uint16_t keycode, bool pressed, socd_emit_fn emit);

void gui_lock_init(gui_lock_state_t *g);
void gui_lock_set(gui_lock_state_t *g, bool locked);
bool gui_lock_process(gui_lock_state_t *g, uint16_t keycode, bool pressed);
