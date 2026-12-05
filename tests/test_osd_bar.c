// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Host C unit tests for TN_CMD_SET_OSD_BAR (0xFC 0x0D) segment math and fade scaling.
 */

#include <assert.h>
#include <stdio.h>
#include "rawhid_vendor.h"

int main(void) {
    /* 1. 0% -> all 10 keys off */
    for (uint8_t i = 0; i < 10; i++) {
        assert(tn_osd_segment_scale(i, 10, 0) == 0);
    }

    /* 2. 50% -> keys 0..4 full (255), keys 5..9 off (0) */
    for (uint8_t i = 0; i < 5; i++) {
        assert(tn_osd_segment_scale(i, 10, 50) == 255);
    }
    for (uint8_t i = 5; i < 10; i++) {
        assert(tn_osd_segment_scale(i, 10, 50) == 0);
    }

    /* 3. 55% -> keys 0..4 full, key 5 half-lit (~127), keys 6..9 off */
    assert(tn_osd_segment_scale(4, 10, 55) == 255);
    uint8_t half = tn_osd_segment_scale(5, 10, 55);
    assert(half >= 126 && half <= 128);
    assert(tn_osd_segment_scale(6, 10, 55) == 0);

    /* 4. 100% and clamped >100% -> all 10 or 12 keys full */
    for (uint8_t i = 0; i < 12; i++) {
        assert(tn_osd_segment_scale(i, 12, 100) == 255);
        assert(tn_osd_segment_scale(i, 12, 180) == 255);
    }

    /* 5. Zero-count safety */
    assert(tn_osd_segment_scale(0, 0, 50) == 0);

    printf("test_osd_bar: ALL TESTS PASSED (fractional 10/12-key OSD math)\n");
    return 0;
}
