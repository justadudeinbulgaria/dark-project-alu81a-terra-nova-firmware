// SPDX-License-Identifier: GPL-2.0-or-later
#include "movement_trainer.h"
#include <string.h>

static inline uint32_t mt_diff32(uint32_t now, uint32_t prev) {
    return (uint32_t)(now - prev);
}

void mt_init(mt_state_t *st) {
    memset(st, 0, sizeof(*st));
}

void mt_clear_transient(mt_state_t *st) {
    st->bhop_airborne   = false;
    st->bhop_grade      = MT_GRADE_IDLE;
    st->bhop_streak     = 0;
    st->strafe_grade    = MT_GRADE_IDLE;
    st->cj_grade        = MT_GRADE_IDLE;
    st->overlap_active  = false;
    st->overlap_counted = false;
    st->a_up_valid      = false;
    st->d_up_valid      = false;
    st->home_held       = false;
    st->end_held        = false;
    st->home_chord_used = false;
    st->end_swallowed   = false;
}

void mt_reset_stats(mt_state_t *st) {
    memset(&st->stats, 0, sizeof(st->stats));
}

bool mt_toggle(mt_state_t *st, bool hw_game_mode, bool pressed) {
    if (!hw_game_mode) {
        return true; /* Pass KC_HOME through in Normal Mode */
    }
    if (pressed) {
        st->trainer_on = !st->trainer_on;
        mt_clear_transient(st);
    }
    return false; /* Swallow key in Game Mode so zero HID packets go to CS2/OS */
}

bool mt_on_home(mt_state_t *st, bool hw_game_mode, bool pressed, bool *tactical_toggled) {
    if (tactical_toggled != NULL) {
        *tactical_toggled = false;
    }
    if (!hw_game_mode) {
        st->home_held       = false;
        st->home_chord_used = false;
        return true; /* Normal Home key in Normal Mode */
    }
    if (pressed) {
        st->home_held = true;
        if (st->end_held) {
            st->home_chord_used = true;
            if (tactical_toggled != NULL) {
                *tactical_toggled = true;
            }
        } else {
            st->home_chord_used = false;
        }
    } else {
        st->home_held = false;
        if (!st->home_chord_used) {
            st->trainer_on     = !st->trainer_on;
            st->bhop_airborne  = false;
            st->bhop_grade     = MT_GRADE_IDLE;
            st->bhop_streak    = 0;
            st->strafe_grade   = MT_GRADE_IDLE;
            st->cj_grade       = MT_GRADE_IDLE;
            st->overlap_active = false;
            st->a_up_valid     = false;
            st->d_up_valid     = false;
        }
        st->home_chord_used = false;
    }
    return false; /* Always swallowed in Game Mode */
}

bool mt_on_end(mt_state_t *st, bool hw_game_mode, bool pressed, bool *tactical_toggled) {
    if (tactical_toggled != NULL) {
        *tactical_toggled = false;
    }
    if (!hw_game_mode) {
        st->end_held      = false;
        st->end_swallowed = false;
        return true; /* Normal End key in Normal Mode */
    }
    if (pressed) {
        st->end_held = true;
        if (st->home_held) {
            st->home_chord_used = true;
            st->end_swallowed   = true;
            if (tactical_toggled != NULL) {
                *tactical_toggled = true;
            }
            return false; /* Swallow End when chorded with Home */
        }
        st->end_swallowed = false;
        return true;
    } else {
        st->end_held = false;
        if (st->end_swallowed) {
            st->end_swallowed = false;
            return false;
        }
        return true;
    }
}

void mt_tick(mt_state_t *st, bool trainer_live, uint32_t now_ms) {
    if (st->bhop_airborne && mt_diff32(now_ms, st->bhop_takeoff_ts) > BHOP_CHAIN_TIMEOUT_MS) {
        st->bhop_airborne = false;
        st->bhop_streak   = 0;
    }

    if (st->bhop_grade != MT_GRADE_IDLE && mt_diff32(now_ms, st->bhop_fb_ts) >= 500U) {
        st->bhop_grade = MT_GRADE_IDLE;
    }
    if (st->strafe_grade != MT_GRADE_IDLE && mt_diff32(now_ms, st->strafe_fb_ts) >= 500U) {
        st->strafe_grade = MT_GRADE_IDLE;
    }
    if (st->cj_grade != MT_GRADE_IDLE && mt_diff32(now_ms, st->cj_fb_ts) >= 500U) {
        st->cj_grade = MT_GRADE_IDLE;
    }

    if (trainer_live && st->overlap_active && st->key_a_held && st->key_d_held) {
        if (mt_diff32(now_ms, st->overlap_start_ts) > 4U) {
            st->strafe_grade = MT_GRADE_LATE_OVERLAP; /* RED: Overlapping A+D (>4 ms) */
            st->strafe_fb_ts = now_ms;
            if (!st->overlap_counted) {
                st->overlap_counted = true;
                if (st->stats.strafe_total < 65535U) st->stats.strafe_total++;
                if (st->stats.strafe_overlaps < 65535U) st->stats.strafe_overlaps++;
            }
        }
    }
}

static inline void mt_record_strafe_gap(mt_state_t *st, uint32_t gap, uint32_t now_ms) {
    uint32_t perf_win = st->strict_mode ? MT_STRAFE_PERF_STRICT_MS : MT_STRAFE_PERF_NORMAL_MS;
    if (gap <= perf_win) {
        st->strafe_grade = MT_GRADE_PERF; /* PERF <= 14 ms (normal) or <= 8 ms (strict) */
        st->strafe_fb_ts = now_ms;
        if (st->stats.strafe_total < 65535U) st->stats.strafe_total++;
        if (st->stats.strafe_perf < 65535U) st->stats.strafe_perf++;
        st->stats.strafe_gap_sum_ms += gap;
    } else if (gap <= 55U) {
        st->strafe_grade = MT_GRADE_EARLY_GAP; /* WIDE GAP */
        st->strafe_fb_ts = now_ms;
        if (st->stats.strafe_total < 65535U) st->stats.strafe_total++;
        st->stats.strafe_gap_sum_ms += gap;
    }
}

void mt_on_a(mt_state_t *st, bool trainer_live, bool pressed, uint32_t now_ms) {
    st->key_a_held = pressed;
    if (pressed) {
        if (trainer_live) {
            if (st->key_d_held) {
                st->overlap_start_ts = now_ms;
                st->overlap_active   = true;
                st->overlap_counted  = false;
            } else if (st->d_up_valid) {
                mt_record_strafe_gap(st, mt_diff32(now_ms, st->d_up_ts), now_ms);
            }
        }
    } else {
        st->a_up_ts         = now_ms;
        st->a_up_valid      = true;
        st->overlap_active  = false;
        st->overlap_counted = false;
    }
}

void mt_on_d(mt_state_t *st, bool trainer_live, bool pressed, uint32_t now_ms) {
    st->key_d_held = pressed;
    if (pressed) {
        if (trainer_live) {
            if (st->key_a_held) {
                st->overlap_start_ts = now_ms;
                st->overlap_active   = true;
                st->overlap_counted  = false;
            } else if (st->a_up_valid) {
                mt_record_strafe_gap(st, mt_diff32(now_ms, st->a_up_ts), now_ms);
            }
        }
    } else {
        st->d_up_ts         = now_ms;
        st->d_up_valid      = true;
        st->overlap_active  = false;
        st->overlap_counted = false;
    }
}

void mt_on_ctrl(mt_state_t *st, bool pressed, uint32_t now_ms) {
    st->ctrl_held = pressed;
    if (pressed) {
        st->ctrl_down_ts    = now_ms;
        st->ctrl_down_valid = true;
    } else {
        st->ctrl_up_ts    = now_ms;
        st->ctrl_up_valid = true;
    }
}

void mt_on_space(mt_state_t *st, bool trainer_live, bool pressed, uint32_t now_ms) {
    st->spc_held = pressed;
    if (!pressed || !trainer_live) {
        return;
    }

    uint32_t since_ctrl_up   = st->ctrl_up_valid ? mt_diff32(now_ms, st->ctrl_up_ts) : UINT32_MAX;
    uint32_t since_ctrl_down = st->ctrl_down_valid ? mt_diff32(now_ms, st->ctrl_down_ts) : UINT32_MAX;

    /* 1. Check Jumpbug vs Crouch-Jump Sync against LCtrl */
    if (!st->ctrl_held && since_ctrl_up <= 45U) {
        /* Attempted Jumpbug (-Ctrl right before +Space) */
        if (st->stats.jb_attempts < 65535U) st->stats.jb_attempts++;
        if (since_ctrl_up >= 1U && since_ctrl_up <= 16U) {
            st->cj_grade = MT_GRADE_JUMPBUG; /* Neon Magenta: 1-tick Jumpbug sync! */
            if (st->stats.jb_hits < 65535U) st->stats.jb_hits++;
        } else {
            st->cj_grade = MT_GRADE_LATE_OVERLAP; /* Red: Released Ctrl too early (>16 ms) or 0 ms */
        }
        st->cj_fb_ts = now_ms;
    } else if (st->ctrl_held) {
        if (st->bhop_airborne && mt_diff32(now_ms, st->bhop_takeoff_ts) > 400U) {
            /* Landed mid-bhop with Ctrl still held -> Failed Jumpbug (still ducked) */
            if (st->stats.jb_attempts < 65535U) st->stats.jb_attempts++;
            st->cj_grade = MT_GRADE_LATE_OVERLAP;
            st->cj_fb_ts = now_ms;
        } else if (since_ctrl_down <= 120U) {
            /* Standing Takeoff Crouch-Jump (+Ctrl before +Space) */
            if (st->stats.cj_attempts < 65535U) st->stats.cj_attempts++;
            if (since_ctrl_down >= 4U && since_ctrl_down <= 28U) {
                st->cj_grade = MT_GRADE_PERF; /* Emerald: Crisp 1-tick 66-unit Crouch-Jump */
                if (st->stats.cj_perf < 65535U) st->stats.cj_perf++;
            } else {
                st->cj_grade = MT_GRADE_WARN; /* Amber: Pre-crouched too early (>28 ms) or 0-3 ms */
            }
            st->cj_fb_ts = now_ms;
        }
    }

    /* 2. Check Flat-Ground Bhop Rhythm */
    if (st->bhop_airborne) {
        uint32_t dt     = mt_diff32(now_ms, st->bhop_takeoff_ts);
        uint32_t target = (st->ctrl_held || since_ctrl_up <= 30U) ? BHOP_AIRTIME_CROUCH_MS : BHOP_AIRTIME_STAND_MS;

        if (dt >= 450U && dt <= 1000U) {
            if (st->stats.bhop_attempts < 65535U) st->stats.bhop_attempts++;
            int32_t err      = (int32_t)dt - (int32_t)target;
            int32_t bhop_win = st->strict_mode ? BHOP_PERF_STRICT_MS : BHOP_PERF_WINDOW_MS;
            if (err >= -bhop_win && err <= bhop_win) {
                st->bhop_grade = MT_GRADE_PERF;
                if (st->stats.bhop_perf < 65535U) st->stats.bhop_perf++;
                if (st->bhop_streak < 255U) {
                    st->bhop_streak++;
                }
                if (st->bhop_streak > st->stats.bhop_best_streak) {
                    st->stats.bhop_best_streak = st->bhop_streak;
                }
            } else if (err < -bhop_win) {
                st->bhop_grade  = MT_GRADE_EARLY_GAP;
                st->bhop_streak = 0;
            } else {
                st->bhop_grade  = MT_GRADE_LATE_OVERLAP;
                st->bhop_streak = 0;
            }
            st->bhop_fb_ts = now_ms;
        } else {
            st->bhop_streak = 0;
        }
    }

    st->bhop_takeoff_ts = now_ms;
    st->bhop_airborne   = true;
}
