// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * KANAGAWA_TACTICAL custom RGB Matrix shader for Dark Project ALU81A Terra Nova (V1 / WB32).
 * Matched to verified 6x15 ANSI matrix (Esc=(0,0), Enter=(3,12), Z-V=(4,1..4), Space=(5,3)).
 * Uses 360 bytes of SRAM (two 6x15 int16_t heightfields) and zero floating-point math.
 */

RGB_MATRIX_EFFECT(KANAGAWA_TACTICAL)

#ifdef RGB_MATRIX_CUSTOM_EFFECT_IMPLS

#include "quantum.h"
#include "tn_state.h"

#define WAVE_ROWS    6
#define WAVE_COLS    15
#define WAVE_STEP_MS 16 /* ~60 FPS physics tick */

/* Double-buffered Q8.8 fixed-point wave heightfields (360 bytes SRAM) */
static int16_t  wave_buf[2][WAVE_ROWS][WAVE_COLS];
static uint8_t  wave_cur    = 0;
static uint32_t wave_timer  = 0;
static uint8_t  drift_phase = 0;

/* Called from process_record_user() on keydown in Normal Mode */
void kanagawa_inject_ripple(uint8_t row, uint8_t col) {
    if (row >= WAVE_ROWS || col >= WAVE_COLS) {
        return;
    }

    wave_buf[wave_cur][row][col] = -1400;
    if (row > 0)             wave_buf[wave_cur][row - 1][col] -= 450;
    if (row < WAVE_ROWS - 1) wave_buf[wave_cur][row + 1][col] -= 450;
    if (col > 0)             wave_buf[wave_cur][row][col - 1] -= 450;
    if (col < WAVE_COLS - 1) wave_buf[wave_cur][row][col + 1] -= 450;
}

static inline uint8_t tn_lerp_u8(uint8_t a, uint8_t b, uint8_t t) {
    return (uint8_t)(a + (((int16_t)(b - a) * t) >> 8));
}

/* Map Q8.8 wave height (-1024..+1024) to Great Wave palette:
 * Trough: Prussian Indigo (10, 34, 70) -> Mid: Pelagic Teal (42, 123, 136) -> Crest: Foam White (232, 244, 248) */
static inline void height_to_kanagawa_rgb(int16_t h, uint8_t scale, uint8_t *r, uint8_t *g, uint8_t *b) {
    if (h < -1024) h = -1024;
    if (h >  1024) h =  1024;

    uint8_t out_r, out_g, out_b;
    if (h < 0) {
        uint8_t t = (uint8_t)(((h + 1024) * 255) >> 10);
        out_r     = tn_lerp_u8(10, 42, t);
        out_g     = tn_lerp_u8(34, 123, t);
        out_b     = tn_lerp_u8(70, 136, t);
    } else {
        uint8_t t = (uint8_t)((h * 255) >> 10);
        out_r     = tn_lerp_u8(42, 232, t);
        out_g     = tn_lerp_u8(123, 244, t);
        out_b     = tn_lerp_u8(136, 248, t);
    }

    *r = (uint8_t)(((uint16_t)out_r * scale) >> 8);
    *g = (uint8_t)(((uint16_t)out_g * scale) >> 8);
    *b = (uint8_t)(((uint16_t)out_b * scale) >> 8);
}

/* Advance discrete 2D Verlet wave equation once every 16 ms */
static void step_water_physics(void) {
    if (timer_elapsed32(wave_timer) < WAVE_STEP_MS) {
        return;
    }
    wave_timer = timer_read32();
    drift_phase += 2;

    uint8_t prev = wave_cur ^ 1U;

    for (uint8_t r = 0; r < WAVE_ROWS; r++) {
        for (uint8_t c = 0; c < WAVE_COLS; c++) {
            int16_t n_up = (r > 0)             ? wave_buf[wave_cur][r - 1][c] : wave_buf[wave_cur][r][c];
            int16_t n_dn = (r < WAVE_ROWS - 1) ? wave_buf[wave_cur][r + 1][c] : wave_buf[wave_cur][r][c];
            int16_t n_lt = (c > 0)             ? wave_buf[wave_cur][r][c - 1] : wave_buf[wave_cur][r][c];
            int16_t n_rt = (c < WAVE_COLS - 1) ? wave_buf[wave_cur][r][c + 1] : wave_buf[wave_cur][r][c];

            int32_t next = ((int32_t)(n_up + n_dn + n_lt + n_rt) >> 1) - wave_buf[prev][r][c];
            next -= (next >> 5); /* Viscous damping (31/32) */

            if (c == 0) {
                int16_t swell = (int16_t)sin8((uint8_t)(drift_phase + (r * 28U))) - 128;
                next += (swell >> 2);
            }

            if (next >  2048) next =  2048;
            if (next < -2048) next = -2048;
            wave_buf[prev][r][c] = (int16_t)next;
        }
    }
    wave_cur = prev;
}

/* Static CS2 Tactical color map matched to verified Terra Nova ANSI 6x15 coordinates */
static inline void get_cs_tactical_color(uint8_t row, uint8_t col, uint8_t scale, uint8_t *r, uint8_t *g, uint8_t *b) {
    uint8_t cr = 0, cg = 5, cb = 14; /* Near-black deep navy base (zero monitor glare) */

    if (row == 0) {
        if (col == 0) {
            cr = 212; cg = 163; cb = 89; /* Esc: Warm Boat Ochre */
        } else if (col >= 1 && col <= 12 && vis_c4_leds_lit > 0) {
            if (col <= vis_c4_leds_lit) {
                if (vis_c4_leds_lit <= 3) {
                    cr = 255; cg = 30; cb = 30; /* <10s No-kit danger red */
                } else {
                    cr = 230; cg = 145; cb = 56; /* Planted warm amber */
                }
            }
        }
    } else if (row == 1) {
        if (col >= 1 && col <= 3) { /* 1, 2, 3 (Primary, Pistol, Knife) */
            bool active = (vis_active_slot == col);
            cr = active ? 232 : 42;
            cg = active ? 244 : 123;
            cb = active ? 248 : 136;
        } else if (col == 4) { /* 4 (Cycle Grenades) */
            cr = 200; cg = 235; cb = 255;
        } else if (col == 5) { /* 5 (C4 Bomb) */
            cr = 230; cg = 145; cb = 56;
        }
    } else if (row == 2) {
        if (col == 0) {
            cr = 30; cg = 80; cb = 100; /* Tab (Scoreboard) */
        } else if (col == 2) {
            cr = 215; cg = 238; cb = 242; /* W (Forward): Seafoam White */
        } else if (col == 1 || col == 3) {
            cr = 180; cg = 230; cb = 255; /* Q / E */
        } else if (col == 4) {
            cr = 190; cg = 45; cb = 45; /* R (Reload): Muted Crimson */
        }
    } else if (row == 3) {
        if (col == 2) {
            cr = 215; cg = 238; cb = 242; /* S (Back) */
        } else if (col == 1) { /* A (Strafe Left) with live SOCD overlap indicator */
            if (vis_key_a_held && vis_key_d_held) {
                if (vis_last_strafe == 1) { cr = 0;  cg = 229; cb = 255; }
                else                      { cr = 10; cg = 35;  cb = 70;  }
            } else {
                cr = 215; cg = 238; cb = 242;
            }
        } else if (col == 3) { /* D (Strafe Right) with live SOCD overlap indicator */
            if (vis_key_a_held && vis_key_d_held) {
                if (vis_last_strafe == 2) { cr = 0;  cg = 229; cb = 255; }
                else                      { cr = 10; cg = 35;  cb = 70;  }
            } else {
                cr = 215; cg = 238; cb = 242;
            }
        } else if (col == 4) {
            cr = 180; cg = 230; cb = 255; /* F (Inspect / Flash) */
        } else if (col == 5) {
            cr = 212; cg = 163; cb = 89; /* G (Drop Weapon) */
        }
    } else if (row == 4) {
        if (col == 0) {
            cr = 215; cg = 238; cb = 242; /* LShift (Walk) */
        } else if (col >= 1 && col <= 4) {
            cr = 160; cg = 220; cb = 245; /* ANSI Z, X, C, V (Utility / Voice) */
        } else if (col == 5) {
            cr = 230; cg = 145; cb = 56; /* B (Buy Menu) */
        }
    } else if (row == 5) {
        if (col == 0 || col == 3) {
            cr = 215; cg = 238; cb = 242; /* LCtrl (Crouch) + Spacebar (LED 0 @ col 3) */
        } else if (col == 1) {
            cr = 0; cg = 0; cb = 0; /* LWin hard-blacked out to show GUI lock */
        }
    }

    *r = (uint8_t)(((uint16_t)cr * scale) >> 8);
    *g = (uint8_t)(((uint16_t)cg * scale) >> 8);
    *b = (uint8_t)(((uint16_t)cb * scale) >> 8);
}

static bool KANAGAWA_TACTICAL(effect_params_t *params) {
    RGB_MATRIX_USE_LIMITS(led_min, led_max);

    uint8_t brightness     = rgb_matrix_config.hsv.v;
    bool    show_tactical  = (vis_hw_game_mode && vis_ghub_game_active);
    bool    show_game_idle = (vis_hw_game_mode && !vis_ghub_game_active);

    if (led_min == 0 && !show_tactical && !show_game_idle) {
        step_water_physics();
    }

    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        for (uint8_t c = 0; c < MATRIX_COLS; c++) {
            uint8_t led_idx = g_led_config.matrix_co[r][c];
            if (led_idx == NO_LED || led_idx < led_min || led_idx >= led_max) {
                continue;
            }

            uint8_t out_r = 0, out_g = 0, out_b = 0;

            if (show_tactical) {
                /* MODE A: Hardware Switch ON + CS2 Active -> Zero-flicker Tactical Map */
                get_cs_tactical_color(r, c, brightness, &out_r, &out_g, &out_b);
            } else if (show_game_idle) {
                /* MODE B: Hardware Switch ON + Desktop/Alt-Tab -> Calm Static Indigo Idle */
                if (r == 0 && c == 0) {
                    out_r = (uint8_t)(((uint16_t)212 * brightness) >> 8);
                    out_g = (uint8_t)(((uint16_t)163 * brightness) >> 8);
                    out_b = (uint8_t)(((uint16_t)89  * brightness) >> 8);
                } else {
                    out_r = (uint8_t)(((uint16_t)12 * brightness) >> 8);
                    out_g = (uint8_t)(((uint16_t)38 * brightness) >> 8);
                    out_b = (uint8_t)(((uint16_t)76 * brightness) >> 8);
                }
            } else {
                /* MODE C: Normal Mode -> Live 60 FPS Kanagawa 2D Water Solver */
                if ((r == 0 && c == 0) || (r == 3 && c == 12)) {
                    /* Novelty Esc (0,0) + ANSI Enter (3,12) Boat Ochre anchors */
                    out_r = (uint8_t)(((uint16_t)212 * brightness) >> 8);
                    out_g = (uint8_t)(((uint16_t)163 * brightness) >> 8);
                    out_b = (uint8_t)(((uint16_t)89  * brightness) >> 8);
                } else {
                    uint8_t wr = (r < WAVE_ROWS) ? r : (WAVE_ROWS - 1);
                    uint8_t wc = (c < WAVE_COLS) ? c : (WAVE_COLS - 1);
                    height_to_kanagawa_rgb(wave_buf[wave_cur][wr][wc], brightness, &out_r, &out_g, &out_b);
                }
            }

            rgb_matrix_set_color(led_idx, out_r, out_g, out_b);
        }
    }

    return rgb_matrix_check_finished_leds(led_max);
}

#endif /* RGB_MATRIX_CUSTOM_EFFECT_IMPLS */
