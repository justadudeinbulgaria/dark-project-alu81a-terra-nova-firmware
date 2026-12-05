// SPDX-License-Identifier: GPL-2.0-or-later
#include "socd.h"

#include <stddef.h>
#include <string.h>

void socd_init(socd_state_t *s) {
    if (!s) {
        return;
    }
    memset(s, 0, sizeof(*s));
}

static void socd_release_axis(bool *neg_held, bool *pos_held, socd_dir_t *active,
                              uint16_t neg_kc, uint16_t pos_kc, socd_emit_fn emit) {
    if (emit) {
        if (*active == SOCD_DIR_NEG) {
            emit(neg_kc, false);
        } else if (*active == SOCD_DIR_POS) {
            emit(pos_kc, false);
        }
    }
    *neg_held = false;
    *pos_held = false;
    *active   = SOCD_DIR_NONE;
}

static void socd_reconcile_axis(socd_mode_t old_mode, socd_mode_t new_mode,
                                bool *neg_held, bool *pos_held, socd_dir_t *active,
                                uint16_t neg_kc, uint16_t pos_kc, socd_emit_fn emit) {
    if (old_mode == new_mode) {
        return;
    }
    if (new_mode == SOCD_MODE_OFF) {
        socd_release_axis(neg_held, pos_held, active, neg_kc, pos_kc, emit);
        return;
    }

    if (*neg_held && *pos_held) {
        if (new_mode == SOCD_MODE_NEUTRAL) {
            /* Neutral mode: neither opposing key may remain held */
            if (old_mode == SOCD_MODE_OFF) {
                /* Both keys were passed through to OS before enabling -> release both */
                if (emit) {
                    emit(neg_kc, false);
                    emit(pos_kc, false);
                }
            } else {
                if (*active == SOCD_DIR_NEG && emit) emit(neg_kc, false);
                if (*active == SOCD_DIR_POS && emit) emit(pos_kc, false);
            }
            *active = SOCD_DIR_NONE;
        } else {
            /* Last-input priority: keep only one active key */
            if (old_mode == SOCD_MODE_OFF) {
                if (*active == SOCD_DIR_POS) {
                    if (emit) emit(neg_kc, false);
                } else {
                    *active = SOCD_DIR_NEG;
                    if (emit) emit(pos_kc, false);
                }
            } else if (*active == SOCD_DIR_NONE) {
                /* Coming from Neutral with both held: stay neutral until next edge */
            }
        }
    } else if (*neg_held) {
        *active = SOCD_DIR_NEG;
    } else if (*pos_held) {
        *active = SOCD_DIR_POS;
    } else {
        *active = SOCD_DIR_NONE;
    }
}

void socd_set_modes(socd_state_t *s, socd_mode_t ad_mode, socd_mode_t ws_mode, socd_emit_fn emit) {
    if (!s) {
        return;
    }
    if (ad_mode > SOCD_MODE_LAST_INPUT) ad_mode = SOCD_MODE_OFF;
    if (ws_mode > SOCD_MODE_LAST_INPUT) ws_mode = SOCD_MODE_OFF;

    socd_reconcile_axis(s->ad_mode, ad_mode, &s->a_held, &s->d_held, &s->active_ad, SOCD_KC_A, SOCD_KC_D, emit);
    socd_reconcile_axis(s->ws_mode, ws_mode, &s->w_held, &s->s_held, &s->active_ws, SOCD_KC_W, SOCD_KC_S, emit);

    s->ad_mode    = ad_mode;
    s->ws_mode    = ws_mode;
    s->ad_enabled = (ad_mode != SOCD_MODE_OFF);
    s->ws_enabled = (ws_mode != SOCD_MODE_OFF);
}

void socd_set_enabled(socd_state_t *s, bool ad_en, bool ws_en, socd_emit_fn emit) {
    socd_set_modes(s, ad_en ? SOCD_MODE_LAST_INPUT : SOCD_MODE_OFF,
                   ws_en ? SOCD_MODE_LAST_INPUT : SOCD_MODE_OFF, emit);
}

static bool socd_handle_axis(socd_mode_t mode, bool *neg_held, bool *pos_held, socd_dir_t *active,
                             uint16_t neg_kc, uint16_t pos_kc,
                             bool is_neg, bool pressed, socd_emit_fn emit) {
    if (is_neg) {
        *neg_held = pressed;
    } else {
        *pos_held = pressed;
    }

    if (mode == SOCD_MODE_NEUTRAL) {
        /* Tournament / Valve-legal Neutral SOCD: A+D together outputs NEITHER; releasing one restores the other */
        socd_dir_t desired = SOCD_DIR_NONE;
        if (*neg_held && !*pos_held) {
            desired = SOCD_DIR_NEG;
        } else if (*pos_held && !*neg_held) {
            desired = SOCD_DIR_POS;
        }
        if (*active != desired) {
            if (*active == SOCD_DIR_NEG && emit) emit(neg_kc, false);
            if (*active == SOCD_DIR_POS && emit) emit(pos_kc, false);
            if (desired == SOCD_DIR_NEG && emit) emit(neg_kc, true);
            if (desired == SOCD_DIR_POS && emit) emit(pos_kc, true);
            *active = desired;
        }
        return false;
    }

    /* SOCD_MODE_LAST_INPUT */
    if (is_neg) {
        if (pressed) {
            if (*active == SOCD_DIR_POS && emit) emit(pos_kc, false);
            if (*active != SOCD_DIR_NEG) {
                if (emit) emit(neg_kc, true);
                *active = SOCD_DIR_NEG;
            }
        } else if (*active == SOCD_DIR_NEG) {
            if (emit) emit(neg_kc, false);
            if (*pos_held) {
                if (emit) emit(pos_kc, true);
                *active = SOCD_DIR_POS;
            } else {
                *active = SOCD_DIR_NONE;
            }
        }
    } else {
        if (pressed) {
            if (*active == SOCD_DIR_NEG && emit) emit(neg_kc, false);
            if (*active != SOCD_DIR_POS) {
                if (emit) emit(pos_kc, true);
                *active = SOCD_DIR_POS;
            }
        } else if (*active == SOCD_DIR_POS) {
            if (emit) emit(pos_kc, false);
            if (*neg_held) {
                if (emit) emit(neg_kc, true);
                *active = SOCD_DIR_NEG;
            } else {
                *active = SOCD_DIR_NONE;
            }
        }
    }
    return false;
}

static void socd_track_passthrough(bool *neg_held, bool *pos_held, socd_dir_t *active,
                                   bool is_neg, bool pressed) {
    if (is_neg) {
        *neg_held = pressed;
        if (pressed) {
            *active = SOCD_DIR_NEG;
        } else if (*active == SOCD_DIR_NEG) {
            *active = *pos_held ? SOCD_DIR_POS : SOCD_DIR_NONE;
        }
    } else {
        *pos_held = pressed;
        if (pressed) {
            *active = SOCD_DIR_POS;
        } else if (*active == SOCD_DIR_POS) {
            *active = *neg_held ? SOCD_DIR_NEG : SOCD_DIR_NONE;
        }
    }
}

bool socd_process_key(socd_state_t *s, uint16_t keycode, bool pressed, socd_emit_fn emit) {
    if (!s) {
        return true;
    }
    if (keycode == SOCD_KC_A || keycode == SOCD_KC_D) {
        bool is_neg = (keycode == SOCD_KC_A);
        if (s->ad_mode != SOCD_MODE_OFF) {
            return socd_handle_axis(s->ad_mode, &s->a_held, &s->d_held, &s->active_ad,
                                    SOCD_KC_A, SOCD_KC_D, is_neg, pressed, emit);
        }
        socd_track_passthrough(&s->a_held, &s->d_held, &s->active_ad, is_neg, pressed);
        return true;
    }
    if (keycode == SOCD_KC_W || keycode == SOCD_KC_S) {
        bool is_neg = (keycode == SOCD_KC_W);
        if (s->ws_mode != SOCD_MODE_OFF) {
            return socd_handle_axis(s->ws_mode, &s->w_held, &s->s_held, &s->active_ws,
                                    SOCD_KC_W, SOCD_KC_S, is_neg, pressed, emit);
        }
        socd_track_passthrough(&s->w_held, &s->s_held, &s->active_ws, is_neg, pressed);
        return true;
    }
    return true;
}

void gui_lock_init(gui_lock_state_t *g) {
    if (!g) {
        return;
    }
    memset(g, 0, sizeof(*g));
}

void gui_lock_set(gui_lock_state_t *g, bool locked) {
    if (!g) {
        return;
    }
    g->locked = locked;
}

bool gui_lock_process(gui_lock_state_t *g, uint16_t keycode, bool pressed) {
    if (!g) {
        return true;
    }
    bool *passed = NULL;
    if (keycode == SOCD_KC_LGUI) {
        passed = &g->lgui_passed;
    } else if (keycode == SOCD_KC_RGUI) {
        passed = &g->rgui_passed;
    } else {
        return true;
    }

    if (pressed) {
        if (g->locked) {
            return false;
        }
        *passed = true;
        return true;
    }

    if (*passed) {
        *passed = false;
        return true;
    }
    return !g->locked;
}
