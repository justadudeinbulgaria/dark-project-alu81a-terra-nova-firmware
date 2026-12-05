// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "quantum_keycodes.h"
#include "socd.h"
#include "movement_trainer.h"

/* Fixed layer contract (Layers 0..3 reserved; Layers 4..9 free for Vial & RawHID) */
enum tn_layers {
    _WIN = 0,
    _MAC,
    _GAME,
    _FN,
    _USER0,
    _USER1,
    _USER2,
    _USER3,
    _USER4,
    _USER5,
};

/* Custom keycodes (order MUST match vial.json customKeycodes) */
enum tn_keycodes {
    TN_USB = QK_KB_0,
    TN_2G4,
    TN_BT1,
    TN_BT2,
    TN_BT3,
    TN_BT4,
    TN_BT5,
    TN_BAT_BAR,
    TN_OS_TOG,
    TN_SOCD_TOG,
    TN_SOCD_WS_TOG,
    TN_DEB_TOG,
    TN_KANAGAWA,
    CS_TRAINER_TOG,
};

/* Debounce runtime modes (RAM-only) */
#define TN_DEB_ASYM_EAGER_DEFER 0 /* Default: 0ms press + 5ms defer release (g3ms Moonstone) */
#define TN_DEB_SYM_EAGER        1 /* 0ms press + 0ms release with 5ms lockout */

/* Automatic battery brightness scaling (~60% on battery, 100% on USB; RAM-only, zero EEPROM wear) */
#define TN_BATTERY_BRIGHTNESS_SCALE 154U

/* Shared visual globals consumed by rgb_matrix_user.inc (all RAM-only, zero EEPROM wear) */
extern bool    vis_hw_game_mode;     /* Physical top-edge C9 switch (Mac detent = Gaming ON) */
extern bool    vis_ghub_game_active; /* ScrollLock (G HUB Lua) OR RawHID CS2 GSI OR Home+End active */
extern bool    vis_key_a_held;       /* Physical A state */
extern bool    vis_key_d_held;       /* Physical D state */
extern uint8_t vis_last_strafe;      /* 0 = none, 1 = A, 2 = D */
extern bool    vis_key_w_held;       /* Physical W state */
extern bool    vis_key_s_held;       /* Physical S state */
extern uint8_t vis_last_ws;          /* 0 = none, 1 = W, 2 = S */
extern uint8_t vis_c4_leds_lit;      /* Live CS2 C4 countdown bar (0..12 on F1..F12) */
extern uint8_t vis_active_slot;      /* Live CS2 weapon slot (1..5) */

/* Defined inside rgb_matrix_user.inc when RGB_MATRIX_CUSTOM_USER is enabled */
void kanagawa_inject_ripple(uint8_t row, uint8_t col, bool big_wave);

/* Runtime getters/setters in RAM for rgb_shaders.c, rawhid_vendor.c, and custom_debounce.c */
bool                tn_is_gaming_mode(void);
bool                tn_is_bat_bar_active(void);
bool                tn_is_rgb_user_off(void);
bool                tn_is_boot_holding(void);
bool                tn_is_eeclr_holding(void);
uint8_t             tn_get_effective_brightness(void);
uint8_t             tn_get_socd_flags(void);
void                tn_set_socd_flags(bool ad_en, bool ws_en);
uint8_t             tn_get_debounce_mode(void);
void                tn_set_debounce_mode(uint8_t mode);
void                tn_set_app_layer(uint8_t layer);
uint8_t             tn_get_app_layer(void);
void                tn_set_tactical_state(bool game_active, uint8_t active_slot, uint8_t c4_leds);
bool                tn_is_tactical_active(void);
const socd_state_t *tn_get_socd_state(void);
const mt_state_t   *tn_get_mt_state(void);
