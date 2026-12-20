#include "holocore.h"
#include "gfx.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint16_t primary;
    uint16_t secondary;
    uint16_t glow;
} hc_palette_t;

static hc_palette_t hc_theme(uint8_t id) {
    switch (id) {
        case 1: return (hc_palette_t){ gfx_rgb565(255, 195, 75),  gfx_rgb565(255, 115, 55),  gfx_rgb565(95, 48, 12) };
        case 2: return (hc_palette_t){ gfx_rgb565(205, 125, 255), gfx_rgb565(95, 225, 255),  gfx_rgb565(65, 24, 105) };
        case 3: return (hc_palette_t){ gfx_rgb565(242, 248, 255), gfx_rgb565(145, 185, 230), gfx_rgb565(48, 62, 82) };
        case 0:
        default:
            return (hc_palette_t){ gfx_rgb565(75, 235, 255),  gfx_rgb565(155, 120, 255), gfx_rgb565(20, 72, 105) };
    }
}

static void radial_glow(uint16_t *fb, float cx, float cy, float max_r, uint16_t color, uint8_t peak_alpha) {
    static const float radii[4]   = { 1.00f, 0.72f, 0.46f, 0.24f };
    static const float weights[4] = { 0.18f, 0.26f, 0.36f, 0.46f };
    for (int i = 0; i < 4; i++) {
        uint8_t a = (uint8_t)((float)peak_alpha * weights[i]);
        if (a > 0) gfx_fill_circle_aa(fb, cx, cy, max_r * radii[i], color, a);
    }
}

static uint16_t dim_rgb565(uint16_t c, float scale) {
    int r = (int)(((c >> 11) & 0x1F) * scale);
    int g = (int)(((c >> 5) & 0x3F) * scale);
    int b = (int)((c & 0x1F) * scale);
    if (r > 31) r = 31; else if (r < 0) r = 0;
    if (g > 63) g = 63; else if (g < 0) g = 0;
    if (b > 31) b = 31; else if (b < 0) b = 0;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

void holocore_init(holocore_state_t *st) {
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->core_r = 46.0f;
    st->calm_alpha = 1.0f;

    /* Fibonacci sphere distribution for balanced 3D orbital shells */
    const float golden = 2.3999632f;
    for (int i = 0; i < HOLOCORE_NUM_PARTICLES; i++) {
        holocore_particle_t *p = &st->p[i];
        float u = ((float)i + 0.5f) / (float)HOLOCORE_NUM_PARTICLES;
        p->phi = acosf(1.0f - 2.0f * u);
        p->theta = golden * (float)i;
        p->base_r = 76.0f + 78.0f * ((float)(i % 7) / 6.0f);
        p->omega = (0.45f + 0.55f * ((float)((i * 3) % 11) / 10.0f)) * ((i & 1) ? 1.0f : -1.0f);
        p->size = 2.2f + 2.4f * ((float)((i * 5) % 9) / 8.0f);
        p->tint = (uint8_t)(i % 3);

        float sp = sinf(p->phi);
        p->x = p->base_r * sp * cosf(p->theta);
        p->y = p->base_r * cosf(p->phi);
        p->z = p->base_r * sp * sinf(p->theta);
    }
    st->initialized = true;
}

void holocore_trigger_ripple(holocore_state_t *st, uint16_t color) {
    if (!st) return;
    int slot = 0;
    float max_r = -1.0f;
    for (int i = 0; i < HOLOCORE_NUM_RIPPLES; i++) {
        if (!st->rip[i].active) { slot = i; break; }
        if (st->rip[i].r > max_r) { max_r = st->rip[i].r; slot = i; }
    }
    st->rip[slot].active = true;
    st->rip[slot].r = st->core_r * 0.85f;
    st->rip[slot].alpha = 240.0f;
    st->rip[slot].ox = st->cx;
    st->rip[slot].oy = st->cy;
    st->rip[slot].color = color;
}

static void draw_orbital_ellipse(uint16_t *fb, float cx, float cy,
                                 float rx, float ry, float tilt, float spin,
                                 uint16_t col, uint8_t alpha) {
    const int segs = 36;
    float ct = cosf(tilt), st = sinf(tilt);
    float px = 0.0f, py = 0.0f;
    for (int i = 0; i <= segs; i++) {
        float a = spin + (float)i * 6.2831853f / (float)segs;
        float lx = cosf(a) * rx;
        float ly = sinf(a) * ry;
        float x = cx + lx * ct - ly * st;
        float y = cy + lx * st + ly * ct;
        if (i > 0) {
            /* Brighter on front arc (sinf(a) > 0) for convincing 3D depth */
            float depth = 0.55f + 0.45f * sinf(a);
            uint8_t al = (uint8_t)((float)alpha * depth);
            gfx_draw_line_aa(fb, px, py, x, y, 1.35f, col, al);
        }
        px = x;
        py = y;
    }
}

void holocore_step_and_render(holocore_state_t *st, uint16_t *fb,
                              float dt_sec, float t_sec,
                              const holocore_input_t *in) {
    if (!st || !fb || !in) return;
    if (!st->initialized) holocore_init(st);
    if (dt_sec < 0.005f) dt_sec = 0.005f;
    if (dt_sec > 0.08f)  dt_sec = 0.08f;

    hc_palette_t pal = hc_theme(in->theme_id);
    if (in->signal_active && in->signal_color) {
        pal.primary = in->signal_color;
        pal.glow = dim_rgb565(in->signal_color, 0.35f);
    }

    float energy = in->mic_energy;
    float bass   = in->mic_bass;
    float pan    = in->mic_pan;
    float pulse  = in->mic_pulse;

    /* Trigger sonic shockwave on rising clap/snap or sharp IMU impulse (rate-limited by ring spacing) */
    float imu_mag = sqrtf(in->imu_ax * in->imu_ax + in->imu_ay * in->imu_ay + in->imu_az * in->imu_az);
    if ((pulse > 0.55f && st->prev_pulse <= 0.55f) || imu_mag > 0.65f) {
        float min_r = 999.0f;
        for (int i = 0; i < HOLOCORE_NUM_RIPPLES; i++) {
            if (st->rip[i].active && st->rip[i].r < min_r) min_r = st->rip[i].r;
        }
        if (min_r > st->core_r + 45.0f) {
            holocore_trigger_ripple(st, pal.primary);
        }
    }
    st->prev_pulse = pulse;

    /* Spring-damper center of mass: leans toward dual-mic sound source + sloshes with IMU */
    float target_x = pan * 44.0f;
    float target_y = sinf(t_sec * 1.15f) * 6.0f;
    float k_spring = 18.0f;
    float k_damp   = 5.2f;
    float ax_c = (target_x - st->cx) * k_spring - st->cvx * k_damp + in->imu_ax * 140.0f;
    float ay_c = (target_y - st->cy) * k_spring - st->cvy * k_damp + in->imu_ay * 140.0f;
    st->cvx += ax_c * dt_sec;
    st->cvy += ay_c * dt_sec;
    st->cx  += st->cvx * dt_sec;
    st->cy  += st->cvy * dt_sec;
    if (st->cx < -72.0f) st->cx = -72.0f; else if (st->cx > 72.0f) st->cx = 72.0f;
    if (st->cy < -72.0f) st->cy = -72.0f; else if (st->cy > 72.0f) st->cy = 72.0f;

    /* Subtle 1.5px slow orbital pixel shift to protect AMOLED from burn-in */
    float burn_x = cosf(t_sec * 0.05f) * 1.5f;
    float burn_y = sinf(t_sec * 0.037f) * 1.5f;
    float cx = 240.0f + st->cx + burn_x;
    float cy = 240.0f + st->cy + burn_y;

    /* Core radius breathes gently, expands on bass/pulse/signal */
    float sig_breath = in->signal_active ? (10.0f * (0.5f + 0.5f * sinf(t_sec * 5.2f))) : 0.0f;
    float target_r = 44.0f + 5.0f * sinf(t_sec * 1.8f) + bass * 26.0f + pulse * 18.0f + sig_breath;
    st->core_r += (target_r - st->core_r) * (dt_sec * 10.0f);

    /* Fade calm clock subtly when core is roaring with sound */
    float target_calm = (energy > 0.35f || pulse > 0.4f) ? 0.35f : 1.0f;
    st->calm_alpha += (target_calm - st->calm_alpha) * (dt_sec * 3.0f);

    /* Step particles: 3D orbital target + spring attraction + acoustic blast + IMU inertia */
    float spin_boost = 1.0f + energy * 2.2f + bass * 1.5f;
    for (int i = 0; i < HOLOCORE_NUM_PARTICLES; i++) {
        holocore_particle_t *p = &st->p[i];
        p->theta += p->omega * spin_boost * dt_sec;
        float r_mod = p->base_r * (1.0f + bass * 0.36f + pulse * 0.25f)
                    + 8.0f * sinf(t_sec * 2.1f + (float)i * 0.4f);

        float sp = sinf(p->phi);
        float tx = r_mod * sp * cosf(p->theta);
        float ty = r_mod * cosf(p->phi);
        float tz = r_mod * sp * sinf(p->theta);

        /* Spring toward orbital target + IMU weightless slosh */
        float fx = (tx - p->x) * 14.0f - p->vx * 4.4f + in->imu_ax * 220.0f;
        float fy = (ty - p->y) * 14.0f - p->vy * 4.4f + in->imu_ay * 220.0f;
        float fz = (tz - p->z) * 14.0f - p->vz * 4.4f + in->imu_az * 160.0f;

        if (pulse > 0.45f) {
            float inv = 1.0f / (sqrtf(p->x * p->x + p->y * p->y + p->z * p->z) + 1.0f);
            float blast = pulse * 420.0f;
            fx += p->x * inv * blast;
            fy += p->y * inv * blast;
            fz += p->z * inv * blast;
        }

        p->vx += fx * dt_sec;
        p->vy += fy * dt_sec;
        p->vz += fz * dt_sec;
        p->x  += p->vx * dt_sec;
        p->y  += p->vy * dt_sec;
        p->z  += p->vz * dt_sec;
    }

    /* Step expanding sonic shockwave ripples */
    for (int i = 0; i < HOLOCORE_NUM_RIPPLES; i++) {
        if (!st->rip[i].active) continue;
        st->rip[i].r += (240.0f + energy * 90.0f) * dt_sec;
        st->rip[i].alpha -= 210.0f * dt_sec;
        if (st->rip[i].alpha <= 4.0f || st->rip[i].r > 235.0f) {
            st->rip[i].active = false;
        }
    }

    /* ===== Render pure-black NPBS hologram ===== */
    gfx_clear(fb);

    /* 1. Soft volumetric core halo */
    radial_glow(fb, cx, cy, st->core_r * 2.75f, pal.glow, (uint8_t)(58 + energy * 45));

    /* 2. Back-hemisphere particles (z < 0) */
    for (int i = 0; i < HOLOCORE_NUM_PARTICLES; i++) {
        const holocore_particle_t *p = &st->p[i];
        if (p->z >= 0.0f) continue;
        float persp = 360.0f / (360.0f - p->z);
        float sx = cx + p->x * persp;
        float sy = cy + p->y * persp;
        float depth = (p->z + 170.0f) / 340.0f;
        if (depth < 0.15f) depth = 0.15f;
        float rad = p->size * persp * (0.75f + energy * 0.45f);
        uint16_t col = (p->tint == 0) ? pal.primary : (p->tint == 1) ? pal.secondary : gfx_rgb565(235, 246, 255);
        uint8_t al = (uint8_t)(195.0f * depth);
        gfx_fill_circle_aa(fb, sx, sy, rad + 2.2f, pal.glow, (uint8_t)(al / 3));
        gfx_fill_circle_aa(fb, sx, sy, rad, col, al);
    }

    /* 3. Rotating 3D holographic orbital gyro rings */
    float ring_r = st->core_r * 1.48f + energy * 18.0f;
    draw_orbital_ellipse(fb, cx, cy, ring_r, ring_r * 0.36f,
                         0.38f + pan * 0.28f, t_sec * (0.9f + energy), pal.primary, 185);
    draw_orbital_ellipse(fb, cx, cy, ring_r * 1.18f, ring_r * 0.42f,
                         -0.62f + pan * 0.20f, -t_sec * (0.7f + bass), pal.secondary, 155);
    draw_orbital_ellipse(fb, cx, cy, ring_r * 0.88f, ring_r * 0.88f * 0.28f,
                         1.35f, t_sec * 1.25f, gfx_rgb565(230, 244, 255), 115);

    /* 4. Luminous gravity core (smooth 7-layer volumetric plasma orb) */
    for (int k = 7; k >= 1; k--) {
        float f = (float)k / 7.0f;
        float r = st->core_r * (0.32f + 1.05f * f);
        uint8_t a = (uint8_t)((float)(155 + bass * 85) * (1.0f - f * 0.76f) * 0.34f);
        gfx_fill_circle_aa(fb, cx, cy, r, pal.primary, a);
    }
    gfx_fill_circle_aa(fb, cx, cy, st->core_r * 0.34f, gfx_rgb565(248, 252, 255), 245);

    /* 5. Expanding sonic shockwave rings */
    for (int i = 0; i < HOLOCORE_NUM_RIPPLES; i++) {
        if (!st->rip[i].active) continue;
        float rx = 240.0f + st->rip[i].ox;
        float ry = 240.0f + st->rip[i].oy;
        float rr = st->rip[i].r;
        uint8_t al = (uint8_t)st->rip[i].alpha;
        const int segs = 40;
        float px = 0.0f, py = 0.0f;
        for (int s = 0; s <= segs; s++) {
            float a = (float)s * 6.2831853f / (float)segs;
            float x = rx + cosf(a) * rr;
            float y = ry + sinf(a) * rr;
            if (s > 0) {
                gfx_draw_line_aa(fb, px, py, x, y, 2.2f, st->rip[i].color, al);
            }
            px = x;
            py = y;
        }
    }

    /* 6. Front-hemisphere particles (z >= 0) with velocity streaks */
    for (int i = 0; i < HOLOCORE_NUM_PARTICLES; i++) {
        const holocore_particle_t *p = &st->p[i];
        if (p->z < 0.0f) continue;
        float persp = 360.0f / (360.0f - p->z);
        float sx = cx + p->x * persp;
        float sy = cy + p->y * persp;
        float rad = p->size * persp * (0.85f + energy * 0.50f);
        uint16_t col = (p->tint == 0) ? pal.primary : (p->tint == 1) ? pal.secondary : gfx_rgb565(245, 250, 255);
        /* Draw comet velocity streak when particles are sloshed or blasted */
        float spd = sqrtf(p->vx * p->vx + p->vy * p->vy);
        if (spd > 42.0f) {
            float tx = sx - p->vx * 0.042f;
            float ty = sy - p->vy * 0.042f;
            gfx_draw_line_aa(fb, tx, ty, sx, sy, rad * 0.72f, col, 175);
        }
        gfx_fill_circle_aa(fb, sx, sy, rad + 3.2f, col, 65);
        gfx_fill_circle_aa(fb, sx, sy, rad, gfx_rgb565(250, 253, 255), 240);
    }

    /* 7. Minimal floating time (calm) OR pure-black-backed glowing Signal Beacon */
    if (in->signal_active && in->signal_label && in->signal_label[0]) {
        float sp = 0.5f + 0.5f * sinf(t_sec * 6.0f);
        uint8_t ba = (uint8_t)(140 + sp * 95);
        /* Pure-black interior (invisible in NPBS prism), crisp neon top/bottom hairlines */
        gfx_draw_line_aa(fb, 96, 384, 384, 384, 1.4f, pal.primary, (uint8_t)(ba / 2));
        gfx_draw_line_aa(fb, 96, 430, 384, 430, 1.4f, pal.primary, (uint8_t)(ba / 2));
        gfx_draw_text_centered(fb, 240, 397, in->signal_label, 3, pal.primary, (uint8_t)(195 + sp * 55));
    } else if (in->rtc && in->rtc->valid) {
        char hhmm[16];
        snprintf(hhmm, sizeof(hhmm), "%02d:%02d", in->rtc->hour, in->rtc->minute);
        uint8_t ta = (uint8_t)(195.0f * st->calm_alpha);
        gfx_draw_text_centered(fb, 240 + (int)burn_x, 392 + (int)burn_y, hhmm, 4, pal.primary, ta);
    }
}
