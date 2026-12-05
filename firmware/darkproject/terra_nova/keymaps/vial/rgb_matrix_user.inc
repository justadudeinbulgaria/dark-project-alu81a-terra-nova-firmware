// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * KANAGAWA_TACTICAL custom RGB Matrix shader for Dark Project ALU81A Terra Nova (V1 / WB32).
 * Matched to verified 6x15 ANSI matrix:
 *   Esc=(0,0), F1..F12=(0,1..12), Home=(1,14), End=(2,14), Enter=(3,12),
 *   PgUp=(3,13), Z..V=(4,1..4), PgDn=(4,13), LCtrl=(5,0), LWin=(5,1), Space=(5,3).
 *
 * Uses a 2x sub-grid (12x30 = 360 cells, 1,440 bytes SRAM double-buffered Q8.8)
 * with physical LED (x,y) bilinear sampling and dual-harmonic ocean swells,
 * zero floating-point math, and zero EEPROM wear.
 */

RGB_MATRIX_EFFECT(KANAGAWA_TACTICAL)

#ifdef RGB_MATRIX_CUSTOM_EFFECT_IMPLS

#include "quantum.h"
#include "tn_state.h"

#define WAVE_SUB_ROWS 12
#define WAVE_SUB_COLS 30
#define WAVE_STEP_MS  16 /* ~60 FPS physics tick */

/* Double-buffered 12x30 Q8.8 fixed-point wave heightfields (1,440 bytes SRAM) */
static int16_t  wave_buf[2][WAVE_SUB_ROWS][WAVE_SUB_COLS];
static uint8_t  wave_cur    = 0;
static uint32_t wave_timer  = 0;
static uint8_t  drift_phase = 0;
static uint8_t  cross_phase = 0;

static inline void wave_add_clamped(uint8_t buf, int8_t r, int8_t c, int16_t delta) {
    if (r < 0 || r >= WAVE_SUB_ROWS || c < 0 || c >= WAVE_SUB_COLS) {
        return;
    }
    int32_t v = (int32_t)wave_buf[buf][r][c] + delta;
    if (v >  2200) v =  2200;
    if (v < -2200) v = -2200;
    wave_buf[buf][r][c] = (int16_t)v;
}

/* Called from process_record_user() on keydown in Normal Mode */
void kanagawa_inject_ripple(uint8_t row, uint8_t col) {
    if (row >= MATRIX_ROWS || col >= MATRIX_COLS) {
        return;
    }

    uint8_t sr, sc;
    uint8_t led_idx = g_led_config.matrix_co[row][col];
    if (led_idx != NO_LED && led_idx < RGB_MATRIX_LED_COUNT) {
        uint8_t px = g_led_config.point[led_idx].x;
        uint8_t py = g_led_config.point[led_idx].y;
        if (px > 150U) px = 150U;
        if (py > 50U)  py = 50U;
        sr = (uint8_t)(((uint16_t)py * (WAVE_SUB_ROWS - 1U) + 25U) / 50U);
        sc = (uint8_t)(((uint16_t)px * (WAVE_SUB_COLS - 1U) + 75U) / 150U);
    } else {
        sr = (uint8_t)(row * 2U + 1U);
        sc = (uint8_t)(col * 2U + 1U);
        if (sr >= WAVE_SUB_ROWS) sr = WAVE_SUB_ROWS - 1U;
        if (sc >= WAVE_SUB_COLS) sc = WAVE_SUB_COLS - 1U;
    }

    int8_t cr = (int8_t)sr;
    int8_t cc = (int8_t)sc;

    /* Circular splash kernel on 12x30 sub-grid for crisp multi-ring concentric ripples */
    wave_buf[wave_cur][cr][cc] = -1800;
    wave_add_clamped(wave_cur, cr - 1, cc,     -760);
    wave_add_clamped(wave_cur, cr + 1, cc,     -760);
    wave_add_clamped(wave_cur, cr,     cc - 1, -760);
    wave_add_clamped(wave_cur, cr,     cc + 1, -760);
    wave_add_clamped(wave_cur, cr - 1, cc - 1, -360);
    wave_add_clamped(wave_cur, cr - 1, cc + 1, -360);
    wave_add_clamped(wave_cur, cr + 1, cc - 1, -360);
    wave_add_clamped(wave_cur, cr + 1, cc + 1, -360);
    wave_add_clamped(wave_cur, cr - 2, cc,     -160);
    wave_add_clamped(wave_cur, cr + 2, cc,     -160);
    wave_add_clamped(wave_cur, cr,     cc - 2, -160);
    wave_add_clamped(wave_cur, cr,     cc + 2, -160);
}

static inline uint8_t tn_lerp_u8(uint8_t a, uint8_t b, uint8_t t) {
    return (uint8_t)(a + (((int16_t)(b - a) * t) >> 8));
}

/* 5-stop darker Prussian Blue Great Wave palette:
 *   h <= -800 : Abyssal Midnight   (1,   4,  20)
 *   h =  -200 : Deep Prussian Navy (3,  14,  52)   <-- rich dark-blue resting/initial ocean
 *   h =  +260 : Indigo Swell Body  (10, 42,  98)
 *   h =  +640 : Pelagic Teal Crest (28, 122, 158)
 *   h >= +1024: Great Wave Foam    (222, 240, 250) */
static inline void height_to_kanagawa_rgb(int16_t h, uint8_t scale, uint8_t *r, uint8_t *g, uint8_t *b) {
    if (h < -800) h = -800;
    if (h > 1024) h = 1024;

    uint8_t out_r, out_g, out_b;
    if (h < -200) {
        uint8_t t = (uint8_t)((((int32_t)(h + 800)) * 255) / 600);
        out_r     = tn_lerp_u8(1,  3,  t);
        out_g     = tn_lerp_u8(4,  14, t);
        out_b     = tn_lerp_u8(20, 52, t);
    } else if (h < 260) {
        uint8_t t = (uint8_t)((((int32_t)(h + 200)) * 255) / 460);
        out_r     = tn_lerp_u8(3,  10, t);
        out_g     = tn_lerp_u8(14, 42, t);
        out_b     = tn_lerp_u8(52, 98, t);
    } else if (h < 640) {
        uint8_t t = (uint8_t)((((int32_t)(h - 260)) * 255) / 380);
        out_r     = tn_lerp_u8(10, 28,  t);
        out_g     = tn_lerp_u8(42, 122, t);
        out_b     = tn_lerp_u8(98, 158, t);
    } else {
        uint8_t t = (uint8_t)((((int32_t)(h - 640)) * 255) / 384);
        out_r     = tn_lerp_u8(28,  222, t);
        out_g     = tn_lerp_u8(122, 240, t);
        out_b     = tn_lerp_u8(158, 250, t);
    }

    *r = (uint8_t)(((uint16_t)out_r * scale) >> 8);
    *g = (uint8_t)(((uint16_t)out_g * scale) >> 8);
    *b = (uint8_t)(((uint16_t)out_b * scale) >> 8);
}

/* Advance 12x30 discrete 2D Verlet wave equation once every 16 ms (~75 us @ 96 MHz) */
static void step_water_physics(void) {
    if (timer_elapsed32(wave_timer) < WAVE_STEP_MS) {
        return;
    }
    wave_timer = timer_read32();
    drift_phase += 3;
    cross_phase += 5;

    uint8_t prev = wave_cur ^ 1U;

    for (uint8_t r = 0; r < WAVE_SUB_ROWS; r++) {
        for (uint8_t c = 0; c < WAVE_SUB_COLS; c++) {
            int16_t n_up = (r > 0)                 ? wave_buf[wave_cur][r - 1][c] : wave_buf[wave_cur][r][c];
            int16_t n_dn = (r < WAVE_SUB_ROWS - 1) ? wave_buf[wave_cur][r + 1][c] : wave_buf[wave_cur][r][c];
            int16_t n_lt = (c > 0)                 ? wave_buf[wave_cur][r][c - 1] : wave_buf[wave_cur][r][c];
            int16_t n_rt = (c < WAVE_SUB_COLS - 1) ? wave_buf[wave_cur][r][c + 1] : wave_buf[wave_cur][r][c];

            int32_t next = ((int32_t)(n_up + n_dn + n_lt + n_rt) >> 1) - wave_buf[prev][r][c];
            next -= (next >> 6); /* Gentle viscous damping (63/64) so fine rings propagate across board */

            /* Subtle left-edge rolling swell injection */
            if (c == 0) {
                int16_t swell = (int16_t)sin8((uint8_t)(drift_phase + (r * 19U))) - 128;
                next += (swell >> 2);
            }

            if (next >  2200) next =  2200;
            if (next < -2200) next = -2200;
            wave_buf[prev][r][c] = (int16_t)next;
        }
    }
    wave_cur = prev;
}

/* Bilinearly sample the 12x30 wavefield at an LED's exact physical (x, y) + layered ocean wavelets */
static inline int16_t sample_kanagawa_height(uint8_t led_idx) {
    uint8_t px = g_led_config.point[led_idx].x;
    uint8_t py = g_led_config.point[led_idx].y;
    if (px > 150U) px = 150U;
    if (py > 50U)  py = 50U;

    uint16_t fx = (uint16_t)(((uint32_t)px * ((WAVE_SUB_COLS - 1U) * 256U)) / 150U);
    uint16_t fy = (uint16_t)(((uint32_t)py * ((WAVE_SUB_ROWS - 1U) * 256U)) / 50U);

    uint8_t c0 = (uint8_t)(fx >> 8);
    uint8_t tx = (uint8_t)(fx & 0xFFU);
    uint8_t r0 = (uint8_t)(fy >> 8);
    uint8_t ty = (uint8_t)(fy & 0xFFU);
    uint8_t c1 = (c0 + 1U < WAVE_SUB_COLS) ? (uint8_t)(c0 + 1U) : c0;
    uint8_t r1 = (r0 + 1U < WAVE_SUB_ROWS) ? (uint8_t)(r0 + 1U) : r0;

    int16_t h00   = wave_buf[wave_cur][r0][c0];
    int16_t h01   = wave_buf[wave_cur][r0][c1];
    int16_t h10   = wave_buf[wave_cur][r1][c0];
    int16_t h11   = wave_buf[wave_cur][r1][c1];
    int32_t h_top = h00 + (((int32_t)(h01 - h00) * tx) >> 8);
    int32_t h_bot = h10 + (((int32_t)(h11 - h10) * tx) >> 8);
    int32_t h_sim = h_top + (((h_bot - h_top) * ty) >> 8);

    /* Dual-harmonic travelling Hokusai ocean swells + fine diagonal capillary wavelets */
    int16_t swell1  = (int16_t)sin8((uint8_t)((px * 2U) - drift_phase + (py * 3U))) - 128;
    int16_t swell2  = (int16_t)sin8((uint8_t)((px * 4U) + cross_phase - (py * 5U))) - 128;
    int32_t ambient = ((int32_t)swell1 * 3) + ((int32_t)swell2 * 2) - 140;

    int32_t total = h_sim + ambient;
    if (total >  2048) total =  2048;
    if (total < -2048) total = -2048;
    return (int16_t)total;
}

/* Helper to translate Movement Trainer grade (1..5) to RGB */
static inline void apply_grade_rgb(uint8_t grade, uint8_t *cr, uint8_t *cg, uint8_t *cb) {
    if      (grade == MT_GRADE_PERF)         { *cr = 0;   *cg = 255; *cb = 100; } /* PERF: Emerald Green */
    else if (grade == MT_GRADE_EARLY_GAP)    { *cr = 0;   *cg = 150; *cb = 255; } /* EARLY / GAP: Cyan-Blue */
    else if (grade == MT_GRADE_LATE_OVERLAP) { *cr = 255; *cg = 25;  *cb = 25;  } /* LATE / OVERLAP: Crimson */
    else if (grade == MT_GRADE_WARN)         { *cr = 255; *cg = 160; *cb = 0;   } /* WARN: Amber */
    else if (grade == MT_GRADE_JUMPBUG)      { *cr = 255; *cg = 50;  *cb = 220; } /* JUMPBUG SYNC: Neon Magenta */
}

/* Static CS2 Tactical color map + Unified Movement Trainer HUD matched to verified ANSI 6x15 */
static inline void get_cs_tactical_color(uint8_t row, uint8_t col, uint8_t scale, uint8_t *r, uint8_t *g, uint8_t *b) {
    uint8_t cr = 0, cg = 4, cb = 14; /* Near-black deep navy base (zero monitor glare) */

    if (row == 0) {
        if (col == 0) {
            cr = 168; cg = 124; cb = 62; /* Esc: Balanced Warm Boat Ochre */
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

    /* Unified CS2 Movement Trainer HUD (verified ANSI 6x15 coordinates) */
    const mt_state_t *mt = tn_get_mt_state();
    if (mt->trainer_on) {
        /* 1. Right-Edge Nav Column HUD: Home=(1,14), PgUp=(3,13), PgDn=(4,13) */
        if (row == 1 && col == 14) {
            cr = 145; cg = 45; cb = 255; /* Home: Solid Violet = Movement Trainer Armed */
        } else if (row == 3 && col == 13) { /* PgUp: Strafe Sync (A <-> D) */
            if (mt->strafe_grade && timer_elapsed32(mt->strafe_fb_ts) < 280U) {
                apply_grade_rgb(mt->strafe_grade, &cr, &cg, &cb);
            } else {
                cr = 18; cg = 30; cb = 45; /* Dim ready state */
            }
        } else if (row == 4 && col == 13) { /* PgDn: Crouch-Jump / Jumpbug Sync (Ctrl <-> Space) */
            if (mt->cj_grade && timer_elapsed32(mt->cj_fb_ts) < 350U) {
                apply_grade_rgb(mt->cj_grade, &cr, &cg, &cb);
            } else {
                cr = 18; cg = 30; cb = 45; /* Dim ready state */
            }
        }

        /* 2. F1..F12 Left-to-Right Bhop Progress Bar (yields automatically if C4 bar is active):
         *    F1..F7   = Cyan-Blue (too early)
         *    F8..F11  = Amber     (a little early / get ready)
         *    Touchdown window (target - 28 .. target + 28 ms) = Full bar Emerald Green (NOW!)
         *    Overshoot (target + 29 .. target + 120 ms)       = Full bar Crimson Red   (too late) */
        if (row == 0 && col >= 1 && col <= 12 && vis_c4_leds_lit == 0 && mt->bhop_airborne) {
            uint32_t elapsed = timer_elapsed32(mt->bhop_takeoff_ts);
            uint32_t target  = mt->ctrl_held ? BHOP_AIRTIME_CROUCH_MS : BHOP_AIRTIME_STAND_MS;
            if (elapsed <= target + 120U) {
                if (elapsed > target + 28U) {
                    cr = 255; cg = 25; cb = 25; /* Too late: Crimson Red */
                } else if (elapsed + 28U >= target) {
                    cr = 0; cg = 255; cb = 110; /* Touchdown NOW: Emerald Green */
                } else {
                    uint8_t filled = (uint8_t)(((elapsed * 12U) / target) + 1U);
                    if (filled > 11U) {
                        filled = 11U;
                    }
                    if (col <= filled) {
                        if (col <= 7U) {
                            cr = 0; cg = 150; cb = 255; /* Too early: Cyan-Blue */
                        } else {
                            cr = 255; cg = 170; cb = 0; /* A little early: Amber */
                        }
                    }
                }
            }
        }

        /* 3. Spacebar Judge (5,3) + 580 ms Thumb-Lift Warning */
        if (row == 5 && col == 3) {
            if (mt->bhop_grade && timer_elapsed32(mt->bhop_fb_ts) < 240U) {
                apply_grade_rgb(mt->bhop_grade, &cr, &cg, &cb);
            } else if (mt->bhop_airborne && mt->spc_held && timer_elapsed32(mt->bhop_takeoff_ts) > 580U) {
                cr = 255; cg = 150; cb = 0; /* Lift thumb before landing! */
            }
        }
    }

    *r = (uint8_t)(((uint16_t)cr * scale) >> 8);
    *g = (uint8_t)(((uint16_t)cg * scale) >> 8);
    *b = (uint8_t)(((uint16_t)cb * scale) >> 8);
}

static bool KANAGAWA_TACTICAL(effect_params_t *params) {
    RGB_MATRIX_USE_LIMITS(led_min, led_max);

    /* Soft backlight off via Fn + Home: blank base layer while keeping _FN / battery / wireless indicators alive */
    if (tn_is_rgb_user_off()) {
        for (uint8_t i = led_min; i < led_max; i++) {
            rgb_matrix_set_color(i, 0, 0, 0);
        }
        return rgb_matrix_check_finished_leds(led_max);
    }

    uint8_t brightness     = tn_get_effective_brightness();
    bool    show_tactical  = (vis_hw_game_mode && vis_ghub_game_active);
    bool    show_game_idle = (vis_hw_game_mode && !vis_ghub_game_active);

    if (led_min == 0 && !show_tactical && !show_game_idle) {
        step_water_physics();
    }

    const mt_state_t *mt = tn_get_mt_state();

    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        for (uint8_t c = 0; c < MATRIX_COLS; c++) {
            uint8_t led_idx = g_led_config.matrix_co[r][c];
            if (led_idx == NO_LED || led_idx < led_min || led_idx >= led_max) {
                continue;
            }

            uint8_t out_r = 0, out_g = 0, out_b = 0;

            if (show_tactical) {
                /* MODE A: Hardware Switch ON + CS2 Active -> Zero-flicker Tactical Map + Movement Trainer */
                get_cs_tactical_color(r, c, brightness, &out_r, &out_g, &out_b);
            } else if (show_game_idle) {
                /* MODE B: Hardware Switch ON + Desktop/Alt-Tab -> Darker Calm Static Indigo Idle */
                if (r == 0 && c == 0) {
                    out_r = (uint8_t)(((uint16_t)110 * brightness) >> 8);
                    out_g = (uint8_t)(((uint16_t)80  * brightness) >> 8);
                    out_b = (uint8_t)(((uint16_t)38  * brightness) >> 8);
                } else if (mt->trainer_on && r == 1 && c == 14) {
                    /* Subtle violet glow on Home so armed trainer state is visible before entering CS2 */
                    out_r = (uint8_t)(((uint16_t)105 * brightness) >> 8);
                    out_g = (uint8_t)(((uint16_t)30  * brightness) >> 8);
                    out_b = (uint8_t)(((uint16_t)195 * brightness) >> 8);
                } else {
                    out_r = (uint8_t)(((uint16_t)4  * brightness) >> 8);
                    out_g = (uint8_t)(((uint16_t)16 * brightness) >> 8);
                    out_b = (uint8_t)(((uint16_t)48 * brightness) >> 8);
                }
            } else {
                /* MODE C: Normal Mode -> Live 60 FPS Detailed Dark-Blue Kanagawa 2D Water Solver */
                if ((r == 0 && c == 0) || (r == 3 && c == 12)) {
                    /* Novelty Esc (0,0) + ANSI Enter (3,12) Balanced Boat Ochre anchors */
                    out_r = (uint8_t)(((uint16_t)128 * brightness) >> 8);
                    out_g = (uint8_t)(((uint16_t)94  * brightness) >> 8);
                    out_b = (uint8_t)(((uint16_t)46  * brightness) >> 8);
                } else {
                    height_to_kanagawa_rgb(sample_kanagawa_height(led_idx), brightness, &out_r, &out_g, &out_b);
                }
            }

            rgb_matrix_set_color(led_idx, out_r, out_g, out_b);
        }
    }

    return rgb_matrix_check_finished_leds(led_max);
}

#endif /* RGB_MATRIX_CUSTOM_EFFECT_IMPLS */
