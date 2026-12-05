/* Host unit tests for 2.4 GHz wireless NKRO overflow frame deduplication */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "wls_nkro_opt.h"

static void test_skip_unchanged_zero_overflow(void) {
    uint8_t prev[WLS_NKRO_OVERFLOW_LEN] = {0};
    uint8_t curr[WLS_NKRO_OVERFLOW_LEN] = {0};

    /* Normal <=6-key press: overflow stays all zero -> skip 0xA2 UART frame */
    assert(wls_nkro_should_send_overflow(prev, curr) == false);
    assert(wls_nkro_should_send_overflow(prev, curr) == false);
}

static void test_emit_on_7th_key_and_skip_when_unchanged(void) {
    uint8_t prev[WLS_NKRO_OVERFLOW_LEN] = {0};
    uint8_t curr[WLS_NKRO_OVERFLOW_LEN] = {0};

    curr[1] = 0x04; /* 7th key held */
    assert(wls_nkro_should_send_overflow(prev, curr) == true);
    assert(prev[1] == 0x04);

    /* Same overflow bitmap -> skip redundant 0xA2 */
    assert(wls_nkro_should_send_overflow(prev, curr) == false);

    /* 8th key added -> must emit */
    curr[2] = 0x10;
    assert(wls_nkro_should_send_overflow(prev, curr) == true);
    assert(prev[2] == 0x10);
}

static void test_emit_clearing_zero_frame_on_nonzero_to_zero(void) {
    /* Review Focus #3: releasing back to <=6 keys MUST send one clearing zero 0xA2 */
    uint8_t prev[WLS_NKRO_OVERFLOW_LEN] = {0};
    uint8_t curr[WLS_NKRO_OVERFLOW_LEN] = {0};

    curr[0] = 0x80;
    assert(wls_nkro_should_send_overflow(prev, curr) == true);

    memset(curr, 0, sizeof(curr));
    assert(wls_nkro_should_send_overflow(prev, curr) == true);
    assert(prev[0] == 0x00);

    /* Next all-zero report is skipped again */
    assert(wls_nkro_should_send_overflow(prev, curr) == false);
}

int main(void) {
    test_skip_unchanged_zero_overflow();
    test_emit_on_7th_key_and_skip_when_unchanged();
    test_emit_clearing_zero_frame_on_nonzero_to_zero();
    printf("ALL WLS NKRO OPT TESTS PASSED\n");
    return 0;
}
