/* LumiWisp — a little fire spirit living in three rising fuel jets. */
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
    st->blink_in = 3.2f;
    st->blink_seed = 0x425729U;
    st->initialized = true;
}

void flame_ignite(flame_state_t *st) {
    if (!st) return;
    st->mode = FLAME_STATE_BURNING;
    st->ignite_flash = st->ember_glow = 1;
    st->blink_in = 3.2f;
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
    st->flare = 0;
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

typedef struct {
    float x, y, tilt, breath;
} wisp_pose_t;

static wisp_pose_t step_wisp(flame_state_t *st, const flame_input_t *in, float dt, float t) {
    wisp_mood_t mood = WISP_CALM;
    if (st->ignite_flash > 0) mood = WISP_IGNITING;
    else if (in->mic_blow > 0.18f) mood = WISP_DODGING;
    else if (in->mic_energy > 0.15f) mood = WISP_CURIOUS;
    else if (in->rtc && in->rtc->valid && (in->rtc->hour >= 23 || in->rtc->hour < 6)) mood = WISP_SLEEPY;

    if (mood == WISP_DODGING && st->mood != mood) st->flare = 1;
    else st->flare = unit(st->flare - dt * 2.15f);
    st->mood = mood;
    st->blink_in -= dt;
    if (st->blink_in < -0.19f) {
        st->blink_seed = st->blink_seed * 1664525U + 1013904223U;
        st->blink_in = 2.8f + (st->blink_seed >> 16) * (1.51f / 65535);
    }
    float look = mood == WISP_CURIOUS ? 4.0f * in->mic_pan : 2.1f * wave(st, t * 0.28f);
    float lift = mood == WISP_CURIOUS ? -1.3f : mood == WISP_SLEEPY ? 2.2f : wave(st, t * 0.47f);
    st->gaze_x += (look - st->gaze_x) * dt * 10;
    st->gaze_y += (lift - st->gaze_y) * dt * 10;
    st->breath_phase += dt * (mood == WISP_SLEEPY ? 0.18f : 0.39f);
    if (st->breath_phase >= 1) st->breath_phase -= 1;
    float breath = wave(st, st->breath_phase);
    float sway = wave(st, t * 0.46f);
    return (wisp_pose_t) {
        .x = CX + 4 * sway + st->wind_x * 14,
        .y = CY - 43 - 3 * breath + 3 * fabsf(st->wind_x),
        .tilt = 0.045f * sway + 0.17f * st->wind_x,
        .breath = breath,
    };
}

static void advect(flame_state_t *st, const wisp_pose_t *pose, float dt, float t) {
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
    float body_y = CY + (pose->y + 4 - CY) * growth;
    float inv_height = 1 / (64 * growth);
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
            /* Anchor the round belly and the eyes to the same moving fuel source. */
            float dy = (OY + 4 * y - body_y) * inv_height;
            float body = unit(1 - dy * dy);
            float width = (20 + pose->breath) * body * (1.5f - 0.5f * body);
            jet(row, (pose->x - OX) * 0.25f - dy * st->wind_x * 3, width * growth,
                body * (1.05f + 0.19f * st->flare) * growth, 0);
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

/* Squared-distance coverage keeps the one-pixel AA fringe free of square roots. */
static void dot(uint16_t *fb, float cx, float cy, float r, uint16_t color, int alpha) {
    float inv = 0.5f / r;
    for (int y = (int)(cy - r - 1); y <= cy + r + 1; ++y) {
        float dy = y + 0.5f - cy;
        float edge = r * r - dy * dy;
        for (int x = (int)(cx - r - 1); x <= cx + r + 1; ++x) {
            float dx = x + 0.5f - cx;
            float a = unit(0.5f + (edge - dx * dx) * inv);
            if (a > 0) gfx_blend_px(fb, x, y, color, alpha * a);
        }
    }
}

static void smile(uint16_t *fb, float cx, float cy, float tilt, float bend, uint16_t ink) {
    for (int x = (int)cx - 8; x <= cx + 8; ++x) {
        float dx = x + 0.5f - cx;
        float arc = cy + dx * tilt + bend * (1 - dx * dx * 0.02f);
        for (int y = (int)arc - 2; y <= arc + 2; ++y) {
            float a = unit(2 - fabsf(y + 0.5f - arc)) * unit(8 - fabsf(dx));
            gfx_blend_px(fb, x, y, ink, 255 * a);
        }
    }
}

static void draw_eye(const flame_state_t *st, uint16_t *fb, float cx, float cy,
                     float tilt, int side, float closed, uint16_t ink) {
    if (st->mood == WISP_DODGING) {
        for (int y = (int)cy - 8; y <= cy + 8; ++y) {
            float dy = y + 0.5f - cy;
            float corner = cx + side * (1.7f * fabsf(dy) - 6) - dy * tilt;
            for (int x = (int)corner - 4; x <= corner + 4; ++x) {
                float a = unit(4 - fabsf(x + 0.5f - corner)) * unit(8 - fabsf(dy));
                gfx_blend_px(fb, x, y, ink, 255 * a);
            }
        }
        return;
    }
    if (closed > 0.82f) {
        smile(fb, cx, cy + 1, tilt, 1.8f, ink);
        return;
    }

    bool pop = st->mood == WISP_IGNITING;
    bool curious = st->mood == WISP_CURIOUS;
    float r = 13.7f + 0.45f * side + (pop ? 3.3f : curious ? 1.5f : 0);
    float pupil = r * (pop ? 0.56f : 0.64f);
    float px = cx + st->gaze_x - 0.9f * side, py = cy + st->gaze_y;
    uint16_t iris = curious ? gfx_rgb565(131, 65, 25) : gfx_rgb565(87, 40, 29);
    uint16_t outline = gfx_rgb565(94, 41, 18);
    uint16_t cream = gfx_rgb565(255, 247, 213);
    float inv = 0.5f / r, pinv = 0.5f / pupil;
    for (int y = (int)(cy - r - 1); y <= cy + r + 1; ++y) {
        float dy = y + 0.5f - cy, sy = y + 0.5f - py;
        uint16_t *row = fb + y * PANEL_WIDTH;
        uint16_t pupil_color = sy > pupil * 0.55f ? iris : ink;
        for (int x = (int)(cx - r - 1); x <= cx + r + 1; ++x) {
            float dx = x + 0.5f - cx;
            float rim = 0.5f + (r * r - dx * dx - dy * dy) * inv;
            float lid = dy + r * (1.25f - 2.1f * closed) - tilt * dx + 0.018f * dx * dx;
            if (rim <= 0 || lid <= 0) continue;
            float edge = rim < lid ? rim : lid;
            float sx = x + 0.5f - px;
            float pupil_edge = 0.5f + (pupil * pupil - sx * sx - sy * sy) * pinv;
            if (edge < 2.4f) {
                gfx_blend_px(fb, x, y, lid < rim ? ink : outline, 252 * unit(edge));
                if (edge > 1.4f)
                    gfx_blend_px(fb, x, y, pupil_edge > 0 ? pupil_color : cream, 255 * (edge - 1.4f));
            } else {
                row[x] = pupil_edge >= 1 ? pupil_color : cream;
                if (pupil_edge > 0 && pupil_edge < 1)
                    gfx_blend_px(fb, x, y, pupil_color, 255 * pupil_edge);
            }
        }
    }
    if (closed < 0.28f) dot(fb, px - 2.5f, py - 3.3f, curious || pop ? 3.7f : 3.1f, 0xffff, 255);
    if (closed < 0.69f) dot(fb, px + 3.4f, py + 3.6f, 1.45f, cream, 250);
}

static void draw_wisp(const flame_state_t *st, const wisp_pose_t *p, uint16_t *fb) {
    if (st->ignite_flash > 0.52f) return;
    bool sleepy = st->mood == WISP_SLEEPY, wind = st->mood == WISP_DODGING;
    float closed = unit(1.35f - fabsf(st->blink_in + 0.095f) * 14);
    if (sleepy && closed < 0.57f) closed = 0.57f;
    uint16_t ink = gfx_rgb565(43, 22, 31);
    float eye_y = p->y - 3;
    for (int side = -1; side <= 1; side += 2) {
        float cheek_x = p->x + side * 34 - p->tilt * 10;
        float cheek_y = eye_y + side * 34 * p->tilt + 13;
        for (int y = (int)cheek_y - 6; y <= cheek_y + 6; ++y) {
            float dy = (y + 0.5f - cheek_y) * 0.18f;
            for (int x = (int)cheek_x - 11; x <= cheek_x + 11; ++x) {
                float dx = (x + 0.5f - cheek_x) * 0.09f;
                float a = unit(1 - dx * dx - dy * dy);
                if (a > 0) gfx_blend_px(fb, x, y, gfx_rgb565(255, 47, 60), a * (wind ? 225 : 119));
            }
        }
        draw_eye(st, fb, p->x + side * 23, eye_y + side * 23 * p->tilt, p->tilt, side, closed, ink);
    }
    float mx = p->x - p->tilt * 15, my = eye_y + 15;
    if (st->mood == WISP_CURIOUS || st->ignite_flash > 0.20f) {
        dot(fb, mx, my, 5.1f + p->breath * 0.6f, ink, 255);
        dot(fb, mx, my + 2, 2.4f, gfx_rgb565(245, 110, 84), 218);
    } else {
        smile(fb, mx, my, p->tilt, wind ? -3.5f : sleepy ? 1.7f : 4.2f, ink);
    }
    if (st->flare > 0) {
        for (int i = 0; i < 14; ++i) {
            float angle = i * 0.382f + st->flare * 0.07f;
            float dx = wave(st, angle), dy = wave(st, angle + 0.25f);
            float radius = 65 + (1 - st->flare) * (38 + 17 * (i % 5));
            float x = p->x + dx * radius, y = p->y + dy * radius;
            gfx_add_line_aa(fb, x, y, x - dx * 9, y - dy * 9, 0.8f, 255, 124, 22, st->flare);
            gfx_add_circle_aa(fb, x, y, 3, 255, 244, 161, st->flare);
        }
    }
}

static void draw_ember(const flame_state_t *st, uint16_t *fb, float t) {
    float pulse = 0.78f + 0.22f * wave(st, t * 0.83f);
    float glow = (0.35f + 0.65f * st->ember_glow) * pulse;
    gfx_add_circle_aa(fb, CX, CY, 20 * pulse, 255, 52, 6, glow);
    uint16_t red = gfx_rgb565(145 + 110 * pulse, 46 * pulse, 11);
    for (int y = -7; y <= 8; ++y) {
        float half = y < -3 ? 7 - (y + 3) * (y + 3) * 0.19f : (8 - y) * 0.65f;
        for (int x = -7; x <= 7; ++x) {
            float dx = x < 0 ? -x : x;
            float notch = y + 4 + dx * 0.9f;
            float a = unit(half - dx + 0.5f) * unit(notch);
            gfx_blend_px(fb, CX + x, CY + y, red, 255 * a);
        }
    }
    dot(fb, CX - 3, CY - 2, 1.8f, gfx_rgb565(255, 194, 74), 220 * pulse);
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

    wisp_pose_t pose = {0};
    if (st->mode == FLAME_STATE_BURNING) pose = step_wisp(st, in, dt, t);
    advect(st, &pose, dt, t);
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
        draw_ember(st, fb, t);
    }
    draw_sparks(st, fb, true);
    if (st->mode == FLAME_STATE_BURNING) draw_wisp(st, &pose, fb);
}
