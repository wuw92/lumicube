/*
 * LumiCube V5 — True 3D Volumetric Sealed Vortex Flame ("3D 悬浮螺旋灵火")
 *
 * Optical architecture designed specifically for the 40mm NPBS beam-splitter prism:
 *   Layer A (Back, z < 0):  Back arc of floating 3D oxidation cradle + sheer
 *                           atmospheric heat veil + back-hemisphere 3D helical
 *                           plasma ribbons (dimmed crimson/cobalt/plum) + back embers.
 *   Layer B (Center Core):  LUT-accelerated 3D translucent Fresnel molten teardrop
 *                           (dark see-through interior attenuates back ribbons for
 *                           real 3D occlusion while preserving pure #000000 glass,
 *                           bright curved Fresnel rim + rotating 3D meridian plasma
 *                           ribs + optical specular + subtle inner furnace heart).
 *   Layer C (Front, z >= 0): Front arc of floating 3D oxidation cradle + crisp
 *                           incandescent front-hemisphere 3D helical plasma ribbons
 *                           wrapping visibly IN FRONT OF the core + bright streaked
 *                           front 3D embers.
 *   Layer D (Blow-Out/Ignite): Wind-bent 3D vortex cone & spark shear; sustained blow
 *                           collapses into a floating 3D Fresnel molten ember orb +
 *                           3 depth-sorted 3D spiraling silver-blue smoke ribbons;
 *                           tap triggers 28 converging 3D golden sparks + 3D bloom.
 *
 * Performance invariant: ZERO sinf/cosf/powf/expf/sqrtf in per-pixel loops!
 */
#include "flame.h"
#include "gfx.h"
#include <math.h>
#include <string.h>

enum {
    GW = FLAME_GRID_W,
    GH = FLAME_GRID_H,
    VEIL_SCALE = 5,
    VEIL_OX = (PANEL_WIDTH - GW * VEIL_SCALE) / 2,
    VEIL_OY = 52,
    VEIL_ROOT = 60,
    CX = PANEL_WIDTH / 2,
    CY = 362,
};

static const float PERSP_D   = 380.0f;
static const float ELEV_TILT = 0.23f;

/* -------------------------------------------------------------------------- */
/*  Precomputed L1-cached LUTs (ZERO libm transcendental calls per pixel)     */
/* -------------------------------------------------------------------------- */
static bool  s_luts_ready = false;
static float s_sin_lut[256];           /* turns [0..1) -> sin(2*pi*t) */
static float s_sqrt_lut[256];          /* [0..1] -> sqrt(t) */
static float s_fresnel_lut[256];       /* nz [0..1] -> (1 - nz)^2.40 */
static float s_veil_lut[256];          /* nz [0..1] -> 0.04 + 0.13*(1 - nz)^1.35 */
static float s_drop_top_lut[256];      /* u [0..1] -> sculpted teardrop upper profile */
static float s_drop_bot_lut[256];      /* v [0..1] -> rounded oblate lower profile */
static float s_asin_turns_lut[256];    /* nx [-1..1] -> asin(nx)/(2*pi) */
static float s_rib_lut[256];           /* t [0..1] -> t^6.5 crisp plasma ribs */
static float s_exp_lut[256];           /* x [0..8] -> exp(-x) */

static void ensure_flame_luts(void) {
    if (s_luts_ready) return;
    for (int i = 0; i < 256; ++i) {
        float t = (float)i / 255.0f;
        s_sin_lut[i]     = sinf((float)i * (6.2831853f / 256.0f));
        s_sqrt_lut[i]    = sqrtf(t);
        s_fresnel_lut[i] = powf(1.0f - t, 2.40f);
        s_veil_lut[i]    = 0.042f + 0.135f * powf(1.0f - t, 1.35f);
        float dt = 1.0f - powf(t, 1.72f);
        s_drop_top_lut[i] = (dt > 0.0f) ? (powf(dt, 0.58f) * (1.0f - 0.10f * t)) : 0.0f;
        float db = 1.0f - t * t;
        s_drop_bot_lut[i] = (db > 0.0f) ? sqrtf(db) : 0.0f;
        float nx = t * 2.0f - 1.0f;
        if (nx < -1.0f) nx = -1.0f; else if (nx > 1.0f) nx = 1.0f;
        s_asin_turns_lut[i] = asinf(nx) * (1.0f / 6.2831853f);
        s_rib_lut[i]     = powf(t, 6.5f);
        s_exp_lut[i]     = expf(-((float)i / 31.875f));
    }
    s_luts_ready = true;
}

static inline float unit(float v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

static inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline float lut_sin_turns(float turns) {
    float f = turns * 256.0f;
    int i = (int)f;
    if (f < (float)i) --i;
    float a = s_sin_lut[i & 255];
    return a + (s_sin_lut[(i + 1) & 255] - a) * (f - (float)i);
}

static inline float lut_cos_turns(float turns) {
    return lut_sin_turns(turns + 0.25f);
}

static inline float lut_exp_neg(float x) {
    if (x <= 0.0f) return 1.0f;
    int idx = (int)(x * 31.875f);
    return (idx >= 255) ? 0.0f : s_exp_lut[idx];
}

static inline uint16_t add565_px(uint16_t bg, int r, int g, int b) {
    int br = (int)((bg >> 11) & 0x1Fu) << 3;
    int bg_g = (int)((bg >> 5) & 0x3Fu) << 2;
    int bb = (int)(bg & 0x1Fu) << 3;
    int nr = br + r; if (nr > 255) nr = 255;
    int ng = bg_g + g; if (ng > 255) ng = 255;
    int nb = bb + b; if (nb > 255) nb = 255;
    return (uint16_t)(((nr & 0xF8) << 8) | ((ng & 0xFC) << 3) | (nb >> 3));
}

/* Attenuate existing RGB565 pixel (0..256 scale) — pure #000000 stays #000000! */
static inline uint16_t atten565_px(uint16_t bg, int scale_256) {
    if (!bg) return 0;
    int r = ((((bg >> 11) & 0x1Fu) << 3) * scale_256) >> 8;
    int g = ((((bg >> 5) & 0x3Fu) << 2) * scale_256) >> 8;
    int b = (((bg & 0x1Fu) << 3) * scale_256) >> 8;
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

/* Fast inline additive RGB565 composite from a precomputed RGB565 LUT entry */
static inline uint16_t add565_c(uint16_t bg, uint16_t fg) {
    if (!fg) return bg;
    if (!bg) return fg;
    int r = (((bg >> 11) & 0x1Fu) + ((fg >> 11) & 0x1Fu));
    int g = (((bg >> 5)  & 0x3Fu) + ((fg >> 5)  & 0x3Fu));
    int b = ((bg & 0x1Fu) + (fg & 0x1Fu));
    if (r > 31) r = 31;
    if (g > 63) g = 63;
    if (b > 31) b = 31;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

/* Single-pass Max-Envelope tapered capsule rasterizer into PSRAM uint8_t buffer:
 * Because consecutive segments combine via MAX (not ADD), ribbons of ANY width
 * and ANY curvature render as 100% silky continuous liquid plasma — ZERO beads,
 * ZERO joint notches, ZERO seams! */
typedef struct {
    int x0, y0, x1, y1;
} cov_bbox_t;

static inline void bbox_reset(cov_bbox_t *b) {
    b->x0 = PANEL_WIDTH;
    b->y0 = PANEL_HEIGHT;
    b->x1 = -1;
    b->y1 = -1;
}

static void stamp_capsule_max(uint8_t *cov, cov_bbox_t *bb,
                              float x0, float y0, float w0,
                              float x1, float y1, float w1,
                              float gain) {
    if (gain <= 0.008f) return;
    float max_w = (w0 > w1 ? w0 : w1) + 1.2f;
    if (max_w < 0.8f) return;

    int bx0 = (int)floorf((x0 < x1 ? x0 : x1) - max_w);
    int bx1 = (int)ceilf((x0 > x1 ? x0 : x1) + max_w);
    int by0 = (int)floorf((y0 < y1 ? y0 : y1) - max_w);
    int by1 = (int)ceilf((y0 > y1 ? y0 : y1) + max_w);
    if (bx0 < 0) bx0 = 0;
    if (by0 < 0) by0 = 0;
    if (bx1 >= PANEL_WIDTH) bx1 = PANEL_WIDTH - 1;
    if (by1 >= PANEL_HEIGHT) by1 = PANEL_HEIGHT - 1;
    if (bx0 > bx1 || by0 > by1) return;

    if (bx0 < bb->x0) bb->x0 = bx0;
    if (by0 < bb->y0) bb->y0 = by0;
    if (bx1 > bb->x1) bb->x1 = bx1;
    if (by1 > bb->y1) bb->y1 = by1;

    float vx = x1 - x0;
    float vy = y1 - y0;
    float len2 = vx * vx + vy * vy;
    float inv_len2 = (len2 > 1e-4f) ? (1.0f / len2) : 0.0f;
    float dw = w1 - w0;
    float g255 = clampf(gain, 0.0f, 1.0f) * 255.0f;

    for (int py = by0; py <= by1; ++py) {
        float fy = (float)py + 0.5f - y0;
        uint8_t *row = cov + (size_t)py * PANEL_WIDTH;
        for (int px = bx0; px <= bx1; ++px) {
            float fx = (float)px + 0.5f - x0;
            float proj = (fx * vx + fy * vy) * inv_len2;
            if (proj < 0.0f) proj = 0.0f;
            else if (proj > 1.0f) proj = 1.0f;
            float dx = fx - proj * vx;
            float dy = fy - proj * vy;
            float r = w0 + dw * proj + 0.9f;
            float d2 = dx * dx + dy * dy;
            float r2 = r * r;
            if (d2 >= r2) continue;
            int v = (int)((1.0f - d2 / r2) * g255);
            if (v > 255) v = 255;
            if (v > row[px]) row[px] = (uint8_t)v;
        }
    }
}

/* Composite one ribbon's tight bbox onto fb through a 256-entry LUT and clear it */
static void flush_cov_lut(uint16_t *fb, uint8_t *cov, const cov_bbox_t *bb,
                          const uint16_t pal[256]) {
    if (bb->x0 > bb->x1 || bb->y0 > bb->y1) return;
    for (int py = bb->y0; py <= bb->y1; ++py) {
        uint8_t  *crow = cov + (size_t)py * PANEL_WIDTH;
        uint16_t *frow = fb  + (size_t)py * PANEL_WIDTH;
        for (int px = bb->x0; px <= bb->x1; ++px) {
            uint8_t v = crow[px];
            if (!v) continue;
            crow[px] = 0;
            frow[px] = add565_c(frow[px], pal[v]);
        }
    }
}

/* Fast standalone tapered additive capsule (used for single spark trails) */
static void add_taper_seg_aa(uint16_t *fb,
                             float x0, float y0, float w0,
                             float x1, float y1, float w1,
                             int cr, int cg, int cb, float intensity) {
    if (intensity <= 0.008f) return;
    float max_w = (w0 > w1 ? w0 : w1) + 1.2f;
    if (max_w < 0.8f) return;

    int bx0 = (int)floorf((x0 < x1 ? x0 : x1) - max_w);
    int bx1 = (int)ceilf((x0 > x1 ? x0 : x1) + max_w);
    int by0 = (int)floorf((y0 < y1 ? y0 : y1) - max_w);
    int by1 = (int)ceilf((y0 > y1 ? y0 : y1) + max_w);
    if (bx0 < 0) bx0 = 0;
    if (by0 < 0) by0 = 0;
    if (bx1 >= PANEL_WIDTH) bx1 = PANEL_WIDTH - 1;
    if (by1 >= PANEL_HEIGHT) by1 = PANEL_HEIGHT - 1;
    if (bx0 > bx1 || by0 > by1) return;

    float vx = x1 - x0;
    float vy = y1 - y0;
    float len2 = vx * vx + vy * vy;
    float inv_len2 = (len2 > 1e-4f) ? (1.0f / len2) : 0.0f;
    float dw = w1 - w0;

    for (int py = by0; py <= by1; ++py) {
        float fy = (float)py + 0.5f - y0;
        uint16_t *row = fb + (size_t)py * PANEL_WIDTH;
        for (int px = bx0; px <= bx1; ++px) {
            float fx = (float)px + 0.5f - x0;
            float proj = (fx * vx + fy * vy) * inv_len2;
            if (proj < 0.0f) proj = 0.0f;
            else if (proj > 1.0f) proj = 1.0f;
            float dx = fx - proj * vx;
            float dy = fy - proj * vy;
            float r = w0 + dw * proj + 0.9f;
            float d2 = dx * dx + dy * dy;
            float r2 = r * r;
            if (d2 >= r2) continue;
            float t = 1.0f - d2 / r2;
            float w = t * t * intensity;
            int ar = (int)(cr * w);
            int ag = (int)(cg * w);
            int ab = (int)(cb * w);
            if ((ar | ag | ab) > 0) {
                row[px] = add565_px(row[px], ar, ag, ab);
            }
        }
    }
}

/* -------------------------------------------------------------------------- */
/*  Three Flame Chemistries (Amber Fire, Spirit Cyan, Amethyst Flame)         */
/* -------------------------------------------------------------------------- */
typedef struct {
    uint8_t back_r, back_g, back_b;       /* back-hemisphere deep atmospheric fire */
    uint8_t aura_r, aura_g, aura_b;       /* front ribbon outer fire sheath */
    uint8_t body_r, body_g, body_b;       /* front ribbon luminous mid body */
    uint8_t core_r, core_g, core_b;       /* front ribbon incandescent spine */
    uint8_t rim_r,  rim_g,  rim_b;        /* 3D Fresnel core bright rim */
    uint8_t rib_r,  rib_g,  rib_b;        /* 3D Fresnel core rotating meridian ribs */
    uint8_t heart_r, heart_g, heart_b;    /* subtle deep inner furnace nucleus */
    uint8_t veil_r, veil_g, veil_b;       /* dark tinted glass interior */
    uint8_t ring_r, ring_g, ring_b;       /* lower oxidation cradle ring */
    uint8_t spk_r,  spk_g,  spk_b;        /* orbiting 3D spark halo */
} flame_pal_t;

static flame_pal_t get_flame_pal(uint8_t chem_id) {
    switch (chem_id % 3) {
        case 1: /* Spirit Cyan (翠蓝灵火) */
            return (flame_pal_t){
                .back_r = 12,  .back_g = 62,  .back_b = 205,
                .aura_r = 0,   .aura_g = 135, .aura_b = 255,
                .body_r = 25,  .body_g = 225, .body_b = 255,
                .core_r = 225, .core_g = 255, .core_b = 255,
                .rim_r  = 70,  .rim_g  = 242, .rim_b  = 255,
                .rib_r  = 115, .rib_g  = 255, .rib_b  = 225,
                .heart_r = 18, .heart_g = 165,.heart_b = 255,
                .veil_r = 4,   .veil_g = 24,  .veil_b = 62,
                .ring_r = 115, .ring_g = 72,  .ring_b = 255,
                .spk_r  = 55,  .spk_g  = 230, .spk_b  = 255,
            };
        case 2: /* Amethyst Flame (紫晶冥火) */
            return (flame_pal_t){
                .back_r = 105, .back_g = 16,  .back_b = 190,
                .aura_r = 172, .aura_g = 34,  .aura_b = 255,
                .body_r = 238, .body_g = 96,  .body_b = 255,
                .core_r = 255, .core_g = 228, .core_b = 255,
                .rim_r  = 248, .rim_g  = 118, .rim_b  = 255,
                .rib_r  = 255, .rib_g  = 178, .rib_b  = 245,
                .heart_r = 195,.heart_g = 42, .heart_b = 235,
                .veil_r = 32,  .veil_g = 6,   .veil_b = 54,
                .ring_r = 72,  .ring_g = 128, .ring_b = 255,
                .spk_r  = 240, .spk_g  = 100, .spk_b  = 255,
            };
        default: /* Amber Fire (琥珀灵火) */
            return (flame_pal_t){
                .back_r = 195, .back_g = 30,  .back_b = 4,
                .aura_r = 255, .aura_g = 72,  .aura_b = 6,
                .body_r = 255, .body_g = 164, .body_b = 24,
                .core_r = 255, .core_g = 244, .core_b = 186,
                .rim_r  = 255, .rim_g  = 148, .rim_b  = 26,
                .rib_r  = 255, .rib_g  = 205, .rib_b  = 72,
                .heart_r = 240,.heart_g = 76, .heart_b = 10,
                .veil_r = 46,  .veil_g = 8,   .veil_b = 2,
                .ring_r = 42,  .ring_g = 138, .ring_b = 255,
                .spk_r  = 255, .spk_g  = 155, .spk_b  = 34,
            };
    }
}

static void build_tables(flame_state_t *st) {
    ensure_flame_luts();
    /* Sheer atmospheric heat/smoke veil palettes (kept translucent & deep!) */
    static const uint8_t colors[4][9][3] = {
        /* 0: Amber sheer heat veil */
        {{0,0,0}, {24,2,0}, {68,9,0}, {118,22,2}, {158,44,5},
         {190,74,10}, {215,108,20}, {235,148,44}, {255,192,88}},
        /* 1: Spirit Cyan sheer heat veil */
        {{0,0,0}, {2,6,28}, {6,18,76}, {6,42,132}, {8,78,175},
         {12,118,205}, {28,158,228}, {68,198,245}, {128,232,255}},
        /* 2: Amethyst sheer heat veil */
        {{0,0,0}, {14,2,28}, {42,6,78}, {78,14,132}, {112,24,178},
         {148,38,210}, {182,66,232}, {215,112,245}, {242,168,255}},
        /* 3: Silver-blue translucent smoke veil */
        {{0,0,0}, {8,14,26}, {20,34,54}, {36,56,84}, {54,80,114},
         {76,108,146}, {104,138,176}, {138,172,208}, {178,208,238}},
    };
    for (int i = 0; i < 256; ++i) {
        st->wave[i] = s_sin_lut[i];
        float u = (float)i / 255.0f;
        for (int p = 0; p < 4; ++p) {
            const uint8_t *a = colors[p][i >> 5];
            const uint8_t *b = colors[p][(i >> 5) + 1];
            int f = i & 31;
            st->lut[p][i] = gfx_rgb565((uint8_t)((a[0] * (32 - f) + b[0] * f) >> 5),
                                       (uint8_t)((a[1] * (32 - f) + b[1] * f) >> 5),
                                       (uint8_t)((a[2] * (32 - f) + b[2] * f) >> 5));
        }

        /* Precompute silky high-contrast multi-band plasma LUTs for all 3 chemistries */
        float w_aura  = powf(u, 1.55f);
        float w_body  = powf(u, 2.45f);
        float w_spine = powf(u, 5.20f);
        float w_back  = powf(u, 1.65f);
        float w_bmid  = powf(u, 3.10f);
        float w_rhalo = powf(u, 1.85f);
        float w_rrim  = powf(u, 5.50f);

        for (uint8_t c = 0; c < 3; ++c) {
            flame_pal_t pal = get_flame_pal(c);

            float fr = pal.aura_r * w_aura * 0.58f + pal.body_r * w_body * 0.78f + pal.core_r * w_spine * 1.05f;
            float fg = pal.aura_g * w_aura * 0.58f + pal.body_g * w_body * 0.78f + pal.core_g * w_spine * 1.05f;
            float fb = pal.aura_b * w_aura * 0.58f + pal.body_b * w_body * 0.78f + pal.core_b * w_spine * 1.05f;
            st->rib_front[c][i] = gfx_rgb565((uint8_t)clampf(fr, 0.0f, 255.0f),
                                             (uint8_t)clampf(fg, 0.0f, 255.0f),
                                             (uint8_t)clampf(fb, 0.0f, 255.0f));

            float br = pal.back_r * w_back * 0.68f + pal.aura_r * w_bmid * 0.42f;
            float bg = pal.back_g * w_back * 0.68f + pal.aura_g * w_bmid * 0.42f;
            float bb = pal.back_b * w_back * 0.68f + pal.aura_b * w_bmid * 0.42f;
            st->rib_back[c][i] = gfx_rgb565((uint8_t)clampf(br, 0.0f, 255.0f),
                                            (uint8_t)clampf(bg, 0.0f, 255.0f),
                                            (uint8_t)clampf(bb, 0.0f, 255.0f));

            float rr = pal.ring_r * w_rhalo * 0.46f + (pal.ring_r * 0.50f + 120.0f) * w_rrim * 0.80f;
            float rg = pal.ring_g * w_rhalo * 0.46f + (pal.ring_g * 0.55f + 100.0f) * w_rrim * 0.80f;
            float rb = pal.ring_b * w_rhalo * 0.46f + 255.0f * w_rrim * 0.88f;
            st->ring_lut[c][i] = gfx_rgb565((uint8_t)clampf(rr, 0.0f, 255.0f),
                                            (uint8_t)clampf(rg, 0.0f, 255.0f),
                                            (uint8_t)clampf(rb, 0.0f, 255.0f));
        }

        /* Precompute silky 3D silver-blue smoke LUTs (front & receding back) */
        float sw = powf(u, 1.75f);
        float sc = powf(u, 4.40f);
        st->smoke_front[i] = gfx_rgb565((uint8_t)clampf(110.0f * sw * 0.52f + 215.0f * sc * 0.62f, 0.0f, 255.0f),
                                        (uint8_t)clampf(162.0f * sw * 0.52f + 238.0f * sc * 0.62f, 0.0f, 255.0f),
                                        (uint8_t)clampf(216.0f * sw * 0.52f + 255.0f * sc * 0.62f, 0.0f, 255.0f));
        st->smoke_back[i]  = gfx_rgb565((uint8_t)clampf(52.0f * sw * 0.48f, 0.0f, 255.0f),
                                        (uint8_t)clampf(86.0f * sw * 0.48f, 0.0f, 255.0f),
                                        (uint8_t)clampf(134.0f * sw * 0.48f, 0.0f, 255.0f));
    }
}

/* -------------------------------------------------------------------------- */
/*  Public Lifecycle API                                                      */
/* -------------------------------------------------------------------------- */
void flame_init(flame_state_t *st) {
    if (!st) return;
    memset(st, 0, sizeof(*st));
    build_tables(st);
    for (int i = 0; i < FLAME_NUM_SPARK; ++i) {
        st->sp[i].height     = (float)i / (float)FLAME_NUM_SPARK;
        st->sp[i].phase      = (float)i * 0.381966f;
        st->sp[i].radius_off = (float)((i * 7) % 11) * 2.8f;
        st->sp[i].speed_mul  = 0.82f + 0.12f * (float)(i % 5);
    }
    st->mode        = FLAME_STATE_BURNING;
    st->vortex_spin = 1.0f;
    st->ember_glow  = 1.0f;
    st->initialized = true;
}

void flame_ignite(flame_state_t *st) {
    if (!st) return;
    st->mode         = FLAME_STATE_BURNING;
    st->ignite_flash = 1.0f;
    st->ember_glow   = 1.0f;
    st->smoke_rise   = 0.0f;
    st->flare        = 0.65f;
    memset(st->density[st->active], 0, sizeof(st->density[0]));
    for (int i = 0; i < FLAME_NUM_SPARK; ++i) {
        st->sp[i].height = (float)(i % 7) * 0.12f;
        st->sp[i].phase  = (float)i * 0.381966f;
        st->sp[i].drift  = 0.0f;
        st->sp[i].x      = 0.0f;
        st->sp[i].y      = 0.0f;
    }
}

void flame_extinguish(flame_state_t *st) {
    if (!st || st->mode == FLAME_STATE_EXTINGUISHED) return;
    st->mode         = FLAME_STATE_EXTINGUISHED;
    st->ember_glow   = 1.0f;
    st->smoke_rise   = 0.0f;
    st->ignite_flash = 0.0f;
    st->flare        = 0.0f;
}

/* -------------------------------------------------------------------------- */
/*  Lightweight Advected Atmospheric Heat/Smoke Veil (Sheer & Hollow-Hearted) */
/* -------------------------------------------------------------------------- */
static inline float sample_grid(const float *field, float x, float y) {
    if (x < 0.0f) x = 0.0f;
    if (x > (float)(GW - 2)) x = (float)(GW - 2);
    if (y < 0.0f) y = 0.0f;
    if (y > (float)(GH - 2)) y = (float)(GH - 2);
    int ix = (int)x, iy = (int)y;
    const float *p = field + iy * GW + ix;
    float fx = x - (float)ix, fy = y - (float)iy;
    float a = p[0] + (p[1] - p[0]) * fx;
    float b = p[GW] + (p[GW + 1] - p[GW]) * fx;
    return a + (b - a) * fy;
}

static void inject_wisp(float *row, float center, float width, float fuel) {
    if (width < 0.4f || fuel <= 0.0f) return;
    int left  = (int)(center - width) + 1;
    int right = (int)(center + width);
    if (left < 2) left = 2;
    if (right > GW - 3) right = GW - 3;
    float inv = 1.0f / width;
    for (int x = left; x <= right; ++x) {
        float u = ((float)x - center) * inv;
        float v = (1.0f - u * u) * fuel;
        if (v > row[x]) row[x] = v;
    }
}

static void step_veil(flame_state_t *st, float dt, float t) {
    const float *src = st->density[st->active];
    st->active ^= 1;
    float *dst = st->density[st->active];
    bool lit = (st->mode == FLAME_STATE_BURNING);
    float step = dt * 22.0f;
    float spin[GW], rise[GW];
    for (int x = 1; x < GW - 1; ++x) {
        spin[x] = lut_sin_turns((float)x * 0.048f + t * 0.44f);
        rise[x] = (lit ? 1.55f : 0.92f) * step * (1.0f + 0.22f * spin[x]);
    }
    float growth = lit ? unit((1.0f - st->ignite_flash) * 1.65f) : 1.0f;
    float root_x = GW * 0.5f;
    float keep   = 1.0f - (lit ? 0.24f : 0.145f) * step;
    if (keep < 0.4f) keep = 0.4f;

    for (int y = 1; y <= VEIL_ROOT + 4; ++y) {
        float *row = dst + y * GW;
        float h = (float)(VEIL_ROOT - y);
        float u = unit(h * (1.0f / 54.0f));
        float w1 = lut_sin_turns(t * 0.65f - h * 0.028f);
        float w2 = lut_sin_turns(t * 0.98f - h * 0.052f + 0.21f);
        float vx = clampf(st->wind_x, -2.5f, 2.5f) * (0.45f + 0.85f * u);
        float curl = w1 * (0.55f + 1.15f * u);
        for (int x = 1; x < GW - 1; ++x) {
            float dx = vx + curl * spin[x];
            float v = sample_grid(src, (float)x - dx * step, (float)y + rise[x]) * keep - 0.012f * step;
            row[x] = (v > 0.0f) ? v : 0.0f;
        }

        float bend = clampf(st->wind_x, -2.5f, 2.5f) * (3.0f * u + 12.0f * u * u);
        float cx = root_x + bend;

        if (lit && h >= 2.0f && h <= 52.0f * growth) {
            /* Inject lush rising wispy flame licks along the helical flanks & upper spire,
               while keeping the lower-center core dark & hollow so the 3D Fresnel heart pops! */
            float env_r = (5.5f + 7.8f * lut_sin_turns(u * 0.44f)) * (1.0f - 0.70f * u);
            float ph = st->spin_phase + u * 1.15f;
            float side1 = lut_cos_turns(ph) * env_r;
            float side2 = lut_cos_turns(ph + 0.38f) * env_r;
            float spire = (1.0f - u * 0.65f) * growth * (0.48f + 0.42f * u);
            inject_wisp(row, cx + side1 + 2.0f * w1, 2.8f + 1.9f * (1.0f - u), spire * 0.68f);
            inject_wisp(row, cx + side2 - 1.8f * w2, 2.5f + 1.6f * (1.0f - u), spire * 0.58f);
            if (u > 0.34f) {
                float tip_f = unit((u - 0.34f) * 2.1f) * (1.0f - u * 0.92f) * growth;
                inject_wisp(row, cx + 3.4f * w1 + 2.0f * w2, 3.8f * (1.0f - u * 0.45f), tip_f * 0.92f);
                inject_wisp(row, cx - 2.6f * w2 + 1.5f * w1, 2.6f * (1.0f - u * 0.50f), tip_f * 0.72f);
            }
        } else if (!lit && h >= 2.0f) {
            float plume = (0.34f + 0.66f * st->ember_glow) * unit(st->smoke_rise * 1.45f - u * 0.75f) * (1.0f - u * 0.80f);
            float sw = (2.6f + 8.5f * u) * w1;
            inject_wisp(row, cx + sw, 2.4f + 3.2f * u, plume * 0.82f);
            inject_wisp(row, cx - sw * 0.78f + 3.2f * w2, 2.0f + 2.6f * u, plume * 0.64f);
        }

        /* Soft border feathering so gusts never clip the simulation box */
        for (int i = 1; i < 7; ++i) {
            float f = (float)i * (1.0f / 7.0f);
            row[i] *= f;
            row[GW - 1 - i] *= f;
        }
        if (y < 7) {
            float f = (float)y * (1.0f / 7.0f);
            for (int x = 1; x < GW - 1; ++x) row[x] *= f;
        }
    }
}

static void draw_veil(const flame_state_t *st, uint16_t *fb) {
    const uint16_t *pal = st->lut[st->mode == FLAME_STATE_BURNING ? st->chem_id : 3];
    const float *field  = st->density[st->active];
    float scale_v = (st->mode == FLAME_STATE_BURNING) ? 185.0f : 195.0f;

    for (int y = 0; y <= VEIL_ROOT + 2; ++y) {
        const float *p = field + y * GW;
        int py0 = VEIL_OY + VEIL_SCALE * y;
        if (py0 < 0 || py0 + VEIL_SCALE >= PANEL_HEIGHT) continue;
        for (int x = 0; x < GW - 1; ++x, ++p) {
            if (p[0] + p[1] + p[GW] + p[GW + 1] < 0.04f) continue;
            int px0 = VEIL_OX + VEIL_SCALE * x;
            if (px0 < 0 || px0 + VEIL_SCALE >= PANEL_WIDTH) continue;

            int a  = (int)(p[0] * scale_v);
            int b  = (int)(p[1] * scale_v);
            int da = (int)(p[GW] * scale_v) - a;
            int db = (int)(p[GW + 1] * scale_v) - b;

            uint16_t *row = fb + (size_t)py0 * PANEL_WIDTH + px0;
            for (int j = 0; j < VEIL_SCALE; ++j, row += PANEL_WIDTH) {
                int l = a * VEIL_SCALE + da * j;
                int delta = b * VEIL_SCALE + db * j - l;
                for (int k = 0; k < VEIL_SCALE; ++k) {
                    int v = (l * VEIL_SCALE + delta * k) / (VEIL_SCALE * VEIL_SCALE);
                    if (v > 10) {
                        uint16_t c = pal[v > 255 ? 255 : v];
                        if (c) {
                            int cr = (int)((c >> 11) & 0x1Fu) << 3;
                            int cg = (int)((c >> 5) & 0x3Fu) << 2;
                            int cb = (int)(c & 0x1Fu) << 3;
                            row[k] = add565_px(row[k], cr, cg, cb);
                        }
                    }
                }
            }
        }
    }
}

/* -------------------------------------------------------------------------- */
/*  3D Perspective Projection Helpers                                         */
/* -------------------------------------------------------------------------- */
typedef struct {
    float sx, sy;
    float z;
    float persp;
    float width;
    float heat;
} ribbon_pt_t;

static inline void project_3d(float x3, float y3_rel, float z3,
                              float base_x, float base_y,
                              float *out_sx, float *out_sy, float *out_persp) {
    float denom = PERSP_D - z3;
    if (denom < 120.0f) denom = 120.0f;
    float persp = PERSP_D / denom;
    *out_sx = base_x + x3 * persp;
    *out_sy = base_y + (y3_rel + z3 * ELEV_TILT) * persp;
    *out_persp = persp;
}

/* -------------------------------------------------------------------------- */
/*  Floating 3D Oxidation Cradle Ring (Silky Max-Envelope Halo, Zero Beads!)  */
/* -------------------------------------------------------------------------- */
static void draw_cradle_ring_3d(flame_state_t *st, uint16_t *fb,
                                float base_x, float base_y, float spin_phase,
                                float intensity, bool front) {
    if (intensity <= 0.02f) return;
    enum { N = 40 };
    float rx = 46.0f;
    float rz = 46.0f;
    float sx[N + 1], sy[N + 1], zz[N + 1], pp[N + 1];

    for (int i = 0; i <= N; ++i) {
        float a = (float)i / (float)N;
        float x3 = lut_cos_turns(a) * rx;
        float z3 = lut_sin_turns(a) * rz;
        project_3d(x3, 0.0f, z3, base_x, base_y, &sx[i], &sy[i], &pp[i]);
        zz[i] = z3;
    }

    cov_bbox_t bb;
    bbox_reset(&bb);
    for (int i = 0; i < N; ++i) {
        float zm = 0.5f * (zz[i] + zz[i + 1]);
        if ((zm >= 0.0f) != front) continue;
        float zn = clampf(zm / rz, -1.0f, 1.0f);
        float side_fade = front ? (0.58f + 0.42f * zn) : (0.28f + 0.30f * (zn + 1.0f));
        float pulse = 0.86f + 0.14f * lut_sin_turns((float)i * (2.0f / (float)N) - spin_phase * 1.6f);
        float gain = intensity * side_fade * pulse;
        stamp_capsule_max(st->rib_cov, &bb,
                          sx[i], sy[i], 9.0f * pp[i],
                          sx[i + 1], sy[i + 1], 9.0f * pp[i + 1],
                          gain);
    }
    flush_cov_lut(fb, st->rib_cov, &bb, st->ring_lut[st->chem_id]);
}

/* -------------------------------------------------------------------------- */
/*  Layer B: 3D Translucent Fresnel Molten Teardrop Core (100% LUT-driven!)   */
/* -------------------------------------------------------------------------- */
static void draw_fresnel_core(uint16_t *fb, const flame_pal_t *pal,
                              float cx, float cy, float tilt_rad,
                              float scale, float spin_phase, float t_sec,
                              float glow_boost) {
    if (scale <= 0.12f) return;

    float rx    = 42.0f * scale;
    float h_top = 72.0f * scale;
    float h_bot = 36.0f * scale;
    float ca    = cosf(tilt_rad);
    float sa    = sinf(tilt_rad);

    float pad_x   = rx + 16.0f;
    float pad_top = h_top + 16.0f;
    float pad_bot = h_bot + 16.0f;
    int x0 = (int)floorf(cx - pad_x);
    int x1 = (int)ceilf(cx + pad_x);
    int y0 = (int)floorf(cy - pad_top);
    int y1 = (int)ceilf(cy + pad_bot);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= PANEL_WIDTH)  x1 = PANEL_WIDTH - 1;
    if (y1 >= PANEL_HEIGHT) y1 = PANEL_HEIGHT - 1;

    float inv_ht = 1.0f / (h_top + 1e-4f);
    float inv_hb = 1.0f / (h_bot + 1e-4f);
    float inv_rx = 1.0f / (rx + 1e-4f);
    float pulse  = 0.88f + 0.12f * lut_sin_turns(t_sec * 0.68f);
    float boost  = (0.94f + 0.36f * glow_boost) * pulse;
    float sway_p = t_sec * 0.85f;

    for (int py = y0; py <= y1; ++py) {
        float dy  = ((float)py + 0.5f) - cy;
        float lx0 = ((float)x0 + 0.5f - cx) * ca + dy * sa;
        float ly0 = -((float)x0 + 0.5f - cx) * sa + dy * ca;
        uint16_t *row = fb + (size_t)py * PANEL_WIDTH;

        for (int px = x0; px <= x1; ++px) {
            float lx = lx0;
            float ly = ly0;
            lx0 += ca;
            ly0 -= sa;

            if (ly < -h_top - 4.0f || ly > h_bot + 4.0f) continue;

            float w_at_y;
            float ny;
            float edge_aa = 1.0f;
            float apex_fade = 1.0f;

            if (ly <= 0.0f) {
                float u = -ly * inv_ht;
                if (u > 1.04f) continue;
                int ui = (int)(u * 255.0f);
                if (ui > 255) ui = 255;
                /* Subtle living flame sway toward the teardrop crown */
                lx -= u * u * 5.2f * scale * lut_sin_turns(sway_p - u * 0.45f);
                w_at_y = rx * s_drop_top_lut[ui];
                ny = -u * 0.72f;
                if (u > 0.92f) edge_aa *= clampf((1.04f - u) * 8.33f, 0.0f, 1.0f);
                apex_fade = 1.0f - 0.32f * u * u;
            } else {
                float v = ly * inv_hb;
                if (v > 1.04f) continue;
                int vi = (int)(v * 255.0f);
                if (vi > 255) vi = 255;
                w_at_y = rx * s_drop_bot_lut[vi];
                ny = v * 0.80f;
                if (v > 0.92f) edge_aa *= clampf((1.04f - v) * 8.33f, 0.0f, 1.0f);
            }

            float ax = (lx >= 0.0f) ? lx : -lx;
            if (ax > w_at_y + 5.0f) continue;

            /* Soft outer fiery rim bloom outside the teardrop silhouette */
            if (ax > w_at_y) {
                float ob = (w_at_y + 5.0f - ax) * 0.20f;
                float bw = ob * ob * edge_aa * 0.45f * boost;
                int br = (int)(pal->aura_r * bw);
                int bg_c = (int)(pal->aura_g * bw);
                int bb = (int)(pal->aura_b * bw);
                if ((br | bg_c | bb) > 0) row[px] = add565_px(row[px], br, bg_c, bb);
                continue;
            }

            if (ax > w_at_y - 2.4f) {
                float ea = (w_at_y - ax) * (1.0f / 2.4f);
                if (ea < 1.0f) edge_aa *= (0.45f + 0.55f * ea);
            }
            if (edge_aa <= 0.01f) continue;

            float nx = lx / (w_at_y + 1e-4f);
            if (nx > 1.0f) nx = 1.0f; else if (nx < -1.0f) nx = -1.0f;

            float nz2 = 1.0f - nx * nx * 0.92f - ny * ny * 0.56f;
            int nzi = 0;
            if (nz2 > 0.0f) {
                int z2i = (int)(nz2 * 255.0f);
                if (z2i > 255) z2i = 255;
                nzi = (int)(s_sqrt_lut[z2i] * 255.0f);
                if (nzi > 255) nzi = 255;
            }

            float fresnel = s_fresnel_lut[nzi];
            float veil    = s_veil_lut[nzi];

            /* Translucent smoky-crystal occlusion of Layer A back ribbons!
               Pure #000000 pixels remain strictly #000000 (invisible glass). */
            int trans_scale = (int)(256.0f * (1.0f - 0.66f * edge_aa * (0.55f + 0.45f * fresnel)));
            uint16_t bg = atten565_px(row[px], trans_scale);

            /* Helical S-twisted 3D meridian plasma ribs spiraling up the teardrop! */
            int nxi = (int)((nx + 1.0f) * 127.5f);
            if (nxi < 0) nxi = 0; else if (nxi > 255) nxi = 255;
            float phi_turns = s_asin_turns_lut[nxi];
            float twist_turns = -ly * (0.0085f / (scale + 0.1f));
            float rwave = 0.5f + 0.5f * lut_sin_turns(phi_turns * 6.0f + spin_phase * 1.35f + twist_turns);
            int rwi = (int)(rwave * 255.0f);
            if (rwi > 255) rwi = 255;
            float nz_f = (float)nzi * (1.0f / 255.0f);
            float rib = s_rib_lut[rwi] * apex_fade * (0.24f + 0.76f * (1.0f - nz_f * 0.68f));

            /* Upper-left curved blown-glass optical specular sheen */
            float sx = nx + 0.38f;
            float sy = ny + 0.42f;
            float spec = lut_exp_neg((sx * sx + sy * sy) * 14.0f) * 0.48f;

            /* Warm glowing deep inner floating furnace heart (leaves outer 75% dark glass!) */
            float hx = lx * inv_rx * 2.2f;
            float hy = (ly - 5.0f * scale) * inv_hb * 1.9f;
            float heart = lut_exp_neg((hx * hx + hy * hy) * 2.6f) * 0.55f * pulse;

            /* Subtle sapphire/violet lower oxidation cradle bounce along bottom curve */
            float bounce = (ny > 0.25f) ? ((ny - 0.25f) * 1.25f * (0.35f + 0.65f * fresnel)) : 0.0f;

            float rim_w = fresnel * 1.05f * boost;
            float rib_w = rib * 0.72f * boost;

            float fr = pal->veil_r * veil
                     + pal->rim_r  * rim_w
                     + pal->rib_r  * rib_w
                     + pal->heart_r * heart
                     + pal->ring_r * bounce * 0.45f
                     + 255.0f * spec * 0.80f;
            float fg = pal->veil_g * veil
                     + pal->rim_g  * rim_w
                     + pal->rib_g  * rib_w
                     + pal->heart_g * heart
                     + pal->ring_g * bounce * 0.50f
                     + 244.0f * spec * 0.76f;
            float fb_c = pal->veil_b * veil
                       + pal->rim_b  * rim_w
                       + pal->rib_b  * rib_w
                       + pal->heart_b * heart
                       + pal->ring_b * bounce * 0.65f
                       + 225.0f * spec * 0.72f;

            int ar = (int)(fr * edge_aa);
            int ag = (int)(fg * edge_aa);
            int ab = (int)(fb_c * edge_aa);
            row[px] = add565_px(bg, ar, ag, ab);
        }
    }
}

/* -------------------------------------------------------------------------- */
/*  Layer A & C: 5 Sculpted 3D Helical Plasma Ribbons                         */
/* -------------------------------------------------------------------------- */
static void build_fire_ribbons(const flame_state_t *st, float t_sec, float growth,
                               ribbon_pt_t out_pts[FLAME_NUM_RIBBONS][FLAME_RIBBON_SEGS + 1]) {
    static const float h_scale[FLAME_NUM_RIBBONS] = { 1.02f, 0.84f, 0.95f, 0.76f, 0.90f };
    static const float r_scale[FLAME_NUM_RIBBONS] = { 1.06f, 0.91f, 1.01f, 0.86f, 0.96f };
    static const float w_scale[FLAME_NUM_RIBBONS] = { 1.15f, 0.90f, 1.04f, 0.85f, 0.98f };
    static const float t_scale[FLAME_NUM_RIBBONS] = { 1.32f, 1.08f, 1.24f, 1.42f, 1.15f };

    float wind_c = clampf(st->wind_x, -2.5f, 2.5f);
    float calm   = 1.0f - 0.16f * st->night_calm;
    float base_h = 282.0f * growth * calm;

    for (int k = 0; k < FLAME_NUM_RIBBONS; ++k) {
        float fk = (float)k;
        float base_ang = fk * (1.0f / (float)FLAME_NUM_RIBBONS);
        float breath = 1.0f + 0.06f * lut_sin_turns(t_sec * (0.48f + 0.07f * fk) + fk * 0.37f);
        float r_max_h = base_h * h_scale[k] * breath;
        float twist_total = t_scale[k];

        for (int s = 0; s <= FLAME_RIBBON_SEGS; ++s) {
            float u = (float)s / (float)FLAME_RIBBON_SEGS;

            /* Teardrop-spire 3D radial envelope:
               roots emerge organically from the floating oxidation cradle (r ~ 34),
               flare gracefully outside the 3D Fresnel core (r ~ 64 at u=0.26),
               then taper into dancing helical flame tongues at the crown! */
            float swell = lut_sin_turns(clampf(u * 0.56f + 0.09f, 0.0f, 0.5f));
            float taper = (1.0f - u * 0.85f);
            float env_r = (22.0f + 56.0f * swell * taper) * r_scale[k] * (0.40f + 0.60f * growth);

            /* Organic upper-half flame-lick peel & buoyancy turbulence */
            float lick_mask = unit((u - 0.44f) * 1.85f);
            float turb = lut_sin_turns(u * 1.40f - t_sec * (0.92f + 0.11f * fk) + fk * 0.41f);
            env_r += lick_mask * (8.5f + 10.5f * turb) * growth;

            /* Variable helical pitch: wraps smoothly around core, stretches into rising flame spires */
            float pitch_u = u * 0.70f + (1.0f - (1.0f - u) * (1.0f - u)) * 0.30f;
            float theta = base_ang + st->spin_phase + pitch_u * twist_total
                        + 0.048f * lut_sin_turns(u * 1.8f - t_sec * 1.1f + fk * 0.29f);

            /* 3D wind-bent cone axis (keeps comfortably inside 480x480!) */
            float bend_x = wind_c * (14.0f * u + 44.0f * u * u) * growth;
            float bend_z = st->wind_z * (10.0f * u + 22.0f * u * u) * growth;
            float sway_x = (3.5f + 12.5f * u * u) * lut_sin_turns(t_sec * 0.54f - u * 0.58f + fk * 0.19f);

            float x3 = env_r * lut_cos_turns(theta) + bend_x + sway_x;
            float z3 = env_r * lut_sin_turns(theta) + bend_z;
            float y3 = 12.0f - u * (r_max_h + 12.0f);

            ribbon_pt_t *pt = &out_pts[k][s];
            project_3d(x3, y3, z3, (float)CX, (float)CY, &pt->sx, &pt->sy, &pt->persp);
            pt->z = z3;

            /* Lush volumetric flame sheet width + traveling upward heat wave */
            float base_in  = unit(u * 6.5f);
            float tip_out  = unit((1.0f - u) * 1.28f);
            float wave_w   = 0.78f + 0.22f * lut_sin_turns(u * 2.1f - t_sec * 1.45f + fk * 0.31f);
            pt->width = (2.6f + 11.2f * base_in * tip_out * (0.58f + 0.42f * (1.0f - u)))
                      * w_scale[k] * wave_w * pt->persp * (0.42f + 0.58f * growth);

            float heat_pulse = 0.82f + 0.18f * lut_sin_turns(u * 1.75f - t_sec * 1.65f + fk * 0.23f);
            float spire_keep = unit((1.0f - u) * 2.6f);
            pt->heat = base_in * spire_keep * heat_pulse * (0.98f + 0.18f * st->flare);
        }
    }
}

static void draw_fire_ribbons_pass(flame_state_t *st, uint16_t *fb,
                                   const ribbon_pt_t pts[FLAME_NUM_RIBBONS][FLAME_RIBBON_SEGS + 1],
                                   bool front_pass) {
    const uint16_t *pal = front_pass ? st->rib_front[st->chem_id] : st->rib_back[st->chem_id];

    for (int k = 0; k < FLAME_NUM_RIBBONS; ++k) {
        cov_bbox_t bb;
        bbox_reset(&bb);

        for (int s = 0; s < FLAME_RIBBON_SEGS; ++s) {
            const ribbon_pt_t *p0 = &pts[k][s];
            const ribbon_pt_t *p1 = &pts[k][s + 1];
            float zm = 0.5f * (p0->z + p1->z);
            if ((zm >= 0.0f) != front_pass) continue;

            float heat = 0.5f * (p0->heat + p1->heat);
            if (heat <= 0.015f) continue;

            /* Smooth lateral safety fade if strong gust approaches prism border */
            float reach = fmaxf(fabsf(p0->sx - (float)CX), fabsf(p1->sx - (float)CX));
            heat *= unit(((float)CX - 16.0f - reach) * (1.0f / 38.0f));
            if (heat <= 0.015f) continue;

            /* Smooth z-depth brightness cue */
            float zn = clampf(zm * (1.0f / 68.0f), -1.0f, 1.0f);
            float gain;
            float w_mul;
            if (!front_pass) {
                gain  = (0.50f + 0.36f * (zn + 1.0f)) * heat;
                w_mul = 1.18f;
            } else {
                float front_mix = unit((zn + 0.22f) * 0.90f);
                gain  = (0.72f + 0.34f * front_mix) * heat;
                w_mul = 1.38f;
            }

            stamp_capsule_max(st->rib_cov, &bb,
                              p0->sx, p0->sy, p0->width * w_mul,
                              p1->sx, p1->sy, p1->width * w_mul,
                              gain);
        }

        flush_cov_lut(fb, st->rib_cov, &bb, pal);
    }
}

/* -------------------------------------------------------------------------- */
/*  Layer D (Blown-Out): 3D Fresnel Molten Ember Orb + 3D Spiraling Smoke     */
/* -------------------------------------------------------------------------- */
static void draw_fresnel_ember_orb(uint16_t *fb, float cx, float cy,
                                   float spin_phase, float t_sec, float ember_glow) {
    float pulse = 0.82f + 0.18f * lut_sin_turns(t_sec * 0.76f);
    float life  = (0.34f + 0.66f * ember_glow) * pulse;
    float R     = 19.0f * (0.94f + 0.06f * pulse);

    /* Soft ambient molten heat halo around the floating ember orb */
    gfx_add_circle_aa(fb, cx, cy, R * 2.35f, 235, 48, 4, 0.46f * life);

    int x0 = (int)floorf(cx - R - 2.0f);
    int x1 = (int)ceilf(cx + R + 2.0f);
    int y0 = (int)floorf(cy - R - 2.0f);
    int y1 = (int)ceilf(cy + R + 2.0f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= PANEL_WIDTH)  x1 = PANEL_WIDTH - 1;
    if (y1 >= PANEL_HEIGHT) y1 = PANEL_HEIGHT - 1;

    float inv_r = 1.0f / R;
    for (int py = y0; py <= y1; ++py) {
        float dy = ((float)py + 0.5f) - cy;
        float ny = dy * inv_r;
        float ny2 = ny * ny;
        if (ny2 > 1.18f) continue;
        uint16_t *row = fb + (size_t)py * PANEL_WIDTH;

        for (int px = x0; px <= x1; ++px) {
            float dx = ((float)px + 0.5f) - cx;
            float nx = dx * inv_r;
            float r2 = nx * nx + ny2;
            if (r2 >= 1.12f) continue;

            float edge_aa = (r2 > 0.86f) ? clampf((1.12f - r2) * 3.84f, 0.0f, 1.0f) : 1.0f;
            float nz2 = 1.0f - r2;
            int nzi = 0;
            if (nz2 > 0.0f) {
                int z2i = (int)(nz2 * 255.0f);
                if (z2i > 255) z2i = 255;
                nzi = (int)(s_sqrt_lut[z2i] * 255.0f);
                if (nzi > 255) nzi = 255;
            }

            /* Attenuate back smoke passing behind the dark molten ember */
            uint16_t bg = atten565_px(row[px], (int)(256.0f * (1.0f - 0.84f * edge_aa)));

            float fresnel = s_fresnel_lut[nzi];
            int nxi = (int)((clampf(nx, -1.0f, 1.0f) + 1.0f) * 127.5f);
            float phi = s_asin_turns_lut[nxi];

            /* Organic glowing molten fissures & top heat glow (no geometric X cross) */
            float swirl = 0.5f + 0.5f * lut_sin_turns(phi * 4.0f + spin_phase * 0.55f + ny * 0.72f);
            float ripple = 0.5f + 0.5f * lut_sin_turns(phi * 7.0f - spin_phase * 0.35f + ny * 0.35f);
            int si = (int)(swirl * 255.0f); if (si > 255) si = 255;
            int ri = (int)(ripple * 255.0f); if (ri > 255) ri = 255;
            float nz_f = (float)nzi * (1.0f / 255.0f);
            float magma = (s_rib_lut[si] * 0.58f + s_rib_lut[ri] * 0.34f) * (0.45f + 0.55f * (1.0f - nz_f));

            /* Warm glowing coal heart + upper-left hot specular */
            float inner = lut_exp_neg(r2 * 4.2f) * 0.35f;
            float sx = nx + 0.34f, sy = ny + 0.38f;
            float spec = lut_exp_neg((sx * sx + sy * sy) * 14.0f) * 0.62f;

            float fr = (18.0f + 255.0f * fresnel * 1.25f + 255.0f * magma * 0.85f + 220.0f * inner + 255.0f * spec) * life;
            float fg = (3.0f  + 84.0f  * fresnel * 1.15f + 125.0f * magma * 0.80f + 55.0f  * inner + 210.0f * spec) * life;
            float fb_c = (1.0f + 12.0f * fresnel         + 16.0f  * magma         + 6.0f   * inner + 85.0f  * spec) * life;

            row[px] = add565_px(bg, (int)(fr * edge_aa), (int)(fg * edge_aa), (int)(fb_c * edge_aa));
        }
    }
}

enum { SMOKE_RIBBONS = 3, SMOKE_SEGS = 36 };

static void build_smoke_ribbons(const flame_state_t *st, float t_sec,
                                ribbon_pt_t out_pts[SMOKE_RIBBONS][SMOKE_SEGS + 1]) {
    float wind_c = clampf(st->wind_x, -2.5f, 2.5f);
    float rise   = clampf(st->smoke_rise, 0.15f, 1.0f);
    float max_h  = 296.0f * rise;
    float life   = 0.42f + 0.58f * st->ember_glow;

    for (int k = 0; k < SMOKE_RIBBONS; ++k) {
        float fk = (float)k;
        float base_a = fk * (1.0f / (float)SMOKE_RIBBONS);
        for (int s = 0; s <= SMOKE_SEGS; ++s) {
            float u = (float)s / (float)SMOKE_SEGS;
            /* Smoke uncoils gently outward & billows organically as it rises */
            float r_expand = 5.0f + (40.0f + 9.0f * fk) * s_sqrt_lut[(int)(u * 255.0f)]
                           + 10.0f * u * lut_sin_turns(u * 1.15f - t_sec * 0.38f + fk * 0.33f);
            float theta = base_a + st->spin_phase * 0.52f + u * (1.28f + 0.14f * fk);
            float drift_x = wind_c * (18.0f * u + 42.0f * u * u)
                          + 16.0f * u * lut_sin_turns(t_sec * 0.28f - u * 0.52f + fk * 0.27f);
            float x3 = r_expand * lut_cos_turns(theta) + drift_x;
            float z3 = r_expand * lut_sin_turns(theta);
            float y3 = -14.0f - u * max_h;

            ribbon_pt_t *pt = &out_pts[k][s];
            project_3d(x3, y3, z3, (float)CX, (float)CY, &pt->sx, &pt->sy, &pt->persp);
            pt->z = z3;
            pt->width = (3.4f + 10.8f * u) * pt->persp;
            pt->heat  = unit(u * 6.5f) * unit((1.0f - u) * 1.30f) * life;
        }
    }
}

static void draw_smoke_ribbons_pass(flame_state_t *st, uint16_t *fb,
                                    const ribbon_pt_t pts[SMOKE_RIBBONS][SMOKE_SEGS + 1],
                                    bool front_pass) {
    const uint16_t *pal = front_pass ? st->smoke_front : st->smoke_back;

    for (int k = 0; k < SMOKE_RIBBONS; ++k) {
        cov_bbox_t bb;
        bbox_reset(&bb);

        for (int s = 0; s < SMOKE_SEGS; ++s) {
            const ribbon_pt_t *p0 = &pts[k][s];
            const ribbon_pt_t *p1 = &pts[k][s + 1];
            float zm = 0.5f * (p0->z + p1->z);
            if ((zm >= 0.0f) != front_pass) continue;

            float h = 0.5f * (p0->heat + p1->heat);
            if (h <= 0.01f) continue;

            float reach = fmaxf(fabsf(p0->sx - (float)CX), fabsf(p1->sx - (float)CX));
            h *= unit(((float)CX - 16.0f - reach) * (1.0f / 38.0f));
            if (h <= 0.01f) continue;

            float zn = clampf(zm * (1.0f / 58.0f), -1.0f, 1.0f);
            float gain = front_pass ? ((0.60f + 0.40f * unit(zn + 0.15f)) * h)
                                    : ((0.45f + 0.35f * (zn + 1.0f)) * h);
            stamp_capsule_max(st->rib_cov, &bb,
                              p0->sx, p0->sy, p0->width * 1.48f,
                              p1->sx, p1->sy, p1->width * 1.48f,
                              gain);
        }

        flush_cov_lut(fb, st->rib_cov, &bb, pal);
    }
}

/* -------------------------------------------------------------------------- */
/*  28 True 3D Orbiting Embers, Wind-Sheared Sparks & Converging Re-Ignition  */
/* -------------------------------------------------------------------------- */
static void step_sparks(flame_state_t *st, float dt) {
    bool lit = (st->mode == FLAME_STATE_BURNING);
    float wind_c = clampf(st->wind_x, -2.5f, 2.5f);
    /* Converging golden spiral during first half of ignite_flash (1.0 -> 0.42) */
    float converge = unit((st->ignite_flash - 0.42f) * (1.0f / 0.58f));

    for (int i = 0; i < FLAME_NUM_SPARK; ++i) {
        flame_spark_t *p = &st->sp[i];
        float prev_x = p->x;
        float prev_y = p->y;
        bool reset = false;

        if (converge > 0.0f) {
            /* Spiral inward from wide 3D shell toward the molten core */
            p->phase += dt * (0.95f + 0.35f * p->speed_mul);
            if (p->phase >= 1.0f) p->phase -= 1.0f;

            float rad = (18.0f + 132.0f * converge) * (0.78f + 0.018f * p->radius_off);
            float y_off = -48.0f + (((float)(i % 9) - 4.0f) * 24.0f) * converge;
            float x3 = rad * lut_cos_turns(p->phase);
            float z3 = rad * lut_sin_turns(p->phase);
            float sx, sy, persp;
            project_3d(x3, y_off, z3, (float)CX, (float)CY, &sx, &sy, &persp);
            p->x = sx;
            p->y = sy;
            p->z = z3;
            if (st->ignite_flash > 0.94f || prev_x == 0.0f) {
                p->trail_x = sx;
                p->trail_y = sy;
            } else {
                float tr = 0.042f / dt;
                if (tr > 2.4f) tr = 2.4f;
                p->trail_x = sx + (prev_x - sx) * tr;
                p->trail_y = sy + (prev_y - sy) * tr;
            }
            continue;
        }

        float spd = (0.28f + 0.06f * (float)(i % 5)) * p->speed_mul;
        p->height += dt * spd * (lit ? (1.0f + 0.35f * st->flare) : 0.48f);
        if (p->height >= 1.0f) {
            p->height -= 1.0f;
            reset = true;
        }
        float h = p->height;
        p->phase += dt * (0.36f * st->vortex_spin + 0.14f * p->speed_mul);
        if (p->phase >= 1.0f) p->phase -= 1.0f;

        /* Downwind spark shear when blowing! */
        float target_drift = wind_c * (22.0f + 68.0f * h) * (1.0f + 0.45f * st->flare);
        p->drift += (target_drift - p->drift) * clampf(dt * (lit ? 6.5f : 3.0f), 0.0f, 1.0f);

        float orbit_r = (lit ? (46.0f + p->radius_off + 30.0f * h) : (20.0f + p->radius_off * 0.7f + 46.0f * h));
        float x3 = orbit_r * lut_cos_turns(p->phase) + p->drift;
        float z3 = orbit_r * lut_sin_turns(p->phase) + st->wind_z * 20.0f * h;
        float y3 = -10.0f - 295.0f * h;

        float sx, sy, persp;
        project_3d(x3, y3, z3, (float)CX, (float)CY, &sx, &sy, &persp);

        if (reset || prev_x == 0.0f) {
            p->trail_x = sx;
            p->trail_y = sy;
        } else {
            float tr = (0.022f + 0.018f * st->flare) / dt;
            if (tr > 2.2f) tr = 2.2f;
            p->trail_x = sx + (prev_x - sx) * tr;
            p->trail_y = sy + (prev_y - sy) * tr;
        }
        p->x = sx;
        p->y = sy;
        p->z = z3;
    }
}

static void draw_sparks_pass(const flame_state_t *st, const flame_pal_t *pal,
                             uint16_t *fb, bool front_pass) {
    bool ash  = (st->mode == FLAME_STATE_EXTINGUISHED);
    bool gold = (st->ignite_flash > 0.15f);
    int r = gold ? 255 : (ash ? 235 : pal->spk_r);
    int g = gold ? 178 : (ash ? 112 : pal->spk_g);
    int b = gold ? 42  : (ash ? 36  : pal->spk_b);

    for (int i = 0; i < FLAME_NUM_SPARK; ++i) {
        const flame_spark_t *p = &st->sp[i];
        if ((p->z >= 0.0f) != front_pass) continue;

        float fade = (st->ignite_flash > 0.42f)
                   ? 1.0f
                   : (unit(p->height * 8.0f) * unit((1.0f - p->height) * 4.5f));
        float reach = fmaxf(fabsf(p->x - (float)CX), fabsf(p->trail_x - (float)CX));
        fade *= unit(((float)CX - 14.0f - reach) * (1.0f / 36.0f));
        if (fade <= 0.02f) continue;

        float zn = clampf(p->z * (1.0f / 85.0f), -1.0f, 1.0f);
        float persp = PERSP_D / fmaxf(140.0f, PERSP_D - p->z);
        float depth_g = front_pass ? (0.76f + 0.24f * zn) : (0.34f + 0.24f * (zn + 1.0f));
        float glow = depth_g * fade * (ash ? (0.30f + 0.70f * st->ember_glow) : 1.0f);
        float sz = (1.35f + 0.38f * (float)(i % 4)) * persp;

        if (front_pass || st->ignite_flash > 0.30f || fabsf(st->wind_x) > 0.55f) {
            add_taper_seg_aa(fb, p->x, p->y, sz * 0.72f, p->trail_x, p->trail_y, sz * 0.10f,
                             r, g, b, 0.90f * glow);
        }
        gfx_add_circle_aa(fb, p->x, p->y, sz * 2.4f, r, g, b, 0.52f * glow);
        gfx_add_circle_aa(fb, p->x, p->y, sz * 1.0f, 255, 248, 224, glow);
    }
}

/* -------------------------------------------------------------------------- */
/*  Ignite 3D Depth-Sorted Expanding Bloom Ring                               */
/* -------------------------------------------------------------------------- */
static void draw_ignite_bloom_3d(flame_state_t *st, uint16_t *fb,
                                 float core_x, float core_y, float ignite_flash,
                                 bool front_pass) {
    if (ignite_flash <= 0.04f) return;
    /* Incandescent golden bloom peaks as converging sparks implode into the core */
    if (front_pass) {
        float peak = unit(1.0f - fabsf(ignite_flash - 0.56f) * 2.2f);
        if (peak > 0.01f) {
            gfx_add_circle_aa(fb, core_x, core_y, 94.0f * peak, 255, 148, 26, 0.48f * peak);
            gfx_add_circle_aa(fb, core_x, core_y, 40.0f * peak, 255, 244, 198, 0.68f * peak);
        }
    }
    /* Expanding tilted 3D plasma shock ring (silky max-envelope, depth-sorted!) */
    if (ignite_flash < 0.64f) {
        float prog = (0.64f - ignite_flash) * (1.0f / 0.64f);
        float ring_r = 46.0f + 104.0f * prog;
        float ring_a = (1.0f - prog) * (1.0f - prog) * (front_pass ? 0.85f : 0.42f);
        enum { N = 36 };
        float sx[N + 1], sy[N + 1], zz[N + 1], pp[N + 1];
        for (int i = 0; i <= N; ++i) {
            float a = (float)i / (float)N;
            float z3 = ring_r * lut_sin_turns(a);
            project_3d(ring_r * lut_cos_turns(a), 0.0f, z3,
                       core_x, core_y, &sx[i], &sy[i], &pp[i]);
            zz[i] = z3;
        }
        cov_bbox_t bb;
        bbox_reset(&bb);
        for (int i = 0; i < N; ++i) {
            float zm = 0.5f * (zz[i] + zz[i + 1]);
            if ((zm >= 0.0f) != front_pass) continue;
            stamp_capsule_max(st->rib_cov, &bb,
                              sx[i], sy[i], 5.4f * pp[i],
                              sx[i + 1], sy[i + 1], 5.4f * pp[i + 1],
                              ring_a);
        }
        flush_cov_lut(fb, st->rib_cov, &bb,
                      front_pass ? st->rib_front[st->chem_id] : st->rib_back[st->chem_id]);
    }
}

/* -------------------------------------------------------------------------- */
/*  Main Step & Depth-Sorted 3D Volumetric Renderer                           */
/* -------------------------------------------------------------------------- */
void flame_step_and_render(flame_state_t *st, uint16_t *fb, float dt, float t,
                           const flame_input_t *in) {
    if (!st || !fb || !in) return;
    if (!st->initialized) flame_init(st);

    dt = clampf(dt, 0.005f, 0.07f);
    st->chem_id = (uint8_t)(in->chem_id % 3);
    float blow   = unit(in->mic_blow);
    float energy = unit(in->mic_energy);

    /* Late-night RTC calm modulation (subtle serene rhythm, never dims to dead) */
    bool late_night = (in->rtc && in->rtc->valid && (in->rtc->hour >= 23 || in->rtc->hour < 6));
    float calm_target = late_night ? 1.0f : 0.0f;
    st->night_calm += (calm_target - st->night_calm) * clampf(dt * 2.5f, 0.0f, 1.0f);

    if (st->mode == FLAME_STATE_BURNING) {
        if (blow >= 0.70f) {
            flame_extinguish(st);
        }
    } else {
        st->ember_glow *= 1.0f - dt * 0.28f;
        if (st->ember_glow < 0.0f) st->ember_glow = 0.0f;
        st->smoke_rise = unit(st->smoke_rise + dt * 0.75f);
        if (in->tap_trigger) {
            flame_ignite(st);
        }
    }

    st->ignite_flash = unit(st->ignite_flash - dt * 1.25f);

    /* Smooth 3D wind vector & accelerated vortex spin under draft */
    float dir = (in->mic_pan < -0.12f) ? -1.0f : 1.0f;
    float wind_target = blow * dir * 3.1f
                      + lut_sin_turns(t * 0.27f) * 0.14f
                      + energy * 0.42f * lut_sin_turns(t * 1.15f);
    st->wind_x += (wind_target - st->wind_x) * clampf(dt * 8.5f, 0.0f, 1.0f);

    float wz_target = blow * 1.1f * lut_sin_turns(t * 0.72f) + energy * 0.25f * lut_cos_turns(t * 0.9f);
    st->wind_z += (wz_target - st->wind_z) * clampf(dt * 6.0f, 0.0f, 1.0f);

    float spin_target = (1.0f - 0.25f * st->night_calm)
                      + blow * 1.95f
                      + energy * 0.55f
                      + st->ignite_flash * 1.40f;
    st->vortex_spin += (spin_target - st->vortex_spin) * clampf(dt * 7.0f, 0.0f, 1.0f);

    st->spin_phase += dt * 0.34f * st->vortex_spin;
    if (st->spin_phase >= 1000.0f) st->spin_phase -= 1000.0f;

    /* Spark-shear flare boost during noticeable draft */
    if (st->mode == FLAME_STATE_BURNING && blow > 0.16f) {
        float fl_target = unit((blow - 0.14f) * 1.9f);
        if (fl_target > st->flare) st->flare = fl_target;
        else st->flare += (fl_target - st->flare) * clampf(dt * 4.0f, 0.0f, 1.0f);
    } else {
        st->flare = unit(st->flare - dt * 1.6f);
    }

    step_veil(st, dt, t);
    step_sparks(st, dt);

    gfx_clear(fb);
    flame_pal_t pal = get_flame_pal(st->chem_id);

    if (st->mode == FLAME_STATE_BURNING) {
        float growth = unit((1.0f - st->ignite_flash) * 1.75f);
        float core_scale = 0.42f + 0.58f * unit((1.0f - st->ignite_flash) * 1.95f);
        float wind_c = clampf(st->wind_x, -2.5f, 2.5f);
        float core_x = (float)CX + wind_c * 9.5f + 2.5f * lut_sin_turns(t * 0.42f);
        float core_y = (float)CY - 48.0f - 2.5f * lut_sin_turns(t * 0.38f) + 2.8f * fabsf(wind_c);
        float core_tilt = 0.04f * lut_sin_turns(t * 0.42f) + 0.15f * wind_c;
        float cradle_x = (float)CX + wind_c * 3.0f;
        float cradle_y = (float)CY + 14.0f;
        float cradle_i = (1.0f - 0.38f * blow) * (0.35f + 0.65f * growth);

        ribbon_pt_t ribbons[FLAME_NUM_RIBBONS][FLAME_RIBBON_SEGS + 1];
        build_fire_ribbons(st, t, growth, ribbons);

        /* ---- LAYER A: Back Hemisphere (z < 0) ---- */
        draw_cradle_ring_3d(st, fb, cradle_x, cradle_y, st->spin_phase, cradle_i, false);
        draw_veil(st, fb);
        draw_sparks_pass(st, &pal, fb, false);
        draw_ignite_bloom_3d(st, fb, core_x, core_y, st->ignite_flash, false);
        draw_fire_ribbons_pass(st, fb, ribbons, false);

        /* ---- LAYER B: 3D Translucent Fresnel Molten Core (Occludes Back!) ---- */
        draw_fresnel_core(fb, &pal, core_x, core_y, core_tilt, core_scale,
                          st->spin_phase, t, st->flare + energy * 0.4f);

        /* ---- LAYER C: Front Hemisphere (z >= 0, Wraps IN FRONT OF Core!) ---- */
        draw_cradle_ring_3d(st, fb, cradle_x, cradle_y, st->spin_phase, cradle_i, true);
        draw_fire_ribbons_pass(st, fb, ribbons, true);
        draw_ignite_bloom_3d(st, fb, core_x, core_y, st->ignite_flash, true);
        draw_sparks_pass(st, &pal, fb, true);
    } else {
        /* ---- LAYER D: Blown-Out 3D Spiraling Smoke + 3D Fresnel Ember Orb ---- */
        ribbon_pt_t smoke[SMOKE_RIBBONS][SMOKE_SEGS + 1];
        build_smoke_ribbons(st, t, smoke);

        /* Back smoke + sheer rising smoke veil + back ash motes */
        draw_veil(st, fb);
        draw_sparks_pass(st, &pal, fb, false);
        draw_smoke_ribbons_pass(st, fb, smoke, false);

        /* Center floating 3D Fresnel pulsing dark-red molten ember orb */
        draw_fresnel_ember_orb(fb, (float)CX, (float)CY - 6.0f, st->spin_phase, t, st->ember_glow);

        /* Front spiraling smoke ribbons + front drifting ash motes */
        draw_smoke_ribbons_pass(st, fb, smoke, true);
        draw_sparks_pass(st, &pal, fb, true);
    }
}
