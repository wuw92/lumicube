/*
 * LumiCube V5 — Living Deep-Sea Jellyfish ("深海标本馆")
 *
 * Volumetric Fresnel translucent bell (near-black interior so real desk shows
 * through the 40mm NPBS glass prism!) + 4 frilled oral arms + 12 Verlet-physics
 * trailing tentacles + bioluminescent spores + living behavior state machine.
 */
#include "jellyfish.h"
#include "gfx.h"
#include <math.h>
#include <string.h>

typedef struct {
    uint8_t rim_r, rim_g, rim_b;
    uint8_t body_r, body_g, body_b;
    uint8_t gonad_r, gonad_g, gonad_b;
    uint8_t tent_r, tent_g, tent_b;
} jelly_pal_t;

static jelly_pal_t get_pal(uint8_t id, float night_dim) {
    jelly_pal_t p;
    switch (id % 3) {
        case 1: /* Golden Aurelia */
            p = (jelly_pal_t){ 255, 210, 95,  140, 68, 18,  255, 115, 70,  255, 185, 80 };
            break;
        case 2: /* Sakura Bioluminescence */
            p = (jelly_pal_t){ 255, 140, 225, 95, 32, 130,  110, 235, 255, 235, 110, 245 };
            break;
        default: /* Abyssal Crystal Cyan + Orchid Gonads */
            p = (jelly_pal_t){ 95, 240, 255,  22, 95, 185,  255, 88, 205,  125, 210, 255 };
            break;
    }
    if (night_dim < 0.99f) {
        p.rim_r = (uint8_t)(p.rim_r * night_dim);
        p.rim_g = (uint8_t)(p.rim_g * night_dim);
        p.rim_b = (uint8_t)(p.rim_b * night_dim);
        p.gonad_r = (uint8_t)(p.gonad_r * night_dim);
        p.gonad_g = (uint8_t)(p.gonad_g * night_dim);
        p.gonad_b = (uint8_t)(p.gonad_b * night_dim);
    }
    return p;
}

static uint32_t s_rng = 0x51A7F39Du;
static float frand01(void) {
    s_rng = s_rng * 1664525u + 1013904223u;
    return (float)((s_rng >> 8) & 0xFFFFu) / 65535.0f;
}

/* Precomputed L1-cached LUTs — ZERO powf/expf/asinf/sinf/cosf in per-pixel bell loop! */
static bool  s_luts_ready = false;
static float s_dome_lut[256];     /* u in [0..1] -> (1 - u^2.35)^0.48 */
static float s_fresnel_lut[256];  /* nz in [0..1] -> (1 - nz)^2.55 */
static float s_veil_lut[256];     /* nz in [0..1] -> 0.055 + 0.12*(1 - nz)^1.3 */
static float s_canal_lut[256];    /* nx in [-1..1] -> (0.5+0.5*cos(14*asin(nx)))^14 */
static float s_exp_lut[256];      /* x in [0..8] -> exp(-x) */
static float s_sqrt_lut[256];     /* v in [0..1] -> sqrt(v) */
static float s_sin_lut[256];      /* angle in [0..2pi) -> sin */

static void ensure_jelly_luts(void) {
    if (s_luts_ready) return;
    for (int i = 0; i < 256; i++) {
        float t = (float)i / 255.0f;
        float d = 1.0f - powf(t, 2.35f);
        s_dome_lut[i]    = (d > 0.0f) ? powf(d, 0.48f) : 0.0f;
        s_fresnel_lut[i] = powf(1.0f - t, 2.55f);
        s_veil_lut[i]    = 0.055f + 0.12f * powf(1.0f - t, 1.3f);
        float nx = t * 2.0f - 1.0f;
        if (nx < -1.0f) nx = -1.0f; else if (nx > 1.0f) nx = 1.0f;
        float cw = 0.5f + 0.5f * cosf(asinf(nx) * 14.0f);
        s_canal_lut[i]   = powf(cw, 14.0f);
        s_exp_lut[i]     = expf(-((float)i / 31.875f)); /* 0..8 */
        s_sqrt_lut[i]    = sqrtf(t);
        s_sin_lut[i]     = sinf(t * 6.2831853f);
    }
    s_luts_ready = true;
}

static inline float lut_exp_neg(float x) {
    if (x <= 0.0f) return 1.0f;
    int idx = (int)(x * 31.875f);
    return (idx >= 255) ? 0.0f : s_exp_lut[idx];
}

static inline float lut_sin(float rad) {
    int idx = (int)(rad * 40.743665f) & 255; /* rad / (2*pi) * 256 */
    return s_sin_lut[idx];
}

static void init_chain(jelly_chain_t *c, float ax, float ay, float seg_len,
                       float anchor_u, float depth_z, float phase_off, uint8_t style) {
    c->seg_len = seg_len;
    c->anchor_u = anchor_u;
    c->depth_z = depth_z;
    c->phase_off = phase_off;
    c->style = style;
    for (int i = 0; i < JELLY_CHAIN_LEN; i++) {
        c->x[i] = ax + sinf(phase_off + i * 0.35f) * 3.0f;
        c->y[i] = ay + (float)i * seg_len;
        c->px[i] = c->x[i];
        c->py[i] = c->y[i];
    }
}

void jellyfish_init(jellyfish_state_t *st) {
    if (!st) return;
    ensure_jelly_luts();
    memset(st, 0, sizeof(*st));
    st->bx = 240.0f;
    st->by = 205.0f;
    st->peek_timer = 38.0f;

    /* 10 outer rim tentacles distributed around 3D circumference (16 smooth silk nodes) */
    for (int i = 0; i < JELLY_NUM_TENTACLES; i++) {
        float ang = ((float)i / (float)JELLY_NUM_TENTACLES) * 6.2831853f + 0.18f;
        float u = cosf(ang) * 0.90f;
        float z = sinf(ang);
        float slen = 9.5f + 4.0f * ((float)((i * 5) % 7) / 6.0f);
        init_chain(&st->tent[i], st->bx + u * 78.0f, st->by + 20.0f,
                   slen, u, z, (float)i * 0.85f, (uint8_t)(i % 3));
    }

    /* 4 inner frilled ribbon oral arms */
    static const float arm_u[4] = { -0.34f, -0.11f, 0.12f, 0.35f };
    static const float arm_z[4] = {  0.25f,  0.85f, 0.70f, 0.15f };
    for (int i = 0; i < JELLY_NUM_ARMS; i++) {
        init_chain(&st->arm[i], st->bx + arm_u[i] * 58.0f, st->by + 12.0f,
                   9.5f + (float)(i % 2) * 2.0f, arm_u[i], arm_z[i],
                   (float)i * 1.55f, (uint8_t)(i & 1));
    }

    /* Ambient deep-sea plankton */
    for (int i = 0; i < JELLY_NUM_SPORES; i++) {
        jelly_spore_t *sp = &st->spore[i];
        sp->x = 40.0f + frand01() * 400.0f;
        sp->y = 40.0f + frand01() * 400.0f;
        sp->vx = (frand01() - 0.5f) * 8.0f;
        sp->vy = -3.0f - frand01() * 7.0f;
        sp->max_life = 4.0f + frand01() * 6.0f;
        sp->life = frand01() * sp->max_life;
        sp->size = 1.1f + frand01() * 1.6f;
        sp->tint = (uint8_t)(i % 3);
    }

    st->initialized = true;
}

void jellyfish_startle(jellyfish_state_t *st) {
    if (!st) return;
    st->startle = 1.0f;
    st->phase = 0.05f; /* snap immediately into contraction stroke */
    st->vy -= 92.0f;
    st->vx += (frand01() - 0.5f) * 75.0f;

    /* Burst 16 bioluminescent spores beneath the bell */
    for (int i = 0; i < 16; i++) {
        jelly_spore_t *sp = &st->spore[i];
        float a = (frand01() - 0.5f) * 2.2f + 1.5708f;
        float spd = 35.0f + frand01() * 75.0f;
        sp->x = st->bx + (frand01() - 0.5f) * 65.0f;
        sp->y = st->by + 12.0f + frand01() * 24.0f;
        sp->vx = cosf(a) * spd;
        sp->vy = sinf(a) * spd;
        sp->max_life = 1.6f + frand01() * 1.8f;
        sp->life = sp->max_life;
        sp->size = 1.8f + frand01() * 2.2f;
        sp->tint = (uint8_t)(i & 1);
    }
}

static void step_chain(jelly_chain_t *c, float ax, float ay, float dt, float t_sec,
                       float current_x, float jet_vy, float drag) {
    c->x[0] = ax;
    c->y[0] = ay;
    c->px[0] = ax;
    c->py[0] = ay;

    float dt2 = dt * dt;
    for (int i = 1; i < JELLY_CHAIN_LEN; i++) {
        float fi = (float)i / (float)JELLY_CHAIN_LEN;
        float vx = (c->x[i] - c->px[i]) * drag;
        float vy = (c->y[i] - c->py[i]) * drag;
        c->px[i] = c->x[i];
        c->py[i] = c->y[i];

        float wave = sinf(t_sec * 2.1f - (float)i * 0.34f + c->phase_off) * (12.0f + 16.0f * fi);
        float fx = current_x * (0.45f + fi) + wave;
        float fy = 26.0f + jet_vy * (1.0f - 0.5f * fi); /* gentle downward droop + propulsion jet wake */
        c->x[i] += vx + fx * dt2;
        c->y[i] += vy + fy * dt2;
    }

    /* Distance constraints (4 relaxation iterations for silky smooth curves) */
    for (int iter = 0; iter < 4; iter++) {
        c->x[0] = ax;
        c->y[0] = ay;
        for (int i = 0; i < JELLY_CHAIN_LEN - 1; i++) {
            float dx = c->x[i + 1] - c->x[i];
            float dy = c->y[i + 1] - c->y[i];
            float d = sqrtf(dx * dx + dy * dy);
            if (d < 0.001f) continue;
            float diff = (d - c->seg_len) / d;
            if (i == 0) {
                c->x[1] -= dx * diff;
                c->y[1] -= dy * diff;
            } else {
                c->x[i]     += dx * diff * 0.35f;
                c->y[i]     += dy * diff * 0.35f;
                c->x[i + 1] -= dx * diff * 0.65f;
                c->y[i + 1] -= dy * diff * 0.65f;
            }
        }
    }
}

static void draw_tentacle(uint16_t *fb, const jelly_chain_t *c, const jelly_pal_t *pal,
                          float t_sec, bool is_front, float boost) {
    float depth_scale = is_front ? (0.58f + 0.32f * c->depth_z) : (0.32f + 0.16f * (c->depth_z + 1.0f));
    depth_scale *= (0.85f + 0.35f * boost);
    uint8_t cr = (c->style == 1) ? pal->gonad_r : pal->tent_r;
    uint8_t cg = (c->style == 1) ? pal->gonad_g : pal->tent_g;
    uint8_t cb = (c->style == 1) ? pal->gonad_b : pal->tent_b;

    for (int i = 0; i < JELLY_CHAIN_LEN - 1; i++) {
        float fi = (float)i / (float)(JELLY_CHAIN_LEN - 1);
        float fade = (1.0f - fi * 0.86f) * depth_scale;
        /* Single glowing silky filament stroke (fast + additive bloom!) */
        gfx_add_line_aa(fb, c->x[i], c->y[i], c->x[i + 1], c->y[i + 1],
                        1.45f - fi * 0.75f,
                        (uint8_t)fminf(255.0f, cr * 0.78f + 55.0f),
                        (uint8_t)fminf(255.0f, cg * 0.78f + 55.0f),
                        (uint8_t)fminf(255.0f, cb * 0.78f + 55.0f),
                        fade * 0.78f);

        /* Bioluminescent nematocyst beads along front tentacles */
        if (is_front && (i == 4 || i == 9)) {
            float shimmer = 0.55f + 0.45f * lut_sin(t_sec * 4.5f - (float)i + c->phase_off);
            gfx_add_circle_aa(fb, c->x[i], c->y[i], 2.5f, cr, cg, cb, fade * shimmer * 0.55f);
        }
    }
}

static void draw_oral_arm(uint16_t *fb, const jelly_chain_t *c, const jelly_pal_t *pal,
                          float t_sec, float boost) {
    for (int i = 0; i < JELLY_CHAIN_LEN - 1; i++) {
        float fi = (float)i / (float)(JELLY_CHAIN_LEN - 1);
        float fade = (1.0f - fi * 0.78f) * (0.62f + 0.30f * boost);
        float w = (6.8f - fi * 4.8f);
        float r1 = lut_sin(t_sec * 3.2f - (float)i * 0.9f + c->phase_off) * w;
        float r2 = lut_sin(t_sec * 3.2f - (float)(i + 1) * 0.9f + c->phase_off) * (w * 0.92f);

        /* Double sinusoidal glowing ribbon edges */
        gfx_add_line_aa(fb, c->x[i] + r1, c->y[i], c->x[i + 1] + r2, c->y[i + 1],
                        1.45f, pal->rim_r, pal->rim_g, pal->rim_b, fade * 0.52f);
        gfx_add_line_aa(fb, c->x[i] - r1 * 0.85f, c->y[i], c->x[i + 1] - r2 * 0.85f, c->y[i + 1],
                        1.35f, pal->gonad_r, pal->gonad_g, pal->gonad_b, fade * 0.60f);
    }
}

/* Per-pixel Volumetric Fresnel Bioluminescent Dome (100% LUT-driven, ZERO libm calls!) */
static void draw_fresnel_bell(uint16_t *fb, float cx, float cy, float angle,
                              float r_base, float h_top, float h_bot,
                              float contract, float t_sec,
                              const jelly_pal_t *pal, float glow_boost) {
    float ca = cosf(angle), sa = sinf(angle);
    float pad_x = r_base + 18.0f;
    float pad_top = h_top + 14.0f;
    float pad_bot = h_bot + 16.0f;
    int x0 = (int)floorf(cx - pad_x), x1 = (int)ceilf(cx + pad_x);
    int y0 = (int)floorf(cy - pad_top), y1 = (int)ceilf(cy + pad_bot);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= PANEL_WIDTH) x1 = PANEL_WIDTH - 1;
    if (y1 >= PANEL_HEIGHT) y1 = PANEL_HEIGHT - 1;

    float inv_ht = 1.0f / h_top;
    float inv_hb = 1.0f / h_bot;
    float inv_rb = 1.0f / (r_base + 1e-4f);
    float inv_gx = 1.0f / (r_base * 0.44f);
    float t_rim = t_sec * 5.0f;
    float t_sc1 = t_sec * 2.2f;
    float t_sc2 = t_sec * 1.4f;
    float t_gon = t_sec * 2.6f;

    for (int py = y0; py <= y1; py++) {
        float dy = ((float)py + 0.5f) - cy;
        float lx0 = ((float)x0 + 0.5f - cx) * ca + dy * sa;
        float ly0 = -((float)x0 + 0.5f - cx) * sa + dy * ca;
        uint16_t *row = fb + (size_t)py * PANEL_WIDTH;
        for (int px = x0; px <= x1; px++) {
            float lx = lx0;
            float ly = ly0;
            lx0 += ca;
            ly0 -= sa;

            if (ly < -h_top - 3.0f || ly > h_bot + 8.0f) continue;

            float u = 0.0f;
            float w_at_y = r_base;
            float rim_mask = 0.0f;
            float edge_aa = 1.0f;

            if (ly <= 0.0f) {
                u = -ly * inv_ht;
                if (u > 1.02f) continue;
                int ui = (int)(u * 255.0f);
                if (ui > 255) ui = 255;
                w_at_y = r_base * s_dome_lut[ui] * (1.0f - contract * 0.14f * (1.0f - (float)ui * 0.00392f));
                if (u > 0.96f) edge_aa *= (1.02f - u) * 16.66f;
            } else {
                float v = ly * inv_hb;
                float nx_approx = lx * inv_rb;
                if (nx_approx < -1.12f || nx_approx > 1.12f) continue;
                float scallop = 0.16f * lut_sin(nx_approx * 16.0f + t_sc1)
                              + 0.08f * lut_sin(nx_approx * 9.0f - t_sc2 + 1.5708f);
                float max_v = 1.0f + scallop;
                if (v > max_v + 0.10f) continue;
                w_at_y = r_base * (1.0f + 0.06f * v - contract * 0.16f);
                float ev = (max_v + 0.10f - v) * 4.54f;
                if (ev < 1.0f) edge_aa *= (ev > 0.0f ? ev : 0.0f);
                float rm = 1.0f - fabsf(v - 0.35f) * 1.6f;
                rim_mask = (rm > 0.0f) ? rm : 0.0f;
                u = 0.0f;
            }

            float ax = (lx >= 0.0f) ? lx : -lx;
            if (ax > w_at_y + 2.5f) continue;
            if (ax > w_at_y - 2.2f) {
                float ea = (w_at_y + 2.2f - ax) * 0.227f;
                if (ea <= 0.01f) continue;
                if (ea < 1.0f) edge_aa *= ea;
            }
            if (edge_aa <= 0.01f) continue;

            float nx = lx / (w_at_y + 1e-4f);
            if (nx > 1.0f) nx = 1.0f; else if (nx < -1.0f) nx = -1.0f;

            /* LUT normal + Fresnel + Veil + Canals (ZERO libm calls!) */
            float nz2 = 1.0f - nx * nx * 0.92f - u * u * 0.58f;
            int nzi = (nz2 > 0.0f) ? (int)(s_sqrt_lut[(int)(nz2 * 255.0f)] * 255.0f) : 0;
            if (nzi > 255) nzi = 255;

            float fresnel   = s_fresnel_lut[nzi];
            float body_veil = s_veil_lut[nzi];
            int nxi = (int)((nx + 1.0f) * 127.5f);
            float canal = s_canal_lut[nxi] * (1.0f - 0.42f * u) * (0.45f + 0.55f * (1.0f - (float)nzi * 0.00392f));

            /* Subtle top-left optical specular sheen */
            float sx = nx + 0.34f, sy = u - 0.64f;
            float spec = lut_exp_neg((sx * sx + sy * sy) * 14.0f) * 0.55f;

            /* Organic soft translucent inner bioluminescent core */
            float g_sum = 0.0f;
            if (ly <= 8.0f && u > 0.04f && u < 0.78f && ax < r_base * 0.62f) {
                float gx = lx * inv_gx;
                float gy = (u - 0.32f) * 3.571f;
                float gxL = gx + 0.34f, gxR = gx - 0.34f, gy1 = gy - 0.12f, gy3 = gy + 0.26f;
                float l1 = lut_exp_neg(gxL * gxL * 3.6f + gy1 * gy1 * 3.2f);
                float l2 = lut_exp_neg(gxR * gxR * 3.6f + gy1 * gy1 * 3.2f);
                float l3 = lut_exp_neg(gx * gx * 2.8f + gy3 * gy3 * 2.6f);
                float heart = lut_exp_neg(gx * gx * 1.4f + gy * gy * 1.8f) * 0.48f;
                g_sum = ((l1 + l2) * 0.45f + l3 * 0.55f + heart) * (0.76f + 0.24f * lut_sin(t_gon - u * 4.0f));
            }

            /* Traveling bioluminescent pulse along scalloped lower rim */
            float rim_band = lut_exp_neg((ly * ly) * 0.03846f)
                           * (0.45f + 0.55f * (0.5f + 0.5f * lut_sin(nx * 18.0f - t_rim)))
                           + rim_mask * 0.45f;

            float gmul = edge_aa * glow_boost;
            float rim_tot = fresnel * 0.92f + canal * 0.42f + rim_band * 0.55f;
            float rf = (pal->body_r * body_veil + pal->rim_r * rim_tot + pal->gonad_r * g_sum * 0.92f + 245.0f * spec) * gmul;
            float gf = (pal->body_g * body_veil + pal->rim_g * rim_tot + pal->gonad_g * g_sum * 0.92f + 250.0f * spec) * gmul;
            float bf = (pal->body_b * body_veil + pal->rim_b * (rim_tot * 1.04f) + pal->gonad_b * g_sum * 0.92f + 255.0f * spec) * gmul;

            if (rf < 5.0f && gf < 5.0f && bf < 5.0f) continue;

            uint32_t bg = row[px];
            uint32_t nr = (((bg >> 11) & 0x1Fu) << 3) + (uint32_t)(rf > 255.0f ? 255 : (int)rf);
            uint32_t ng = (((bg >> 5)  & 0x3Fu) << 2) + (uint32_t)(gf > 255.0f ? 255 : (int)gf);
            uint32_t nb = ((bg & 0x1Fu) << 3)         + (uint32_t)(bf > 255.0f ? 255 : (int)bf);
            if (nr > 255u) nr = 255u;
            if (ng > 255u) ng = 255u;
            if (nb > 255u) nb = 255u;
            row[px] = (uint16_t)(((nr & 0xF8u) << 8) | ((ng & 0xFCu) << 3) | (nb >> 3));
        }
    }
}

void jellyfish_step_and_render(jellyfish_state_t *st, uint16_t *fb,
                               float dt_sec, float t_sec,
                               const jellyfish_input_t *in) {
    if (!st || !fb || !in) return;
    if (!st->initialized) jellyfish_init(st);
    if (dt_sec < 0.005f) dt_sec = 0.005f;
    if (dt_sec > 0.08f)  dt_sec = 0.08f;

    if (in->tap_trigger || in->mic_pulse > 0.70f) {
        if (st->startle < 0.4f) jellyfish_startle(st);
    }

    st->startle *= expf(-1.45f * dt_sec);
    float target_cur = fminf(1.0f, in->mic_energy * 1.4f + in->mic_bass * 0.8f);
    st->curiosity += (target_cur - st->curiosity) * fminf(1.0f, dt_sec * 4.0f);
    st->wander_t += dt_sec;

    /* Nighttime softer bioluminescence (23:00..06:00) */
    float night_dim = 1.0f;
    if (in->rtc && in->rtc->valid && (in->rtc->hour >= 23 || in->rtc->hour < 6)) {
        night_dim = 0.72f;
    }
    jelly_pal_t pal = get_pal(in->palette_id, night_dim);

    /* Organic propulsion stroke rhythm (faster when startled or music plays) */
    float stroke_rate = 2.15f + st->startle * 4.8f + st->curiosity * 1.5f;
    float prev_s = sinf(st->phase);
    st->phase += stroke_rate * dt_sec;
    float cur_s = sinf(st->phase);

    /* Fast contraction, slow buoyant glide */
    float contract = powf(0.5f + 0.5f * cur_s, 1.9f);
    float thrust = (cur_s > prev_s) ? ((cur_s - prev_s) / dt_sec) : 0.0f;

    /* Target wander position (gentle figure-8 inside the 40mm prism + acoustic lean) */
    float tx = 240.0f + sinf(st->wander_t * 0.31f) * 48.0f + in->mic_pan * 36.0f;
    float ty = 198.0f + sinf(st->wander_t * 0.47f) * 26.0f - st->startle * 42.0f;

    /* Occasional serene edge-peek mystery (every ~45s) */
    st->peek_timer -= dt_sec;
    if (st->peek_timer < 0.0f && st->peek_timer > -4.5f) {
        tx = 355.0f;
        ty = 175.0f;
    } else if (st->peek_timer <= -4.5f) {
        st->peek_timer = 42.0f + frand01() * 20.0f;
    }

    /* Swim physics */
    float ax = (tx - st->bx) * 1.15f + in->mic_blow * 140.0f;
    float ay = (ty - st->by) * 1.35f - thrust * (16.0f + st->startle * 26.0f) + 12.0f;
    st->vx = (st->vx + ax * dt_sec) * expf(-2.1f * dt_sec);
    st->vy = (st->vy + ay * dt_sec) * expf(-2.2f * dt_sec);
    st->bx += st->vx * dt_sec;
    st->by += st->vy * dt_sec;

    /* Soft boundary inside glass cube */
    if (st->bx < 115.0f) { st->bx = 115.0f; st->vx = fabsf(st->vx) * 0.4f; }
    if (st->bx > 365.0f) { st->bx = 365.0f; st->vx = -fabsf(st->vx) * 0.4f; }
    if (st->by < 110.0f) { st->by = 110.0f; st->vy = fabsf(st->vy) * 0.4f; }
    if (st->by > 280.0f) { st->by = 280.0f; st->vy = -fabsf(st->vy) * 0.4f; }

    /* Graceful body tilt into swim direction */
    float target_ang = st->vx * 0.0042f + sinf(t_sec * 0.7f) * 0.06f;
    if (target_ang > 0.38f) target_ang = 0.38f;
    if (target_ang < -0.38f) target_ang = -0.38f;
    st->angle += (target_ang - st->angle) * fminf(1.0f, dt_sec * 4.5f);

    /* Bell dimensions react to contraction (majestic ~68% prism fill) */
    float r_base = 102.0f * (1.06f - contract * 0.21f);
    float h_top  = 78.0f * (0.94f + contract * 0.19f);
    float h_bot  = 21.0f * (1.05f - contract * 0.24f);
    float ca = cosf(st->angle), sa = sinf(st->angle);

    float current_x = -st->vx * 0.65f + in->mic_blow * 180.0f + sinf(t_sec * 0.8f) * 14.0f;
    float jet_vy = 18.0f + thrust * 32.0f + st->startle * 70.0f;

    /* Step Verlet tentacles & oral arms */
    for (int i = 0; i < JELLY_NUM_TENTACLES; i++) {
        float lx = st->tent[i].anchor_u * r_base * 0.88f;
        float ly = h_bot * 0.45f;
        float axp = st->bx + lx * ca - ly * sa;
        float ayp = st->by + lx * sa + ly * ca;
        step_chain(&st->tent[i], axp, ayp, dt_sec, t_sec, current_x, jet_vy, 0.92f);
    }
    for (int i = 0; i < JELLY_NUM_ARMS; i++) {
        float lx = st->arm[i].anchor_u * r_base * 0.62f;
        float ly = 4.0f;
        float axp = st->bx + lx * ca - ly * sa;
        float ayp = st->by + lx * sa + ly * ca;
        step_chain(&st->arm[i], axp, ayp, dt_sec, t_sec, current_x * 0.8f, jet_vy * 0.9f, 0.90f);
    }

    /* ===== Render pure-black NPBS hologram ===== */
    gfx_clear(fb);

    float boost = 1.0f + st->startle * 0.42f + st->curiosity * 0.25f;

    /* 1. Ambient deep-sea plankton & startle spores */
    for (int i = 0; i < JELLY_NUM_SPORES; i++) {
        jelly_spore_t *sp = &st->spore[i];
        sp->life -= dt_sec;
        if (sp->life <= 0.0f) {
            sp->x = 45.0f + frand01() * 390.0f;
            sp->y = 435.0f;
            sp->vx = (frand01() - 0.5f) * 10.0f;
            sp->vy = -5.0f - frand01() * 11.0f;
            sp->max_life = 5.0f + frand01() * 6.0f;
            sp->life = sp->max_life;
            sp->size = 1.1f + frand01() * 1.4f;
        }
        sp->x += (sp->vx + sinf(t_sec * 1.2f + (float)i) * 4.0f) * dt_sec;
        sp->y += sp->vy * dt_sec;
        sp->vx *= expf(-1.2f * dt_sec);

        float lf = sp->life / sp->max_life;
        float fade = sinf(lf * 3.14159f);
        uint8_t sr = (sp->tint == 1) ? pal.gonad_r : pal.rim_r;
        uint8_t sg = (sp->tint == 1) ? pal.gonad_g : pal.rim_g;
        uint8_t sb = (sp->tint == 1) ? pal.gonad_b : pal.rim_b;
        gfx_add_circle_aa(fb, sp->x, sp->y, sp->size * 2.2f, sr, sg, sb, fade * 0.35f * night_dim);
        gfx_add_circle_aa(fb, sp->x, sp->y, sp->size * 0.9f, 240, 250, 255, fade * 0.72f * night_dim);
    }

    /* 2. Back-hemisphere tentacles (depth_z < 0) */
    for (int i = 0; i < JELLY_NUM_TENTACLES; i++) {
        if (st->tent[i].depth_z < 0.0f) {
            draw_tentacle(fb, &st->tent[i], &pal, t_sec, false, boost);
        }
    }

    /* 3. Frilled translucent oral arms */
    for (int i = 0; i < JELLY_NUM_ARMS; i++) {
        draw_oral_arm(fb, &st->arm[i], &pal, t_sec, boost);
    }

    /* 4. Volumetric Fresnel Translucent Bell */
    draw_fresnel_bell(fb, st->bx, st->by, st->angle, r_base, h_top, h_bot,
                      contract, t_sec, &pal, boost);

    /* 5. Front-hemisphere tentacles (depth_z >= 0) */
    for (int i = 0; i < JELLY_NUM_TENTACLES; i++) {
        if (st->tent[i].depth_z >= 0.0f) {
            draw_tentacle(fb, &st->tent[i], &pal, t_sec, true, boost);
        }
    }
}
