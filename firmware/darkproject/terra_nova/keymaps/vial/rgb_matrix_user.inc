// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * KANAGAWA_TACTICAL custom RGB Matrix shader for Dark Project ALU81A Terra Nova (V1 / WB32).
 * Matched to verified 6x15 ANSI matrix:
 *   Esc=(0,0), F1..F12=(0,1..12), Home=(1,14), End=(2,14), Enter=(3,12),
 *   PgUp=(3,13), Z..V=(4,1..4), PgDn=(4,13), LCtrl=(5,0), LWin=(5,1), Space=(5,3).
 *
 * Mode C (Normal Mode): Living Kanagawa Seascape (~120 bytes SRAM, zero float math, zero EEPROM wear):
 *   - Esc (0,0)  : Radiant golden Sun with gentle solar pulse
 *   - Upper rows : Warm sunrise/dusk sky (non-water amber -> dusty rose-plum) + drifting warm clouds
 *   - Lower rows : Dark Prussian-blue -> abyssal ocean rising up to Row 2 / Row 1
 *   - Typing     : Launches small travelling waves across the ocean + tracks typing speed (WPM energy)
 *   - Spacebar or fast typing: Surges huge whitecap Great Waves up through Row 1 & Row 0 (F-row)!
 *
 * Mode B (Game Mode + Desktop): Calm dark indigo idle + balanced Ochre Esc + armed Trainer indicator
 * Mode A (Game Mode + CS2 Tactical): Zero-flicker CS2 key map + SOCD + C4 bar + Movement Trainer HUD
 */

RGB_MATRIX_EFFECT(KANAGAWA_TACTICAL)

#ifdef RGB_MATRIX_CUSTOM_EFFECT_IMPLS

#include "quantum.h"
#include "tn_state.h"

#define SEA_STEP_MS        16U  /* ~60 FPS animation tick */
#define SEA_MAX_WAVES      8U   /* Simultaneous travelling wave packets */
#define SEA_BASE_WATER_Q4  310  /* Resting waterline in Q4 (Row 0=0, Row 1=160, Row 2=320, Row 5=800) */
#define SEA_FAST_ENERGY    720U /* Typing energy threshold that spawns extra big waves */
#define SEA_BIG_COOLDOWN   460U /* Min ms between auto-spawned fast-typing big waves */

typedef struct {
    int16_t  pos_q4;   /* Horizontal center in Q4 (0..2400 maps to x=0..150) */
    int16_t  vel_q4;   /* Horizontal speed per 16 ms tick */
    int16_t  amp_q4;   /* Peak upward wave lift in Q4 */
    uint16_t w_front;  /* Leading-edge half-width (steeper wave face) */
    uint16_t w_back;   /* Trailing-edge half-width (longer wave tail) */
    uint8_t  decay;    /* Per-tick amplitude decay in Q4 */
    bool     active;
} sea_wave_t;

static sea_wave_t g_waves[SEA_MAX_WAVES];
static uint32_t   g_sea_timer      = 0;
static uint32_t   g_big_wave_ts    = 0;
static uint16_t   g_typing_energy  = 0; /* Smoothly tracks typing cadence (0..1400) */
static uint16_t   g_cloud_accum    = 0; /* Sub-pixel cloud drift accumulator */
static uint8_t    g_swell_phase    = 0;
static uint8_t    g_chop_phase     = 0;
static uint8_t    g_sun_phase      = 0;

static void sea_spawn_wave(int16_t start_x_q4, int16_t vel_q4, int16_t amp_q4, uint16_t w_front, uint16_t w_back, uint8_t decay) {
    /* Prefer an inactive slot; otherwise recycle the weakest active wave */
    uint8_t slot    = 0;
    int16_t min_amp = 32767;
    for (uint8_t i = 0; i < SEA_MAX_WAVES; i++) {
        if (!g_waves[i].active) {
            slot = i;
            break;
        }
        if (g_waves[i].amp_q4 < min_amp) {
            min_amp = g_waves[i].amp_q4;
            slot    = i;
        }
    }

    g_waves[slot].pos_q4  = start_x_q4;
    g_waves[slot].vel_q4  = vel_q4;
    g_waves[slot].amp_q4  = amp_q4;
    g_waves[slot].w_front = w_front;
    g_waves[slot].w_back  = w_back;
    g_waves[slot].decay   = decay;
    g_waves[slot].active  = true;
}

/* Called from process_record_user() on keydown in Normal Mode */
void kanagawa_inject_ripple(uint8_t row, uint8_t col, bool big_wave) {
    if (row >= MATRIX_ROWS || col >= MATRIX_COLS) {
        return;
    }

    uint32_t now = timer_read32();

    /* Raise typing speed energy (decays smoothly when pausing) */
    uint16_t boost = big_wave ? 260U : 175U;
    if (g_typing_energy + boost > 1400U) {
        g_typing_energy = 1400U;
    } else {
        g_typing_energy = (uint16_t)(g_typing_energy + boost);
    }

    if (big_wave) {
        /* Spacebar: launch a huge whitecap Great Wave sweeping left -> right up to Row 0/1 */
        g_big_wave_ts = now;
        sea_spawn_wave(-240, 34, 340, 320, 500, 1);
        return;
    }

    /* Normal typing: small wave travelling across the keyboard from near the left/key column */
    uint8_t px = 20U;
    uint8_t led_idx = g_led_config.matrix_co[row][col];
    if (led_idx != NO_LED && led_idx < RGB_MATRIX_LED_COUNT) {
        px = g_led_config.point[led_idx].x;
        if (px > 150U) px = 150U;
    }

    /* Start small wave near left side (or slightly behind typed key) so it visibly rolls across */
    int16_t start_x = (px > 75U) ? (int16_t)((int16_t)(px - 75U) * 16) : -120;
    int16_t amp     = (int16_t)(135 + (g_typing_energy >> 4)); /* Grows taller as you type faster */
    if (amp > 215) amp = 215;
    sea_spawn_wave(start_x, 42, amp, 190, 290, 2);

    /* Sustained fast typing automatically sends big breaking waves rolling across the board */
    if (g_typing_energy >= SEA_FAST_ENERGY && timer_elapsed32(g_big_wave_ts) >= SEA_BIG_COOLDOWN) {
        g_big_wave_ts   = now;
        int16_t big_amp = (int16_t)(280 + ((g_typing_energy - SEA_FAST_ENERGY) >> 3));
        if (big_amp > 360) big_amp = 360;
        sea_spawn_wave(-240, 36, big_amp, 300, 480, 1);
    }
}

static inline uint8_t tn_lerp_u8(uint8_t a, uint8_t b, uint8_t t) {
    return (uint8_t)(a + (((int16_t)(b - a) * t) >> 8));
}

/* Advance seascape physics once every 16 ms (~60 FPS, <30 us on WB32 @ 96 MHz) */
static void step_seascape_physics(void) {
    if (timer_elapsed32(g_sea_timer) < SEA_STEP_MS) {
        return;
    }
    g_sea_timer = timer_read32();

    /* Slow drifting clouds + gentle solar pulse + rolling ocean swell */
    g_cloud_accum += 3U; /* ~1 step every 5 ticks -> smooth, unhurried cloud drift */
    g_sun_phase   += 1U;
    g_swell_phase += (uint8_t)(2U + (g_typing_energy >> 8)); /* Faster swell during brisk typing */
    g_chop_phase  += (uint8_t)(4U + (g_typing_energy >> 7));

    /* Exponential-like smooth decay of typing energy when idle */
    if (g_typing_energy > 9U) {
        g_typing_energy -= 9U;
    } else {
        g_typing_energy = 0U;
    }

    for (uint8_t i = 0; i < SEA_MAX_WAVES; i++) {
        if (!g_waves[i].active) {
            continue;
        }
        g_waves[i].pos_q4 = (int16_t)(g_waves[i].pos_q4 + g_waves[i].vel_q4);
        if (g_waves[i].amp_q4 > g_waves[i].decay) {
            g_waves[i].amp_q4 = (int16_t)(g_waves[i].amp_q4 - g_waves[i].decay);
        } else {
            g_waves[i].active = false;
            continue;
        }
        if (g_waves[i].pos_q4 > (int16_t)(2400 + g_waves[i].w_back)) {
            g_waves[i].active = false;
        }
    }
}

/* Warm Japanese sunrise/dusk sky (non-water amber -> dusty rose-plum) + drifting cream clouds */
static inline void eval_sky_rgb(uint8_t px, uint8_t py, uint8_t *r, uint8_t *g, uint8_t *b) {
    uint16_t dist = (uint16_t)px + ((uint16_t)py * 2U);
    if (dist > 150U) dist = 150U;
    uint8_t tx = (uint8_t)((dist * 255U) / 150U);

    /* Warm sunlit amber-peach near Esc sun -> dusty rose-plum sky across right side */
    uint8_t sr = tn_lerp_u8(130, 56, tx);
    uint8_t sg = tn_lerp_u8(60,  22, tx);
    uint8_t sb = tn_lerp_u8(20,  46, tx);

    /* Soft warm horizon band around Row 1 (py ~ 10) */
    if (py >= 8U) {
        sr = (sr <= 237U) ? (uint8_t)(sr + 18U) : 255U;
        sg = (sg <= 245U) ? (uint8_t)(sg + 10U) : 255U;
    }

    /* Drifting clouds moving gently left-to-right across the sky */
    uint8_t cphase = (uint8_t)(g_cloud_accum >> 2);
    uint8_t c1     = sin8((uint8_t)((px * 2U) - cphase + (py * 3U)));
    uint8_t c2     = sin8((uint8_t)((px * 3U) - (uint8_t)(cphase * 2U) - (py * 4U)));
    uint8_t cloud  = (uint8_t)(((uint16_t)c1 + (uint16_t)c2) >> 1);
    if (cloud > 156U) {
        uint16_t ct16 = (uint16_t)(cloud - 156U) * 3U;
        uint8_t  ct   = (ct16 > 240U) ? 240U : (uint8_t)ct16;
        /* Soft sunlit cloud ivory/peach */
        sr = tn_lerp_u8(sr, 222, ct);
        sg = tn_lerp_u8(sg, 198, ct);
        sb = tn_lerp_u8(sb, 178, ct);
    }

    *r = sr;
    *g = sg;
    *b = sb;
}

/* Dark Prussian-blue ocean shading with pelagic teal shoulders & whitecap foam crests */
static inline void eval_ocean_rgb(int16_t depth_q4, int16_t lift_q4, uint8_t px, uint8_t py, uint8_t *r, uint8_t *g, uint8_t *b) {
    /* Subtle underwater current shimmer so deep ocean isn't static */
    int16_t shimmer = (int16_t)sin8((uint8_t)((px * 3U) - g_chop_phase + (py * 4U))) - 128;

    if (depth_q4 < 85) {
        /* Surface / Wave Crest / Breaking Foam zone */
        int32_t foam32 = ((int32_t)(lift_q4 - 55) * 255) / 235;
        if (foam32 < 0)   foam32 = 0;
        if (foam32 > 255) foam32 = 255;
        uint8_t foam = (uint8_t)foam32;

        /* Idle surface: dark pelagic blue-teal -> Small wave: bright teal -> Big wave: crisp foam white */
        uint8_t cr = tn_lerp_u8(14,  232, foam);
        uint8_t cg = tn_lerp_u8(64,  246, foam);
        uint8_t cb = tn_lerp_u8(116, 255, foam);

        if (depth_q4 <= 0) {
            *r = cr;
            *g = cg;
            *b = cb;
            return;
        }
        uint8_t t = (uint8_t)(((uint16_t)depth_q4 * 255U) / 85U);
        *r = tn_lerp_u8(cr, 10, t);
        *g = tn_lerp_u8(cg, 44, t);
        *b = tn_lerp_u8(cb, 96, t);
    } else if (depth_q4 < 250) {
        /* Upper-to-mid ocean: pelagic indigo -> deep dark Prussian blue */
        uint8_t t = (uint8_t)(((uint16_t)(depth_q4 - 85) * 255U) / 165U);
        uint8_t or = tn_lerp_u8(10, 3,  t);
        uint8_t og = tn_lerp_u8(44, 15, t);
        uint8_t ob = tn_lerp_u8(96, 52, t);
        int16_t sh = shimmer >> 4; /* -8..+7 */
        int16_t nb = (int16_t)ob + sh;
        *r = or;
        *g = og;
        *b = (nb < 16) ? 16U : ((nb > 130) ? 130U : (uint8_t)nb);
    } else {
        /* Deep ocean -> abyssal midnight seafloor */
        uint16_t d = (uint16_t)(depth_q4 - 250);
        if (d > 260U) d = 260U;
        uint8_t t  = (uint8_t)((d * 255U) / 260U);
        uint8_t or = tn_lerp_u8(3,  1,  t);
        uint8_t og = tn_lerp_u8(15, 5,  t);
        uint8_t ob = tn_lerp_u8(52, 20, t);
        int16_t sh = shimmer >> 5; /* -4..+3 */
        int16_t nb = (int16_t)ob + sh;
        *r = or;
        *g = og;
        *b = (nb < 10) ? 10U : (uint8_t)nb;
    }
}

/* Render Mode C (Normal Mode) living seascape at an LED's exact physical (x, y) */
static inline void render_seascape_led(uint8_t row, uint8_t col, uint8_t led_idx, uint8_t brightness, uint8_t *r, uint8_t *g, uint8_t *b) {
    /* Esc (0,0): Radiant Golden Sun shining above the sky and clouds */
    if (row == 0 && col == 0) {
        uint8_t pulse = sin8(g_sun_phase);
        uint8_t sr    = tn_lerp_u8(230, 255, pulse);
        uint8_t sg    = tn_lerp_u8(148, 186, pulse);
        uint8_t sb    = tn_lerp_u8(26,  52,  pulse);
        *r = (uint8_t)(((uint16_t)sr * brightness) >> 8);
        *g = (uint8_t)(((uint16_t)sg * brightness) >> 8);
        *b = (uint8_t)(((uint16_t)sb * brightness) >> 8);
        return;
    }

    uint8_t px = g_led_config.point[led_idx].x;
    uint8_t py = g_led_config.point[led_idx].y;
    if (px > 150U) px = 150U;
    if (py > 50U)  py = 50U;

    int16_t px_q4 = (int16_t)((uint16_t)px << 4);
    int16_t py_q4 = (int16_t)((uint16_t)py << 4);

    /* Ambient rolling ocean swell (grows choppier with typing speed) */
    int16_t s1        = (int16_t)sin8((uint8_t)((px * 2U) - g_swell_phase)) - 128;
    int16_t s2        = (int16_t)sin8((uint8_t)((px * 4U) - g_chop_phase)) - 128;
    int16_t amb_scale = (int16_t)(34 + (g_typing_energy >> 4));
    int32_t lift_q4   = (((int32_t)s1 * amb_scale) >> 7) + (((int32_t)s2 * (amb_scale >> 1)) >> 7) + (int32_t)(g_typing_energy >> 4);
    if (lift_q4 < -30) lift_q4 = -30;

    /* Add all active travelling waves (small typing waves & huge Space/fast-typing Great Waves) */
    for (uint8_t i = 0; i < SEA_MAX_WAVES; i++) {
        if (!g_waves[i].active) {
            continue;
        }
        int32_t dx = (int32_t)px_q4 - (int32_t)g_waves[i].pos_q4;
        if (dx >= -(int32_t)g_waves[i].w_back && dx <= (int32_t)g_waves[i].w_front) {
            uint16_t span = (dx >= 0) ? g_waves[i].w_front : g_waves[i].w_back;
            uint16_t adx  = (uint16_t)((dx >= 0) ? dx : -dx);
            uint32_t u    = 256U - (((uint32_t)adx * 256U) / span);
            uint32_t hump = (u * u) >> 8; /* Smooth quadratic breaking-wave crest */
            lift_q4 += ((int32_t)g_waves[i].amp_q4 * (int32_t)hump) >> 8;
        }
    }

    int16_t surf_y_q4 = (int16_t)(SEA_BASE_WATER_Q4 - lift_q4);
    if (surf_y_q4 < -10) surf_y_q4 = -10; /* Clamp so big wave foam caps crest cleanly on Row 0 */

    int16_t depth_q4 = (int16_t)(py_q4 - surf_y_q4);
    uint8_t out_r, out_g, out_b;

    if (depth_q4 <= -65) {
        /* Pure Sky + Clouds above the wave */
        eval_sky_rgb(px, py, &out_r, &out_g, &out_b);
    } else if (depth_q4 < -10) {
        /* Anti-aliased shoreline transition from sky into wave crest */
        uint8_t sky_r, sky_g, sky_b, sea_r, sea_g, sea_b;
        eval_sky_rgb(px, py, &sky_r, &sky_g, &sky_b);
        eval_ocean_rgb(0, (int16_t)lift_q4, px, py, &sea_r, &sea_g, &sea_b);
        uint8_t blend = (uint8_t)(((uint16_t)(depth_q4 + 65) * 255U) / 55U);
        out_r = tn_lerp_u8(sky_r, sea_r, blend);
        out_g = tn_lerp_u8(sky_g, sea_g, blend);
        out_b = tn_lerp_u8(sky_b, sea_b, blend);
    } else {
        /* Ocean body + breaking wave crest */
        eval_ocean_rgb(depth_q4, (int16_t)lift_q4, px, py, &out_r, &out_g, &out_b);
    }

    *r = (uint8_t)(((uint16_t)out_r * brightness) >> 8);
    *g = (uint8_t)(((uint16_t)out_g * brightness) >> 8);
    *b = (uint8_t)(((uint16_t)out_b * brightness) >> 8);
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
        step_seascape_physics();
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
                /* MODE C: Normal Mode -> Living Seascape (Sun + Clouds + Sky + Travelling Ocean Waves) */
                render_seascape_led(r, c, led_idx, brightness, &out_r, &out_g, &out_b);
            }

            rgb_matrix_set_color(led_idx, out_r, out_g, out_b);
        }
    }

    return rgb_matrix_check_finished_leds(led_max);
}

#endif /* RGB_MATRIX_CUSTOM_EFFECT_IMPLS */
