// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Pure C host-testable CS2 Unified Movement Trainer (Bhop + Strafe + CJ/Jumpbug).
 * Strictly RAM-only, zero floating-point math, zero EEPROM wear.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Timing constants (all milliseconds) */
#define BHOP_AIRTIME_STAND_MS     734U
#define BHOP_AIRTIME_CROUCH_MS    789U
#define BHOP_PERF_WINDOW_MS       12
#define BHOP_PERF_STRICT_MS       8
#define BHOP_CHAIN_TIMEOUT_MS     1100U
#define MT_STRAFE_PERF_NORMAL_MS  14U
#define MT_STRAFE_PERF_STRICT_MS  8U

/* Grade codes shared with rgb_matrix_user.inc */
enum mt_grade {
    MT_GRADE_IDLE         = 0,
    MT_GRADE_PERF         = 1, /* Emerald Green */
    MT_GRADE_EARLY_GAP    = 2, /* Cyan-Blue */
    MT_GRADE_LATE_OVERLAP = 3, /* Crimson */
    MT_GRADE_WARN         = 4, /* Amber */
    MT_GRADE_JUMPBUG      = 5, /* Neon Magenta */
};

typedef struct {
    uint16_t strafe_total;
    uint16_t strafe_perf;
    uint16_t strafe_overlaps;
    uint32_t strafe_gap_sum_ms;
    uint16_t bhop_attempts;
    uint16_t bhop_perf;
    uint8_t  bhop_best_streak;
    uint16_t cj_attempts;
    uint16_t cj_perf;
    uint16_t jb_attempts;
    uint16_t jb_hits;
} mt_session_stats_t;

typedef struct {
    bool     trainer_on;
    bool     strict_mode; /* true = <=8ms strict strafe/bhop; false = <=14ms/12ms normal */

    /* Bhop state */
    bool     bhop_airborne;
    bool     spc_held;
    uint32_t bhop_takeoff_ts;
    uint32_t bhop_fb_ts;
    uint8_t  bhop_grade;
    uint8_t  bhop_streak;

    /* Strafe (A <-> D) state */
    bool     key_a_held;
    bool     key_d_held;
    bool     a_up_valid;
    bool     d_up_valid;
    bool     overlap_active;
    bool     overlap_counted;
    uint32_t a_up_ts;
    uint32_t d_up_ts;
    uint32_t overlap_start_ts;
    uint32_t strafe_fb_ts;
    uint8_t  strafe_grade;

    /* Crouch-Jump & Jumpbug (LCtrl <-> Space) state */
    bool     ctrl_held;
    bool     ctrl_down_valid;
    bool     ctrl_up_valid;
    uint32_t ctrl_down_ts;
    uint32_t ctrl_up_ts;
    uint32_t cj_fb_ts;
    uint8_t  cj_grade;

    /* Home + End on-board Tactical Mode chord state (RAM-only) */
    bool     home_held;
    bool     end_held;
    bool     home_chord_used;
    bool     end_swallowed;

    /* Live RAM-only session accuracy telemetry */
    mt_session_stats_t stats;
} mt_state_t;

void mt_init(mt_state_t *st);
void mt_clear_transient(mt_state_t *st);
void mt_reset_stats(mt_state_t *st);

/* Returns false when key should be swallowed (Game Mode), true to pass through (Normal Mode) */
bool mt_toggle(mt_state_t *st, bool hw_game_mode, bool pressed);
bool mt_on_home(mt_state_t *st, bool hw_game_mode, bool pressed, bool *tactical_toggled);
bool mt_on_end(mt_state_t *st, bool hw_game_mode, bool pressed, bool *tactical_toggled);

void mt_tick(mt_state_t *st, bool trainer_live, uint32_t now_ms);
void mt_on_a(mt_state_t *st, bool trainer_live, bool pressed, uint32_t now_ms);
void mt_on_d(mt_state_t *st, bool trainer_live, bool pressed, uint32_t now_ms);
void mt_on_ctrl(mt_state_t *st, bool pressed, uint32_t now_ms);
void mt_on_space(mt_state_t *st, bool trainer_live, bool pressed, uint32_t now_ms);
