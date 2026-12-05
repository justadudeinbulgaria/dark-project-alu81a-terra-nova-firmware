// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Host unit tests for the 128-bit 2-hash fast-path keycode Bloom filter.
 * Guarantees 0% false negatives across all firmware-intercepted keycodes
 * and verifies high fast-path rejection rate across normal typing keys.
 */

#include <assert.h>
#include <stdio.h>
#include "keycode_bloom.h"

int main(void) {
    /* Representative set of special keycodes intercepted by process_record_user() */
    const uint16_t special_kcs[] = {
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
    };
    const size_t n_special = sizeof(special_kcs) / sizeof(special_kcs[0]);

    tn_bloom128_t bf = tn_bloom128_empty();
    for (size_t i = 0; i < n_special; i++) {
        tn_bloom128_add(&bf, special_kcs[i]);
    }

    /* 1. INVARIANT: 0% false negatives across ALL inserted special keycodes */
    for (size_t i = 0; i < n_special; i++) {
        assert(tn_bloom128_might_contain(&bf, special_kcs[i]) == true);
    }

    /* 2. Compile-time macro mask matches runtime builder bit-for-bit */
    tn_bloom128_t ct = tn_bloom128_empty();
    for (size_t i = 0; i < n_special; i++) {
        ct.lo |= TN_BLOOM128_LO_BIT(special_kcs[i]);
        ct.hi |= TN_BLOOM128_HI_BIT(special_kcs[i]);
    }
    assert(ct.lo == bf.lo && ct.hi == bf.hi);

    /* 3. Verify high fast-path rejection rate (>75%) on ordinary typing keys */
    int normal_tested = 0;
    int fast_rejected = 0;
    for (uint16_t kc = 0x0004; kc <= 0x0038; kc++) {
        bool is_special = false;
        for (size_t i = 0; i < n_special; i++) {
            if (special_kcs[i] == kc) {
                is_special = true;
                break;
            }
        }
        if (is_special) {
            continue;
        }
        normal_tested++;
        if (!tn_bloom128_might_contain(&bf, kc)) {
            fast_rejected++;
        }
    }
    assert(normal_tested >= 40);
    assert(fast_rejected * 100 / normal_tested >= 75);

    printf("test_bloom_filter: ALL TESTS PASSED (fast-path rejected %d/%d = %d%% of normal keys, 0%% FN)\n",
           fast_rejected, normal_tested, (fast_rejected * 100) / normal_tested);
    return 0;
}
