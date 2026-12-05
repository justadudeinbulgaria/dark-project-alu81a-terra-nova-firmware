// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Sparse-bitmask runtime-switchable per-key debounce engine + RAM-only switch
 * chatter health monitor for Dark Project ALU81A Terra Nova (g3ms Moonstone).
 *
 * Performance:
 *   Tracks a per-row 16-bit active_mask[MATRIX_ROWS] bitset and iterates ONLY
 *   changed/bouncing keys via __builtin_ctz(), skipping untouched rows in 1 cycle
 *   (~15-60x fewer loop iterations than dense 90-key scans).
 *
 * Mode 0 (default): asym_eager_defer_pk — 0 ms press actuation, N ms deferred release.
 * Mode 1:           sym_eager_pk        — 0 ms press + 0 ms release with N ms lockout.
 * Timing (RAM-only): 3 ms (Game default) / 5 ms (Standard default) / 8 ms (anti-chatter).
 */

#ifdef TN_DEBOUNCE_UNIT_TEST
#    include <stdbool.h>
#    include <stdint.h>
#    include <string.h>
#    define MATRIX_ROWS 6
#    define MATRIX_COLS 15
#    define TN_DEB_ASYM_EAGER_DEFER 0
#    define TN_DEB_SYM_EAGER 1
typedef uint16_t matrix_row_t;
typedef uint32_t fast_timer_t;
typedef struct {
    uint8_t row;
    uint8_t col;
    uint8_t count;
} tn_chatter_entry_t;
extern fast_timer_t test_now_ms;
static inline fast_timer_t timer_read_fast(void) { return test_now_ms; }
static inline uint32_t     timer_elapsed_fast(fast_timer_t last) { return test_now_ms - last; }
#else
#    include "debounce.h"
#    include "timer.h"
#    include "tn_state.h"
#    include <string.h>
#endif

#ifndef DEBOUNCE
#    define DEBOUNCE 5
#endif

#define ROW_SHIFTER          ((matrix_row_t)1)
#define TN_NUM_KEYS          (MATRIX_ROWS * MATRIX_COLS)
#define TN_RECENT_REL_SLOTS  8U
#define TN_CHATTER_WINDOW_MS 25U /* Re-press < 25 ms after cooked release = mechanical chatter */

static uint8_t      debounce_counters[TN_NUM_KEYS];
static matrix_row_t active_mask[MATRIX_ROWS];
static fast_timer_t last_time         = 0;
static bool         counters_need_upd = false;
static uint8_t      debounce_mode     = TN_DEB_ASYM_EAGER_DEFER;
static uint8_t      debounce_ms       = DEBOUNCE;

/* RAM-only per-key chatter / switch health monitor (114 B total, zero EEPROM wear) */
static uint8_t  chatter_hits[TN_NUM_KEYS];
static uint16_t chatter_total = 0;
static uint16_t recent_rel_ts[TN_RECENT_REL_SLOTS];
static uint8_t  recent_rel_key[TN_RECENT_REL_SLOTS];
static uint8_t  recent_rel_cursor = 0;

static void tn_health_on_release(uint8_t key_idx, uint16_t now16) {
    for (uint8_t i = 0; i < TN_RECENT_REL_SLOTS; i++) {
        if (recent_rel_key[i] == (uint8_t)(key_idx + 1U)) {
            recent_rel_ts[i] = now16;
            return;
        }
    }
    recent_rel_key[recent_rel_cursor] = (uint8_t)(key_idx + 1U);
    recent_rel_ts[recent_rel_cursor]  = now16;
    recent_rel_cursor                 = (uint8_t)((recent_rel_cursor + 1U) % TN_RECENT_REL_SLOTS);
}

static void tn_health_on_press(uint8_t key_idx, uint16_t now16) {
    uint8_t tag = (uint8_t)(key_idx + 1U);
    for (uint8_t i = 0; i < TN_RECENT_REL_SLOTS; i++) {
        if (recent_rel_key[i] == tag) {
            uint16_t dt = (uint16_t)(now16 - recent_rel_ts[i]);
            if (dt < TN_CHATTER_WINDOW_MS) {
                if (chatter_hits[key_idx] < 255U) {
                    chatter_hits[key_idx]++;
                }
                if (chatter_total < 65535U) {
                    chatter_total++;
                }
            }
            recent_rel_key[i] = 0U; /* Consume release record */
            return;
        }
    }
}

uint16_t tn_get_chatter_report(tn_chatter_entry_t *top_out, uint8_t max_entries) {
    if (top_out != NULL && max_entries > 0U) {
        memset(top_out, 0, sizeof(tn_chatter_entry_t) * max_entries);
        for (uint8_t k = 0; k < TN_NUM_KEYS; k++) {
            uint8_t cnt = chatter_hits[k];
            if (cnt == 0U) {
                continue;
            }
            /* Insertion-sort top-N worst chattering keys */
            for (uint8_t s = 0; s < max_entries; s++) {
                if (cnt > top_out[s].count) {
                    for (uint8_t j = (uint8_t)(max_entries - 1U); j > s; j--) {
                        top_out[j] = top_out[j - 1U];
                    }
                    top_out[s].row   = (uint8_t)(k / MATRIX_COLS);
                    top_out[s].col   = (uint8_t)(k % MATRIX_COLS);
                    top_out[s].count = cnt;
                    break;
                }
            }
        }
    }
    return chatter_total;
}

void tn_reset_chatter_stats(void) {
    memset(chatter_hits, 0, sizeof(chatter_hits));
    memset(recent_rel_key, 0, sizeof(recent_rel_key));
    chatter_total     = 0U;
    recent_rel_cursor = 0U;
}

uint8_t tn_get_debounce_mode(void) {
    return debounce_mode;
}

void tn_set_debounce_mode(uint8_t mode) {
    uint8_t next = (mode == TN_DEB_SYM_EAGER) ? TN_DEB_SYM_EAGER : TN_DEB_ASYM_EAGER_DEFER;
    if (next != debounce_mode) {
        debounce_mode = next;
        memset(debounce_counters, 0, sizeof(debounce_counters));
        memset(active_mask, 0, sizeof(active_mask));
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
        memset(active_mask, 0, sizeof(active_mask));
        counters_need_upd = true;
        last_time         = timer_read_fast();
    }
}

void debounce_init(uint8_t num_rows) {
    (void)num_rows;
    memset(debounce_counters, 0, sizeof(debounce_counters));
    memset(active_mask, 0, sizeof(active_mask));
    tn_reset_chatter_stats();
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

    uint16_t now16          = (uint16_t)now;
    uint8_t  deb_time       = debounce_ms;
    bool     cooked_changed = false;
    bool     any_active     = false;

    if (debounce_mode == TN_DEB_SYM_EAGER) {
        /* Sparse symmetric per-key eager: 0 ms press & release with deb_time ms post-edge lockout */
        for (uint8_t r = 0; r < num_rows && r < MATRIX_ROWS; r++) {
            matrix_row_t raw_row    = raw[r];
            matrix_row_t cooked_row = cooked[r];
            matrix_row_t delta      = raw_row ^ cooked_row;
            matrix_row_t todo       = delta | active_mask[r];
            if (todo == 0) {
                continue; /* Skip untouched row in 1 check */
            }

            matrix_row_t next_active = 0;
            uint8_t      row_base    = (uint8_t)(r * MATRIX_COLS);
            while (todo != 0) {
                uint8_t      c    = (uint8_t)__builtin_ctz((unsigned int)todo);
                matrix_row_t mask = (matrix_row_t)(ROW_SHIFTER << c);
                todo &= (matrix_row_t)(todo - 1U);
                if (c >= MATRIX_COLS) {
                    continue;
                }

                uint8_t  key_idx = (uint8_t)(row_base + c);
                uint8_t *cnt     = &debounce_counters[key_idx];
                if (*cnt > 0) {
                    *cnt = (*cnt <= elapsed) ? 0 : (uint8_t)(*cnt - elapsed);
                }
                if ((delta & mask) && *cnt == 0) {
                    bool becoming_down = (raw_row & mask) != 0;
                    cooked_row ^= mask;
                    *cnt           = deb_time;
                    cooked_changed = true;
                    if (becoming_down) {
                        tn_health_on_press(key_idx, now16);
                    } else {
                        tn_health_on_release(key_idx, now16);
                    }
                }
                if (*cnt > 0 || ((raw_row ^ cooked_row) & mask) != 0) {
                    next_active |= mask;
                }
            }
            cooked[r]      = cooked_row;
            active_mask[r] = next_active;
            if (next_active != 0) {
                any_active = true;
            }
        }
        counters_need_upd = any_active;
        return cooked_changed;
    }

    /* Mode 0: Sparse asymmetric per-key eager-press / defer-release (bit 7 = defer-release, bits 6..0 = timer) */
    for (uint8_t r = 0; r < num_rows && r < MATRIX_ROWS; r++) {
        matrix_row_t raw_row    = raw[r];
        matrix_row_t cooked_row = cooked[r];
        matrix_row_t todo       = (raw_row ^ cooked_row) | active_mask[r];
        if (todo == 0) {
            continue; /* Skip untouched row in 1 check */
        }

        matrix_row_t next_active = 0;
        uint8_t      row_base    = (uint8_t)(r * MATRIX_COLS);
        while (todo != 0) {
            uint8_t      c    = (uint8_t)__builtin_ctz((unsigned int)todo);
            matrix_row_t mask = (matrix_row_t)(ROW_SHIFTER << c);
            todo &= (matrix_row_t)(todo - 1U);
            if (c >= MATRIX_COLS) {
                continue;
            }

            uint8_t  key_idx = (uint8_t)(row_base + c);
            uint8_t *entry   = &debounce_counters[key_idx];
            uint8_t  timer   = *entry & 0x7FU;
            bool     in_rel  = (*entry & 0x80U) != 0;
            bool     raw_dn  = (raw_row & mask) != 0;
            bool     ck_dn   = (cooked_row & mask) != 0;

            if (timer > 0) {
                timer = (timer <= elapsed) ? 0 : (uint8_t)(timer - elapsed);
            }

            if (!ck_dn) {
                in_rel = false;
                if (raw_dn && timer == 0) {
                    cooked_row |= mask;
                    timer          = deb_time;
                    cooked_changed = true;
                    tn_health_on_press(key_idx, now16);
                }
            } else {
                if (raw_dn) {
                    if (in_rel) {
                        in_rel = false;
                        timer  = 0;
                    }
                } else {
                    if (!in_rel) {
                        if (timer == 0) {
                            in_rel = true;
                            timer  = deb_time;
                        }
                    } else if (timer == 0) {
                        cooked_row &= ~mask;
                        in_rel         = false;
                        cooked_changed = true;
                        tn_health_on_release(key_idx, now16);
                    }
                }
            }

            *entry = (uint8_t)((in_rel ? 0x80U : 0U) | (timer & 0x7FU));
            if (timer > 0 || in_rel || ((raw_row ^ cooked_row) & mask) != 0) {
                next_active |= mask;
            }
        }
        cooked[r]      = cooked_row;
        active_mask[r] = next_active;
        if (next_active != 0) {
            any_active = true;
        }
    }

    counters_need_upd = any_active;
    return cooked_changed;
}
