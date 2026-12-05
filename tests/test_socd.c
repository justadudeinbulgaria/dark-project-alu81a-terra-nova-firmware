/* Host unit tests for SOCD cleaner and GUI-lock state machine */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "socd.h"

#define TEST_KC_A    0x04
#define TEST_KC_D    0x07
#define TEST_KC_W    0x1A
#define TEST_KC_S    0x16
#define TEST_KC_LGUI 0xE3
#define TEST_KC_RGUI 0xE7
#define TEST_KC_SPC  0x2C

typedef struct {
    uint16_t keycode;
    bool     pressed;
} emit_event_t;

static emit_event_t g_events[32];
static size_t       g_event_count = 0;

static void reset_events(void) {
    memset(g_events, 0, sizeof(g_events));
    g_event_count = 0;
}

static void record_emit(uint16_t keycode, bool pressed) {
    assert(g_event_count < (sizeof(g_events) / sizeof(g_events[0])));
    g_events[g_event_count].keycode = keycode;
    g_events[g_event_count].pressed = pressed;
    g_event_count++;
}

static void test_ad_last_input_priority(void) {
    socd_state_t s;
    socd_init(&s);
    socd_set_enabled(&s, true, false, record_emit);
    reset_events();

    /* Press A -> emits A down */
    assert(socd_process_key(&s, TEST_KC_A, true, record_emit) == false);
    assert(g_event_count == 1);
    assert(g_events[0].keycode == TEST_KC_A && g_events[0].pressed == true);
    assert(s.a_held == true && s.d_held == false && s.active_ad == SOCD_DIR_NEG);

    /* Press D while holding A -> emits A up, D down */
    reset_events();
    assert(socd_process_key(&s, TEST_KC_D, true, record_emit) == false);
    assert(g_event_count == 2);
    assert(g_events[0].keycode == TEST_KC_A && g_events[0].pressed == false);
    assert(g_events[1].keycode == TEST_KC_D && g_events[1].pressed == true);
    assert(s.a_held == true && s.d_held == true && s.active_ad == SOCD_DIR_POS);

    /* Release D while still holding A -> emits D up, A down */
    reset_events();
    assert(socd_process_key(&s, TEST_KC_D, false, record_emit) == false);
    assert(g_event_count == 2);
    assert(g_events[0].keycode == TEST_KC_D && g_events[0].pressed == false);
    assert(g_events[1].keycode == TEST_KC_A && g_events[1].pressed == true);
    assert(s.a_held == true && s.d_held == false && s.active_ad == SOCD_DIR_NEG);

    /* Release A -> emits A up */
    reset_events();
    assert(socd_process_key(&s, TEST_KC_A, false, record_emit) == false);
    assert(g_event_count == 1);
    assert(g_events[0].keycode == TEST_KC_A && g_events[0].pressed == false);
    assert(s.a_held == false && s.d_held == false && s.active_ad == SOCD_DIR_NONE);
}

static void test_ws_optional_axis(void) {
    socd_state_t s;
    socd_init(&s);
    socd_set_enabled(&s, true, false, record_emit);
    reset_events();

    /* W/S pass through untouched when ws_en == false */
    assert(socd_process_key(&s, TEST_KC_W, true, record_emit) == true);
    assert(socd_process_key(&s, TEST_KC_S, true, record_emit) == true);
    assert(socd_process_key(&s, TEST_KC_W, false, record_emit) == true);
    assert(socd_process_key(&s, TEST_KC_S, false, record_emit) == true);
    assert(g_event_count == 0);

    /* Enable W+S SOCD */
    socd_set_enabled(&s, true, true, record_emit);
    reset_events();
    assert(socd_process_key(&s, TEST_KC_W, true, record_emit) == false);
    assert(socd_process_key(&s, TEST_KC_S, true, record_emit) == false);
    assert(g_event_count == 3);
    assert(g_events[0].keycode == TEST_KC_W && g_events[0].pressed == true);
    assert(g_events[1].keycode == TEST_KC_W && g_events[1].pressed == false);
    assert(g_events[2].keycode == TEST_KC_S && g_events[2].pressed == true);

    /* Release S while W held -> re-emits W */
    reset_events();
    assert(socd_process_key(&s, TEST_KC_S, false, record_emit) == false);
    assert(g_event_count == 2);
    assert(g_events[0].keycode == TEST_KC_S && g_events[0].pressed == false);
    assert(g_events[1].keycode == TEST_KC_W && g_events[1].pressed == true);
}

static void test_disable_while_keys_held_releases_cleanly(void) {
    /* Review Focus #1: Hold A then D, then disable SOCD -> zero stuck keys */
    socd_state_t s;
    socd_init(&s);
    socd_set_enabled(&s, true, true, record_emit);
    reset_events();

    socd_process_key(&s, TEST_KC_A, true, record_emit);
    socd_process_key(&s, TEST_KC_D, true, record_emit);
    socd_process_key(&s, TEST_KC_W, true, record_emit);
    reset_events();

    /* Disable both axes while A+D+W are physically held */
    socd_set_enabled(&s, false, false, record_emit);
    assert(g_event_count == 2);
    assert(g_events[0].keycode == TEST_KC_D && g_events[0].pressed == false);
    assert(g_events[1].keycode == TEST_KC_W && g_events[1].pressed == false);
    assert(s.a_held == false && s.d_held == false && s.active_ad == SOCD_DIR_NONE);
    assert(s.w_held == false && s.s_held == false && s.active_ws == SOCD_DIR_NONE);

    /* Subsequent physical keyups pass through normally without emitting duplicates */
    reset_events();
    assert(socd_process_key(&s, TEST_KC_D, false, record_emit) == true);
    assert(socd_process_key(&s, TEST_KC_A, false, record_emit) == true);
    assert(g_event_count == 0);
}

static void test_gui_lock_allows_held_release_through(void) {
    /* Review Focus #2: Hold LGUI before lock -> release MUST pass through */
    gui_lock_state_t g;
    gui_lock_init(&g);

    assert(gui_lock_process(&g, TEST_KC_LGUI, true) == true);
    gui_lock_set(&g, true);

    /* Release of already-held LGUI MUST pass through */
    assert(gui_lock_process(&g, TEST_KC_LGUI, false) == true);

    /* Subsequent LGUI presses while locked MUST be dropped */
    assert(gui_lock_process(&g, TEST_KC_LGUI, true) == false);
    assert(gui_lock_process(&g, TEST_KC_LGUI, false) == false);

    /* RGUI also blocked while locked, non-GUI unaffected */
    assert(gui_lock_process(&g, TEST_KC_RGUI, true) == false);
    assert(gui_lock_process(&g, TEST_KC_SPC, true) == true);

    /* Unlock restores normal GUI behavior */
    gui_lock_set(&g, false);
    assert(gui_lock_process(&g, TEST_KC_LGUI, true) == true);
    assert(gui_lock_process(&g, TEST_KC_LGUI, false) == true);
}

static void test_preheld_keys_before_socd_enable_never_stick(void) {
    /* Critical review finding #1: A held BEFORE enabling SOCD must release cleanly */
    socd_state_t s;
    socd_init(&s);
    reset_events();

    /* Hold A while SOCD is disabled -> passes through to QMK */
    assert(socd_process_key(&s, TEST_KC_A, true, record_emit) == true);
    assert(g_event_count == 0);

    /* Enable SOCD while A is physically held */
    socd_set_enabled(&s, true, false, record_emit);
    assert(g_event_count == 0);
    assert(s.a_held == true && s.active_ad == SOCD_DIR_NEG);

    /* Pressing D now must suppress pre-held A and emit D */
    reset_events();
    assert(socd_process_key(&s, TEST_KC_D, true, record_emit) == false);
    assert(g_event_count == 2);
    assert(g_events[0].keycode == TEST_KC_A && g_events[0].pressed == false);
    assert(g_events[1].keycode == TEST_KC_D && g_events[1].pressed == true);

    /* Releasing D re-emits A, releasing A emits A up */
    reset_events();
    assert(socd_process_key(&s, TEST_KC_D, false, record_emit) == false);
    assert(socd_process_key(&s, TEST_KC_A, false, record_emit) == false);
    assert(g_event_count == 3);
    assert(g_events[2].keycode == TEST_KC_A && g_events[2].pressed == false);

    /* Case 2: Both A and D held BEFORE enabling SOCD -> enabling reconciles to last-pressed */
    socd_set_enabled(&s, false, false, record_emit);
    reset_events();
    assert(socd_process_key(&s, TEST_KC_A, true, record_emit) == true);
    assert(socd_process_key(&s, TEST_KC_D, true, record_emit) == true);
    socd_set_enabled(&s, true, false, record_emit);
    assert(g_event_count == 1);
    assert(g_events[0].keycode == TEST_KC_A && g_events[0].pressed == false);
    assert(s.active_ad == SOCD_DIR_POS);

    /* Releasing D restores A, releasing A releases A cleanly */
    reset_events();
    assert(socd_process_key(&s, TEST_KC_D, false, record_emit) == false);
    assert(socd_process_key(&s, TEST_KC_A, false, record_emit) == false);
    assert(g_event_count == 3);
    assert(g_events[0].keycode == TEST_KC_D && g_events[0].pressed == false);
    assert(g_events[1].keycode == TEST_KC_A && g_events[1].pressed == true);
    assert(g_events[2].keycode == TEST_KC_A && g_events[2].pressed == false);
}

static void test_ad_neutral_valve_legal_mode(void) {
    socd_state_t s;
    socd_init(&s);
    socd_set_modes(&s, SOCD_MODE_NEUTRAL, SOCD_MODE_OFF, record_emit);
    reset_events();

    /* Press A -> emits A down */
    assert(socd_process_key(&s, TEST_KC_A, true, record_emit) == false);
    assert(g_event_count == 1 && g_events[0].keycode == TEST_KC_A && g_events[0].pressed == true);

    /* Press D while holding A -> NEUTRAL: releases A and emits NEITHER (Valve/CS2-legal!) */
    reset_events();
    assert(socd_process_key(&s, TEST_KC_D, true, record_emit) == false);
    assert(g_event_count == 1 && g_events[0].keycode == TEST_KC_A && g_events[0].pressed == false);
    assert(s.a_held && s.d_held && s.active_ad == SOCD_DIR_NONE);

    /* Release D while still holding A -> restores A */
    reset_events();
    assert(socd_process_key(&s, TEST_KC_D, false, record_emit) == false);
    assert(g_event_count == 1 && g_events[0].keycode == TEST_KC_A && g_events[0].pressed == true);
    assert(s.a_held && !s.d_held && s.active_ad == SOCD_DIR_NEG);

    /* Release A -> releases A */
    reset_events();
    assert(socd_process_key(&s, TEST_KC_A, false, record_emit) == false);
    assert(g_event_count == 1 && g_events[0].keycode == TEST_KC_A && g_events[0].pressed == false);

    /* Pre-held A+D before enabling NEUTRAL releases BOTH keys cleanly */
    socd_set_modes(&s, SOCD_MODE_OFF, SOCD_MODE_OFF, record_emit);
    reset_events();
    assert(socd_process_key(&s, TEST_KC_A, true, record_emit) == true);
    assert(socd_process_key(&s, TEST_KC_D, true, record_emit) == true);
    socd_set_modes(&s, SOCD_MODE_NEUTRAL, SOCD_MODE_OFF, record_emit);
    assert(g_event_count == 2);
    assert(s.active_ad == SOCD_DIR_NONE);
}

int main(void) {
    test_ad_last_input_priority();
    test_ws_optional_axis();
    test_disable_while_keys_held_releases_cleanly();
    test_gui_lock_allows_held_release_through();
    test_preheld_keys_before_socd_enable_never_stick();
    test_ad_neutral_valve_legal_mode();
    printf("ALL SOCD + GUI_LOCK TESTS PASSED\n");
    return 0;
}
