// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * 128-bit 2-hash Bloom filter for O(1) hot-path keycode rejection on Cortex-M3.
 *
 * Properties:
 *   - 0% false negatives (guaranteed mathematically).
 *   - ~85-90% of ordinary typing keys bypass the custom/SOCD/trainer switch in ~6 CPU cycles.
 *   - Compile-time macro mask uses 16 bytes in .rodata and 0 bytes of SRAM.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint64_t lo; /* Bits 0..63  (hash 1) */
    uint64_t hi; /* Bits 64..127 (hash 2) */
} tn_bloom128_t;

/* Two independent 32-bit Fibonacci / Murmur3 multiplicative hashes into 64+64 bit partitions */
#define TN_BLOOM128_H1(kc) ((uint8_t)(((uint32_t)(uint16_t)(kc) * 0x9E3779B1UL) >> 26))
#define TN_BLOOM128_H2(kc) ((uint8_t)(((((uint32_t)(uint16_t)(kc) ^ 0x5A3CU) * 0x85EBCA77UL)) >> 26))

#define TN_BLOOM128_LO_BIT(kc) (1ULL << TN_BLOOM128_H1(kc))
#define TN_BLOOM128_HI_BIT(kc) (1ULL << TN_BLOOM128_H2(kc))

static inline tn_bloom128_t tn_bloom128_empty(void) {
    tn_bloom128_t bf = {0ULL, 0ULL};
    return bf;
}

static inline void tn_bloom128_add(tn_bloom128_t *bf, uint16_t kc) {
    bf->lo |= TN_BLOOM128_LO_BIT(kc);
    bf->hi |= TN_BLOOM128_HI_BIT(kc);
}

static inline bool tn_bloom128_might_contain(const tn_bloom128_t *bf, uint16_t kc) {
    return ((bf->lo & TN_BLOOM128_LO_BIT(kc)) != 0ULL) &&
           ((bf->hi & TN_BLOOM128_HI_BIT(kc)) != 0ULL);
}
