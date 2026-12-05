// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define WLS_NKRO_OVERFLOW_LEN 14

/* Returns true iff the 14-byte NKRO overflow bitmap differs from prev.
 * Skips redundant all-zero 0xA2 UART packets during normal <=6-key typing while
 * guaranteeing a clearing all-zero 0xA2 packet on non-zero -> zero transitions. */
static inline bool wls_nkro_should_send_overflow(uint8_t       prev[WLS_NKRO_OVERFLOW_LEN],
                                                 const uint8_t curr[WLS_NKRO_OVERFLOW_LEN]) {
    if (memcmp(prev, curr, WLS_NKRO_OVERFLOW_LEN) == 0) {
        return false;
    }
    memcpy(prev, curr, WLS_NKRO_OVERFLOW_LEN);
    return true;
}
