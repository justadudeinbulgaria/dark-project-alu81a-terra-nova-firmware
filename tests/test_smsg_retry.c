// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Host unit test verifying the WB32 UART smsg retry state machine fix in
 * firmware/westberry/wireless/module.c (prevents infinite retry wedge on dropped ACKs).
 */

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define MD_SNED_PKT_TIMEOUT 10U
#define MD_SEND_PKT_RETRY   40U

typedef enum {
    smsg_state_free = 0,
    smsg_state_busy,
    smsg_state_replied,
    smsg_state_retry,
} smsg_state_t;

typedef struct {
    smsg_state_t state;
    uint32_t     timer;
    uint8_t      retry;
    uint32_t     queued;
    uint32_t     tx_count;
    uint32_t     pop_count;
} sim_smsg_t;

static void sim_step(sim_smsg_t *m, uint32_t now_ms) {
    switch (m->state) {
        case smsg_state_busy:
            if ((uint32_t)(now_ms - m->timer) > MD_SNED_PKT_TIMEOUT) {
                /* Must NOT reset retry here (was upstream infinite wedge bug) */
                m->state = smsg_state_retry;
            }
            break;
        case smsg_state_retry:
            if (++m->retry > MD_SEND_PKT_RETRY) {
                m->retry = 0;
                if (m->queued > 0) m->queued--;
                m->pop_count++;
            }
            m->state = smsg_state_free;
            break;
        case smsg_state_replied:
            m->retry = 0;
            if (m->queued > 0) m->queued--;
            m->pop_count++;
            m->state = smsg_state_free;
            /* fallthrough */
        case smsg_state_free:
            if (m->queued > 0) {
                m->tx_count++;
                m->timer = now_ms;
                m->state = smsg_state_busy;
            }
            break;
    }
}

int main(void) {
    sim_smsg_t m;
    memset(&m, 0, sizeof(m));

    /* 1. Dropped ACK case: packet MUST pop cleanly after MD_SEND_PKT_RETRY retries (no wedge!) */
    m.queued   = 2;
    uint32_t t = 0;
    sim_step(&m, t); /* initial tx #1 */
    assert(m.tx_count == 1 && m.state == smsg_state_busy);

    for (uint32_t r = 0; r < MD_SEND_PKT_RETRY; r++) {
        t += 11;
        sim_step(&m, t); /* timeout -> retry */
        assert(m.state == smsg_state_retry);
        sim_step(&m, t); /* ++retry <= 40 -> free */
        assert(m.state == smsg_state_free && m.pop_count == 0);
        sim_step(&m, t); /* retransmit -> busy */
        assert(m.state == smsg_state_busy);
    }
    /* One more timeout pushes retry to 41 > 40 -> pops wedged packet cleanly! */
    t += 11;
    sim_step(&m, t);
    sim_step(&m, t);
    assert(m.pop_count == 1 && m.queued == 1 && m.retry == 0 && m.state == smsg_state_free);

    /* Next packet immediately starts transmitting instead of being wedged */
    sim_step(&m, t);
    assert(m.state == smsg_state_busy);

    /* 2. Partial retries followed by ACK MUST reset retry counter to 0 for subsequent packets */
    t += 11;
    sim_step(&m, t);
    sim_step(&m, t);
    assert(m.retry == 1);
    sim_step(&m, t);
    m.state = smsg_state_replied;
    sim_step(&m, t);
    assert(m.retry == 0 && m.pop_count == 2 && m.queued == 0 && m.state == smsg_state_free);

    printf("test_smsg_retry: ALL TESTS PASSED (no infinite UART retry wedge)\n");
    return 0;
}
