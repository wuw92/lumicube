/*
 * LumiCube V5 — Sealed Floating Flame ("被封印的微火")
 *
 * Real 88x120 dual-channel fluid advection + curl turbulence simulation (heat + smoke)
 * bilinearly upscaled 3x to 264x360 centered on a pure #000000 NPBS prism background.
 * No wick, no candle: pure floating fire that bends & blows out into curling silver-blue
 * smoke when you blow on the prism, and re-ignites with golden flint sparks on a desk tap.
 */
#include "flame.h"
#include "gfx.h"
#include <math.h>
#include <string.h>

static uint32_t s_frng = 0x9E3779B9u;
static float frand_f(void) {
    s_frng = s_frng * 1664525u + 1013904223u;
    return (float)((s_frng >> 8) & 0xFFFFu) / 65535.0f;
}

static void build_palettes(flame_state_t *st) {
    for (int i = 0; i < 256; i++) {
        /* Hard black-crush below 24 so NPBS prism stays pure invisible glass */
        if (i < 24) {
            st->lut[0][i] = 0;
            st->lut[1][i] = 0;
            st->lut[2][i] = 0;
            continue;
        }
        float t = (float)(i - 24) / 231.0f; /* 0..1 */

        /* 0: Amber Real Fire (crimson -> molten orange -> incandescent white-gold) */
        float r0 = fminf(1.0f, powf(t, 0.55f) * 1.45f);
        float g0 = fminf(1.0f, powf(fmaxf(0.0f, t - 0.14f) / 0.86f, 1.35f) * 1.25f);
        float b0 = fminf(1.0f, powf(fmaxf(0.0f, t - 0.58f) / 0.42f, 1.9f) * 1.05f);
        st->lut[0][i] = gfx_rgb565((uint8_t)(r0 * 255), (uint8_t)(g0 * 255), (uint8_t)(b0 * 255));

        /* 1: Spirit Cyan (abyssal indigo -> electric teal -> incandescent ice-white) */
        float r1 = fminf(1.0f, powf(fmaxf(0.0f, t - 0.46f) / 0.54f, 1.55f) * 1.05f);
        float g1 = fminf(1.0f, powf(fmaxf(0.0f, t - 0.08f) / 0.92f, 1.05f) * 1.22f);
        float b1 = fminf(1.0f, powf(t, 0.52f) * 1.40f);
        st->lut[1][i] = gfx_rgb565((uint8_t)(r1 * 255), (uint8_t)(g1 * 255), (uint8_t)(b1 * 255));

        /* 2: Amethyst Flame (deep plum -> vivid orchid-violet -> rose-white) */
        float r2 = fminf(1.0f, powf(t, 0.62f) * 1.32f);
        float g2 = fminf(1.0f, powf(fmaxf(0.0f, t - 0.45f) / 0.55f, 1.5f) * 1.05f);
        float b2 = fminf(1.0f, powf(t, 0.50f) * 1.45f);
        st->lut[2][i] = gfx_rgb565((uint8_t)(r2 * 255), (uint8_t)(g2 * 255), (uint8_t)(b2 * 255));
    }
}

void flame_init(flame_state_t *st) {
    if (!st) return;
    memset(st, 0, sizeof(*st));
    build_palettes(st);
    st->mode = FLAME_STATE_BURNING;
    st->ember_glow = 1.0f;
    st->initialized = true;
}

void flame_ignite(flame_state_t *st) {
    if (!st) return;
    st->mode = FLAME_STATE_BURNING;
    st->blow_hold_s = 0.0f;
    st->ignite_flash = 1.0f;
    st->ember_glow = 1.0f;

    /* Burst 20 bright flint sparks from floating core */
    for (int i = 0; i < 20; i++) {
        flame_spark_t *sp = &st->sp[i];
        float a = frand_f() * 6.2831853f;
        float spd = 55.0f + frand_f() * 145.0f;
        sp->x = 240.0f + (frand_f() - 0.5f) * 14.0f;
        sp->y = 318.0f + (frand_f() - 0.5f) * 14.0f;
        sp->vx = cosf(a) * spd;
        sp->vy = sinf(a) * spd - 45.0f;
        sp->max_life = 0.55f + frand_f() * 0.75f;
        sp->life = sp->max_life;
        sp->size = 1.6f + frand_f() * 1.8f;
        sp->is_flint = true;
    }

    /* Seed immediate spherical fuel bloom */
    const int cx = FLAME_GRID_W / 2, cy = 92;
    for (int y = cy - 14; y <= cy + 12; y++) {
        for (int x = cx - 14; x <= cx + 14; x++) {
            if (x < 1 || x >= FLAME_GRID_W - 1 || y < 1 || y >= FLAME_GRID_H - 1) continue;
            float d = sqrtf((float)((x - cx) * (x - cx) + (y - cy) * (y - cy)));
            if (d < 13.0f) {
                st->heat[y * FLAME_GRID_W + x] = fmaxf(st->heat[y * FLAME_GRID_W + x], (1.0f - d / 13.0f) * 1.35f);
            }
        }
    }
}

void flame_extinguish(flame_state_t *st) {
    if (!st || st->mode == FLAME_STATE_EXTINGUISHED) return;
    st->mode = FLAME_STATE_EXTINGUISHED;
    st->blow_hold_s = 0.0f;
    st->ember_glow = 1.0f;
    /* Convert living flame heat directly into curling smoke plume */
    const int n = FLAME_GRID_W * FLAME_GRID_H;
    for (int i = 0; i < n; i++) {
        st->smoke[i] = fminf(1.2f, st->smoke[i] + st->heat[i] * 0.85f);
        st->heat[i] *= 0.20f;
    }
    /* Scatter blown sparks sideways */
    float dir = (st->wind_x >= 0.0f) ? 1.0f : -1.0f;
    for (int i = 0; i < 14; i++) {
        flame_spark_t *sp = &st->sp[i];
        sp->x = 240.0f + (frand_f() - 0.5f) * 28.0f;
        sp->y = 300.0f - frand_f() * 60.0f;
        sp->vx = dir * (90.0f + frand_f() * 140.0f);
        sp->vy = -30.0f - frand_f() * 80.0f;
        sp->max_life = 0.45f + frand_f() * 0.65f;
        sp->life = sp->max_life;
        sp->size = 1.3f + frand_f() * 1.5f;
        sp->is_flint = false;
    }
}

static inline float sample_bilinear(const float *g, float fx, float fy) {
    if (fx < 0.0f) fx = 0.0f; else if (fx > (float)(FLAME_GRID_W - 2)) fx = (float)(FLAME_GRID_W - 2);
    if (fy < 0.0f) fy = 0.0f; else if (fy > (float)(FLAME_GRID_H - 2)) fy = (float)(FLAME_GRID_H - 2);
    int x0 = (int)fx, y0 = (int)fy;
    float tx = fx - (float)x0, ty = fy - (float)y0;
    const float *r0 = g + y0 * FLAME_GRID_W + x0;
    const float *r1 = r0 + FLAME_GRID_W;
    float a = r0[0] + (r0[1] - r0[0]) * tx;
    float b = r1[0] + (r1[1] - r1[0]) * tx;
    return a + (b - a) * ty;
}

void flame_step_and_render(flame_state_t *st, uint16_t *fb,
                           float dt_sec, float t_sec,
                           const flame_input_t *in) {
    if (!st || !fb || !in) return;
    if (!st->initialized) flame_init(st);
    if (dt_sec < 0.005f) dt_sec = 0.005f;
    if (dt_sec > 0.07f)  dt_sec = 0.07f;

    st->chem_id = in->chem_id % 3;

    /* Blow-out & tap-ignite state transitions */
    float blow = in->mic_blow;
    if (blow < 0.0f) blow = 0.0f; else if (blow > 1.0f) blow = 1.0f;

    if (st->mode == FLAME_STATE_BURNING) {
        if (blow > 0.56f) {
            st->blow_hold_s += dt_sec;
            if (st->blow_hold_s >= 0.22f) {
                flame_extinguish(st);
            }
        } else {
            st->blow_hold_s = fmaxf(0.0f, st->blow_hold_s - dt_sec * 1.5f);
        }
    } else {
        st->ember_glow *= expf(-0.32f * dt_sec);
        if (in->tap_trigger) {
            flame_ignite(st);
        }
    }
    st->ignite_flash *= expf(-5.5f * dt_sec);

    /* Smoothed wind force */
    float wind_dir = (fabsf(in->mic_pan) > 0.12f) ? ((in->mic_pan > 0.0f) ? 1.0f : -1.0f) : 1.0f;
    float target_wind = blow * 2.85f * wind_dir + sinf(t_sec * 1.9f) * 0.16f + in->mic_energy * 0.35f * sinf(t_sec * 7.5f);
    st->wind_x += (target_wind - st->wind_x) * fminf(1.0f, dt_sec * 9.0f);

    /* 1. Inject floating fuel (burning) OR dying ember wisp (extinguished) */
    const float fcx = (float)(FLAME_GRID_W / 2) + sinf(t_sec * 3.1f) * 1.4f;
    const float fcy = 92.0f;

    if (st->mode == FLAME_STATE_BURNING) {
        float breath = 1.15f + 0.11f * sinf(t_sec * 4.8f) + 0.07f * sinf(t_sec * 10.9f) + st->ignite_flash * 0.55f;
        /* Smooth, lush teardrop belly floating in crystal glass */
        float rad_x = 15.5f * (1.0f - blow * 0.20f);
        float rad_y = 14.5f * (1.0f - blow * 0.16f);
        int x_min = (int)(fcx - rad_x - 2.0f), x_max = (int)(fcx + rad_x + 2.0f);
        for (int y = 74; y <= 110; y++) {
            float dy = ((float)y - fcy) / rad_y;
            for (int x = x_min; x <= x_max; x++) {
                if (x < 2 || x >= FLAME_GRID_W - 2) continue;
                float dx = ((float)x - fcx) / rad_x;
                float d2 = dx * dx + dy * dy;
                if (d2 < 1.0f) {
                    float turb = 0.94f + 0.10f * sinf((float)x * 0.22f + t_sec * 7.5f - (float)y * 0.18f);
                    float fuel = powf(1.0f - d2, 0.78f) * breath * turb;
                    float *cell = &st->heat[y * FLAME_GRID_W + x];
                    if (fuel > *cell) *cell = fuel;
                }
            }
        }
    } else if (st->ember_glow > 0.03f) {
        /* Lush sinuous curling smoke ribbon rising from dying floating ember */
        float ex = fcx + sinf(t_sec * 2.6f) * 2.5f;
        float ey = fcy - 2.0f;
        for (int dy = -5; dy <= 5; dy++) {
            for (int dx = -5; dx <= 5; dx++) {
                float d = sqrtf((float)(dx * dx + dy * dy));
                if (d < 5.0f) {
                    int gx = (int)ex + dx, gy = (int)ey + dy;
                    if (gx > 1 && gx < FLAME_GRID_W - 2 && gy > 1 && gy < FLAME_GRID_H - 2) {
                        int idx = gy * FLAME_GRID_W + gx;
                        float s_in = (1.0f - d / 5.0f) * fminf(1.1f, st->ember_glow * 1.25f);
                        if (s_in > st->smoke[idx]) st->smoke[idx] = s_in;
                    }
                }
            }
        }
    }

    /* 2. Advect heat & smoke upward with buoyancy + curl turbulence + blow wind */
    float step_scale = dt_sec * 25.0f; /* tuned for 25fps nominal */
    for (int y = 1; y < FLAME_GRID_H - 1; y++) {
        float yf = (float)y;
        float height_frac = fmaxf(0.0f, (fcy - yf) / 86.0f); /* 0 at core, 1 at top */
        for (int x = 1; x < FLAME_GRID_W - 1; x++) {
            float xf = (float)x;
            int idx = y * FLAME_GRID_W + x;

            /* Curl-like organic multi-octave vortex drift */
            float curl = sinf(yf * 0.135f - t_sec * 6.2f) * cosf(xf * 0.11f + t_sec * 2.8f) * (1.15f + height_frac * 2.1f)
                       + sinf(yf * 0.25f - t_sec * 10.4f + xf * 0.17f) * 0.72f;

            /* Natural flame tapers gracefully toward licking tip */
            float pinch = (xf - fcx) * (0.016f + 0.022f * height_frac);

            /* Heat advection */
            float h_cur = st->heat[idx];
            float vx = (curl + st->wind_x * (0.48f + height_frac * 1.45f) - pinch) * step_scale;
            float vy = (1.65f + h_cur * 1.45f + height_frac * 0.65f) * step_scale;
            float h_adv = sample_bilinear(st->heat, xf - vx, yf + vy);
            float cool = (st->mode == FLAME_STATE_BURNING)
                       ? (0.024f + 0.026f * height_frac + blow * 0.018f)
                       : 0.12f;
            float h_new = h_adv * (1.0f - cool * step_scale) - 0.005f * step_scale;
            if (h_new < 0.0f) h_new = 0.0f;
            if (h_new > 1.45f) h_new = 1.45f;
            st->heat_tmp[idx] = h_new;

            /* Smoke advection (graceful S-curve rising vortex ribbon) */
            float scurl = sinf(yf * 0.105f - t_sec * 2.9f) * (1.85f + height_frac * 2.8f)
                        + cosf(yf * 0.19f - t_sec * 4.8f + xf * 0.11f) * 0.95f;
            float svx = (scurl + st->wind_x * 0.85f) * step_scale;
            float svy = (1.45f + height_frac * 0.65f) * step_scale;
            float s_adv = sample_bilinear(st->smoke, xf - svx, yf + svy);
            float s_new = s_adv * (1.0f - (0.012f + 0.014f * height_frac) * step_scale) - 0.0012f * step_scale;
            /* Soft boundary feather so smoke/fire NEVER hits a hard rectangular clip line */
            if (x < 10) s_new *= (float)x / 10.0f;
            else if (x > FLAME_GRID_W - 11) s_new *= (float)(FLAME_GRID_W - 1 - x) / 10.0f;
            if (y < 10) s_new *= (float)y / 10.0f;
            if (x < 10) h_new *= (float)x / 10.0f;
            else if (x > FLAME_GRID_W - 11) h_new *= (float)(FLAME_GRID_W - 1 - x) / 10.0f;
            if (y < 10) h_new *= (float)y / 10.0f;
            if (s_new < 0.0f) s_new = 0.0f;
            st->heat_tmp[idx] = h_new;
            st->smoke_tmp[idx] = s_new;
        }
    }
    memcpy(st->heat, st->heat_tmp, sizeof(st->heat));
    memcpy(st->smoke, st->smoke_tmp, sizeof(st->smoke));

    /* 3. Render pure-black NPBS hologram via fast 3x bilinear upscale (88x120 -> 264x360) */
    gfx_clear(fb);

    const int ox = (PANEL_WIDTH  - FLAME_GRID_W * 3) / 2; /* 108 */
    const int oy = (PANEL_HEIGHT - FLAME_GRID_H * 3) / 2; /* 60 */
    const uint16_t *pal = st->lut[st->chem_id];

    for (int gy = 0; gy < FLAME_GRID_H - 1; gy++) {
        const float *hr0 = st->heat  + gy * FLAME_GRID_W;
        const float *hr1 = hr0 + FLAME_GRID_W;
        const float *sr0 = st->smoke + gy * FLAME_GRID_W;
        const float *sr1 = sr0 + FLAME_GRID_W;

        for (int gx = 0; gx < FLAME_GRID_W - 1; gx++) {
            float h00 = hr0[gx], h10 = hr0[gx + 1], h01 = hr1[gx], h11 = hr1[gx + 1];
            float s00 = sr0[gx], s10 = sr0[gx + 1], s01 = sr1[gx], s11 = sr1[gx + 1];
            /* Skip completely empty pure-black cells immediately! */
            if (h00 + h10 + h01 + h11 < 0.05f && s00 + s10 + s01 + s11 < 0.05f) continue;

            int base_y = oy + gy * 3;
            int base_x = ox + gx * 3;
            for (int sy = 0; sy < 3; sy++) {
                float ty = (float)sy * 0.333333f;
                float ha = h00 + (h01 - h00) * ty;
                float hb = h10 + (h11 - h10) * ty;
                float sa = s00 + (s01 - s00) * ty;
                float sb = s10 + (s11 - s10) * ty;
                uint16_t *row = fb + (size_t)(base_y + sy) * PANEL_WIDTH + base_x;
                for (int sx = 0; sx < 3; sx++) {
                    float tx = (float)sx * 0.333333f;
                    float h = ha + (hb - ha) * tx;
                    float sm = sa + (sb - sa) * tx;

                    int hi = (int)(h * 225.0f);
                    if (hi > 255) hi = 255;
                    uint16_t col = (hi >= 24) ? pal[hi] : 0;

                    if (sm > 0.05f) {
                        /* Silky translucent silver-blue curling smoke wisp */
                        float si = fminf(1.0f, powf((sm - 0.05f) * 1.25f, 0.85f));
                        uint8_t sr = (uint8_t)(si * 155.0f);
                        uint8_t sg = (uint8_t)(si * 185.0f);
                        uint8_t sb8 = (uint8_t)(si * 225.0f);
                        if (col == 0) {
                            col = gfx_rgb565(sr, sg, sb8);
                        } else {
                            row[sx] = col;
                            gfx_add_px(fb, base_x + sx, base_y + sy, sr >> 1, sg >> 1, sb8 >> 1);
                            continue;
                        }
                    }
                    if (col) row[sx] = col;
                }
            }
        }
    }

    /* 4. Subtle cobalt-blue oxidation veil at floating base (Amber Fire only) */
    float scr_cx = (float)ox + fcx * 3.0f;
    float scr_cy = (float)oy + fcy * 3.0f;
    if (st->mode == FLAME_STATE_BURNING && st->chem_id == 0) {
        gfx_add_circle_aa(fb, scr_cx, scr_cy + 16.0f, 22.0f, 24, 95, 255, 0.36f * (1.0f - blow * 0.5f));
    }

    /* 5. Dying / waiting floating ember pinpoint when extinguished */
    if (st->mode == FLAME_STATE_EXTINGUISHED) {
        float pulse = 0.08f + 0.05f * sinf(t_sec * 2.2f);
        float eg = fmaxf(st->ember_glow, pulse);
        gfx_add_circle_aa(fb, scr_cx, scr_cy, 11.0f * (0.5f + 0.5f * eg), 255, 85, 18, eg * 0.65f);
        gfx_add_circle_aa(fb, scr_cx, scr_cy, 3.8f, 255, 210, 120, eg * 0.95f);
    }

    /* 6. Ignition flash bloom */
    if (st->ignite_flash > 0.02f) {
        gfx_add_circle_aa(fb, scr_cx, scr_cy - 8.0f, 75.0f * st->ignite_flash, 255, 215, 130, st->ignite_flash * 0.65f);
    }

    /* 7. Rising embers & flint sparks (emitted gracefully near upper flame tips) */
    for (int i = 0; i < FLAME_NUM_SPARK; i++) {
        flame_spark_t *sp = &st->sp[i];
        sp->life -= dt_sec;
        if (sp->life <= 0.0f) {
            if (st->mode == FLAME_STATE_BURNING && frand_f() < (0.08f + blow * 0.25f)) {
                sp->x = scr_cx + st->wind_x * 16.0f + (frand_f() - 0.5f) * 44.0f;
                sp->y = scr_cy - 65.0f - frand_f() * 65.0f;
                sp->vx = st->wind_x * 55.0f + (frand_f() - 0.5f) * 34.0f;
                sp->vy = -50.0f - frand_f() * 75.0f;
                sp->max_life = 0.70f + frand_f() * 1.15f;
                sp->life = sp->max_life;
                sp->size = 1.4f + frand_f() * 1.5f;
                sp->is_flint = false;
            }
            continue;
        }
        sp->vx += (st->wind_x * 38.0f + sinf(t_sec * 5.0f + (float)i) * 28.0f) * dt_sec;
        sp->vy += (sp->is_flint ? 85.0f : -16.0f) * dt_sec;
        sp->x += sp->vx * dt_sec;
        sp->y += sp->vy * dt_sec;

        float lf = sp->life / sp->max_life;
        uint8_t sr = (st->chem_id == 1) ? 120 : 255;
        uint8_t sg = (st->chem_id == 2) ? 150 : (st->chem_id == 1 ? 245 : 205);
        uint8_t sb = (st->chem_id == 0) ? 85  : 255;
        gfx_add_circle_aa(fb, sp->x, sp->y, sp->size * 2.4f, sr, sg, sb, lf * 0.45f);
        gfx_add_circle_aa(fb, sp->x, sp->y, sp->size * 0.95f, 255, 250, 235, lf * 0.92f);
    }
}
