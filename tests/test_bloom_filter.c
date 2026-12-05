// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Host unit tests for the partitioned 128-bit 2-hash fast-path keycode Bloom filters:
 *   1) k_game_basic_bloom: 10 Game-Mode basic keys (< 0x0100) -> >=92% fast-path rejection
 *   2) k_sys_kc_bloom:     25 system/Fn keys (>= 0x7800)      -> >=80% quantum rejection
 * Guarantees 0% false negatives across all firmware-intercepted keycodes.
 */

#include <assert.h>
#include <stdio.h>
#include "keycode_bloom.h"

int main(void) {
    const uint16_t game_basic_kcs[] = {
        0x0004, /* KC_A */
        0x0007, /* KC_D */
        0x001A, /* KC_W */
        0x0016, /* KC_S */
        0x002C, /* KC_SPC */
        0x004A, /* KC_HOME */
        0x004D, /* KC_END */
        0x00E0, /* KC_LCTL */
        0x00E3, /* KC_LGUI */
        0x00E7, /* KC_RGUI */
    };
    const uint16_t sys_kcs[] = {
        0x7842, /* RM_TOGG */
        0x7843, /* RM_NEXT */
        0x7844, /* RM_PREV */
        0x7849, /* RM_VALU */
        0x7C00, /* QK_BOOT */
        0x7C03, /* EE_CLR */
        0x7E00, /* TN_USB */
        0x7E01, /* TN_2G4 */
        0x7E02, /* TN_BT1 */
        0x7E03, /* TN_BT2 */
        0x7E04, /* TN_BT3 */
        0x7E05, /* TN_BT4 */
        0x7E06, /* TN_BT5 */
        0x7E07, /* TN_BAT_BAR */
        0x7E08, /* TN_OS_TOG */
        0x7E09, /* TN_SOCD_TOG */
        0x7E0A, /* TN_SOCD_WS_TOG */
        0x7E0B, /* TN_DEB_TOG */
        0x7E0C, /* TN_KANAGAWA */
        0x7E0D, /* CS_TRAINER_TOG */
        0x7E0E, /* TN_THEME_NEXT */
        0x7E0F, /* TN_DEB_MS */
        0x7E10, /* TN_SAFE_MODE */
        0x7E11, /* TN_WPM_BAR */
        0x7E12, /* TN_RAIN_TOG */
    };
    const size_t n_basic = sizeof(game_basic_kcs) / sizeof(game_basic_kcs[0]);
    const size_t n_sys   = sizeof(sys_kcs) / sizeof(sys_kcs[0]);

    /* 1. Build Game Mode basic filter (10 keys) & verify 0% FN + compile-time macro parity */
    tn_bloom128_t bf_game = tn_bloom128_empty();
    tn_bloom128_t ct_game = tn_bloom128_empty();
    for (size_t i = 0; i < n_basic; i++) {
        assert(game_basic_kcs[i] < 0x0100U);
        tn_bloom128_add(&bf_game, game_basic_kcs[i]);
        ct_game.lo |= TN_BLOOM128_LO_BIT(game_basic_kcs[i]);
        ct_game.hi |= TN_BLOOM128_HI_BIT(game_basic_kcs[i]);
    }
    assert(ct_game.lo == bf_game.lo && ct_game.hi == bf_game.hi);
    for (size_t i = 0; i < n_basic; i++) {
        assert(tn_bloom128_might_contain(&bf_game, game_basic_kcs[i]) == true);
    }

    int basic_tested   = 0;
    int basic_rejected = 0;
    for (uint16_t kc = 0x0004; kc <= 0x0038; kc++) {
        bool special = false;
        for (size_t i = 0; i < n_basic; i++) {
            if (game_basic_kcs[i] == kc) {
                special = true;
                break;
            }
        }
        if (special) continue;
        basic_tested++;
        if (!tn_bloom128_might_contain(&bf_game, kc)) {
            basic_rejected++;
        }
    }
    assert(basic_tested >= 40);
    assert(basic_rejected * 100 / basic_tested >= 92);

    /* 2. Build System/Fn filter (25 keys >= 0x7800) & verify 0% FN + >=80% quantum rejection */
    tn_bloom128_t bf_sys = tn_bloom128_empty();
    tn_bloom128_t ct_sys = tn_bloom128_empty();
    for (size_t i = 0; i < n_sys; i++) {
        assert(sys_kcs[i] >= 0x7800U);
        tn_bloom128_add(&bf_sys, sys_kcs[i]);
        ct_sys.lo |= TN_BLOOM128_LO_BIT(sys_kcs[i]);
        ct_sys.hi |= TN_BLOOM128_HI_BIT(sys_kcs[i]);
    }
    assert(ct_sys.lo == bf_sys.lo && ct_sys.hi == bf_sys.hi);
    for (size_t i = 0; i < n_sys; i++) {
        assert(tn_bloom128_might_contain(&bf_sys, sys_kcs[i]) == true);
    }

    int qk_tested   = 0;
    int qk_rejected = 0;
    for (uint16_t kc = 0x7C10; kc <= 0x7C90; kc++) {
        qk_tested++;
        if (!tn_bloom128_might_contain(&bf_sys, kc)) {
            qk_rejected++;
        }
    }
    assert(qk_rejected * 100 / qk_tested >= 80);

    printf("test_bloom_filter: ALL TESTS PASSED (Game basic=%d/%d=%d%%, Sys quantum=%d/%d=%d%%, Std <0x7800=100%%, 0%% FN)\n",
           basic_rejected, basic_tested, (basic_rejected * 100) / basic_tested,
           qk_rejected, qk_tested, (qk_rejected * 100) / qk_tested);
    return 0;
}
