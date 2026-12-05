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
    TN_THEME_NEXT,
    TN_DEB_MS,
    TN_SAFE_MODE,
    TN_WPM_BAR,
    TN_RAIN_TOG,
};

/* Debounce runtime modes (RAM-only) */
#define TN_DEB_ASYM_EAGER_DEFER 0 /* Default: 0ms press + defer release (g3ms Moonstone) */
#define TN_DEB_SYM_EAGER        1 /* 0ms press + 0ms release with lockout */

/* Automatic battery brightness scaling (RAM-only, zero EEPROM wear) */
#define TN_BATTERY_BRIGHTNESS_SCALE 154U /* ~60% on normal battery (>25%) */
#define TN_BATTERY_ECO_SCALE        102U /* ~40% + 30 FPS eco step at <=25% battery */

/* Switchable Normal Mode Living Seascape themes (RAM-only) */
typedef enum {
    TN_THEME_SUNSET = 0, /* Golden Esc sun, apricot/coral/plum sky, golden ocean reflections */
    TN_THEME_NIGHT  = 1, /* Silver Esc moon, starry midnight sky + aurora, silver reflections */
    TN_THEME_DAWN   = 2, /* Rose-gold Esc dawn sun, sakura-pink/lavender sky, soft dawn ocean */
    TN_THEME_CUSTOM = 3, /* Live user-editable RAM palette via RawHID 0xFC 0x0B */
    TN_THEME_COUNT  = 4,
} tn_seascape_theme_t;

typedef struct {
    uint8_t sun[3];        /* Esc Sun/Moon RGB */
    uint8_t sky_left[3];   /* Horizon sky RGB near Esc */
    uint8_t sky_right[3];  /* Far-right sky RGB */
    uint8_t cloud[3];      /* Cloud & leading rim RGB */
    uint8_t ocean_top[3];  /* Upper ocean crest RGB */
    uint8_t ocean_deep[3]; /* Abyssal ocean RGB */
    uint8_t glint[3];      /* Solar/lunar water reflection RGB */
} tn_custom_theme_t;

/* Mode-exclusive dynamic RAM arena (loaded on demand when entering Normal vs Game Mode; zero malloc!) */
#define SEA_MAX_WAVES    8U
#define SEA_MAX_SPLASHES 8U
#define SEA_NUM_CLOUDS   3U
#define SEA_MAX_RAIN     6U
#define SEA_WPM_BUCKETS  6U

typedef struct {
    int16_t  pos_q4;
    int16_t  vel_q4;
    int16_t  amp_q4;
    uint16_t w_front;
    uint16_t w_back;
    uint8_t  decay;
    bool     active;
} sea_wave_t;

typedef struct {
    uint8_t px;
    uint8_t py;
    uint8_t energy;
} sea_splash_t;

typedef struct {
    int16_t  x_q4;
    uint8_t  py;
    uint16_t half_w;
    uint8_t  speed;
} sea_cloud_t;

typedef struct {
    uint8_t px;
    int16_t y_q4;
    uint8_t speed;
    bool    active;
} sea_rain_t;

typedef struct {
    sea_wave_t   waves[SEA_MAX_WAVES];
    sea_splash_t splashes[SEA_MAX_SPLASHES];
    sea_cloud_t  clouds[SEA_NUM_CLOUDS];
    sea_rain_t   rain[SEA_MAX_RAIN];
    uint32_t     sea_timer;
    uint32_t     big_wave_ts;
    uint32_t     wpm_bucket_ts;
    uint16_t     typing_energy;
    uint16_t     splash_col_mask; /* 16-bit column occupancy bitmask for O(1) splash rejection */
    uint8_t      wpm_buckets[SEA_WPM_BUCKETS];
    uint8_t      wpm_head;
    uint8_t      wpm_live;
    uint8_t      wpm_peak;
    uint8_t      cloud_div;
    uint8_t      swell_phase;
    uint8_t      chop_phase;
    uint8_t      sun_phase;
    uint8_t      splash_cursor;
    uint8_t      rain_prng;
} tn_seascape_ram_t;

typedef struct {
    uint8_t  hp_pct;         /* 0 = unused, 1..100 live CS2 HP */
    uint8_t  flash_lvl;      /* 0..255 live CS2 flashbang intensity */
    bool     ammo_low;       /* True when active mag < 25% */
    bool     has_defuse_kit; /* True when CT player holds a defuse kit (5s danger threshold) */
    bool     kill_pulse_on;  /* Transient 400ms emerald kill confirmation edge flash */
    uint32_t kill_pulse_ts;
} tn_cs2_gsi_ext_t;

typedef struct {
    uint8_t row;
    uint8_t col;
    uint8_t count;
} tn_chatter_entry_t;

typedef struct {
    mt_state_t       mt;
    socd_state_t     socd;
    gui_lock_state_t gui_lock;
    tn_cs2_gsi_ext_t gsi;
} tn_game_ram_t;

typedef enum {
    TN_RAM_NONE     = 0,
    TN_RAM_SEASCAPE = 1,
    TN_RAM_GAME     = 2,
} tn_ram_owner_t;

typedef union {
    tn_seascape_ram_t sea;
    tn_game_ram_t     game;
} tn_mode_ram_t;

/* Shared mode-exclusive RAM overlay (owned by keymap.c) */
extern tn_mode_ram_t  g_tn_mode_ram;
extern tn_ram_owner_t g_tn_ram_owner;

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
void kanagawa_inject_audio(uint8_t energy, bool beat, uint8_t col_hint);
void kanagawa_init_seascape_ram(tn_seascape_ram_t *sea);
void kanagawa_wpm_tick(tn_seascape_ram_t *sea, uint32_t now);

/* Runtime getters/setters in RAM for rgb_shaders.c, rawhid_vendor.c, and custom_debounce.c */
bool                tn_is_gaming_mode(void);
bool                tn_is_bat_bar_active(void);
bool                tn_is_wpm_bar_active(void);
bool                tn_is_rgb_user_off(void);
bool                tn_is_boot_holding(void);
bool                tn_is_eeclr_holding(void);
bool                tn_is_macro_recording(void);
bool                tn_is_safe_mode(void);
bool                tn_get_safe_pulse(bool *locked_out);
bool                tn_is_rain_enabled(void);
void                tn_set_rain_enabled(bool on);
bool                tn_is_trainer_strict(void);
void                tn_set_trainer_strict(bool strict);
bool                tn_get_charge_done_pulse(void);
uint8_t             tn_get_xfade_alpha(tn_seascape_theme_t *prev_theme_out);
void                tn_get_wpm_stats(uint8_t *live_out, uint8_t *peak_out);
bool                tn_is_eco_battery(void);
uint8_t             tn_get_effective_brightness(void);
uint8_t             tn_get_socd_flags(void);
void                tn_set_socd_modes(socd_mode_t ad_mode, socd_mode_t ws_mode);
void                tn_set_socd_flags(bool ad_en, bool ws_en);
uint8_t             tn_get_debounce_mode(void);
void                tn_set_debounce_mode(uint8_t mode);
uint8_t             tn_get_debounce_ms(void);
void                tn_set_debounce_ms(uint8_t ms);
uint16_t            tn_get_chatter_report(tn_chatter_entry_t *top_out, uint8_t max_entries);
void                tn_reset_chatter_stats(void);
void                tn_set_app_layer(uint8_t layer);
uint8_t             tn_get_app_layer(void);
void                tn_set_tactical_state(bool game_active, uint8_t active_slot, uint8_t c4_leds);
void                tn_set_cs2_gsi_ext(uint8_t flags, uint8_t hp_pct, uint8_t flash_lvl);
bool                tn_is_tactical_active(void);
tn_seascape_theme_t      tn_get_seascape_theme(void);
void                     tn_set_seascape_theme(uint8_t theme);
const tn_custom_theme_t *tn_get_custom_theme(void);
void                     tn_set_custom_theme(const tn_custom_theme_t *cfg, bool apply_now);
const socd_state_t *tn_get_socd_state(void);
const mt_state_t   *tn_get_mt_state(void);
void                tn_get_mt_session_stats(mt_session_stats_t *out);
void                tn_reset_mt_session_stats(void);
void                tn_trigger_radio_pulse(uint8_t dev);
bool                tn_get_radio_pulse(uint8_t *dev_out);
bool                tn_get_app_layer_pulse(uint8_t *layer_out);
