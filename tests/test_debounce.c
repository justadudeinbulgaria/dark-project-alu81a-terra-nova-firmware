// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Host unit tests for sparse-bitmask custom_debounce.c and RAM-only chatter monitor.
 */

#include <assert.h>
#include <stdio.h>

#define TN_DEBOUNCE_UNIT_TEST
#include <stdint.h>
uint32_t test_now_ms = 0;
#include "custom_debounce.c"

int main(void) {
    matrix_row_t raw[MATRIX_ROWS]    = {0};
    matrix_row_t cooked[MATRIX_ROWS] = {0};

    test_now_ms = 100;
    debounce_init(MATRIX_ROWS);
    assert(tn_get_debounce_mode() == TN_DEB_ASYM_EAGER_DEFER);
    assert(tn_get_debounce_ms() == 5);

    /* 1. Eager press on (2, 2) 'W': 0 ms latency */
    raw[2] = (1U << 2);
    assert(debounce(raw, cooked, MATRIX_ROWS, true) == true);
    assert(cooked[2] == (1U << 2));

    /* Bounce drop at +2 ms during press lockout: must stay DOWN */
    test_now_ms = 102;
    raw[2]      = 0;
    assert(debounce(raw, cooked, MATRIX_ROWS, true) == false);
    assert(cooked[2] == (1U << 2));

    /* Still released at +5 ms -> starts 5 ms defer-release countdown, still DOWN */
    test_now_ms = 105;
    assert(debounce(raw, cooked, MATRIX_ROWS, false) == false);
    assert(cooked[2] == (1U << 2));

    /* At +9 ms (4 ms of defer): still DOWN */
    test_now_ms = 109;
    assert(debounce(raw, cooked, MATRIX_ROWS, false) == false);
    assert(cooked[2] == (1U << 2));

    /* At +10 ms (5 ms continuous LOW): commits release! */
    test_now_ms = 110;
    assert(debounce(raw, cooked, MATRIX_ROWS, false) == true);
    assert(cooked[2] == 0);

    /* 2. Chatter detection: re-press 12 ms after cooked release (<25 ms window) */
    test_now_ms = 122;
    raw[2]      = (1U << 2);
    assert(debounce(raw, cooked, MATRIX_ROWS, true) == true);
    tn_chatter_entry_t top[4];
    uint16_t           tot = tn_get_chatter_report(top, 4);
    assert(tot == 1);
    assert(top[0].row == 2 && top[0].col == 2 && top[0].count == 1);

    /* Normal human release + 80 ms later press -> NOT counted as chatter */
    test_now_ms = 140;
    raw[2]      = 0;
    debounce(raw, cooked, MATRIX_ROWS, true);
    test_now_ms = 145;
    assert(debounce(raw, cooked, MATRIX_ROWS, false) == true);
    assert(cooked[2] == 0);

    test_now_ms = 225;
    raw[2]      = (1U << 2);
    assert(debounce(raw, cooked, MATRIX_ROWS, true) == true);
    assert(tn_get_chatter_report(top, 4) == 1); /* unchanged */

    /* 3. Runtime 3 ms + Sym Eager mode test */
    tn_set_debounce_ms(3);
    tn_set_debounce_mode(TN_DEB_SYM_EAGER);
    assert(tn_get_debounce_ms() == 3);
    assert(tn_get_debounce_mode() == TN_DEB_SYM_EAGER);

    test_now_ms = 300;
    raw[2]      = 0;
    assert(debounce(raw, cooked, MATRIX_ROWS, true) == true); /* 0 ms eager release */
    assert(cooked[2] == 0);

    /* Ignored during 3 ms lockout */
    test_now_ms = 302;
    raw[2]      = (1U << 2);
    assert(debounce(raw, cooked, MATRIX_ROWS, true) == false);
    assert(cooked[2] == 0);

    /* Accepted at +3 ms */
    test_now_ms = 303;
    assert(debounce(raw, cooked, MATRIX_ROWS, false) == true);
    assert(cooked[2] == (1U << 2));

    tn_reset_chatter_stats();
    assert(tn_get_chatter_report(top, 4) == 0);

    printf("test_debounce: ALL TESTS PASSED (sparse bitmask + 3/5/8ms + chatter monitor)\n");
    return 0;
}
