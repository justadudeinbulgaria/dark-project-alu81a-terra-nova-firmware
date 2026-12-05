// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Host unit tests for the unified CS2 Movement Trainer (Bhop + Strafe + CJ/Jumpbug).
 * Compile & run: clang -Wall -Wextra -Werror -std=c11 -I firmware/darkproject/terra_nova/keymaps/vial \
 *                tests/test_movement_trainer.c firmware/darkproject/terra_nova/keymaps/vial/movement_trainer.c -o /tmp/test_mt && /tmp/test_mt
 */

#include <assert.h>
#include <stdio.h>
#include "movement_trainer.h"

static void test_toggle_and_reset(void) {
    mt_state_t st;
    mt_init(&st);
    assert(!st.trainer_on);

    /* Home in Normal Mode passes through and does not arm trainer */
    assert(mt_toggle(&st, false, true) == true);
    assert(!st.trainer_on);

    /* Home in Game Mode arms trainer on press and swallows press+release */
    assert(mt_toggle(&st, true, true) == false);
    assert(st.trainer_on);
    assert(mt_toggle(&st, true, false) == false);
    assert(st.trainer_on);

    /* Inject state, then toggle OFF clears airborne and grades */
    mt_on_space(&st, true, true, 1000);
    assert(st.bhop_airborne);
    assert(mt_toggle(&st, true, true) == false);
    assert(!st.trainer_on);
    assert(!st.bhop_airborne);
    assert(st.bhop_grade == MT_GRADE_IDLE);
    assert(st.strafe_grade == MT_GRADE_IDLE);
    assert(st.cj_grade == MT_GRADE_IDLE);
}

static void test_strafe_sync_and_overlap(void) {
    mt_state_t st;
    mt_init(&st);
    mt_toggle(&st, true, true);

    /* Initial press of A with no prior D release must NOT produce a bogus grade */
    mt_on_a(&st, true, true, 10);
    assert(st.strafe_grade == MT_GRADE_IDLE);

    /* Release A at t=100, press D at t=110 -> 10 ms gap => PERF (1) */
    mt_on_a(&st, true, false, 100);
    mt_on_d(&st, true, true, 110);
    assert(st.strafe_grade == MT_GRADE_PERF);
    assert(st.strafe_fb_ts == 110);

    /* Release D at t=200, press A at t=235 -> 35 ms gap => EARLY/GAP (2) */
    mt_on_d(&st, true, false, 200);
    mt_on_a(&st, true, true, 235);
    assert(st.strafe_grade == MT_GRADE_EARLY_GAP);
    assert(st.strafe_fb_ts == 235);

    /* Release A at t=300, press D at t=400 -> 100 ms (>55ms) => no new grade update */
    mt_on_a(&st, true, false, 300);
    mt_on_d(&st, true, true, 400);
    assert(st.strafe_fb_ts == 235);

    /* Overlap D -> A starting at t=500: <=4ms no overlap penalty yet, >4ms => LATE/OVERLAP (3) */
    mt_on_a(&st, true, true, 500);
    mt_tick(&st, true, 504);
    assert(st.strafe_grade != MT_GRADE_LATE_OVERLAP);
    mt_tick(&st, true, 505);
    assert(st.strafe_grade == MT_GRADE_LATE_OVERLAP);
    assert(st.strafe_fb_ts == 505);

    /* Releasing both stops overlap updates */
    mt_on_d(&st, true, false, 520);
    mt_on_a(&st, true, false, 525);
    mt_tick(&st, true, 600);
    assert(st.strafe_fb_ts == 505);
}

static void test_crouch_jump_and_jumpbug(void) {
    mt_state_t st;
    mt_init(&st);
    mt_toggle(&st, true, true);

    /* Crisp standing crouch-jump: Ctrl down at 1000, Space down at 1016 (16 ms in [4..28]) => PERF (1) */
    mt_on_ctrl(&st, true, 1000);
    mt_on_space(&st, true, true, 1016);
    assert(st.cj_grade == MT_GRADE_PERF);
    assert(st.cj_fb_ts == 1016);
    mt_on_space(&st, true, false, 1050);

    /* Mid-bhop landing with Ctrl still held (>400 ms after takeoff) => FAILED JUMPBUG (3) */
    mt_on_space(&st, true, true, 1790);
    assert(st.cj_grade == MT_GRADE_LATE_OVERLAP);
    assert(st.cj_fb_ts == 1790);
    mt_on_space(&st, true, false, 1810);

    /* Successful Jumpbug: release Ctrl at 2570, press Space at 2580 (10 ms in [1..16]) => JUMPBUG (5) */
    mt_on_ctrl(&st, false, 2570);
    mt_on_space(&st, true, true, 2580);
    assert(st.cj_grade == MT_GRADE_JUMPBUG);
    assert(st.cj_fb_ts == 2580);
    mt_on_space(&st, true, false, 2600);

    /* Too-early Ctrl release before Space: release Ctrl at 3300, press Space at 3330 (30 ms in (16..45]) => RED (3) */
    mt_on_ctrl(&st, true, 3000);
    mt_on_ctrl(&st, false, 3300);
    mt_on_space(&st, true, true, 3330);
    assert(st.cj_grade == MT_GRADE_LATE_OVERLAP);
    assert(st.cj_fb_ts == 3330);
    mt_on_space(&st, true, false, 3350);

    /* Timeout airborne chain, then test early pre-crouch CJ (>28ms <=120ms) => WARN (4) */
    mt_tick(&st, true, 5000);
    assert(!st.bhop_airborne);
    mt_on_ctrl(&st, true, 5100);
    mt_on_space(&st, true, true, 5160); /* 60 ms => WARN */
    assert(st.cj_grade == MT_GRADE_WARN);
    assert(st.cj_fb_ts == 5160);
}

static void test_bhop_rhythm_and_timeout(void) {
    mt_state_t st;
    mt_init(&st);
    mt_toggle(&st, true, true);

    /* Standing takeoff at 1000 */
    mt_on_space(&st, true, true, 1000);
    assert(st.bhop_airborne);
    assert(st.bhop_grade == MT_GRADE_IDLE);

    /* Perfect standing landing at 1734 (+0 ms) => PERF (1) */
    mt_on_space(&st, true, true, 1734);
    assert(st.bhop_grade == MT_GRADE_PERF);
    assert(st.bhop_fb_ts == 1734);

    /* Early standing landing at +700 ms (-34 ms) => EARLY (2) */
    mt_on_space(&st, true, true, 2434);
    assert(st.bhop_grade == MT_GRADE_EARLY_GAP);

    /* Late standing landing at +760 ms (+26 ms) => LATE (3) */
    mt_on_space(&st, true, true, 3194);
    assert(st.bhop_grade == MT_GRADE_LATE_OVERLAP);

    /* Crouched landing target = 789 ms: release Ctrl 10ms before landing (<=30ms still counts as crouch airtime) */
    mt_on_ctrl(&st, true, 3500);
    mt_on_ctrl(&st, false, 3973);
    mt_on_space(&st, true, true, 3983); /* dt = 789 ms => PERF (1) */
    assert(st.bhop_grade == MT_GRADE_PERF);

    /* Chain timeout > 1100 ms clears airborne */
    mt_tick(&st, true, 5083);
    assert(st.bhop_airborne);
    mt_tick(&st, true, 5084);
    assert(!st.bhop_airborne);
}

static void test_timer_wraparound_and_inactive_gating(void) {
    mt_state_t st;
    mt_init(&st);
    mt_toggle(&st, true, true);

    /* Wraparound across UINT32_MAX: takeoff at 0xFFFFFE00, landing 734 ms later at 0x000000DE */
    uint32_t t0 = 0xFFFFFE00UL;
    uint32_t t1 = (uint32_t)(t0 + 734UL);
    mt_on_space(&st, true, true, t0);
    mt_on_space(&st, true, true, t1);
    assert(st.bhop_grade == MT_GRADE_PERF);

    /* When trainer_live == false, physical keys are still tracked but no grades fire */
    mt_init(&st);
    mt_on_a(&st, false, true, 100);
    mt_on_a(&st, false, false, 150);
    mt_on_d(&st, false, true, 155);
    assert(st.strafe_grade == MT_GRADE_IDLE);
    assert(!st.key_a_held && st.key_d_held);
}

static void test_home_end_tactical_chord(void) {
    mt_state_t st;
    mt_init(&st);
    bool tactical_toggled = false;

    /* 1. Normal Mode: Home and End both pass through without triggering trainer or tactical */
    assert(mt_on_home(&st, false, true, &tactical_toggled) == true);
    assert(!tactical_toggled && !st.trainer_on);
    assert(mt_on_end(&st, false, true, &tactical_toggled) == true);
    assert(!tactical_toggled && !st.trainer_on);
    assert(mt_on_end(&st, false, false, &tactical_toggled) == true);
    assert(mt_on_home(&st, false, false, &tactical_toggled) == true);
    assert(!tactical_toggled && !st.trainer_on);

    /* 2. Game Mode solo Home tap: toggles trainer_on on release, swallows both, no tactical toggle */
    assert(mt_on_home(&st, true, true, &tactical_toggled) == false);
    assert(!st.trainer_on && !tactical_toggled);
    assert(mt_on_home(&st, true, false, &tactical_toggled) == false);
    assert(st.trainer_on && !tactical_toggled);

    /* 3. Game Mode Home + End chord (Home first, End second): toggles tactical, swallows BOTH, does NOT flip trainer_on */
    assert(mt_on_home(&st, true, true, &tactical_toggled) == false);
    assert(!tactical_toggled);
    assert(mt_on_end(&st, true, true, &tactical_toggled) == false);
    assert(tactical_toggled);
    assert(st.trainer_on); /* Unchanged! */
    tactical_toggled = false;
    assert(mt_on_end(&st, true, false, &tactical_toggled) == false);
    assert(mt_on_home(&st, true, false, &tactical_toggled) == false);
    assert(!tactical_toggled && st.trainer_on); /* Still unchanged! */

    /* 4. Game Mode Home + End chord releasing Home BEFORE End: still swallows End release cleanly */
    assert(mt_on_home(&st, true, true, &tactical_toggled) == false);
    assert(mt_on_end(&st, true, true, &tactical_toggled) == false);
    assert(tactical_toggled);
    tactical_toggled = false;
    assert(mt_on_home(&st, true, false, &tactical_toggled) == false);
    assert(mt_on_end(&st, true, false, &tactical_toggled) == false);
    assert(!tactical_toggled && st.trainer_on);

    /* 5. Game Mode End first, then Home: End passes down & up (never sticks!), chord still fires tactical */
    assert(mt_on_end(&st, true, true, &tactical_toggled) == true);
    assert(!tactical_toggled);
    assert(mt_on_home(&st, true, true, &tactical_toggled) == false);
    assert(tactical_toggled);
    tactical_toggled = false;
    assert(mt_on_home(&st, true, false, &tactical_toggled) == false);
    assert(mt_on_end(&st, true, false, &tactical_toggled) == true); /* Clean release! */
    assert(!tactical_toggled && st.trainer_on);

    /* 6. Solo End in Game Mode passes through normally */
    assert(mt_on_end(&st, true, true, &tactical_toggled) == true);
    assert(mt_on_end(&st, true, false, &tactical_toggled) == true);
    assert(!tactical_toggled);
}

static void test_bhop_streak_and_grade_expiry(void) {
    mt_state_t st;
    mt_init(&st);
    mt_toggle(&st, true, true);

    /* Chain 3 consecutive perfect standing bhops -> streak climbs 1, 2, 3 */
    mt_on_space(&st, true, true, 1000);
    assert(st.bhop_streak == 0);
    mt_on_space(&st, true, true, 1734); /* +734 ms -> PERF */
    assert(st.bhop_grade == MT_GRADE_PERF && st.bhop_streak == 1);
    mt_on_space(&st, true, true, 2470); /* +736 ms -> PERF */
    assert(st.bhop_grade == MT_GRADE_PERF && st.bhop_streak == 2);
    mt_on_space(&st, true, true, 3200); /* +730 ms -> PERF */
    assert(st.bhop_grade == MT_GRADE_PERF && st.bhop_streak == 3);

    /* Early miss resets streak to 0 */
    mt_on_space(&st, true, true, 3850); /* +650 ms -> EARLY */
    assert(st.bhop_grade == MT_GRADE_EARLY_GAP && st.bhop_streak == 0);

    /* Trigger strafe & CJ grades too, then verify mt_tick expires stale grades after 500 ms */
    mt_on_a(&st, true, false, 3900);
    mt_on_d(&st, true, true, 3908);
    assert(st.strafe_grade == MT_GRADE_PERF);
    mt_on_ctrl(&st, true, 3920);
    mt_on_space(&st, true, true, 3935);
    assert(st.cj_grade == MT_GRADE_PERF);

    /* Release Ctrl, then verify chain timeout also clears bhop_streak */
    mt_on_ctrl(&st, false, 4000);
    mt_tick(&st, true, 4450);
    assert(st.bhop_grade == MT_GRADE_IDLE);
    assert(st.strafe_grade == MT_GRADE_IDLE);
    assert(st.cj_grade == MT_GRADE_IDLE);

    mt_on_space(&st, true, true, 5000);
    mt_on_space(&st, true, true, 5734);
    assert(st.bhop_streak == 1);
    mt_tick(&st, true, 6900);
    assert(!st.bhop_airborne && st.bhop_streak == 0);
}

static void test_session_telemetry_counters(void) {
    mt_state_t st;
    mt_init(&st);
    mt_toggle(&st, true, true);

    /* 1 PERF strafe (gap=10 ms), 1 WIDE strafe (gap=30 ms), 1 overlap (>4 ms) */
    mt_on_a(&st, true, true, 100);
    mt_on_a(&st, true, false, 150);
    mt_on_d(&st, true, true, 160);  /* gap 10ms -> PERF */
    mt_on_d(&st, true, false, 200);
    mt_on_a(&st, true, true, 230);  /* gap 30ms -> WIDE */
    mt_on_d(&st, true, true, 260);  /* overlap start */
    mt_tick(&st, true, 266);        /* >4ms -> 1 overlap counted ONCE per overlap event! */
    mt_tick(&st, true, 280);        /* still same overlap -> must NOT double-count! */
    mt_on_a(&st, true, false, 290);
    mt_on_d(&st, true, false, 300);

    assert(st.stats.strafe_total == 3);
    assert(st.stats.strafe_perf == 1);
    assert(st.stats.strafe_overlaps == 1);
    assert(st.stats.strafe_gap_sum_ms == 40);

    /* 2 PERF bhops + 1 miss -> best_streak == 2 */
    mt_on_space(&st, true, true, 1000);
    mt_on_space(&st, true, true, 1734);
    mt_on_space(&st, true, true, 2468);
    mt_on_space(&st, true, true, 3100);
    assert(st.stats.bhop_attempts == 3);
    assert(st.stats.bhop_perf == 2);
    assert(st.stats.bhop_best_streak == 2);

    /* 1 crisp CJ + 1 Jumpbug hit */
    mt_tick(&st, true, 5000);
    mt_on_ctrl(&st, true, 5100);
    mt_on_space(&st, true, true, 5112); /* 12 ms -> CJ PERF */
    mt_on_ctrl(&st, false, 5880);
    mt_on_space(&st, true, true, 5890); /* 10 ms -> JB HIT */
    assert(st.stats.cj_attempts == 1 && st.stats.cj_perf == 1);
    assert(st.stats.jb_attempts == 1 && st.stats.jb_hits == 1);

    /* Reset session stats clears all counters cleanly */
    mt_reset_stats(&st);
    assert(st.stats.strafe_total == 0 && st.stats.bhop_best_streak == 0 && st.stats.jb_hits == 0);
}

static void test_strict_mode_windows(void) {
    mt_state_t st;
    mt_init(&st);
    mt_toggle(&st, true, true);
    st.strict_mode = true;

    /* 11 ms gap is PERF in normal (<=14ms) but WIDE in strict (<=8ms) */
    mt_on_a(&st, true, true, 100);
    mt_on_a(&st, true, false, 150);
    mt_on_d(&st, true, true, 161);
    assert(st.strafe_grade == MT_GRADE_EARLY_GAP);

    /* 7 ms gap is PERF in strict mode */
    mt_on_d(&st, true, false, 200);
    mt_on_a(&st, true, true, 207);
    assert(st.strafe_grade == MT_GRADE_PERF);

    /* +10 ms bhop error is PERF in normal (<=12ms) but LATE in strict (<=8ms) */
    mt_on_space(&st, true, true, 1000);
    mt_on_space(&st, true, true, 1744);
    assert(st.bhop_grade == MT_GRADE_LATE_OVERLAP);

    /* +6 ms bhop error is PERF in strict mode */
    mt_on_space(&st, true, true, 2484);
    assert(st.bhop_grade == MT_GRADE_PERF);
}

int main(void) {
    test_toggle_and_reset();
    test_strafe_sync_and_overlap();
    test_crouch_jump_and_jumpbug();
    test_bhop_rhythm_and_timeout();
    test_timer_wraparound_and_inactive_gating();
    test_home_end_tactical_chord();
    test_bhop_streak_and_grade_expiry();
    test_session_telemetry_counters();
    test_strict_mode_windows();
    printf("test_movement_trainer: ALL TESTS PASSED\n");
    return 0;
}
