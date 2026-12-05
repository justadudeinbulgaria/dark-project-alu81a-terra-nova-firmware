// SPDX-License-Identifier: GPL-2.0-or-later

#include QMK_KEYBOARD_H
#include "terra_nova.h"
#include "tn_state.h"
#include "socd.h"
#include "movement_trainer.h"
#include "rgb_shaders.h"
#include "rawhid_vendor.h"
#include "dynamic_keymap.h"
#include "vial.h"

/* One-time fresh-EEPROM sentinel for seeding Shift+Backspace=Delete into Vial Key Override slot 0 */
#define TN_EECONFIG_SEED_MAGIC 0x544E0001UL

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

/* Internal RAM-only runtime state */
static socd_state_t     g_socd;
static gui_lock_state_t g_gui_lock;
static mt_state_t       g_mt;
static bool             g_bat_bar_active          = false;
static bool             g_rgb_user_off            = false;
static bool             g_scrolllock_game_active  = false;
static bool             g_rawhid_game_active      = false;
static bool             g_manual_tactical_active  = false;
static uint8_t          g_app_layer               = 0xFF; /* 0xFF = none */
static bool             g_stage1_rgb_asleep       = false;
static bool             g_stage1_rgb_was_enabled  = true;
static uint32_t         g_os_switch_poll_timer    = 0;
static deferred_token   g_pair_token              = INVALID_DEFERRED_TOKEN;
static uint8_t          g_pair_target             = DEVS_USB;
static deferred_token   g_boot_token              = INVALID_DEFERRED_TOKEN;
static deferred_token   g_eeclr_token             = INVALID_DEFERRED_TOKEN;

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

static void socd_emit_cb(uint16_t keycode, bool pressed) {
    if (pressed) {
        register_code16(keycode);
    } else {
        unregister_code16(keycode);
    }
}

static void tn_sync_visual_strafe(void) {
    vis_key_a_held  = g_socd.a_held;
    vis_key_d_held  = g_socd.d_held;
    vis_last_strafe = (uint8_t)g_socd.active_ad;
    vis_key_w_held  = g_socd.w_held;
    vis_key_s_held  = g_socd.s_held;
    vis_last_ws     = (uint8_t)g_socd.active_ws;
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
    } else {
        g_manual_tactical_active = true;
    }
    tn_refresh_game_active_flag();
}

static void tn_apply_gaming_mode(bool on) {
    if (on == vis_hw_game_mode) {
        return;
    }
    vis_hw_game_mode = on;
    wireless_set_gaming_mode(on);

    if (on) {
        layer_on(_GAME);
        gui_lock_set(&g_gui_lock, true);
        socd_set_enabled(&g_socd, true, g_socd.ws_enabled, socd_emit_cb);
    } else {
        socd_set_enabled(&g_socd, false, false, socd_emit_cb);
        gui_lock_set(&g_gui_lock, false);
        mt_clear_transient(&g_mt);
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

bool tn_is_rgb_user_off(void) {
    return g_rgb_user_off;
}

bool tn_is_boot_holding(void) {
    return g_boot_token != INVALID_DEFERRED_TOKEN;
}

bool tn_is_eeclr_holding(void) {
    return g_eeclr_token != INVALID_DEFERRED_TOKEN;
}

uint8_t tn_get_effective_brightness(void) {
    uint8_t v = rgb_matrix_get_val();
    if (!terra_nova_is_usb_powered()) {
        uint8_t scaled = (uint8_t)(((uint16_t)v * TN_BATTERY_BRIGHTNESS_SCALE) >> 8);
        if (scaled < 24U && v > 0U) {
            scaled = 24U;
        }
        return scaled;
    }
    return v;
}

uint8_t tn_get_socd_flags(void) {
    return (uint8_t)((g_socd.ad_enabled ? 0x01U : 0x00U) | (g_socd.ws_enabled ? 0x02U : 0x00U));
}

void tn_set_socd_flags(bool ad_en, bool ws_en) {
    socd_set_enabled(&g_socd, ad_en, ws_en, socd_emit_cb);
    tn_sync_visual_strafe();
}

const socd_state_t *tn_get_socd_state(void) {
    return &g_socd;
}

const mt_state_t *tn_get_mt_state(void) {
    return &g_mt;
}

void tn_set_app_layer(uint8_t layer) {
    if (g_app_layer >= _USER0 && g_app_layer < DYNAMIC_KEYMAP_LAYER_COUNT) {
        layer_off(g_app_layer);
    }
    if (layer >= _USER0 && layer < DYNAMIC_KEYMAP_LAYER_COUNT) {
        g_app_layer = layer;
        layer_on(g_app_layer);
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
    }
    tn_refresh_game_active_flag();
}

bool tn_is_tactical_active(void) {
    return vis_ghub_game_active;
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
        TN_BAT_BAR,  KC_BRID,     KC_BRIU,        _______,    _______,    _______, _______, KC_MPRV, KC_MPLY, KC_MNXT, KC_MUTE, KC_VOLD, KC_VOLU, EE_CLR,
        _______,     TN_BT1,      TN_BT2,         TN_BT3,     TN_2G4,     TN_USB,  TN_BT4,  TN_BT5,  _______, _______, _______, _______, _______, QK_BOOT, RM_TOGG,
        _______,     QK_REP,      QK_AREP,        _______,    _______,    _______, _______, _______, _______, _______, KC_PSCR, KC_SCRL, KC_PAUS, _______, RM_NEXT,
        CW_TOGG,     _______,     _______,        _______,    _______,    _______, _______, _______, TN_KANAGAWA, _______, _______, _______, _______, RM_PREV,
        _______,     TN_SOCD_TOG, TN_SOCD_WS_TOG, TN_DEB_TOG, _______,    _______, _______, TN_OS_TOG, _______, _______, _______, _______, RM_VALU, _______,
        _______,     GU_TOGG,     _______,        _______,                _______, _______, RM_SPDD, RM_VALD, RM_SPDU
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

static void tn_seed_default_key_overrides_once(void) {
#ifdef VIAL_KEY_OVERRIDE_ENABLE
    if (eeconfig_read_user() == TN_EECONFIG_SEED_MAGIC) {
        return;
    }
    /* Pre-wire Shift + Backspace = Delete in Vial Key Override slot 0 (editable in Vial GUI) */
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
    eeconfig_update_user(TN_EECONFIG_SEED_MAGIC);
#endif
}

void keyboard_post_init_user(void) {
    socd_init(&g_socd);
    gui_lock_init(&g_gui_lock);
    mt_init(&g_mt);

    tn_seed_default_key_overrides_once();

    /* Honor physical C9 switch immediately on cold boot (RAM-only) */
    tn_apply_gaming_mode(terra_nova_read_os_switch_mac_detent());

    /* Ensure RGB engine is enabled and activate Kanagawa Tactical shader in RAM only (zero EEPROM wear) */
    g_rgb_user_off = false;
    rgb_matrix_enable_noeeprom();
    rgb_matrix_mode_noeeprom(RGB_MATRIX_CUSTOM_KANAGAWA_TACTICAL);
}

void housekeeping_task_user(void) {
    /* Poll physical top-edge C9 Win/Mac switch every 10 ms (RAM-only) */
    if (sync_timer_elapsed32(g_os_switch_poll_timer) >= 10) {
        g_os_switch_poll_timer = sync_timer_read32();
        tn_apply_gaming_mode(terra_nova_read_os_switch_mac_detent());
    }

    /* Update CS2 Movement Trainer timers (bhop chain timeout + live A+D overlap check) */
    bool trainer_live = (vis_hw_game_mode && vis_ghub_game_active && g_mt.trainer_on);
    mt_tick(&g_mt, trainer_live, timer_read32());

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

/* G HUB Lua ScrollLock listener (works over both USB and 2.4 GHz wireless) */
bool led_update_user(led_t led_state) {
    g_scrolllock_game_active = led_state.scroll_lock;
    if (!g_scrolllock_game_active && !g_rawhid_game_active) {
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
        if (!vis_hw_game_mode && !g_rgb_user_off) {
            kanagawa_inject_ripple(record->event.key.row, record->event.key.col, keycode == KC_SPC);
        }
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
                /* Single explicit persistent default-layer switch (Win <-> Mac) */
                uint8_t next = (get_highest_layer(default_layer_state) == _WIN) ? _MAC : _WIN;
                set_single_persistent_default_layer(next);
            }
            return false;
        case TN_SOCD_TOG:
            if (record->event.pressed) {
                tn_set_socd_flags(!g_socd.ad_enabled, g_socd.ws_enabled);
            }
            return false;
        case TN_SOCD_WS_TOG:
            if (record->event.pressed) {
                tn_set_socd_flags(g_socd.ad_enabled, !g_socd.ws_enabled);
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
        case TN_KANAGAWA:
            if (record->event.pressed) {
                g_rgb_user_off = false;
                rgb_matrix_enable_noeeprom();
                rgb_matrix_mode_noeeprom(RGB_MATRIX_CUSTOM_KANAGAWA_TACTICAL);
            }
            return false;
        case RM_TOGG:
            /* Soft RAM-only backlight toggle on keydown: blanks base RGB while keeping
             * _FN mask, Fn+Esc battery bar, Caps, alerts, and wireless blink alive (zero EEPROM wear). */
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
            /* Adjusting brightness or effect wakes soft-off backlight immediately */
            if (record->event.pressed && g_rgb_user_off) {
                g_rgb_user_off = false;
                rgb_matrix_enable_noeeprom();
            }
            break;
        case QK_BOOT:
            /* Guard DFU jump behind a 1.5-second hold so brushing Backspace beside Home never drops into DFU */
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
            /* Guard EEPROM wipe behind a 3-second hold so accidental Fn+Del never erases Vial */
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
            /* Solo tap in Game Mode toggles Movement Trainer; chorded with End toggles CS2 Tactical Mode */
            bool tactical_toggled = false;
            bool pass             = mt_on_home(&g_mt, vis_hw_game_mode, record->event.pressed, &tactical_toggled);
            if (tactical_toggled) {
                tn_toggle_manual_tactical();
            }
            return pass;
        }
        case KC_END: {
            /* Chorded with Home in Game Mode toggles CS2 Tactical Mode (swallowed); solo passes End through */
            bool tactical_toggled = false;
            bool pass             = mt_on_end(&g_mt, vis_hw_game_mode, record->event.pressed, &tactical_toggled);
            if (tactical_toggled) {
                tn_toggle_manual_tactical();
            }
            return pass;
        }
        case CS_TRAINER_TOG:
            /* Rebindable Vial Movement Trainer toggle (active in Game Mode, always swallowed) */
            (void)mt_toggle(&g_mt, vis_hw_game_mode, record->event.pressed);
            return false;
        default:
            break;
    }

    /* Observe physical A / D / LCtrl / Space BEFORE SOCD cleaner so strafe sync sees raw inputs */
    {
        uint32_t now          = timer_read32();
        bool     trainer_live = (vis_hw_game_mode && vis_ghub_game_active && g_mt.trainer_on);
        switch (keycode) {
            case KC_A:
                mt_on_a(&g_mt, trainer_live, record->event.pressed, now);
                break;
            case KC_D:
                mt_on_d(&g_mt, trainer_live, record->event.pressed, now);
                break;
            case KC_LCTL:
                mt_on_ctrl(&g_mt, record->event.pressed, now);
                break;
            case KC_SPC:
                mt_on_space(&g_mt, trainer_live, record->event.pressed, now);
                break;
            default:
                break;
        }
    }

    /* GUI/Win lock (allows release of pre-held Win key so it never sticks) */
    if (!gui_lock_process(&g_gui_lock, keycode, record->event.pressed)) {
        return false;
    }

    /* Hardware SOCD cleaner (always tracks physical A/D/W/S so pre-held keys never stick on enable) */
    bool passthrough = socd_process_key(&g_socd, keycode, record->event.pressed, socd_emit_cb);
    tn_sync_visual_strafe();
    return passthrough;
}

#ifdef RGB_MATRIX_ENABLE
bool rgb_matrix_indicators_advanced_user(uint8_t led_min, uint8_t led_max) {
    rgb_shaders_render(led_min, led_max);
    return false;
}
#endif
