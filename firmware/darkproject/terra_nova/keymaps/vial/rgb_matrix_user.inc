// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * KANAGAWA_TACTICAL custom RGB Matrix shader for Dark Project ALU81A Terra Nova (V1 / WB32).
 * Uses the mutually-exclusive mode RAM overlay (g_tn_mode_ram) so Seascape RAM and Game Mode
 * RAM never coexist in SRAM (zero malloc, zero fragmentation, zero EEPROM wear, zero floats).
 *
 * Mode C (Normal Mode): Living Kanagawa Seascape (3 RAM-switchable themes: Sunset / Moonlit Night / Sakura Dawn)
 *   - 3 discrete parallax clouds + twinkling night stars + solar/lunar water glitter path
 *   - 16-bit column occupancy bitmask for O(1) tactile splash skipping
 *   - Small travelling waves on normal typing; towering whitecap Great Waves on Space or fast typing
 *   - Auto-drops to 30 FPS + ~40% eco brightness below 25% battery
 *
 * Mode B (Game Mode + Desktop): Whisper-dark breathing indigo + Ochre Esc + End tactical pip + armed Home
 * Mode A (Game Mode + CS2 Tactical): Zero-flicker CS2 key map + 3-mode SOCD + C4 bar + GSI HP/Ammo/Flash + Movement Trainer
 */

RGB_MATRIX_EFFECT(KANAGAWA_TACTICAL)

#ifdef RGB_MATRIX_CUSTOM_EFFECT_IMPLS

#include "quantum.h"
#include "tn_state.h"
#include <string.h>

#define SEA_STEP_MS        16U  /* ~60 FPS normal */
#define SEA_STEP_ECO_MS    32U  /* ~30 FPS low-battery eco (<=25%) */
#define SEA_BASE_WATER_Q4  310  /* Resting waterline in Q4 (Row 0=0, Row 1=160, Row 2=320, Row 5=800) */
#define SEA_FAST_ENERGY    720U /* Typing energy threshold that auto-spawns big waves */
#define SEA_BIG_COOLDOWN   460U /* Min ms between auto-spawned fast-typing big waves */

void kanagawa_init_seascape_ram(tn_seascape_ram_t *sea) {
    memset(sea, 0, sizeof(*sea));
    sea->clouds[0]     = (sea_cloud_t){ 540,  0,  230, 2 };
    sea->clouds[1]     = (sea_cloud_t){ 1500, 10, 260, 3 };
    sea->clouds[2]     = (sea_cloud_t){ 2300, 0,  200, 2 };
    sea->sea_timer     = timer_read32();
    sea->wpm_bucket_ts = sync_timer_read32();
    sea->rain_prng     = 0x5AU;
}

static inline void sea_recompute_wpm(tn_seascape_ram_t *sea) {
    uint16_t sum = 0U;
    for (uint8_t i = 0; i < SEA_WPM_BUCKETS; i++) {
        sum += sea->wpm_buckets[i];
    }
    /* 6-second rolling window -> WPM = (chars / 5) * (60 / 6) = chars * 2 */
    uint16_t wpm = (uint16_t)(sum * 2U);
    if (wpm > 250U) wpm = 250U;
    sea->wpm_live = (uint8_t)wpm;
    if (sea->wpm_live > sea->wpm_peak) {
        sea->wpm_peak = sea->wpm_live;
    }
}

void kanagawa_wpm_tick(tn_seascape_ram_t *sea, uint32_t now) {
    if (now - sea->wpm_bucket_ts >= 1000U) {
        sea->wpm_bucket_ts = now;
        sea->wpm_head      = (uint8_t)((sea->wpm_head + 1U) % SEA_WPM_BUCKETS);
        sea->wpm_buckets[sea->wpm_head] = 0U;
        sea_recompute_wpm(sea);
    }
}

static void sea_spawn_wave(tn_seascape_ram_t *sea, int16_t start_x_q4, int16_t vel_q4, int16_t amp_q4,
                           uint16_t w_front, uint16_t w_back, uint8_t decay) {
    uint8_t slot    = 0;
    int16_t min_amp = 32767;
    for (uint8_t i = 0; i < SEA_MAX_WAVES; i++) {
        if (!sea->waves[i].active) {
            slot = i;
            break;
        }
        if (sea->waves[i].amp_q4 < min_amp) {
            min_amp = sea->waves[i].amp_q4;
            slot    = i;
        }
    }

    sea->waves[slot].pos_q4  = start_x_q4;
    sea->waves[slot].vel_q4  = vel_q4;
    sea->waves[slot].amp_q4  = amp_q4;
    sea->waves[slot].w_front = w_front;
    sea->waves[slot].w_back  = w_back;
    sea->waves[slot].decay   = decay;
    sea->waves[slot].active  = true;
}

static inline void sea_mark_splash_mask(tn_seascape_ram_t *sea, uint8_t px) {
    uint8_t col = px / 10U;
    if (col > 15U) col = 15U;
    sea->splash_col_mask |= (uint16_t)(1U << col);
    if (col > 0U)  sea->splash_col_mask |= (uint16_t)(1U << (col - 1U));
    if (col < 15U) sea->splash_col_mask |= (uint16_t)(1U << (col + 1U));
}

static void sea_spawn_splash(tn_seascape_ram_t *sea, uint8_t px, uint8_t py, uint8_t energy) {
    uint8_t idx              = sea->splash_cursor;
    sea->splashes[idx].px     = px;
    sea->splashes[idx].py     = py;
    sea->splashes[idx].energy = energy;
    sea->splash_cursor        = (uint8_t)((idx + 1U) % SEA_MAX_SPLASHES);
    sea_mark_splash_mask(sea, px);
}

/* Called from process_record_user() on keydown in Normal Mode */
void kanagawa_inject_ripple(uint8_t row, uint8_t col, bool big_wave) {
    if (g_tn_ram_owner != TN_RAM_SEASCAPE || row >= MATRIX_ROWS || col >= MATRIX_COLS) {
        return;
    }

    tn_seascape_ram_t *sea = &g_tn_mode_ram.sea;
    uint32_t           now = timer_read32();

    /* Track rolling live WPM directly inside Seascape RAM (0 B in Game Mode) */
    if (sea->wpm_buckets[sea->wpm_head] < 255U) {
        sea->wpm_buckets[sea->wpm_head]++;
    }
    sea_recompute_wpm(sea);

    uint8_t px      = 20U;
    uint8_t py      = (uint8_t)(row * 10U);
    uint8_t led_idx = g_led_config.matrix_co[row][col];
    if (led_idx != NO_LED && led_idx < RGB_MATRIX_LED_COUNT) {
        px = g_led_config.point[led_idx].x;
        py = g_led_config.point[led_idx].y;
        if (px > 150U) px = 150U;
        if (py > 50U)  py = 50U;
    }

    sea_spawn_splash(sea, px, py, big_wave ? 255U : 210U);

    uint16_t boost = big_wave ? 270U : 175U;
    if (sea->typing_energy + boost > 1400U) {
        sea->typing_energy = 1400U;
    } else {
        sea->typing_energy = (uint16_t)(sea->typing_energy + boost);
    }

    if (big_wave) {
        sea->big_wave_ts = now;
        sea_spawn_wave(sea, -240, 34, 345, 320, 520, 1);
        return;
    }

    int16_t start_x = (px > 75U) ? (int16_t)((int16_t)(px - 75U) * 16) : -120;
    int16_t amp     = (int16_t)(138 + (sea->typing_energy >> 4));
    if (amp > 220) amp = 220;
    sea_spawn_wave(sea, start_x, 42, amp, 195, 295, 2);

    if (sea->typing_energy >= SEA_FAST_ENERGY && timer_elapsed32(sea->big_wave_ts) >= SEA_BIG_COOLDOWN) {
        sea->big_wave_ts = now;
        int16_t big_amp  = (int16_t)(290 + ((sea->typing_energy - SEA_FAST_ENERGY) >> 3));
        if (big_amp > 365) big_amp = 365;
        sea_spawn_wave(sea, -240, 36, big_amp, 300, 490, 1);
    }
}

/* Optional host audio-reactive impulse via RawHID 0xFC 0x0C (zero extra SRAM, 0 cycles in Game Mode) */
void kanagawa_inject_audio(uint8_t energy, bool beat, uint8_t col_hint) {
    if (g_tn_ram_owner != TN_RAM_SEASCAPE || tn_is_rgb_user_off()) {
        return;
    }
    tn_seascape_ram_t *sea = &g_tn_mode_ram.sea;
    uint32_t           now = timer_read32();

    uint16_t target_e = (uint16_t)energy * 5U;
    if (target_e > 1400U) target_e = 1400U;
    if (target_e > sea->typing_energy) {
        sea->typing_energy = (uint16_t)((sea->typing_energy + target_e) >> 1);
    }

    uint8_t px = (col_hint < MATRIX_COLS) ? (uint8_t)(col_hint * 10U) : (uint8_t)((energy * 145U) >> 8);
    if (px > 150U) px = 150U;

    if (beat && timer_elapsed32(sea->big_wave_ts) >= 240U) {
        sea->big_wave_ts = now;
        int16_t amp      = (int16_t)(250 + ((int16_t)energy >> 1));
        if (amp > 365) amp = 365;
        sea_spawn_wave(sea, -240, 38, amp, 310, 500, 1);
        sea_spawn_splash(sea, px, 20U, 230U);
    } else if (energy >= 45U) {
        int16_t start_x = (px > 75U) ? (int16_t)((int16_t)(px - 75U) * 16) : -120;
        int16_t amp     = (int16_t)(115 + (energy >> 2));
        if (amp > 215) amp = 215;
        sea_spawn_wave(sea, start_x, 42, amp, 190, 290, 2);
        sea_spawn_splash(sea, px, 30U, (uint8_t)(110U + (energy >> 1)));
    }
}

static inline uint8_t tn_lerp_u8(uint8_t a, uint8_t b, uint8_t t) {
    return (uint8_t)(a + (((int16_t)(b - a) * t) >> 8));
}

/* Advance seascape physics once per frame (16 ms normal / 32 ms eco battery) */
static void step_seascape_physics(tn_seascape_ram_t *sea) {
    uint32_t step_ms = tn_is_eco_battery() ? SEA_STEP_ECO_MS : SEA_STEP_MS;
    if (timer_elapsed32(sea->sea_timer) < step_ms) {
        return;
    }
    sea->sea_timer = timer_read32();

    uint8_t mult = (step_ms == SEA_STEP_ECO_MS) ? 2U : 1U;
    sea->sun_phase   += mult;
    sea->swell_phase += (uint8_t)((2U + (sea->typing_energy >> 8)) * mult);
    sea->chop_phase  += (uint8_t)((4U + (sea->typing_energy >> 7)) * mult);

    sea->cloud_div++;
    if ((sea->cloud_div & 1U) == 0U || mult > 1U) {
        for (uint8_t i = 0; i < SEA_NUM_CLOUDS; i++) {
            sea->clouds[i].x_q4 = (int16_t)(sea->clouds[i].x_q4 + (int16_t)(sea->clouds[i].speed * mult));
            if (sea->clouds[i].x_q4 > 2760) {
                sea->clouds[i].x_q4 = -360;
            }
        }
    }

    uint16_t dec = (uint16_t)(9U * mult);
    if (sea->typing_energy > dec) {
        sea->typing_energy -= dec;
    } else {
        sea->typing_energy = 0U;
    }

    /* Rebuild 16-bit column splash occupancy bitmask as splashes fade */
    sea->splash_col_mask = 0U;
    uint8_t sdec         = (uint8_t)(12U * mult);
    for (uint8_t i = 0; i < SEA_MAX_SPLASHES; i++) {
        if (sea->splashes[i].energy > sdec) {
            sea->splashes[i].energy -= sdec;
            sea_mark_splash_mask(sea, sea->splashes[i].px);
        } else {
            sea->splashes[i].energy = 0U;
        }
    }

    for (uint8_t i = 0; i < SEA_MAX_WAVES; i++) {
        if (!sea->waves[i].active) {
            continue;
        }
        sea->waves[i].pos_q4 = (int16_t)(sea->waves[i].pos_q4 + (int16_t)(sea->waves[i].vel_q4 * mult));
        int16_t wdec         = (int16_t)(sea->waves[i].decay * mult);
        if (sea->waves[i].amp_q4 > wdec) {
            sea->waves[i].amp_q4 = (int16_t)(sea->waves[i].amp_q4 - wdec);
        } else {
            sea->waves[i].active = false;
            continue;
        }
        if (sea->waves[i].pos_q4 > (int16_t)(2400 + sea->waves[i].w_back)) {
            sea->waves[i].active = false;
        }
    }

    /* Gentle Rain physics (when Fn + R enabled): falling droplets spawn tiny water splashes */
    if (tn_is_rain_enabled()) {
        for (uint8_t i = 0; i < SEA_MAX_RAIN; i++) {
            if (!sea->rain[i].active) {
                sea->rain_prng = (uint8_t)(sea->rain_prng * 73U + 29U + (uint8_t)(i * 17U));
                if ((sea->rain_prng & 0x0FU) == 0U) {
                    sea->rain[i].px     = (uint8_t)(12U + (sea->rain_prng % 136U));
                    sea->rain[i].y_q4   = -16;
                    sea->rain[i].speed  = (uint8_t)(22U + (sea->rain_prng & 0x07U));
                    sea->rain[i].active = true;
                }
            } else {
                sea->rain[i].y_q4 = (int16_t)(sea->rain[i].y_q4 + (int16_t)(sea->rain[i].speed * mult));
                if (sea->rain[i].y_q4 >= SEA_BASE_WATER_Q4) {
                    sea_spawn_splash(sea, sea->rain[i].px, (uint8_t)(SEA_BASE_WATER_Q4 >> 4), 115U);
                    sea->rain[i].active = false;
                }
            }
        }
    } else {
        for (uint8_t i = 0; i < SEA_MAX_RAIN; i++) {
            sea->rain[i].active = false;
        }
    }
}

/* 3-theme sky renderer (Sunset / Moonlit Midnight + Stars / Sakura Dawn) + 3 discrete parallax clouds */
static inline void eval_sky_rgb(const tn_seascape_ram_t *sea, tn_seascape_theme_t theme,
                                uint8_t px, uint8_t py, uint8_t *r, uint8_t *g, uint8_t *b) {
    uint8_t sr, sg, sb;
    uint8_t rim_r, rim_g, rim_b, cld_r, cld_g, cld_b;

    if (theme == TN_THEME_NIGHT) {
        /* Moonlit Midnight: deep obsidian indigo -> subtle night violet (clearly darker/warmer purple than ocean) */
        uint8_t t = (uint8_t)(((uint16_t)px * 255U) / 150U);
        sr = tn_lerp_u8(16, 22, t);
        sg = tn_lerp_u8(18, 12, t);
        sb = tn_lerp_u8(38, 46, t);
        rim_r = 215U; rim_g = 228U; rim_b = 255U;
        cld_r = 78U;  cld_g = 86U;  cld_b = 122U;

        /* Crisp twinkling stars in clear night sky (deterministic spatial hash on key coordinates) */
        uint8_t star_hash = (uint8_t)((px * 7U) ^ (py * 13U));
        if ((star_hash & 0x07U) == 0x03U && px >= 25U) {
            uint8_t tw = sin8((uint8_t)(sea->sun_phase * 2U + star_hash * 19U));
            if (tw > 185U) {
                uint8_t st = (uint8_t)((tw - 185U) * 3U);
                sr = tn_lerp_u8(sr, 230U, st);
                sg = tn_lerp_u8(sg, 238U, st);
                sb = tn_lerp_u8(sb, 255U, st);
            }
        }

        /* Subtle Aurora Borealis shimmer across upper night sky when calm */
        if (py <= 12U && px >= 30U && sea->typing_energy < 500U) {
            uint8_t aw1 = sin8((uint8_t)((px * 2U) + sea->sun_phase));
            uint8_t aw2 = sin8((uint8_t)((px * 3U) - (uint8_t)(sea->sun_phase >> 1) + 64U));
            uint16_t aur = (uint16_t)aw1 * (uint16_t)aw2;
            if (aur > 28000U) {
                uint8_t at = (uint8_t)(((aur - 28000U) * 110U) / 37535U);
                sr = tn_lerp_u8(sr, 20U,  at);
                sg = tn_lerp_u8(sg, 195U, at);
                sb = tn_lerp_u8(sb, 155U, at);
            }
        }
    } else if (theme == TN_THEME_CUSTOM) {
        const tn_custom_theme_t *ct = tn_get_custom_theme();
        uint8_t                  t  = (uint8_t)(((uint16_t)px * 255U) / 150U);
        sr = tn_lerp_u8(ct->sky_left[0], ct->sky_right[0], t);
        sg = tn_lerp_u8(ct->sky_left[1], ct->sky_right[1], t);
        sb = tn_lerp_u8(ct->sky_left[2], ct->sky_right[2], t);
        rim_r = ct->cloud[0]; rim_g = ct->cloud[1]; rim_b = ct->cloud[2];
        cld_r = (uint8_t)((ct->cloud[0] * 3U) >> 2);
        cld_g = (uint8_t)((ct->cloud[1] * 3U) >> 2);
        cld_b = (uint8_t)((ct->cloud[2] * 3U) >> 2);
    } else if (theme == TN_THEME_DAWN) {
        /* Sakura Dawn: rose-gold horizon near Esc -> soft sakura pink -> misty lavender */
        if (px < 75U) {
            uint8_t t = (uint8_t)(((uint16_t)px * 255U) / 75U);
            sr = tn_lerp_u8(168, 145, t);
            sg = tn_lerp_u8(96,  64,  t);
            sb = tn_lerp_u8(88,  104, t);
        } else {
            uint8_t t = (uint8_t)(((uint16_t)(px - 75U) * 255U) / 75U);
            sr = tn_lerp_u8(145, 76,  t);
            sg = tn_lerp_u8(64,  48,  t);
            sb = tn_lerp_u8(104, 108, t);
        }
        rim_r = 255U; rim_g = 210U; rim_b = 190U;
        cld_r = 242U; cld_g = 226U; cld_b = 232U;
    } else {
        /* Sunset (default): golden-apricot -> coral-rose -> twilight plum */
        if (px < 75U) {
            uint8_t t = (uint8_t)(((uint16_t)px * 255U) / 75U);
            sr = tn_lerp_u8(152, 114, t);
            sg = tn_lerp_u8(70,  36,  t);
            sb = tn_lerp_u8(18,  46,  t);
        } else {
            uint8_t t = (uint8_t)(((uint16_t)(px - 75U) * 255U) / 75U);
            sr = tn_lerp_u8(114, 48, t);
            sg = tn_lerp_u8(36,  18, t);
            sb = tn_lerp_u8(46,  60, t);
        }
        if (py >= 8U) {
            sr = (sr <= 233U) ? (uint8_t)(sr + 22U) : 255U;
            sg = (sg <= 243U) ? (uint8_t)(sg + 12U) : 255U;
        }
        rim_r = 250U; rim_g = 196U; rim_b = 142U;
        cld_r = 232U; cld_g = 216U; cld_b = 204U;
    }

    /* Blend 3 discrete parallax clouds with sunlit/moonlit leading rim */
    int16_t px_q4 = (int16_t)((uint16_t)px << 4);
    for (uint8_t i = 0; i < SEA_NUM_CLOUDS; i++) {
        int16_t dy = (int16_t)py - (int16_t)sea->clouds[i].py;
        if (dy < -6 || dy > 6) {
            continue;
        }
        int32_t dx  = (int32_t)px_q4 - (int32_t)sea->clouds[i].x_q4;
        int32_t adx = (dx >= 0) ? dx : -dx;
        if (adx < (int32_t)sea->clouds[i].half_w) {
            uint32_t u = 256U - (((uint32_t)adx * 256U) / sea->clouds[i].half_w);
            uint8_t  c = (uint8_t)((u * u) >> 8);
            if (c > 230U) c = 230U;
            bool    lit_rim = (dx < 0);
            sr = tn_lerp_u8(sr, lit_rim ? rim_r : cld_r, c);
            sg = tn_lerp_u8(sg, lit_rim ? rim_g : cld_g, c);
            sb = tn_lerp_u8(sb, lit_rim ? rim_b : cld_b, c);
        }
    }

    *r = sr;
    *g = sg;
    *b = sb;
}

/* Dark Prussian-blue ocean shading with pelagic crests, whitecap foam & solar/lunar reflection glitter */
static inline void eval_ocean_rgb(const tn_seascape_ram_t *sea, tn_seascape_theme_t theme,
                                  int16_t depth_q4, int16_t lift_q4, uint8_t px, uint8_t py,
                                  uint8_t *r, uint8_t *g, uint8_t *b) {
    int16_t shimmer = (int16_t)sin8((uint8_t)((px * 3U) - sea->chop_phase + (py * 4U))) - 128;
    uint8_t or, og, ob;

    const tn_custom_theme_t *ct   = (theme == TN_THEME_CUSTOM) ? tn_get_custom_theme() : NULL;
    uint8_t                  ot_r = ct ? ct->ocean_top[0]  : 12U;
    uint8_t                  ot_g = ct ? ct->ocean_top[1]  : 62U;
    uint8_t                  ot_b = ct ? ct->ocean_top[2]  : 118U;
    uint8_t                  om_r = ct ? (uint8_t)((ct->ocean_top[0] + ct->ocean_deep[0]) >> 1) : 10U;
    uint8_t                  om_g = ct ? (uint8_t)((ct->ocean_top[1] + ct->ocean_deep[1]) >> 1) : 44U;
    uint8_t                  om_b = ct ? (uint8_t)((ct->ocean_top[2] + ct->ocean_deep[2]) >> 1) : 98U;
    uint8_t                  od_r = ct ? ct->ocean_deep[0] : 3U;
    uint8_t                  od_g = ct ? ct->ocean_deep[1] : 15U;
    uint8_t                  od_b = ct ? ct->ocean_deep[2] : 52U;

    if (depth_q4 < 85) {
        int32_t foam32 = ((int32_t)(lift_q4 - 50) * 255) / 230;
        if (foam32 < 0)   foam32 = 0;
        if (foam32 > 255) foam32 = 255;
        uint8_t foam = (uint8_t)foam32;

        uint8_t cr = tn_lerp_u8(ot_r, 236, foam);
        uint8_t cg = tn_lerp_u8(ot_g, 248, foam);
        uint8_t cb = tn_lerp_u8(ot_b, 255, foam);

        if (depth_q4 <= 0) {
            or = cr;
            og = cg;
            ob = cb;
        } else {
            uint8_t t = (uint8_t)(((uint16_t)depth_q4 * 255U) / 85U);
            or = tn_lerp_u8(cr, om_r, t);
            og = tn_lerp_u8(cg, om_g, t);
            ob = tn_lerp_u8(cb, om_b, t);
        }
    } else if (depth_q4 < 250) {
        uint8_t t   = (uint8_t)(((uint16_t)(depth_q4 - 85) * 255U) / 165U);
        uint8_t br  = tn_lerp_u8(om_r, od_r, t);
        uint8_t bg  = tn_lerp_u8(om_g, od_g, t);
        uint8_t bb  = tn_lerp_u8(om_b, od_b, t);
        int16_t cur = (int16_t)(shimmer >> 4) + (int16_t)(sea->typing_energy >> 8);
        int16_t ng  = (int16_t)bg + (cur >> 1);
        int16_t nb  = (int16_t)bb + cur;
        or = br;
        og = (ng < 4)  ? 4U  : ((ng > 220) ? 220U : (uint8_t)ng);
        ob = (nb < 10) ? 10U : ((nb > 240) ? 240U : (uint8_t)nb);
    } else {
        uint16_t d = (uint16_t)(depth_q4 - 250);
        if (d > 260U) d = 260U;
        uint8_t t  = (uint8_t)((d * 255U) / 260U);
        or = tn_lerp_u8(od_r, (uint8_t)(od_r >> 1), t);
        og = tn_lerp_u8(od_g, (uint8_t)(od_g >> 1), t);
        int16_t nb = (int16_t)tn_lerp_u8(od_b, (uint8_t)(od_b > 20U ? (od_b >> 1) : 12U), t) + (shimmer >> 5);
        ob = (nb < 8) ? 8U : ((nb > 240) ? 240U : (uint8_t)nb);
    }

    /* Sun / Moon reflection path glittering on ocean directly under Esc (px <= 54) */
    if (px <= 54U && depth_q4 >= -10 && depth_q4 < 220) {
        uint8_t glint_wave = sin8((uint8_t)((px * 6U) - (uint8_t)(sea->chop_phase * 2U) + (py * 5U)));
        if (glint_wave > 155U) {
            uint16_t prox_x = (uint16_t)(54U - px);
            uint16_t prox_d = (uint16_t)(220 - (depth_q4 < 0 ? 0 : depth_q4));
            uint16_t g_amt  = (uint16_t)(((uint32_t)(glint_wave - 155U) * prox_x * prox_d) / (100U * 54U * 2U));
            if (g_amt > 135U) g_amt = 135U;
            uint8_t gr = ct ? ct->glint[0] : ((theme == TN_THEME_NIGHT) ? 210U : 255U);
            uint8_t gg = ct ? ct->glint[1] : ((theme == TN_THEME_NIGHT) ? 225U : ((theme == TN_THEME_DAWN) ? 190U : 178U));
            uint8_t gb = ct ? ct->glint[2] : ((theme == TN_THEME_NIGHT) ? 255U : ((theme == TN_THEME_DAWN) ? 165U : 72U));
            or = tn_lerp_u8(or, gr, (uint8_t)g_amt);
            og = tn_lerp_u8(og, gg, (uint8_t)g_amt);
            ob = tn_lerp_u8(ob, gb, (uint8_t)g_amt);
        }
    }

    *r = or;
    *g = og;
    *b = ob;
}

/* O(1) bitmask-gated tactile keypress splash lookup */
static inline uint8_t sample_splash_energy(const tn_seascape_ram_t *sea, uint8_t px, uint8_t py) {
    uint8_t col = px / 10U;
    if (col > 15U) col = 15U;
    if ((sea->splash_col_mask & (uint16_t)(1U << col)) == 0U) {
        return 0U; /* Fast-path exit in 1 check when no splash is near this column */
    }

    uint8_t best = 0U;
    for (uint8_t i = 0; i < SEA_MAX_SPLASHES; i++) {
        uint8_t e = sea->splashes[i].energy;
        if (e == 0U) {
            continue;
        }
        int16_t dx   = (int16_t)px - (int16_t)sea->splashes[i].px;
        int16_t dy   = (int16_t)py - (int16_t)sea->splashes[i].py;
        int16_t dist = ((dx >= 0) ? dx : -dx) + ((dy >= 0) ? dy : -dy);
        if (dist <= 16) {
            uint8_t contrib = (uint8_t)(((uint16_t)e * (uint16_t)(16 - dist)) >> 4);
            if (contrib > best) {
                best = contrib;
            }
        }
    }
    return best;
}

/* Render Mode C (Normal Mode) living seascape at an LED's exact physical (x, y) */
static inline void render_seascape_led(const tn_seascape_ram_t *sea, tn_seascape_theme_t theme,
                                       uint8_t row, uint8_t col, uint8_t led_idx, uint8_t brightness,
                                       uint8_t *r, uint8_t *g, uint8_t *b) {
    /* Esc (0,0): Golden Sun (Sunset), Pale Silver Moon (Night), or Rose-Gold Sun (Dawn) */
    if (row == 0 && col == 0) {
        uint8_t pulse = sin8(sea->sun_phase);
        uint8_t sr, sg, sb;
        if (theme == TN_THEME_CUSTOM) {
            const tn_custom_theme_t *ct = tn_get_custom_theme();
            sr = tn_lerp_u8((uint8_t)((ct->sun[0] * 3U) >> 2), ct->sun[0], pulse);
            sg = tn_lerp_u8((uint8_t)((ct->sun[1] * 3U) >> 2), ct->sun[1], pulse);
            sb = tn_lerp_u8((uint8_t)((ct->sun[2] * 3U) >> 2), ct->sun[2], pulse);
        } else if (theme == TN_THEME_NIGHT) {
            sr = tn_lerp_u8(195, 228, pulse);
            sg = tn_lerp_u8(210, 238, pulse);
            sb = tn_lerp_u8(240, 255, pulse);
        } else if (theme == TN_THEME_DAWN) {
            sr = tn_lerp_u8(235, 255, pulse);
            sg = tn_lerp_u8(170, 205, pulse);
            sb = tn_lerp_u8(120, 155, pulse);
        } else {
            sr = tn_lerp_u8(232, 255, pulse);
            sg = tn_lerp_u8(152, 192, pulse);
            sb = tn_lerp_u8(24,  54,  pulse);
        }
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

    int16_t s1        = (int16_t)sin8((uint8_t)((px * 2U) - sea->swell_phase)) - 128;
    int16_t s2        = (int16_t)sin8((uint8_t)((px * 4U) - sea->chop_phase)) - 128;
    int16_t amb_scale = (int16_t)(34 + (sea->typing_energy >> 4));
    int32_t lift_q4   = (((int32_t)s1 * amb_scale) >> 7) + (((int32_t)s2 * (amb_scale >> 1)) >> 7) + (int32_t)(sea->typing_energy >> 4);
    if (lift_q4 < -30) lift_q4 = -30;

    for (uint8_t i = 0; i < SEA_MAX_WAVES; i++) {
        if (!sea->waves[i].active) {
            continue;
        }
        int32_t dx = (int32_t)px_q4 - (int32_t)sea->waves[i].pos_q4;
        if (dx >= -(int32_t)sea->waves[i].w_back && dx <= (int32_t)sea->waves[i].w_front) {
            uint16_t span = (dx >= 0) ? sea->waves[i].w_front : sea->waves[i].w_back;
            uint16_t adx  = (uint16_t)((dx >= 0) ? dx : -dx);
            uint32_t u    = 256U - (((uint32_t)adx * 256U) / span);
            uint32_t hump = (u * u) >> 8;
            lift_q4 += ((int32_t)sea->waves[i].amp_q4 * (int32_t)hump) >> 8;
        }
    }

    int16_t surf_y_q4 = (int16_t)(SEA_BASE_WATER_Q4 - lift_q4);
    if (surf_y_q4 < -10) surf_y_q4 = -10;

    int16_t depth_q4 = (int16_t)(py_q4 - surf_y_q4);
    uint8_t out_r, out_g, out_b;
    bool    in_sky = false;

    if (depth_q4 <= -65) {
        eval_sky_rgb(sea, theme, px, py, &out_r, &out_g, &out_b);
        in_sky = true;
    } else if (depth_q4 < -10) {
        uint8_t sky_r, sky_g, sky_b, sea_r, sea_g, sea_b;
        eval_sky_rgb(sea, theme, px, py, &sky_r, &sky_g, &sky_b);
        eval_ocean_rgb(sea, theme, 0, (int16_t)lift_q4, px, py, &sea_r, &sea_g, &sea_b);
        uint8_t blend = (uint8_t)(((uint16_t)(depth_q4 + 65) * 255U) / 55U);
        out_r = tn_lerp_u8(sky_r, sea_r, blend);
        out_g = tn_lerp_u8(sky_g, sea_g, blend);
        out_b = tn_lerp_u8(sky_b, sea_b, blend);
    } else {
        eval_ocean_rgb(sea, theme, depth_q4, (int16_t)lift_q4, px, py, &out_r, &out_g, &out_b);
    }

    uint8_t splash = sample_splash_energy(sea, px, py);
    if (splash > 0U) {
        uint8_t st = (uint8_t)(((uint16_t)splash * 175U) >> 8);
        if (in_sky) {
            uint8_t sr = (theme == TN_THEME_NIGHT) ? 215U : 255U;
            uint8_t sg = (theme == TN_THEME_NIGHT) ? 230U : 205U;
            uint8_t sb = (theme == TN_THEME_NIGHT) ? 255U : 145U;
            out_r = tn_lerp_u8(out_r, sr, st);
            out_g = tn_lerp_u8(out_g, sg, st);
            out_b = tn_lerp_u8(out_b, sb, st);
        } else {
            out_r = tn_lerp_u8(out_r, 110U, st);
            out_g = tn_lerp_u8(out_g, 232U, st);
            out_b = tn_lerp_u8(out_b, 248U, st);
        }
    }

    /* Gentle Rain droplet shimmer in sky (only when Fn + R rain is ON) */
    if (in_sky && tn_is_rain_enabled()) {
        for (uint8_t i = 0; i < SEA_MAX_RAIN; i++) {
            if (!sea->rain[i].active) continue;
            int16_t dx = (int16_t)px - (int16_t)sea->rain[i].px;
            int16_t dy = (int16_t)py_q4 - sea->rain[i].y_q4;
            if (dx >= -6 && dx <= 6 && dy >= -96 && dy <= 96) {
                out_r = tn_lerp_u8(out_r, 165U, 155U);
                out_g = tn_lerp_u8(out_g, 225U, 155U);
                out_b = tn_lerp_u8(out_b, 255U, 155U);
                break;
            }
        }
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

/* Static CS2 Tactical color map + Expanded GSI (HP/Ammo/Flash) + Unified Movement Trainer HUD */
static inline void get_cs_tactical_color(const tn_game_ram_t *game, uint8_t row, uint8_t col, uint8_t scale,
                                         uint8_t *r, uint8_t *g, uint8_t *b) {
    const mt_state_t       *mt    = &game->mt;
    const tn_cs2_gsi_ext_t *gsi   = &game->gsi;
    bool                    pulse = ((sync_timer_read32() / 220U) & 1U) == 0U;
    uint8_t                 cr = 0, cg = 4, cb = 14;

    if (row == 0) {
        if (col == 0) {
            if (gsi->hp_pct > 0U && gsi->hp_pct <= 25U && pulse) {
                cr = 255; cg = 20; cb = 20; /* Low HP (<25%) danger pulse on Esc */
            } else {
                cr = 168; cg = 124; cb = 62; /* Esc: Balanced Warm Boat Ochre */
            }
        } else if (col >= 1 && col <= 12 && vis_c4_leds_lit > 0) {
            if (col <= vis_c4_leds_lit) {
                /* Split C4 warning threshold: <=2 LEDs (~5s) with defuse kit, <=3 LEDs (~10s) without kit */
                uint8_t danger_leds = gsi->has_defuse_kit ? 2U : 3U;
                if (vis_c4_leds_lit <= danger_leds) {
                    cr = 255; cg = 30; cb = 30; /* Danger red */
                } else {
                    cr = 230; cg = 145; cb = 56; /* Planted warm amber */
                }
            }
        }
    } else if (row == 1) {
        if (col == 0 && gsi->hp_pct > 0U && gsi->hp_pct <= 25U && pulse) {
            cr = 255; cg = 20; cb = 20; /* Low HP companion pulse on ~ */
        } else if (col >= 1 && col <= 3) {
            bool active = (vis_active_slot == col);
            cr = active ? 232 : 42;
            cg = active ? 244 : 123;
            cb = active ? 248 : 136;
        } else if (col == 4) {
            cr = 200; cg = 235; cb = 255;
        } else if (col == 5) {
            cr = 230; cg = 145; cb = 56;
        }
    } else if (row == 2) {
        if (col == 0) {
            cr = 30; cg = 80; cb = 100;
        } else if (col == 2) {
            if (vis_key_w_held && vis_key_s_held) {
                if (vis_last_ws == 1) { cr = 0;  cg = 235; cb = 255; }
                else                  { cr = 10; cg = 35;  cb = 70;  }
            } else if (vis_key_w_held) {
                cr = 232; cg = 250; cb = 255;
            } else {
                cr = 175; cg = 212; cb = 225;
            }
        } else if (col == 1 || col == 3) {
            cr = 165; cg = 215; cb = 240;
        } else if (col == 4) {
            if (gsi->ammo_low && pulse) {
                cr = 255; cg = 20; cb = 20; /* Low magazine (<25%) reload pulse on R */
            } else {
                cr = 190; cg = 45; cb = 45;
            }
        } else if (col == 14) {
            cr = 28; cg = 165; cb = 195; /* End (2,14): Mode A Tactical Active pip */
        }
    } else if (row == 3) {
        if (col == 2) {
            if (vis_key_w_held && vis_key_s_held) {
                if (vis_last_ws == 2) { cr = 0;  cg = 235; cb = 255; }
                else                  { cr = 10; cg = 35;  cb = 70;  }
            } else if (vis_key_s_held) {
                cr = 232; cg = 250; cb = 255;
            } else {
                cr = 175; cg = 212; cb = 225;
            }
        } else if (col == 1) {
            if (vis_key_a_held && vis_key_d_held) {
                if (vis_last_strafe == 1) { cr = 0;  cg = 235; cb = 255; }
                else                      { cr = 10; cg = 35;  cb = 70;  }
            } else if (vis_key_a_held) {
                cr = 232; cg = 250; cb = 255;
            } else {
                cr = 175; cg = 212; cb = 225;
            }
        } else if (col == 3) {
            if (vis_key_a_held && vis_key_d_held) {
                if (vis_last_strafe == 2) { cr = 0;  cg = 235; cb = 255; }
                else                      { cr = 10; cg = 35;  cb = 70;  }
            } else if (vis_key_d_held) {
                cr = 232; cg = 250; cb = 255;
            } else {
                cr = 175; cg = 212; cb = 225;
            }
        } else if (col == 4) {
            cr = 165; cg = 215; cb = 240;
        } else if (col == 5) {
            cr = 195; cg = 148; cb = 78;
        }
    } else if (row == 4) {
        if (col == 0) {
            cr = 185; cg = 220; cb = 235;
        } else if (col >= 1 && col <= 4) {
            cr = 145; cg = 205; cb = 235;
        } else if (col == 5) {
            cr = 215; cg = 136; cb = 52;
        }
    } else if (row == 5) {
        if (col == 0) {
            if (mt->ctrl_held) { cr = 255; cg = 228; cb = 135; }
            else               { cr = 185; cg = 220; cb = 235; }
        } else if (col == 3) {
            cr = 185; cg = 220; cb = 235;
        } else if (col == 1) {
            cr = 0; cg = 0; cb = 0;
        }
    }

    /* Unified CS2 Movement Trainer HUD */
    if (mt->trainer_on) {
        if (row == 1 && col == 14) {
            cr = 145; cg = 45; cb = 255;
        } else if (row == 3 && col == 13) {
            if (mt->strafe_grade && timer_elapsed32(mt->strafe_fb_ts) < 280U) {
                apply_grade_rgb(mt->strafe_grade, &cr, &cg, &cb);
            } else {
                cr = 18; cg = 30; cb = 45;
            }
        } else if (row == 4 && col == 13) {
            if (mt->cj_grade && timer_elapsed32(mt->cj_fb_ts) < 350U) {
                apply_grade_rgb(mt->cj_grade, &cr, &cg, &cb);
            } else {
                cr = 18; cg = 30; cb = 45;
            }
        }

        if (row == 0 && col >= 1 && col <= 12 && vis_c4_leds_lit == 0 && mt->bhop_airborne) {
            uint32_t elapsed = timer_elapsed32(mt->bhop_takeoff_ts);
            uint32_t target  = mt->ctrl_held ? BHOP_AIRTIME_CROUCH_MS : BHOP_AIRTIME_STAND_MS;
            if (elapsed <= target + 120U) {
                if (elapsed > target + 28U) {
                    cr = 255; cg = 25; cb = 25;
                } else if (elapsed + 28U >= target) {
                    cr = 0; cg = 255; cb = 110;
                } else {
                    uint8_t filled = (uint8_t)(((elapsed * 12U) / target) + 1U);
                    if (filled > 11U) {
                        filled = 11U;
                    }
                    if (col <= filled) {
                        if (col <= 7U) { cr = 0;   cg = 150; cb = 255; }
                        else           { cr = 255; cg = 170; cb = 0;   }
                    }
                }
            }
        }

        if (row == 5 && col == 3) {
            if (mt->bhop_grade && timer_elapsed32(mt->bhop_fb_ts) < 240U) {
                if (mt->bhop_grade == MT_GRADE_PERF && mt->bhop_streak >= 3U) {
                    cr = 115; cg = 255; cb = 65;
                } else {
                    apply_grade_rgb(mt->bhop_grade, &cr, &cg, &cb);
                }
            } else if (mt->bhop_airborne && mt->spc_held && timer_elapsed32(mt->bhop_takeoff_ts) > 580U) {
                cr = 255; cg = 150; cb = 0;
            }
        }
    }

    /* Live CS2 Flashbang blind wash across upper rows (0..1) */
    if (gsi->flash_lvl > 20U && row <= 1U) {
        uint8_t ft = (uint8_t)(((uint16_t)gsi->flash_lvl * 190U) >> 8);
        cr = tn_lerp_u8(cr, 255U, ft);
        cg = tn_lerp_u8(cg, 255U, ft);
        cb = tn_lerp_u8(cb, 255U, ft);
    }

    /* Live CS2 Kill Confirmation 400 ms emerald edge highlight on outer columns */
    if (gsi->kill_pulse_on) {
        uint32_t kdt = sync_timer_elapsed32(gsi->kill_pulse_ts);
        if (kdt < 400U) {
            bool right_edge = (row == 0 && col == 13) || (row == 1 && col == 14) ||
                              (row == 2 && col == 14) || (row == 3 && col == 13) ||
                              (row == 4 && col == 13);
            if (col == 0 || right_edge) {
                uint8_t kt = (uint8_t)(((400U - kdt) * 200U) / 400U);
                cr = tn_lerp_u8(cr, 20U,  kt);
                cg = tn_lerp_u8(cg, 255U, kt);
                cb = tn_lerp_u8(cb, 120U, kt);
            }
        }
    }

    *r = (uint8_t)(((uint16_t)cr * scale) >> 8);
    *g = (uint8_t)(((uint16_t)cg * scale) >> 8);
    *b = (uint8_t)(((uint16_t)cb * scale) >> 8);
}

static bool KANAGAWA_TACTICAL(effect_params_t *params) {
    RGB_MATRIX_USE_LIMITS(led_min, led_max);

    if (tn_is_rgb_user_off()) {
        for (uint8_t i = led_min; i < led_max; i++) {
            rgb_matrix_set_color(i, 0, 0, 0);
        }
        return rgb_matrix_check_finished_leds(led_max);
    }

    uint8_t brightness     = tn_get_effective_brightness();
    bool    show_tactical  = (vis_hw_game_mode && vis_ghub_game_active && g_tn_ram_owner == TN_RAM_GAME);
    bool    show_game_idle = (vis_hw_game_mode && !vis_ghub_game_active && g_tn_ram_owner == TN_RAM_GAME);

    if (led_min == 0 && g_tn_ram_owner == TN_RAM_SEASCAPE) {
        step_seascape_physics(&g_tn_mode_ram.sea);
    }

    uint8_t             idle_b     = show_game_idle ? sin8((uint8_t)(sync_timer_read32() >> 5)) : 0U;
    tn_seascape_theme_t theme      = tn_get_seascape_theme();
    tn_seascape_theme_t prev_theme = theme;
    uint8_t             xf_alpha   = tn_get_xfade_alpha(&prev_theme);
    bool                theme_xf   = (xf_alpha < 255U && prev_theme != theme && g_tn_ram_owner == TN_RAM_SEASCAPE);
    if (xf_alpha < 255U && !theme_xf) {
        /* Smooth 350 ms ramp-in when switching Standard <-> Game Mode */
        brightness = (uint8_t)(((uint16_t)brightness * (uint16_t)(64U + ((xf_alpha * 191U) >> 8))) >> 8);
    }

    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        for (uint8_t c = 0; c < MATRIX_COLS; c++) {
            uint8_t led_idx = g_led_config.matrix_co[r][c];
            if (led_idx == NO_LED || led_idx < led_min || led_idx >= led_max) {
                continue;
            }

            uint8_t out_r = 0, out_g = 0, out_b = 0;

            if (show_tactical) {
                get_cs_tactical_color(&g_tn_mode_ram.game, r, c, brightness, &out_r, &out_g, &out_b);
            } else if (show_game_idle) {
                if (r == 0 && c == 0) {
                    out_r = (uint8_t)(((uint16_t)110 * brightness) >> 8);
                    out_g = (uint8_t)(((uint16_t)80  * brightness) >> 8);
                    out_b = (uint8_t)(((uint16_t)38  * brightness) >> 8);
                } else if (g_tn_mode_ram.game.mt.trainer_on && r == 1 && c == 14) {
                    out_r = (uint8_t)(((uint16_t)105 * brightness) >> 8);
                    out_g = (uint8_t)(((uint16_t)30  * brightness) >> 8);
                    out_b = (uint8_t)(((uint16_t)195 * brightness) >> 8);
                } else if (r == 2 && c == 14) {
                    out_r = (uint8_t)(((uint16_t)14 * brightness) >> 8);
                    out_g = (uint8_t)(((uint16_t)48 * brightness) >> 8);
                    out_b = (uint8_t)(((uint16_t)64 * brightness) >> 8);
                } else {
                    uint8_t br = tn_lerp_u8(3,  6,  idle_b);
                    uint8_t bg = tn_lerp_u8(12, 20, idle_b);
                    uint8_t bb = tn_lerp_u8(40, 58, idle_b);
                    out_r = (uint8_t)(((uint16_t)br * brightness) >> 8);
                    out_g = (uint8_t)(((uint16_t)bg * brightness) >> 8);
                    out_b = (uint8_t)(((uint16_t)bb * brightness) >> 8);
                }
            } else if (g_tn_ram_owner == TN_RAM_SEASCAPE) {
                render_seascape_led(&g_tn_mode_ram.sea, theme, r, c, led_idx, brightness, &out_r, &out_g, &out_b);
                if (theme_xf) {
                    uint8_t pr = 0, pg = 0, pb = 0;
                    render_seascape_led(&g_tn_mode_ram.sea, prev_theme, r, c, led_idx, brightness, &pr, &pg, &pb);
                    out_r = tn_lerp_u8(pr, out_r, xf_alpha);
                    out_g = tn_lerp_u8(pg, out_g, xf_alpha);
                    out_b = tn_lerp_u8(pb, out_b, xf_alpha);
                }
            }

            rgb_matrix_set_color(led_idx, out_r, out_g, out_b);
        }
    }

    return rgb_matrix_check_finished_leds(led_max);
}

#endif /* RGB_MATRIX_CUSTOM_EFFECT_IMPLS */
