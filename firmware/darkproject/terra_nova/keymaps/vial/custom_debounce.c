// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Runtime-switchable per-key debounce engine for Dark Project ALU81A Terra Nova
 * (tuned for g3ms Moonstone linear switches, zero dynamic heap allocation).
 *
 * Mode 0 (default): asym_eager_defer_pk — 0 ms press actuation latency, N ms deferred
 *                   release to reject Moonstone contact leaf chatter.
 * Mode 1:           sym_eager_pk        — 0 ms press + 0 ms release with N ms lockout.
 * Timing (RAM-only): adjustable between 3 ms, 5 ms (default), and 8 ms.
 */

#include "debounce.h"
#include "timer.h"
#include "tn_state.h"
#include <string.h>

#ifndef DEBOUNCE
#    define DEBOUNCE 5
#endif

#define ROW_SHIFTER ((matrix_row_t)1)

static uint8_t      debounce_counters[MATRIX_ROWS * MATRIX_COLS];
static fast_timer_t last_time         = 0;
static bool         counters_need_upd = false;
static uint8_t      debounce_mode     = TN_DEB_ASYM_EAGER_DEFER;
static uint8_t      debounce_ms       = DEBOUNCE;

uint8_t tn_get_debounce_mode(void) {
    return debounce_mode;
}

void tn_set_debounce_mode(uint8_t mode) {
    uint8_t next = (mode == TN_DEB_SYM_EAGER) ? TN_DEB_SYM_EAGER : TN_DEB_ASYM_EAGER_DEFER;
    if (next != debounce_mode) {
        debounce_mode = next;
        memset(debounce_counters, 0, sizeof(debounce_counters));
        /* Force reconciliation on next scan so any mid-debounce raw != cooked key resolves cleanly */
        counters_need_upd = true;
        last_time         = timer_read_fast();
    }
}

uint8_t tn_get_debounce_ms(void) {
    return debounce_ms;
}

void tn_set_debounce_ms(uint8_t ms) {
    uint8_t next = (ms == 3U || ms == 5U || ms == 8U) ? ms : 5U;
    if (next != debounce_ms) {
        debounce_ms = next;
        memset(debounce_counters, 0, sizeof(debounce_counters));
        counters_need_upd = true;
        last_time         = timer_read_fast();
    }
}

void debounce_init(uint8_t num_rows) {
    (void)num_rows;
    memset(debounce_counters, 0, sizeof(debounce_counters));
    counters_need_upd = false;
    last_time         = timer_read_fast();
}

void debounce_free(void) {}

bool debounce(matrix_row_t raw[], matrix_row_t cooked[], uint8_t num_rows, bool changed) {
    fast_timer_t now     = timer_read_fast();
    uint32_t     dt32    = timer_elapsed_fast(last_time);
    uint8_t      elapsed = (dt32 > 255U) ? 255U : (uint8_t)dt32;
    if (elapsed > 0) {
        last_time = now;
    }

    if (!changed && !counters_need_upd) {
        return false;
    }

    uint8_t deb_time       = debounce_ms;
    bool    cooked_changed = false;
    bool    any_active     = false;

    if (debounce_mode == TN_DEB_SYM_EAGER) {
        /* Symmetric per-key eager: 0 ms press & release, deb_time ms post-edge lockout */
        for (uint8_t r = 0; r < num_rows && r < MATRIX_ROWS; r++) {
            matrix_row_t raw_row    = raw[r];
            matrix_row_t cooked_row = cooked[r];
            matrix_row_t delta      = raw_row ^ cooked_row;

            for (uint8_t c = 0; c < MATRIX_COLS; c++) {
                uint8_t *cnt = &debounce_counters[r * MATRIX_COLS + c];
                if (*cnt > 0) {
                    *cnt = (*cnt <= elapsed) ? 0 : (uint8_t)(*cnt - elapsed);
                }
                if ((delta & (ROW_SHIFTER << c)) && *cnt == 0) {
                    cooked_row ^= (ROW_SHIFTER << c);
                    *cnt           = deb_time;
                    cooked_changed = true;
                }
                if (*cnt > 0) {
                    any_active = true;
                }
            }
            cooked[r] = cooked_row;
        }
        counters_need_upd = any_active;
        return cooked_changed;
    }

    /* Mode 0: Asymmetric per-key eager-press / defer-release (bit 7 = defer-release flag, bits 6..0 = timer) */
    for (uint8_t r = 0; r < num_rows && r < MATRIX_ROWS; r++) {
        matrix_row_t raw_row    = raw[r];
        matrix_row_t cooked_row = cooked[r];

        for (uint8_t c = 0; c < MATRIX_COLS; c++) {
            uint8_t     *entry  = &debounce_counters[r * MATRIX_COLS + c];
            uint8_t      timer  = *entry & 0x7FU;
            bool         in_rel = (*entry & 0x80U) != 0; /* 1 = deferring release, 0 = eager press lockout */
            matrix_row_t mask   = ROW_SHIFTER << c;
            bool         raw_dn = (raw_row & mask) != 0;
            bool         ck_dn  = (cooked_row & mask) != 0;

            if (timer > 0) {
                timer = (timer <= elapsed) ? 0 : (uint8_t)(timer - elapsed);
            }

            if (!ck_dn) {
                /* Currently UP */
                in_rel = false;
                if (raw_dn && timer == 0) {
                    /* Eager press: 0 ms actuation */
                    cooked_row |= mask;
                    timer          = deb_time;
                    cooked_changed = true;
                }
            } else {
                /* Currently DOWN */
                if (raw_dn) {
                    /* Still physically held: cancel any in-progress release defer */
                    if (in_rel) {
                        in_rel = false;
                        timer  = 0;
                    }
                } else {
                    /* Raw dropped LOW while cooked is DOWN */
                    if (!in_rel) {
                        /* Wait for any post-press lockout to finish, then start defer-release countdown */
                        if (timer == 0) {
                            in_rel = true;
                            timer  = deb_time;
                        }
                    } else if (timer == 0) {
                        /* Raw remained LOW continuously for deb_time ms -> commit release */
                        cooked_row &= ~mask;
                        in_rel         = false;
                        cooked_changed = true;
                    }
                }
            }

            *entry = (uint8_t)((in_rel ? 0x80U : 0x00U) | (timer & 0x7FU));
            if (timer > 0 || (ck_dn && !raw_dn)) {
                any_active = true;
            }
        }
        cooked[r] = cooked_row;
    }

    counters_need_upd = any_active;
    return cooked_changed;
}
