/* LumiCube — 被封印的微火. Three fuel jets in a shared, rising vortex field. */
#include "flame.h"
#include "gfx.h"
#include <math.h>
#include <string.h>

enum {
    W = FLAME_GRID_W, H = FLAME_GRID_H, ROOT = 72,
    OX = (PANEL_WIDTH - W * 4) / 2, OY = (PANEL_HEIGHT - H * 4) / 2,
    CX = PANEL_WIDTH / 2, CY = OY + ROOT * 4,
};

static inline float unit(float v) {
    return v < 0 ? 0 : v > 1 ? 1 : v;
}

/* Angles in turns. Interpolate so slow movement stays smooth at the tips. */
static float wave(const flame_state_t *st, float turns) {
    float f = turns * 256;
    int i = (int)f;
    if (f < i) --i;
    float a = st->wave[i & 255];
    return a + (st->wave[(i + 1) & 255] - a) * (f - i);
}

static void build_tables(flame_state_t *st) {
    static const uint8_t colors[4][9][3] = {
        {{0,0,0}, {81,4,0}, {206,25,0}, {255,67,2}, {255,124,8},
         {255,177,20}, {255,215,70}, {255,240,147}, {255,255,237}},
        {{0,0,0}, {6,8,79}, {17,40,202}, {0,101,255}, {0,175,255},
         {10,225,255}, {61,253,255}, {156,255,255}, {242,255,255}},
        {{0,0,0}, {36,3,77}, {105,15,204}, {169,39,255}, {213,65,255},
         {244,105,255}, {255,161,249}, {255,213,245}, {255,245,255}},
        {{0,0,0}, {14,22,43}, {35,54,82}, {58,83,116}, {82,114,149},
         {109,146,183}, {148,184,218}, {185,215,246}, {222,243,255}},
    };
    for (int i = 0; i < 256; ++i) {
        st->wave[i] = sinf(i * (6.2831853f / 256));
        for (int p = 0; p < 4; ++p) {
            const uint8_t *a = colors[p][i >> 5], *b = colors[p][(i >> 5) + 1];
            int u = i & 31;
            st->lut[p][i] = gfx_rgb565((a[0] * (32 - u) + b[0] * u) >> 5,
                                       (a[1] * (32 - u) + b[1] * u) >> 5,
                                       (a[2] * (32 - u) + b[2] * u) >> 5);
        }
    }
}

void flame_init(flame_state_t *st) {
    if (!st) return;
    memset(st, 0, sizeof(*st));
    build_tables(st);
    for (int i = 0; i < FLAME_NUM_SPARK; ++i) {
        st->sp[i].height = (float)i / FLAME_NUM_SPARK;
        st->sp[i].phase = i * 0.382f;
    }
    st->mode = FLAME_STATE_BURNING;
    st->ember_glow = 1;
    st->initialized = true;
}

void flame_ignite(flame_state_t *st) {
    if (!st) return;
    st->mode = FLAME_STATE_BURNING;
    st->ignite_flash = st->ember_glow = 1;
    memset(st->density[st->active], 0, sizeof(st->density[0]));
    for (int i = 0; i < FLAME_NUM_SPARK; ++i) {
        st->sp[i].height = 0;
        st->sp[i].drift = 0;
    }
}

void flame_extinguish(flame_state_t *st) {
    if (!st || st->mode == FLAME_STATE_EXTINGUISHED) return;
    st->mode = FLAME_STATE_EXTINGUISHED;
    st->ember_glow = 1;
    st->ignite_flash = 0;
    /* The existing heat field now advects as smoke; wind carries its embers away. */
}

static inline float sample(const float *field, float x, float y) {
    if (x < 0) x = 0;
    if (x > W - 2) x = W - 2;
    if (y > H - 2) y = H - 2;
    int ix = (int)x, iy = (int)y;
    const float *p = field + iy * W + ix;
    float a = p[0] + (p[1] - p[0]) * (x - ix);
    float b = p[W] + (p[W + 1] - p[W]) * (x - ix);
    return a + (b - a) * (y - iy);
}

/* Feed a narrow cross-section, with a brighter edge on the inside of each curl. */
static void jet(float *row, float center, float width, float fuel, float skew) {
    if (width < 0.3f || fuel <= 0) return;
    int left = (int)(center - width) + 1, right = (int)(center + width);
    if (left < 1) left = 1;
    if (right > W - 2) right = W - 2;
    float inv = 1 / width;
    for (int x = left; x <= right; ++x) {
        float u = (x - center) * inv;
        float v = (1 - u * u) * (1 + skew * u) * fuel;
        if (v > row[x]) row[x] = v;
    }
}

static void advect(flame_state_t *st, float dt, float t) {
    const float *src = st->density[st->active];
    st->active ^= 1;
    float *dst = st->density[st->active];
    bool lit = st->mode == FLAME_STATE_BURNING;
    float step = dt * 25;
    float spin[W], counter[W], rise[W];
    for (int x = 1; x < W - 1; ++x) {
        spin[x] = wave(st, x * 0.034f + t * 0.53f);
        counter[x] = wave(st, x * 0.061f - t * 0.72f);
        rise[x] = (lit ? 1.75f : 1.05f) * step * (1 + 0.23f * spin[x] + 0.15f * counter[x]);
    }
    float growth = unit((1 - st->ignite_flash) * 1.55f);
    float main_h = (56 + 5 * wave(st, t * 0.74f)) * growth;
    float left_h = (36 + 9 * wave(st, t * 0.83f + 0.35f)) * growth;
    float right_h = (41 + 10 * wave(st, t * 0.64f)) * growth;
    float root_x = W * 0.5f + wave(st, t * 0.46f);
    /* Flow only rises: rows below the lowest fuel injection stay empty. */
    for (int y = 1; y <= ROOT + 6; ++y) {
        float *row = dst + y * W;
        float h = ROOT - y, u = unit(h * (1.0f / 60));
        float a = wave(st, t * 0.77f - h * 0.023f);
        float b = wave(st, t * 1.13f - h * 0.047f);
        float c = wave(st, t * 0.48f - h * 0.028f + 0.19f);
        float vx = st->wind_x * (0.62f + u);
        float keep = 1 - (lit ? 0.19f : 0.135f) * step;
        float curl = a * (0.65f + u * 1.45f), eddy = b * (0.47f + u);
        for (int x = 1; x < W - 1; ++x) {
            float dx = vx + curl * spin[x] - eddy * counter[x];
            float v = sample(src, x - dx * step, y + rise[x]) * keep - 0.009f * step;
            row[x] = v > 0 ? v : 0;
        }

        float center = root_x + st->wind_x * u * 15;
        if (lit && h > -7) {
            float base = h >= 0 ? 1 : 1 - h * h * (1.0f / 49);
            float spread = (6 + 10 * unit(h * 0.057f) - 10 * u * u) * base;
            float sway = (1.3f + 6 * u) * a + (0.6f + 2.6f * u) * b;
            float core = unit((main_h - h) * 0.018f);
            float left = unit((left_h - h) * 0.025f);
            float right = unit((right_h - h) * 0.025f);
            jet(row, center + sway, (1.3f + 7.8f * core + 1.4f * c) * base,
                (0.30f + 0.85f * core) * base * unit(core * 9), 0.77f * c);
            jet(row, center - spread + 3 * c + 2 * b + 2 * a, (1.1f + 5.7f * left) * base,
                (0.31f + 0.39f * left) * base * unit(left * 7), 1.25f);
            jet(row, center + spread - 3 * c + 3 * b + 2 * a, (1.2f + 6.2f * right) * base,
                (0.37f + 0.36f * right) * base * unit(right * 7), -1.25f);
        } else if (!lit && h >= 0) {
            float plume = st->ember_glow * unit((1 - st->ember_glow) * 5.2f - u) * (1 - u);
            float lift = unit(h * 0.12f);
            center += (3 * lift + 9 * u) * c;
            jet(row, center + (lift + 6 * u) * a, 2.3f + u, 1.65f * plume, b);
            jet(row, center - (2 * lift + 9 * u) * b, 1.6f + u, 1.35f * plume, -c);
            jet(row, center + (3 * lift + 10 * u) * b, 1.5f + u, 1.2f * plume, a);
        }
        /* Feather gusts which reach the simulation boundary. */
        for (int i = 1; i < 8; ++i) {
            row[i] *= i * 0.125f;
            row[W - 1 - i] *= i * 0.125f;
        }
        if (y < 8) for (int x = 1; x < W - 1; ++x) row[x] *= y * 0.125f;
    }
}

/* Interpolate density before palette lookup; empty cells leave rear sparks intact. */
static void draw_field(const flame_state_t *st, uint16_t *fb) {
    const uint16_t *pal = st->lut[st->mode == FLAME_STATE_BURNING ? st->chem_id : 3];
    const float *field = st->density[st->active];
    for (int y = 0; y <= ROOT + 6; ++y) {
        const float *p = field + y * W;
        for (int x = 0; x < W - 1; ++x, ++p) {
            if (p[0] + p[1] + p[W] + p[W + 1] < 0.025f) continue;
            int a = (int)(p[0] * 240), b = (int)(p[1] * 240);
            int da = (int)(p[W] * 240) - a, db = (int)(p[W + 1] * 240) - b;
            uint16_t *row = fb + (OY + 4 * y) * PANEL_WIDTH + OX + 4 * x;
            for (int j = 0; j < 4; ++j, row += PANEL_WIDTH) {
                int l = a * 4 + da * j, delta = b * 4 + db * j - l;
                for (int k = 0; k < 4; ++k) {
                    int v = (l * 4 + delta * k) >> 4;
                    if (v > 5) row[k] = pal[v > 255 ? 255 : v];
                }
            }
        }
    }
}

static void step_sparks(flame_state_t *st, float dt) {
    bool lit = st->mode == FLAME_STATE_BURNING;
    float gather = unit((st->ignite_flash - 0.60f) * 2.5f);
    for (int i = 0; i < FLAME_NUM_SPARK; ++i) {
        flame_spark_t *p = &st->sp[i];
        float speed = 0.30f + 0.048f * (i % 5);
        if (gather == 0) p->height += dt * speed * (lit ? 1 : 0.64f);
        bool reset = p->height >= 1;
        if (reset) p->height -= 1;
        float h = p->height;
        p->phase += dt * (0.42f + speed + st->wind_x * 0.09f);
        if (p->phase >= 1) p->phase -= 1;
        p->drift += (st->wind_x * (24 + 38 * h) - p->drift) * dt * (lit ? 6 : 3);
        float z = wave(st, p->phase);
        float perspective = 1 + 0.18f * z;
        float radius = (52 + 6 * (i % 7) + 19 * h) * perspective;
        float x = CX + p->drift + radius * wave(st, p->phase + 0.25f);
        float y = CY + 9 - 310 * h + z * radius * 0.21f;
        if (st->ignite_flash > 0) {
            float scale = gather > 0 ? gather * 1.7f : 1 - st->ignite_flash / 0.60f;
            x = CX + (x - CX) * scale;
            y = CY + (y - CY) * scale + gather * (z * 87 - 60);
        }
        float trail = (reset || p->x == 0 || st->ignite_flash > 0.86f) ? 0 : 0.017f / dt;
        p->trail_x = x + (p->x - x) * trail;
        p->trail_y = y + (p->y - y) * trail;
        p->x = x;
        p->y = y;
        p->z = z;
    }
}

static void draw_sparks(const flame_state_t *st, uint16_t *fb, bool front) {
    bool ash = st->mode == FLAME_STATE_EXTINGUISHED;
    bool gold = st->ignite_flash > 0 || st->chem_id == 0;
    int r = !gold && st->chem_id == 1 ? 60 : 255;
    int g = gold ? 155 : st->chem_id == 1 ? 224 : 93;
    int b = gold ? 34 : 255;
    for (int i = 0; i < FLAME_NUM_SPARK; ++i) {
        const flame_spark_t *p = &st->sp[i];
        if ((p->z >= 0) != front) continue;
        float fade = unit(p->height * 9) * unit((1 - p->height) * 5);
        if (st->ignite_flash > 0.5f) fade = 1;
        /* A sustained sideways gust can sweep the whole orbit outside the prism. */
        float reach = fmaxf(fabsf(p->x - CX), fabsf(p->trail_x - CX));
        fade *= unit((CX - 12 - reach) * (1.0f / 40));
        float glow = (0.75f + p->z * 0.3f) * fade * (ash ? st->ember_glow : 1);
        float size = (1.35f + 0.40f * (i % 4)) * (1 + p->z * 0.23f);
        gfx_add_circle_aa(fb, p->x, p->y, size * 2.2f, r, g, b, 0.55f * glow);
        if (front || st->ignite_flash > 0 || fabsf(st->wind_x) > 0.7f)
            gfx_add_line_aa(fb, p->x, p->y, p->trail_x, p->trail_y, size * 0.31f, r, g, b, glow);
        gfx_add_circle_aa(fb, p->x, p->y, size, 255, 244, 212, glow);
    }
}

static void draw_cradle(uint16_t *fb, float intensity) {
    for (int x = -53; x <= 53; ++x) {
        float u = x * (1.0f / 53);
        float arc = CY + 27 - u * u * (12 + 26 * u * u);
        float power = (1 - u * u) * intensity;
        for (int y = (int)arc - 10; y <= (int)arc + 10; ++y) {
            float d = y - arc;
            float halo = unit(1 - d * d * 0.01f) * power;
            float rim = unit(1 - d * d * 0.29f) * power;
            gfx_add_px(fb, CX + x, y, 57 * halo + 24 * rim, 61 * halo + 125 * rim,
                       164 * halo + 91 * rim);
        }
    }
    gfx_add_circle_aa(fb, CX, CY, 12, 255, 179, 55, 0.52f * intensity);
}

void flame_step_and_render(flame_state_t *st, uint16_t *fb, float dt, float t,
                           const flame_input_t *in) {
    if (!st || !fb || !in) return;
    if (!st->initialized) flame_init(st);
    dt = fminf(0.07f, fmaxf(0.005f, dt));
    st->chem_id = in->chem_id % 3;
    float blow = unit(in->mic_blow);
    if (st->mode == FLAME_STATE_BURNING) {
        if (blow >= 0.70f) flame_extinguish(st);
    } else {
        st->ember_glow *= 1 - dt * 0.34f;
        if (in->tap_trigger) flame_ignite(st);
    }
    st->ignite_flash = unit(st->ignite_flash - dt * 1.65f);
    float wind = blow * (in->mic_pan < -0.12f ? -3.1f : 3.1f);
    wind += wave(st, t * 0.31f) * 0.15f + in->mic_energy * 0.35f * wave(st, t * 1.2f);
    st->wind_x += (wind - st->wind_x) * dt * 9;

    advect(st, dt, t);
    step_sparks(st, dt);
    gfx_clear(fb);
    draw_sparks(st, fb, false);
    draw_field(st, fb);
    if (st->mode == FLAME_STATE_BURNING) {
        draw_cradle(fb, 1 - 0.5f * blow);
        if (st->ignite_flash > 0) {
            float flash = unit(1 - fabsf(st->ignite_flash - 0.60f) * 2.2f);
            gfx_add_circle_aa(fb, CX, CY, 84 * flash, 255, 174, 50, flash * 0.8f);
            gfx_add_circle_aa(fb, CX, CY, 40 * flash, 255, 248, 213, flash);
        }
    } else {
        float eg = fmaxf(st->ember_glow, 0.10f + 0.06f * wave(st, t * 0.35f));
        gfx_add_circle_aa(fb, CX, CY, 15, 255, 71, 9, eg);
        gfx_add_circle_aa(fb, CX, CY, 5, 255, 211, 115, eg);
    }
    draw_sparks(st, fb, true);
}
