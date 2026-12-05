// SPDX-License-Identifier: GPL-2.0-or-later

#include QMK_KEYBOARD_H
#include "terra_nova.h"
#include "tn_state.h"
#include "socd.h"
#include "movement_trainer.h"
#include "keycode_bloom.h"
#include "rgb_shaders.h"
#include "rawhid_vendor.h"
#include "dynamic_keymap.h"
#include "vial.h"
#include <string.h>

/* One-time EEPROM migration sentinel + bit 31 Hardware Safe Mode flag (persists across USB replugs!) */
#define TN_EECONFIG_SEED_V1    0x544E0001UL
#define TN_EECONFIG_SEED_V2    0x544E0002UL
#define TN_EECONFIG_SEED_MAGIC 0x544E0003UL
#define TN_EECONFIG_SAFE_BIT   0x80000000UL
#define TN_EECONFIG_VER_MASK   0x7FFFFFFFUL

/* Mutually-exclusive mode RAM overlay (Seascape vs Game Mode never coexist in SRAM; zero malloc!) */
tn_mode_ram_t  g_tn_mode_ram;
tn_ram_owner_t g_tn_ram_owner = TN_RAM_NONE;

/* Visual state globals consumed by rgb_matrix_user.inc (all RAM-only) */
bool    vis_hw_game_mode     = false;
bool    vis_ghub_game_active = false;
bool    vis_key_a_held       = false;
bool    vis_key_d_held       = false;
uint8_t vis_last_strafe      = 0;
bool    vis_key_w_held       = false;
bool    vis_key_s_held       = false;
uint8_t vis_last_ws          = 0;
uint8_t vis_c4_leds_lit      = 0;
uint8_t vis_active_slot      = 0;

/* Compile-time 128-bit 2-hash Bloom filters in .rodata (0 B SRAM) for O(1) hot-path rejection
 * in process_record_user() (0% false negatives guaranteed).
 * Standard Mode omits A/D/W/S/Space/LCtrl/Win/Home/End because SOCD, Win-lock & Trainer are
 * strictly Game-Mode-only, rejecting ~90%+ of all normal typing keys in ~6 CPU cycles. */
#define TN_SYS_BLOOM_LO ( \
    TN_BLOOM128_LO_BIT(RM_TOGG)        | TN_BLOOM128_LO_BIT(RM_VALU)       | \
    TN_BLOOM128_LO_BIT(RM_NEXT)        | TN_BLOOM128_LO_BIT(RM_PREV)       | \
    TN_BLOOM128_LO_BIT(QK_BOOT)        | TN_BLOOM128_LO_BIT(EE_CLR)        | \
    TN_BLOOM128_LO_BIT(TN_USB)         | TN_BLOOM128_LO_BIT(TN_2G4)        | \
    TN_BLOOM128_LO_BIT(TN_BT1)         | TN_BLOOM128_LO_BIT(TN_BT2)        | \
    TN_BLOOM128_LO_BIT(TN_BT3)         | TN_BLOOM128_LO_BIT(TN_BT4)        | \
    TN_BLOOM128_LO_BIT(TN_BT5)         | TN_BLOOM128_LO_BIT(TN_BAT_BAR)    | \
    TN_BLOOM128_LO_BIT(TN_OS_TOG)      | TN_BLOOM128_LO_BIT(TN_SOCD_TOG)   | \
    TN_BLOOM128_LO_BIT(TN_SOCD_WS_TOG) | TN_BLOOM128_LO_BIT(TN_DEB_TOG)    | \
    TN_BLOOM128_LO_BIT(TN_KANAGAWA)    | TN_BLOOM128_LO_BIT(CS_TRAINER_TOG)| \
    TN_BLOOM128_LO_BIT(TN_THEME_NEXT)  | TN_BLOOM128_LO_BIT(TN_DEB_MS)     | \
    TN_BLOOM128_LO_BIT(TN_SAFE_MODE)   | TN_BLOOM128_LO_BIT(TN_WPM_BAR)    | \
    TN_BLOOM128_LO_BIT(TN_RAIN_TOG))

#define TN_SYS_BLOOM_HI ( \
    TN_BLOOM128_HI_BIT(RM_TOGG)        | TN_BLOOM128_HI_BIT(RM_VALU)       | \
    TN_BLOOM128_HI_BIT(RM_NEXT)        | TN_BLOOM128_HI_BIT(RM_PREV)       | \
    TN_BLOOM128_HI_BIT(QK_BOOT)        | TN_BLOOM128_HI_BIT(EE_CLR)        | \
    TN_BLOOM128_HI_BIT(TN_USB)         | TN_BLOOM128_HI_BIT(TN_2G4)        | \
    TN_BLOOM128_HI_BIT(TN_BT1)         | TN_BLOOM128_HI_BIT(TN_BT2)        | \
    TN_BLOOM128_HI_BIT(TN_BT3)         | TN_BLOOM128_HI_BIT(TN_BT4)        | \
    TN_BLOOM128_HI_BIT(TN_BT5)         | TN_BLOOM128_HI_BIT(TN_BAT_BAR)    | \
    TN_BLOOM128_HI_BIT(TN_OS_TOG)      | TN_BLOOM128_HI_BIT(TN_SOCD_TOG)   | \
    TN_BLOOM128_HI_BIT(TN_SOCD_WS_TOG) | TN_BLOOM128_HI_BIT(TN_DEB_TOG)    | \
    TN_BLOOM128_HI_BIT(TN_KANAGAWA)    | TN_BLOOM128_HI_BIT(CS_TRAINER_TOG)| \
    TN_BLOOM128_HI_BIT(TN_THEME_NEXT)  | TN_BLOOM128_HI_BIT(TN_DEB_MS)     | \
    TN_BLOOM128_HI_BIT(TN_SAFE_MODE)   | TN_BLOOM128_HI_BIT(TN_WPM_BAR)    | \
    TN_BLOOM128_HI_BIT(TN_RAIN_TOG))

/* Two orthogonal compile-time 128-bit 2-hash Bloom filters in .rodata (0 B SRAM, 0% FN):
 * 1) k_sys_kc_bloom: 25 system/Fn keycodes (>= 0x7800) shared by Standard & Game Modes.
 * 2) k_game_basic_bloom: 10 Game-Mode-only basic keys (< 0x0100: A/D/W/S/Space/Ctrl/Win/Home/End),
 *    yielding ~96-100% fast-path rejection of ordinary typing keys in Game Mode (~2% FP)! */
static const tn_bloom128_t k_sys_kc_bloom = {
    .lo = TN_SYS_BLOOM_LO,
    .hi = TN_SYS_BLOOM_HI,
};

static const tn_bloom128_t k_game_basic_bloom = {
    .lo = TN_BLOOM128_LO_BIT(KC_A)    | TN_BLOOM128_LO_BIT(KC_D)    |
          TN_BLOOM128_LO_BIT(KC_W)    | TN_BLOOM128_LO_BIT(KC_S)    |
          TN_BLOOM128_LO_BIT(KC_SPC)  | TN_BLOOM128_LO_BIT(KC_HOME) |
          TN_BLOOM128_LO_BIT(KC_END)  | TN_BLOOM128_LO_BIT(KC_LCTL) |
          TN_BLOOM128_LO_BIT(KC_LGUI) | TN_BLOOM128_LO_BIT(KC_RGUI),
    .hi = TN_BLOOM128_HI_BIT(KC_A)    | TN_BLOOM128_HI_BIT(KC_D)    |
          TN_BLOOM128_HI_BIT(KC_W)    | TN_BLOOM128_HI_BIT(KC_S)    |
          TN_BLOOM128_HI_BIT(KC_SPC)  | TN_BLOOM128_HI_BIT(KC_HOME) |
          TN_BLOOM128_HI_BIT(KC_END)  | TN_BLOOM128_HI_BIT(KC_LCTL) |
          TN_BLOOM128_HI_BIT(KC_LGUI) | TN_BLOOM128_HI_BIT(KC_RGUI),
};

/* Compact always-resident runtime state (all RAM-only; SOCD & GUI-lock live inside Game Mode overlay) */
static mt_session_stats_t  g_saved_mt_stats; /* Preserved across Game -> Normal overlay swap */
static socd_mode_t         g_game_ad_socd_pref       = SOCD_MODE_NEUTRAL; /* Valve/CS2-legal default */
static socd_mode_t         g_game_ws_socd_pref       = SOCD_MODE_OFF;
static tn_seascape_theme_t g_seascape_theme          = TN_THEME_SUNSET;
static tn_seascape_theme_t g_xfade_prev_theme        = TN_THEME_SUNSET;
/* Default 4th RAM theme: Bioluminescent Lagoon (live-editable via 0xFC 0x0B, zero EEPROM wear) */
static tn_custom_theme_t   g_custom_theme            = {
    .sun        = {80, 255, 235},
    .sky_left   = {52, 24, 96},
    .sky_right  = {14, 18, 52},
    .cloud      = {160, 240, 255},
    .ocean_top  = {16, 138, 168},
    .ocean_deep = {2, 14, 42},
    .glint      = {80, 255, 215},
};
static bool                g_xfade_active            = false;
static uint32_t            g_xfade_ts                = 0;
static bool                g_rain_enabled            = false;
static bool                g_trainer_pref_on         = false;
static bool                g_trainer_strict_pref     = false;
static uint8_t             g_std_debounce_ms         = 5U; /* Chatter-free Standard Mode default */
static uint8_t             g_game_debounce_ms        = 3U; /* Ultra-fast Game Mode default */
static uint8_t             g_saved_wpm_peak          = 0U;
static bool                g_safe_mode               = false;
static bool                g_safe_pulse_active       = false;
static bool                g_safe_pulse_locked       = false;
static uint32_t            g_safe_pulse_ts           = 0;
static bool                g_bat_bar_active          = false;
static bool                g_wpm_bar_active          = false;
static bool                g_prev_charging           = false;
static uint8_t             g_prev_bat_pct            = 0U;
static bool                g_charge_done_pulse       = false;
static uint32_t            g_charge_done_ts          = 0;
static bool                g_rgb_user_off            = false;
static bool                g_scrolllock_game_active  = false;
static bool                g_rawhid_game_active      = false;
static bool                g_manual_tactical_active  = false;
static uint8_t             g_app_layer               = 0xFF; /* 0xFF = none */
static bool                g_stage1_rgb_asleep       = false;
static bool                g_stage1_rgb_was_enabled  = true;
static uint32_t            g_os_switch_poll_timer    = 0;
static deferred_token      g_pair_token              = INVALID_DEFERRED_TOKEN;
static uint8_t             g_pair_target             = DEVS_USB;
static deferred_token      g_boot_token              = INVALID_DEFERRED_TOKEN;
static deferred_token      g_eeclr_token             = INVALID_DEFERRED_TOKEN;
static bool                g_radio_pulse_active      = false;
static uint8_t             g_radio_pulse_dev         = DEVS_USB;
static uint32_t            g_radio_pulse_ts          = 0;
static bool                g_app_pulse_active        = false;
static uint8_t             g_app_pulse_layer         = _USER0;
static uint32_t            g_app_pulse_ts            = 0;
static bool                g_macro_recording         = false;

static void socd_emit_cb(uint16_t keycode, bool pressed) {
    if (pressed) {
        register_code16(keycode);
    } else {
        unregister_code16(keycode);
    }
}

static void tn_load_mode_ram(bool game_mode) {
    if (game_mode) {
        if (g_tn_ram_owner == TN_RAM_GAME) {
            return;
        }
        if (g_tn_ram_owner == TN_RAM_SEASCAPE && g_tn_mode_ram.sea.wpm_peak > g_saved_wpm_peak) {
            g_saved_wpm_peak = g_tn_mode_ram.sea.wpm_peak;
        }
        memset(&g_tn_mode_ram.game, 0, sizeof(g_tn_mode_ram.game));
        mt_init(&g_tn_mode_ram.game.mt);
        socd_init(&g_tn_mode_ram.game.socd);
        gui_lock_init(&g_tn_mode_ram.game.gui_lock);
        g_tn_mode_ram.game.mt.trainer_on  = g_trainer_pref_on;
        g_tn_mode_ram.game.mt.strict_mode = g_trainer_strict_pref;
        g_tn_mode_ram.game.mt.stats       = g_saved_mt_stats;
        g_tn_ram_owner                    = TN_RAM_GAME;
    } else {
        if (g_tn_ram_owner == TN_RAM_SEASCAPE) {
            return;
        }
        if (g_tn_ram_owner == TN_RAM_GAME) {
            socd_set_modes(&g_tn_mode_ram.game.socd, SOCD_MODE_OFF, SOCD_MODE_OFF, socd_emit_cb);
            gui_lock_set(&g_tn_mode_ram.game.gui_lock, false);
            g_saved_mt_stats      = g_tn_mode_ram.game.mt.stats;
            g_trainer_pref_on     = g_tn_mode_ram.game.mt.trainer_on;
            g_trainer_strict_pref = g_tn_mode_ram.game.mt.strict_mode;
        }
        kanagawa_init_seascape_ram(&g_tn_mode_ram.sea);
        g_tn_mode_ram.sea.wpm_peak = g_saved_wpm_peak;
        g_tn_ram_owner             = TN_RAM_SEASCAPE;
    }
}

static uint32_t boot_hold_cb(uint32_t trigger_time, void *cb_arg) {
    (void)trigger_time;
    (void)cb_arg;
    g_boot_token = INVALID_DEFERRED_TOKEN;
    reset_keyboard();
    return 0;
}

static uint32_t eeclr_hold_cb(uint32_t trigger_time, void *cb_arg) {
    (void)trigger_time;
    (void)cb_arg;
    g_eeclr_token = INVALID_DEFERRED_TOKEN;
    eeconfig_disable();
    soft_reset_keyboard();
    return 0;
}

static void tn_sync_visual_strafe(void) {
    if (g_tn_ram_owner == TN_RAM_GAME) {
        const socd_state_t *s = &g_tn_mode_ram.game.socd;
        vis_key_a_held        = s->a_held;
        vis_key_d_held        = s->d_held;
        vis_last_strafe       = (uint8_t)s->active_ad;
        vis_key_w_held        = s->w_held;
        vis_key_s_held        = s->s_held;
        vis_last_ws           = (uint8_t)s->active_ws;
    } else {
        vis_key_a_held  = false;
        vis_key_d_held  = false;
        vis_last_strafe = 0;
        vis_key_w_held  = false;
        vis_key_s_held  = false;
        vis_last_ws     = 0;
    }
}

static void tn_refresh_game_active_flag(void) {
    vis_ghub_game_active = g_scrolllock_game_active || g_rawhid_game_active || g_manual_tactical_active;
}

static void tn_toggle_manual_tactical(void) {
    if (vis_ghub_game_active) {
        g_manual_tactical_active = false;
        g_rawhid_game_active     = false;
        g_scrolllock_game_active = false;
        vis_c4_leds_lit          = 0;
        vis_active_slot          = 0;
        if (g_tn_ram_owner == TN_RAM_GAME) {
            memset(&g_tn_mode_ram.game.gsi, 0, sizeof(g_tn_mode_ram.game.gsi));
        }
    } else {
        g_manual_tactical_active = true;
    }
    tn_refresh_game_active_flag();
}

static void tn_apply_gaming_mode(bool on, bool force) {
    if (!force && on == vis_hw_game_mode) {
        return;
    }
    vis_hw_game_mode = on;
    wireless_set_gaming_mode(on);
    tn_load_mode_ram(on);

    /* Auto Game-Mode Debounce Profile: 3 ms in Game Mode, 5 ms in Standard Mode (user prefs remembered) */
    tn_set_debounce_ms(on ? g_game_debounce_ms : g_std_debounce_ms);

    if (!force) {
        g_xfade_prev_theme = g_seascape_theme;
        g_xfade_ts         = sync_timer_read32();
        g_xfade_active     = true;
    }

    if (on) {
        layer_on(_GAME);
        gui_lock_set(&g_tn_mode_ram.game.gui_lock, true);
        socd_set_modes(&g_tn_mode_ram.game.socd, g_game_ad_socd_pref, g_game_ws_socd_pref, socd_emit_cb);
    } else {
        layer_off(_GAME);
    }
    tn_sync_visual_strafe();
}

static void tn_wake_stage1_rgb_if_asleep(void) {
    if (g_stage1_rgb_asleep) {
        g_stage1_rgb_asleep = false;
        terra_nova_set_rgb_power(true);
        if (g_stage1_rgb_was_enabled) {
            rgb_matrix_enable_noeeprom();
        }
    }
}

bool tn_is_gaming_mode(void) {
    return vis_hw_game_mode;
}

bool tn_is_bat_bar_active(void) {
    return g_bat_bar_active;
}

bool tn_is_wpm_bar_active(void) {
    return g_wpm_bar_active;
}

bool tn_is_safe_mode(void) {
    return g_safe_mode;
}

bool tn_get_safe_pulse(bool *locked_out) {
    if (!g_safe_pulse_active) {
        return false;
    }
    if (sync_timer_elapsed32(g_safe_pulse_ts) >= 800U) {
        g_safe_pulse_active = false;
        return false;
    }
    if (locked_out) {
        *locked_out = g_safe_pulse_locked;
    }
    return true;
}

bool tn_is_rain_enabled(void) {
    return g_rain_enabled;
}

void tn_set_rain_enabled(bool on) {
    g_rain_enabled = on;
}

bool tn_is_trainer_strict(void) {
    return g_trainer_strict_pref;
}

void tn_set_trainer_strict(bool strict) {
    g_trainer_strict_pref = strict;
    if (g_tn_ram_owner == TN_RAM_GAME) {
        g_tn_mode_ram.game.mt.strict_mode = strict;
    }
}

bool tn_get_charge_done_pulse(void) {
    if (!g_charge_done_pulse) {
        return false;
    }
    if (sync_timer_elapsed32(g_charge_done_ts) >= 3000U) {
        g_charge_done_pulse = false;
        return false;
    }
    return true;
}

uint8_t tn_get_xfade_alpha(tn_seascape_theme_t *prev_theme_out) {
    if (!g_xfade_active) {
        return 255U;
    }
    uint32_t dt = sync_timer_elapsed32(g_xfade_ts);
    if (dt >= 350U) {
        g_xfade_active = false;
        return 255U;
    }
    if (prev_theme_out) {
        *prev_theme_out = g_xfade_prev_theme;
    }
    return (uint8_t)((dt * 255U) / 350U);
}

void tn_get_wpm_stats(uint8_t *live_out, uint8_t *peak_out) {
    if (g_tn_ram_owner == TN_RAM_SEASCAPE) {
        if (live_out) *live_out = g_tn_mode_ram.sea.wpm_live;
        if (peak_out) *peak_out = g_tn_mode_ram.sea.wpm_peak;
    } else {
        if (live_out) *live_out = 0U;
        if (peak_out) *peak_out = g_saved_wpm_peak;
    }
}

bool tn_is_rgb_user_off(void) {
    return g_rgb_user_off;
}

bool tn_is_boot_holding(void) {
    return g_boot_token != INVALID_DEFERRED_TOKEN;
}

bool tn_is_eeclr_holding(void) {
    return g_eeclr_token != INVALID_DEFERRED_TOKEN;
}

bool tn_is_macro_recording(void) {
    return g_macro_recording;
}

#ifdef DYNAMIC_MACRO_ENABLE
bool dynamic_macro_record_start_user(int8_t direction) {
    (void)direction;
    g_macro_recording = true;
    return true;
}

bool dynamic_macro_record_end_user(int8_t direction) {
    (void)direction;
    g_macro_recording = false;
    return true;
}
#endif

bool tn_is_eco_battery(void) {
    if (terra_nova_is_usb_powered() || terra_nova_is_charging()) {
        return false;
    }
    uint8_t pct = terra_nova_get_battery_pct();
    return (pct > 0U && pct <= 25U);
}

uint8_t tn_get_effective_brightness(void) {
    uint8_t v = rgb_matrix_get_val();
    if (!terra_nova_is_usb_powered()) {
        uint8_t scale  = tn_is_eco_battery() ? TN_BATTERY_ECO_SCALE : TN_BATTERY_BRIGHTNESS_SCALE;
        uint8_t scaled = (uint8_t)(((uint16_t)v * scale) >> 8);
        if (scaled < 20U && v > 0U) {
            scaled = 20U;
        }
        v = scaled;
    }

    /* Smooth 3 s linear fade-out before Stage 1 wireless idle RGB power-off (117 s -> 120 s) */
    if (!g_stage1_rgb_asleep && wireless_get_current_devs() != DEVS_USB && lpwr_get_state() == LPWR_NORMAL) {
        uint32_t idle = last_input_activity_elapsed();
        if (idle >= (TN_RGB_IDLE_TIMEOUT_MS - 3000U) && idle < TN_RGB_IDLE_TIMEOUT_MS) {
            uint32_t rem = TN_RGB_IDLE_TIMEOUT_MS - idle;
            v            = (uint8_t)(((uint32_t)v * rem) / 3000U);
        }
    }
    return v;
}

/* Backward-compatible SOCD bitfield (strictly 0 / OFF in Standard Mode):
 * bit 0: ad_enabled, bit 1: ws_enabled, bits 3:2: ad_mode (0..2), bits 5:4: ws_mode (0..2) */
uint8_t tn_get_socd_flags(void) {
    if (g_tn_ram_owner != TN_RAM_GAME) {
        return 0U;
    }
    const socd_state_t *s = &g_tn_mode_ram.game.socd;
    uint8_t             f = 0;
    if (s->ad_enabled) f |= 0x01U;
    if (s->ws_enabled) f |= 0x02U;
    f |= (uint8_t)(((uint8_t)s->ad_mode & 0x03U) << 2);
    f |= (uint8_t)(((uint8_t)s->ws_mode & 0x03U) << 4);
    return f;
}

void tn_set_socd_modes(socd_mode_t ad_mode, socd_mode_t ws_mode) {
    if (ad_mode > SOCD_MODE_LAST_INPUT) ad_mode = SOCD_MODE_OFF;
    if (ws_mode > SOCD_MODE_LAST_INPUT) ws_mode = SOCD_MODE_OFF;
    /* SOCD is permanently disabled in Standard Mode; only apply when Game Mode is active */
    if (!vis_hw_game_mode || g_tn_ram_owner != TN_RAM_GAME) {
        return;
    }
    g_game_ad_socd_pref = ad_mode;
    g_game_ws_socd_pref = ws_mode;
    socd_set_modes(&g_tn_mode_ram.game.socd, ad_mode, ws_mode, socd_emit_cb);
    tn_sync_visual_strafe();
}

void tn_set_socd_flags(bool ad_en, bool ws_en) {
    tn_set_socd_modes(ad_en ? SOCD_MODE_LAST_INPUT : SOCD_MODE_OFF,
                      ws_en ? SOCD_MODE_LAST_INPUT : SOCD_MODE_OFF);
}

const socd_state_t *tn_get_socd_state(void) {
    if (g_tn_ram_owner == TN_RAM_GAME) {
        return &g_tn_mode_ram.game.socd;
    }
    return NULL;
}

const mt_state_t *tn_get_mt_state(void) {
    if (g_tn_ram_owner == TN_RAM_GAME) {
        return &g_tn_mode_ram.game.mt;
    }
    return NULL;
}

void tn_get_mt_session_stats(mt_session_stats_t *out) {
    if (!out) {
        return;
    }
    if (g_tn_ram_owner == TN_RAM_GAME) {
        *out = g_tn_mode_ram.game.mt.stats;
    } else {
        *out = g_saved_mt_stats;
    }
}

void tn_reset_mt_session_stats(void) {
    memset(&g_saved_mt_stats, 0, sizeof(g_saved_mt_stats));
    if (g_tn_ram_owner == TN_RAM_GAME) {
        mt_reset_stats(&g_tn_mode_ram.game.mt);
    }
}

tn_seascape_theme_t tn_get_seascape_theme(void) {
    return g_seascape_theme;
}

void tn_set_seascape_theme(uint8_t theme) {
    tn_seascape_theme_t next = (tn_seascape_theme_t)(theme % (uint8_t)TN_THEME_COUNT);
    if (next != g_seascape_theme) {
        g_xfade_prev_theme = g_seascape_theme;
        g_xfade_ts         = sync_timer_read32();
        g_xfade_active     = true;
        g_seascape_theme   = next;
    }
}

const tn_custom_theme_t *tn_get_custom_theme(void) {
    return &g_custom_theme;
}

void tn_set_custom_theme(const tn_custom_theme_t *cfg, bool apply_now) {
    if (cfg == NULL) {
        return;
    }
    g_custom_theme = *cfg;
    if (apply_now) {
        tn_set_seascape_theme((uint8_t)TN_THEME_CUSTOM);
    }
}

void tn_trigger_radio_pulse(uint8_t dev) {
    g_radio_pulse_dev    = dev;
    g_radio_pulse_ts     = sync_timer_read32();
    g_radio_pulse_active = true;
}

bool tn_get_radio_pulse(uint8_t *dev_out) {
    if (!g_radio_pulse_active) {
        return false;
    }
    if (sync_timer_elapsed32(g_radio_pulse_ts) >= 800U) {
        g_radio_pulse_active = false;
        return false;
    }
    if (dev_out) {
        *dev_out = g_radio_pulse_dev;
    }
    return true;
}

bool tn_get_app_layer_pulse(uint8_t *layer_out) {
    if (!g_app_pulse_active) {
        return false;
    }
    if (sync_timer_elapsed32(g_app_pulse_ts) >= 600U) {
        g_app_pulse_active = false;
        return false;
    }
    if (layer_out) {
        *layer_out = g_app_pulse_layer;
    }
    return true;
}

void tn_set_app_layer(uint8_t layer) {
    if (g_app_layer >= _USER0 && g_app_layer < DYNAMIC_KEYMAP_LAYER_COUNT) {
        layer_off(g_app_layer);
    }
    if (layer >= _USER0 && layer < DYNAMIC_KEYMAP_LAYER_COUNT) {
        g_app_layer        = layer;
        layer_on(g_app_layer);
        g_app_pulse_layer  = layer;
        g_app_pulse_ts     = sync_timer_read32();
        g_app_pulse_active = true;
    } else {
        g_app_layer = 0xFF;
    }
}

uint8_t tn_get_app_layer(void) {
    return g_app_layer;
}

void tn_set_tactical_state(bool game_active, uint8_t active_slot, uint8_t c4_leds) {
    g_rawhid_game_active = game_active;
    vis_active_slot      = (active_slot <= 5) ? active_slot : 0;
    vis_c4_leds_lit      = (c4_leds <= 12) ? c4_leds : 12;
    if (!game_active) {
        vis_active_slot = 0;
        vis_c4_leds_lit = 0;
        if (g_tn_ram_owner == TN_RAM_GAME) {
            memset(&g_tn_mode_ram.game.gsi, 0, sizeof(g_tn_mode_ram.game.gsi));
        }
    }
    tn_refresh_game_active_flag();
}

void tn_set_cs2_gsi_ext(uint8_t flags, uint8_t hp_pct, uint8_t flash_lvl) {
    if (g_tn_ram_owner != TN_RAM_GAME) {
        return;
    }
    g_tn_mode_ram.game.gsi.ammo_low       = (flags & 0x01U) != 0U;
    g_tn_mode_ram.game.gsi.has_defuse_kit = (flags & 0x02U) != 0U;
    if ((flags & 0x04U) != 0U) {
        g_tn_mode_ram.game.gsi.kill_pulse_on = true;
        g_tn_mode_ram.game.gsi.kill_pulse_ts = sync_timer_read32();
    }
    g_tn_mode_ram.game.gsi.hp_pct    = (hp_pct <= 100U) ? hp_pct : 100U;
    g_tn_mode_ram.game.gsi.flash_lvl = flash_lvl;
}

bool tn_is_tactical_active(void) {
    return vis_ghub_game_active;
}

/* Pulse active channel indicator for 0.8 s whenever radio transport changes */
void wireless_devs_change_user(uint8_t old_devs, uint8_t new_devs, bool reset) {
    (void)old_devs;
    (void)reset;
    tn_trigger_radio_pulse(new_devs);
}

static uint32_t pair_timeout_cb(uint32_t trigger_time, void *cb_arg) {
    (void)trigger_time;
    (void)cb_arg;
    g_pair_token = INVALID_DEFERRED_TOKEN;
    wireless_devs_change(wireless_get_current_devs(), g_pair_target, true);
    return 0;
}

static bool handle_wireless_channel_key(uint8_t dev, bool pressed) {
    if (pressed) {
        if (dev >= DEVS_BT1 && dev <= DEVS_BT5) {
            terra_nova_set_last_bt_channel(dev);
        }
        wireless_devs_change(wireless_get_current_devs(), dev, false);
        if (dev != DEVS_USB) {
            if (g_pair_token != INVALID_DEFERRED_TOKEN) {
                cancel_deferred_exec(g_pair_token);
            }
            g_pair_target = dev;
            g_pair_token  = defer_exec(3000, pair_timeout_cb, NULL);
        }
    } else {
        if (g_pair_token != INVALID_DEFERRED_TOKEN) {
            cancel_deferred_exec(g_pair_token);
            g_pair_token = INVALID_DEFERRED_TOKEN;
        }
    }
    return false;
}

const uint16_t PROGMEM keymaps[][MATRIX_ROWS][MATRIX_COLS] = {
    /* Layer 0: Windows ANSI (Default Base) */
    [_WIN] = LAYOUT_ansi_81(
        KC_ESC,  KC_F1,   KC_F2,   KC_F3,   KC_F4,   KC_F5,   KC_F6,   KC_F7,   KC_F8,   KC_F9,   KC_F10,  KC_F11,  KC_F12,  KC_DEL,
        KC_GRV,  KC_1,    KC_2,    KC_3,    KC_4,    KC_5,    KC_6,    KC_7,    KC_8,    KC_9,    KC_0,    KC_MINS, KC_EQL,  KC_BSPC, KC_HOME,
        KC_TAB,  KC_Q,    KC_W,    KC_E,    KC_R,    KC_T,    KC_Y,    KC_U,    KC_I,    KC_O,    KC_P,    KC_LBRC, KC_RBRC, KC_BSLS, KC_END,
        KC_CAPS, KC_A,    KC_S,    KC_D,    KC_F,    KC_G,    KC_H,    KC_J,    KC_K,    KC_L,    KC_SCLN, KC_QUOT, KC_ENT,  KC_PGUP,
        KC_LSFT, KC_Z,    KC_X,    KC_C,    KC_V,    KC_B,    KC_N,    KC_M,    KC_COMM, KC_DOT,  KC_SLSH, KC_RSFT, KC_UP,   KC_PGDN,
        KC_LCTL, KC_LGUI, KC_LALT, KC_SPC,           KC_RALT, MO(_FN), KC_LEFT, KC_DOWN, KC_RGHT
    ),

    /* Layer 1: macOS ANSI (Persistent toggle via Fn + M) */
    [_MAC] = LAYOUT_ansi_81(
        KC_ESC,  KC_F1,   KC_F2,   KC_F3,   KC_F4,   KC_F5,   KC_F6,   KC_F7,   KC_F8,   KC_F9,   KC_F10,  KC_F11,  KC_F12,  KC_DEL,
        KC_GRV,  KC_1,    KC_2,    KC_3,    KC_4,    KC_5,    KC_6,    KC_7,    KC_8,    KC_9,    KC_0,    KC_MINS, KC_EQL,  KC_BSPC, KC_HOME,
        KC_TAB,  KC_Q,    KC_W,    KC_E,    KC_R,    KC_T,    KC_Y,    KC_U,    KC_I,    KC_O,    KC_P,    KC_LBRC, KC_RBRC, KC_BSLS, KC_END,
        KC_CAPS, KC_A,    KC_S,    KC_D,    KC_F,    KC_G,    KC_H,    KC_J,    KC_K,    KC_L,    KC_SCLN, KC_QUOT, KC_ENT,  KC_PGUP,
        KC_LSFT, KC_Z,    KC_X,    KC_C,    KC_V,    KC_B,    KC_N,    KC_M,    KC_COMM, KC_DOT,  KC_SLSH, KC_RSFT, KC_UP,   KC_PGDN,
        KC_LCTL, KC_LALT, KC_LGUI, KC_SPC,           KC_RGUI, MO(_FN), KC_LEFT, KC_DOWN, KC_RGHT
    ),

    /* Layer 2: Opaque Gaming Layer (Physical top-edge Mac detent = Gaming Mode ON) */
    [_GAME] = LAYOUT_ansi_81(
        KC_ESC,  KC_F1,   KC_F2,   KC_F3,   KC_F4,   KC_F5,   KC_F6,   KC_F7,   KC_F8,   KC_F9,   KC_F10,  KC_F11,  KC_F12,  KC_DEL,
        KC_GRV,  KC_1,    KC_2,    KC_3,    KC_4,    KC_5,    KC_6,    KC_7,    KC_8,    KC_9,    KC_0,    KC_MINS, KC_EQL,  KC_BSPC, KC_HOME,
        KC_TAB,  KC_Q,    KC_W,    KC_E,    KC_R,    KC_T,    KC_Y,    KC_U,    KC_I,    KC_O,    KC_P,    KC_LBRC, KC_RBRC, KC_BSLS, KC_END,
        KC_CAPS, KC_A,    KC_S,    KC_D,    KC_F,    KC_G,    KC_H,    KC_J,    KC_K,    KC_L,    KC_SCLN, KC_QUOT, KC_ENT,  KC_PGUP,
        KC_LSFT, KC_Z,    KC_X,    KC_C,    KC_V,    KC_B,    KC_N,    KC_M,    KC_COMM, KC_DOT,  KC_SLSH, KC_RSFT, KC_UP,   KC_PGDN,
        KC_LCTL, KC_LGUI, KC_LALT, KC_SPC,           KC_RALT, MO(_FN), KC_LEFT, KC_DOWN, KC_RGHT
    ),

    /* Layer 3: Momentary Fn Layer */
    [_FN] = LAYOUT_ansi_81(
        TN_BAT_BAR,  KC_BRID,     KC_BRIU,        _______,    DM_REC1,     DM_PLY1, DM_RSTP, KC_MPRV,       KC_MPLY,     KC_MNXT, KC_MUTE, KC_VOLD, KC_VOLU, EE_CLR,
        _______,     TN_BT1,      TN_BT2,         TN_BT3,     TN_2G4,      TN_USB,  TN_BT4,  TN_BT5,        _______,     _______, _______, _______, _______, QK_BOOT, RM_TOGG,
        TN_WPM_BAR,  QK_REP,      QK_AREP,        _______,    TN_RAIN_TOG, _______, _______, _______,       _______,     _______, KC_PSCR, KC_SCRL, KC_PAUS, _______, RM_NEXT,
        CW_TOGG,     _______,     TN_SAFE_MODE,   _______,    _______,     _______, _______, TN_THEME_NEXT, TN_KANAGAWA, QK_LLCK, _______, _______, _______, RM_PREV,
        _______,     TN_SOCD_TOG, TN_SOCD_WS_TOG, TN_DEB_TOG, TN_DEB_MS,   _______, _______, TN_OS_TOG,     _______,     _______, _______, _______, RM_VALU, _______,
        _______,     GU_TOGG,     _______,        _______,                 _______, _______, RM_SPDD,       RM_VALD,     RM_SPDU
    ),

    /* Layers 4..9: Free Vial / RawHID app profile layers */
    [_USER0] = LAYOUT_ansi_81(
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______,          _______, _______, _______, _______, _______
    ),
    [_USER1] = LAYOUT_ansi_81(
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______,          _______, _______, _______, _______, _______
    ),
    [_USER2] = LAYOUT_ansi_81(
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______,          _______, _______, _______, _______, _______
    ),
    [_USER3] = LAYOUT_ansi_81(
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______,          _______, _______, _______, _______, _______
    ),
    [_USER4] = LAYOUT_ansi_81(
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______,          _______, _______, _______, _______, _______
    ),
    [_USER5] = LAYOUT_ansi_81(
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______,          _______, _______, _______, _______, _______
    ),
};

#ifdef CHORDAL_HOLD
/* Handedness map for 81-key ANSI home-row mods */
const char chordal_hold_layout[MATRIX_ROWS][MATRIX_COLS] PROGMEM = LAYOUT_ansi_81(
    'L', 'L', 'L', 'L', 'L', 'L', 'L', 'R', 'R', 'R', 'R', 'R', 'R', 'R',
    'L', 'L', 'L', 'L', 'L', 'L', 'R', 'R', 'R', 'R', 'R', 'R', 'R', 'R', 'R',
    'L', 'L', 'L', 'L', 'L', 'L', 'R', 'R', 'R', 'R', 'R', 'R', 'R', 'R', 'R',
    'L', 'L', 'L', 'L', 'L', 'L', 'R', 'R', 'R', 'R', 'R', 'R', 'R', 'R',
    'L', 'L', 'L', 'L', 'L', 'L', 'R', 'R', 'R', 'R', 'R', 'R', 'R', 'R',
    '*', '*', '*', '*',           '*', '*', 'R', 'R', 'R'
);
#endif

static void tn_seed_fn_slot_if_blank(uint8_t row, uint8_t col, uint16_t kc) {
    if (dynamic_keymap_get_keycode(_FN, row, col) == KC_TRNS) {
        dynamic_keymap_set_keycode(_FN, row, col, kc);
    }
}

static void tn_seed_default_key_overrides_once(void) {
    uint32_t raw_ee = eeconfig_read_user();
    uint32_t ver    = raw_ee & TN_EECONFIG_VER_MASK;
    g_safe_mode     = (raw_ee & TN_EECONFIG_SAFE_BIT) != 0UL;
    if (ver == TN_EECONFIG_SEED_MAGIC) {
        return;
    }
#ifdef VIAL_KEY_OVERRIDE_ENABLE
    if (ver != TN_EECONFIG_SEED_V1 && ver != TN_EECONFIG_SEED_V2) {
        vial_key_override_entry_t ko = {
            .trigger           = KC_BSPC,
            .replacement       = KC_DEL,
            .layers            = 0xFFFF,
            .trigger_mods      = MOD_MASK_SHIFT,
            .negative_mod_mask = 0,
            .suppressed_mods   = MOD_MASK_SHIFT,
            .options           = vial_ko_option_activation_trigger_down |
                                 vial_ko_option_activation_required_mod_down |
                                 vial_ko_option_activation_negative_mod_up |
                                 vial_ko_enabled,
        };
        dynamic_keymap_set_key_override(0, &ko);
        vial_init();
    }
#endif
    /* Non-destructively populate newly added _FN binds ONLY where still blank (KC_TRNS) */
    tn_seed_fn_slot_if_blank(0, 4, DM_REC1);       /* Fn + F4:  Record Dynamic Macro 1 */
    tn_seed_fn_slot_if_blank(0, 5, DM_PLY1);       /* Fn + F5:  Play Dynamic Macro 1 */
    tn_seed_fn_slot_if_blank(0, 6, DM_RSTP);       /* Fn + F6:  Stop Macro Recording */
    tn_seed_fn_slot_if_blank(2, 0, TN_WPM_BAR);    /* Fn + Tab: Live Typing WPM Bar */
    tn_seed_fn_slot_if_blank(2, 4, TN_RAIN_TOG);   /* Fn + R:   Toggle Gentle Seascape Rain */
    tn_seed_fn_slot_if_blank(3, 2, TN_SAFE_MODE);  /* Fn + S:   Hardware Safe Mode (USB Write-Lock) */
    tn_seed_fn_slot_if_blank(3, 7, TN_THEME_NEXT); /* Fn + J:   Cycle Seascape Theme */
    tn_seed_fn_slot_if_blank(3, 9, QK_LLCK);       /* Fn + L:   Layer Lock */
    tn_seed_fn_slot_if_blank(4, 4, TN_DEB_MS);     /* Fn + V:   Cycle Debounce Window (5/3/8 ms) */
    eeconfig_update_user(TN_EECONFIG_SEED_MAGIC | (g_safe_mode ? TN_EECONFIG_SAFE_BIT : 0UL));
}

void keyboard_post_init_user(void) {
    memset(&g_saved_mt_stats, 0, sizeof(g_saved_mt_stats));

    tn_seed_default_key_overrides_once();

    /* Load ONLY the active mode's RAM overlay on cold boot (zero wasted SRAM) */
    tn_apply_gaming_mode(terra_nova_read_os_switch_mac_detent(), true);

    /* Ensure RGB engine is enabled and activate Kanagawa Tactical shader in RAM only (zero EEPROM wear) */
    g_rgb_user_off = false;
    rgb_matrix_enable_noeeprom();
    rgb_matrix_mode_noeeprom(RGB_MATRIX_CUSTOM_KANAGAWA_TACTICAL);
}

void housekeeping_task_user(void) {
    /* Poll physical top-edge C9 Win/Mac switch every 10 ms (RAM-only) */
    if (sync_timer_elapsed32(g_os_switch_poll_timer) >= 10) {
        g_os_switch_poll_timer = sync_timer_read32();
        tn_apply_gaming_mode(terra_nova_read_os_switch_mac_detent(), false);
    }

    /* Update ONLY the active mode's RAM overlay (0 cycles spent on inactive mode!) */
    if (g_tn_ram_owner == TN_RAM_GAME) {
        bool trainer_live = (vis_hw_game_mode && vis_ghub_game_active && g_tn_mode_ram.game.mt.trainer_on);
        mt_tick(&g_tn_mode_ram.game.mt, trainer_live, timer_read32());
    } else if (g_tn_ram_owner == TN_RAM_SEASCAPE) {
        kanagawa_wpm_tick(&g_tn_mode_ram.sea, sync_timer_read32());
    }

    /* Detect 100% battery charge completion -> 3 s emerald wave pulse across 1..0 */
    bool    chg = terra_nova_is_charging();
    uint8_t pct = terra_nova_get_battery_pct();
    if ((g_prev_charging && !chg && pct >= 99U) ||
        (chg && g_prev_bat_pct > 0U && g_prev_bat_pct < 100U && pct >= 100U)) {
        g_charge_done_ts    = sync_timer_read32();
        g_charge_done_pulse = true;
    }
    g_prev_charging = chg;
    g_prev_bat_pct  = pct;

    /* Two-Stage Sleep Stage 1: turn off RGB + LED power gate after 2 min wireless idle
     * while keeping 2.4GHz/BT radio awake (zero dropped first keypress). */
    bool wls_mode = (wireless_get_current_devs() != DEVS_USB);
    if (!g_stage1_rgb_asleep && wls_mode && lpwr_get_state() == LPWR_NORMAL &&
        last_input_activity_elapsed() >= TN_RGB_IDLE_TIMEOUT_MS) {
        g_stage1_rgb_was_enabled = rgb_matrix_is_enabled();
        g_stage1_rgb_asleep      = true;
        rgb_matrix_disable_noeeprom();
        terra_nova_set_rgb_power(false);
    } else if (g_stage1_rgb_asleep && (!wls_mode || last_input_activity_elapsed() < TN_RGB_IDLE_TIMEOUT_MS)) {
        tn_wake_stage1_rgb_if_asleep();
    }
}

/* G HUB Lua ScrollLock listener (works over both USB and 2.4 GHz wireless; ignored in Safe Mode) */
bool led_update_user(led_t led_state) {
    if (g_safe_mode) {
        return true;
    }
    g_scrolllock_game_active = led_state.scroll_lock;
    if (!g_scrolllock_game_active && !g_rawhid_game_active && !g_manual_tactical_active) {
        vis_c4_leds_lit = 0;
        vis_active_slot = 0;
    }
    tn_refresh_game_active_flag();
    return true;
}

void raw_hid_receive_kb(uint8_t *data, uint8_t length) {
    if (!rawhid_vendor_handle(data, length)) {
        data[0] = id_unhandled;
    }
}

bool process_record_user(uint16_t keycode, keyrecord_t *record) {
    /* Wake Stage 1 RGB immediately without dropping the triggering keypress */
    if (record->event.pressed) {
        tn_wake_stage1_rgb_if_asleep();
        if (g_tn_ram_owner == TN_RAM_SEASCAPE && !g_rgb_user_off) {
            kanagawa_inject_ripple(record->event.key.row, record->event.key.col, keycode == KC_SPC);
        }
    }

    /* O(1) Partitioned 128-bit Bloom Filter Fast-Path (0 B SRAM, 0% FN):
     * - Standard Mode: 100% of basic/mod/media keys (< 0x7800) exit in ~2 cycles.
     * - Game Mode: ~96%+ of non-WASD/Space/Ctrl/Win basic keys exit in ~6 cycles;
     *   100% of 0x0100..0x77FF exit in ~2 cycles; ~80%+ of quantum keys exit in ~6 cycles. */
    if (keycode < 0x0100U) {
        if (g_tn_ram_owner != TN_RAM_GAME || !tn_bloom128_might_contain(&k_game_basic_bloom, keycode)) {
            return true;
        }
    } else if (keycode < 0x7800U) {
        return true;
    } else if (!tn_bloom128_might_contain(&k_sys_kc_bloom, keycode)) {
        return true;
    }

    /* Custom keycodes & safety-guarded system binds */
    switch (keycode) {
        case TN_USB:
            return handle_wireless_channel_key(DEVS_USB, record->event.pressed);
        case TN_2G4:
            return handle_wireless_channel_key(DEVS_2G4, record->event.pressed);
        case TN_BT1:
            return handle_wireless_channel_key(DEVS_BT1, record->event.pressed);
        case TN_BT2:
            return handle_wireless_channel_key(DEVS_BT2, record->event.pressed);
        case TN_BT3:
            return handle_wireless_channel_key(DEVS_BT3, record->event.pressed);
        case TN_BT4:
            return handle_wireless_channel_key(DEVS_BT4, record->event.pressed);
        case TN_BT5:
            return handle_wireless_channel_key(DEVS_BT5, record->event.pressed);
        case TN_BAT_BAR:
            g_bat_bar_active = record->event.pressed;
            if (g_bat_bar_active) {
                md_inquire_bat();
            }
            return false;
        case TN_OS_TOG:
            if (record->event.pressed) {
                uint8_t next = (get_highest_layer(default_layer_state) == _WIN) ? _MAC : _WIN;
                set_single_persistent_default_layer(next);
            }
            return false;
        case TN_SOCD_TOG:
            if (record->event.pressed && vis_hw_game_mode && g_tn_ram_owner == TN_RAM_GAME) {
                /* Game-Mode-only A+D SOCD cycle: OFF -> Neutral (Valve/CS2-legal) -> Last-Input -> OFF */
                socd_state_t *s    = &g_tn_mode_ram.game.socd;
                socd_mode_t   next = (socd_mode_t)(((uint8_t)s->ad_mode + 1U) % 3U);
                tn_set_socd_modes(next, s->ws_mode);
            }
            return false;
        case TN_SOCD_WS_TOG:
            if (record->event.pressed && vis_hw_game_mode && g_tn_ram_owner == TN_RAM_GAME) {
                /* Game-Mode-only W+S SOCD cycle: OFF -> Neutral -> Last-Input -> OFF */
                socd_state_t *s    = &g_tn_mode_ram.game.socd;
                socd_mode_t   next = (socd_mode_t)(((uint8_t)s->ws_mode + 1U) % 3U);
                tn_set_socd_modes(s->ad_mode, next);
            }
            return false;
        case TN_DEB_TOG:
            if (record->event.pressed) {
                uint8_t next = (tn_get_debounce_mode() == TN_DEB_ASYM_EAGER_DEFER)
                                   ? TN_DEB_SYM_EAGER
                                   : TN_DEB_ASYM_EAGER_DEFER;
                tn_set_debounce_mode(next);
            }
            return false;
        case TN_DEB_MS:
            if (record->event.pressed) {
                /* Cycle runtime debounce window (5 -> 3 -> 8 -> 5 ms) & remember per mode */
                uint8_t cur  = tn_get_debounce_ms();
                uint8_t next = (cur == 5U) ? 3U : ((cur == 3U) ? 8U : 5U);
                if (vis_hw_game_mode) {
                    g_game_debounce_ms = next;
                } else {
                    g_std_debounce_ms = next;
                }
                tn_set_debounce_ms(next);
            }
            return false;
        case TN_SAFE_MODE:
            if (record->event.pressed) {
                /* Physical-only Hardware Safe Mode toggle (persists across USB replugs/reboots) */
                g_safe_mode         = !g_safe_mode;
                g_safe_pulse_locked = g_safe_mode;
                g_safe_pulse_ts     = sync_timer_read32();
                g_safe_pulse_active = true;
                if (g_safe_mode) {
                    /* Purge any active USB-originating host overlays immediately */
                    g_rawhid_game_active     = false;
                    g_scrolllock_game_active = false;
                    vis_c4_leds_lit          = 0;
                    vis_active_slot          = 0;
                    rawhid_clear_alert();
                    rawhid_clear_osd();
                    tn_set_app_layer(0xFFU);
                    tn_refresh_game_active_flag();
                }
                eeconfig_update_user(TN_EECONFIG_SEED_MAGIC | (g_safe_mode ? TN_EECONFIG_SAFE_BIT : 0UL));
            }
            return false;
        case TN_WPM_BAR:
            g_wpm_bar_active = record->event.pressed;
            return false;
        case TN_RAIN_TOG:
            if (record->event.pressed) {
                g_rain_enabled = !g_rain_enabled;
            }
            return false;
        case TN_KANAGAWA:
            if (record->event.pressed) {
                g_rgb_user_off = false;
                rgb_matrix_enable_noeeprom();
                rgb_matrix_mode_noeeprom(RGB_MATRIX_CUSTOM_KANAGAWA_TACTICAL);
            }
            return false;
        case TN_THEME_NEXT:
            if (record->event.pressed) {
                g_rgb_user_off = false;
                tn_set_seascape_theme((uint8_t)g_seascape_theme + 1U);
            }
            return false;
        case RM_TOGG:
            if (record->event.pressed) {
                if (!rgb_matrix_is_enabled()) {
                    rgb_matrix_enable_noeeprom();
                    g_rgb_user_off = false;
                } else {
                    g_rgb_user_off = !g_rgb_user_off;
                }
            }
            return false;
        case RM_VALU:
        case RM_NEXT:
        case RM_PREV:
            if (record->event.pressed && g_rgb_user_off) {
                g_rgb_user_off = false;
                rgb_matrix_enable_noeeprom();
            }
            break;
        case QK_BOOT:
            if (record->event.pressed) {
                if (g_boot_token != INVALID_DEFERRED_TOKEN) {
                    cancel_deferred_exec(g_boot_token);
                }
                g_boot_token = defer_exec(1500, boot_hold_cb, NULL);
            } else if (g_boot_token != INVALID_DEFERRED_TOKEN) {
                cancel_deferred_exec(g_boot_token);
                g_boot_token = INVALID_DEFERRED_TOKEN;
            }
            return false;
        case EE_CLR:
            if (record->event.pressed) {
                if (g_eeclr_token != INVALID_DEFERRED_TOKEN) {
                    cancel_deferred_exec(g_eeclr_token);
                }
                g_eeclr_token = defer_exec(3000, eeclr_hold_cb, NULL);
            } else if (g_eeclr_token != INVALID_DEFERRED_TOKEN) {
                cancel_deferred_exec(g_eeclr_token);
                g_eeclr_token = INVALID_DEFERRED_TOKEN;
            }
            return false;
        case KC_HOME: {
            if (g_tn_ram_owner != TN_RAM_GAME) {
                return true;
            }
            bool tactical_toggled = false;
            bool pass = mt_on_home(&g_tn_mode_ram.game.mt, vis_hw_game_mode, record->event.pressed, &tactical_toggled);
            g_trainer_pref_on = g_tn_mode_ram.game.mt.trainer_on;
            if (tactical_toggled) {
                tn_toggle_manual_tactical();
            }
            return pass;
        }
        case KC_END: {
            if (g_tn_ram_owner != TN_RAM_GAME) {
                return true;
            }
            bool tactical_toggled = false;
            bool pass = mt_on_end(&g_tn_mode_ram.game.mt, vis_hw_game_mode, record->event.pressed, &tactical_toggled);
            if (tactical_toggled) {
                tn_toggle_manual_tactical();
            }
            return pass;
        }
        case CS_TRAINER_TOG:
            if (g_tn_ram_owner == TN_RAM_GAME) {
                (void)mt_toggle(&g_tn_mode_ram.game.mt, vis_hw_game_mode, record->event.pressed);
                g_trainer_pref_on = g_tn_mode_ram.game.mt.trainer_on;
            }
            return false;
        default:
            break;
    }

    /* Movement Trainer, GUI/Win lock, and 3-mode SOCD run EXCLUSIVELY when Game Mode RAM is loaded */
    if (g_tn_ram_owner != TN_RAM_GAME) {
        return true;
    }

    {
        uint32_t now          = timer_read32();
        bool     trainer_live = (vis_hw_game_mode && vis_ghub_game_active && g_tn_mode_ram.game.mt.trainer_on);
        switch (keycode) {
            case KC_A:
                mt_on_a(&g_tn_mode_ram.game.mt, trainer_live, record->event.pressed, now);
                break;
            case KC_D:
                mt_on_d(&g_tn_mode_ram.game.mt, trainer_live, record->event.pressed, now);
                break;
            case KC_LCTL:
                mt_on_ctrl(&g_tn_mode_ram.game.mt, record->event.pressed, now);
                break;
            case KC_SPC:
                mt_on_space(&g_tn_mode_ram.game.mt, trainer_live, record->event.pressed, now);
                break;
            default:
                break;
        }
    }

    /* GUI/Win lock (allows release of pre-held Win key so it never sticks) */
    if (!gui_lock_process(&g_tn_mode_ram.game.gui_lock, keycode, record->event.pressed)) {
        return false;
    }

    /* Hardware 3-mode SOCD cleaner (Game Mode only) */
    bool passthrough = socd_process_key(&g_tn_mode_ram.game.socd, keycode, record->event.pressed, socd_emit_cb);
    tn_sync_visual_strafe();
    return passthrough;
}

#ifdef RGB_MATRIX_ENABLE
bool rgb_matrix_indicators_advanced_user(uint8_t led_min, uint8_t led_max) {
    rgb_shaders_render(led_min, led_max);
    return false;
}
#endif
