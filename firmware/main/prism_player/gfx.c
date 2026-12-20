#include "gfx.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static inline uint16_t blend565(uint16_t bg, uint16_t fg, uint8_t a) {
    if (a >= 252) return fg;
    if (a <= 2) return bg;
    uint32_t alpha = (uint32_t)(a + 4) >> 3; /* 0..32 */
    uint32_t bg_rb = ((uint32_t)bg | ((uint32_t)bg << 16)) & 0x07E0F81Fu;
    uint32_t fg_rb = ((uint32_t)fg | ((uint32_t)fg << 16)) & 0x07E0F81Fu;
    uint32_t res = ((((fg_rb - bg_rb) * alpha) >> 5) + bg_rb) & 0x07E0F81Fu;
    return (uint16_t)(res | (res >> 16));
}

void gfx_clear(uint16_t *fb) {
    memset(fb, 0, (size_t)PANEL_WIDTH * PANEL_HEIGHT * sizeof(uint16_t));
}

void gfx_scale_brightness(uint16_t *fb, uint8_t factor) {
    if (factor >= 252) return;
    if (factor <= 2) {
        gfx_clear(fb);
        return;
    }
    uint32_t alpha = (uint32_t)(factor + 4) >> 3;
    size_t n = (size_t)PANEL_WIDTH * PANEL_HEIGHT;
    for (size_t i = 0; i < n; i++) {
        uint16_t c = fb[i];
        if (!c) continue;
        uint32_t rb = ((uint32_t)c | ((uint32_t)c << 16)) & 0x07E0F81Fu;
        uint32_t res = ((rb * alpha) >> 5) & 0x07E0F81Fu;
        fb[i] = (uint16_t)(res | (res >> 16));
    }
}

static inline uint16_t add565(uint16_t bg, uint8_t r, uint8_t g, uint8_t b) {
    uint32_t br = ((bg >> 11) & 0x1Fu) << 3;
    uint32_t bg_g = ((bg >> 5) & 0x3Fu) << 2;
    uint32_t bb = (bg & 0x1Fu) << 3;
    uint32_t nr = br + r; if (nr > 255u) nr = 255u;
    uint32_t ng = bg_g + g; if (ng > 255u) ng = 255u;
    uint32_t nb = bb + b; if (nb > 255u) nb = 255u;
    return (uint16_t)(((nr & 0xF8u) << 8) | ((ng & 0xFCu) << 3) | (nb >> 3));
}

void gfx_blend_px(uint16_t *fb, int x, int y, uint16_t color, uint8_t alpha) {
    if ((unsigned)x >= PANEL_WIDTH || (unsigned)y >= PANEL_HEIGHT || alpha == 0) return;
    size_t idx = (size_t)y * PANEL_WIDTH + (size_t)x;
    fb[idx] = blend565(fb[idx], color, alpha);
}

void gfx_add_px(uint16_t *fb, int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    if ((unsigned)x >= PANEL_WIDTH || (unsigned)y >= PANEL_HEIGHT) return;
    if ((r | g | b) == 0) return;
    size_t idx = (size_t)y * PANEL_WIDTH + (size_t)x;
    fb[idx] = add565(fb[idx], r, g, b);
}

void gfx_add_circle_aa(uint16_t *fb, float cx, float cy, float r,
                       uint8_t cr, uint8_t cg, uint8_t cb, float intensity) {
    if (r <= 0.2f || intensity <= 0.005f) return;
    int x0 = (int)floorf(cx - r - 1.0f);
    int x1 = (int)ceilf(cx + r + 1.0f);
    int y0 = (int)floorf(cy - r - 1.0f);
    int y1 = (int)ceilf(cy + r + 1.0f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= PANEL_WIDTH) x1 = PANEL_WIDTH - 1;
    if (y1 >= PANEL_HEIGHT) y1 = PANEL_HEIGHT - 1;
    float inv_r2 = 1.0f / (r * r);
    for (int y = y0; y <= y1; y++) {
        float dy = ((float)y + 0.5f) - cy;
        float dy2 = dy * dy;
        uint16_t *row = fb + (size_t)y * PANEL_WIDTH;
        for (int x = x0; x <= x1; x++) {
            float dx = ((float)x + 0.5f) - cx;
            float t = 1.0f - (dx * dx + dy2) * inv_r2;
            if (t <= 0.0f) continue;
            float w = t * t * intensity;
            uint8_t ar = (uint8_t)fminf(255.0f, cr * w);
            uint8_t ag = (uint8_t)fminf(255.0f, cg * w);
            uint8_t ab = (uint8_t)fminf(255.0f, cb * w);
            if (ar | ag | ab) row[x] = add565(row[x], ar, ag, ab);
        }
    }
}

void gfx_add_line_aa(uint16_t *fb, float x0, float y0, float x1, float y1, float half_w,
                     uint8_t cr, uint8_t cg, uint8_t cb, float intensity) {
    if (intensity <= 0.005f) return;
    float pad = half_w + 1.4f;
    int bx0 = (int)floorf(fminf(x0, x1) - pad);
    int bx1 = (int)ceilf(fmaxf(x0, x1) + pad);
    int by0 = (int)floorf(fminf(y0, y1) - pad);
    int by1 = (int)ceilf(fmaxf(y0, y1) + pad);
    if (bx0 < 0) bx0 = 0;
    if (by0 < 0) by0 = 0;
    if (bx1 >= PANEL_WIDTH) bx1 = PANEL_WIDTH - 1;
    if (by1 >= PANEL_HEIGHT) by1 = PANEL_HEIGHT - 1;
    float vx = x1 - x0, vy = y1 - y0;
    float len2 = vx * vx + vy * vy;
    float inv_len2 = (len2 > 1e-4f) ? (1.0f / len2) : 0.0f;
    float pad_r = half_w + 1.0f;
    float inv_pad2 = 1.0f / (pad_r * pad_r);
    for (int y = by0; y <= by1; y++) {
        float py = (float)y + 0.5f - y0;
        uint16_t *row = fb + (size_t)y * PANEL_WIDTH;
        for (int x = bx0; x <= bx1; x++) {
            float px = (float)x + 0.5f - x0;
            float proj = (px * vx + py * vy) * inv_len2;
            if (proj < 0.0f) proj = 0.0f;
            else if (proj > 1.0f) proj = 1.0f;
            float dx = px - proj * vx;
            float dy = py - proj * vy;
            float t = 1.0f - (dx * dx + dy * dy) * inv_pad2;
            if (t <= 0.0f) continue;
            float w = t * t * intensity;
            uint8_t ar = (uint8_t)fminf(255.0f, cr * w);
            uint8_t ag = (uint8_t)fminf(255.0f, cg * w);
            uint8_t ab = (uint8_t)fminf(255.0f, cb * w);
            if (ar | ag | ab) row[x] = add565(row[x], ar, ag, ab);
        }
    }
}

void gfx_fill_circle_aa(uint16_t *fb, float cx, float cy, float r, uint16_t color, uint8_t alpha) {
    if (r <= 0.2f || alpha == 0) return;
    int x0 = (int)floorf(cx - r - 1.5f);
    int x1 = (int)ceilf(cx + r + 1.5f);
    int y0 = (int)floorf(cy - r - 1.5f);
    int y1 = (int)ceilf(cy + r + 1.5f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= PANEL_WIDTH) x1 = PANEL_WIDTH - 1;
    if (y1 >= PANEL_HEIGHT) y1 = PANEL_HEIGHT - 1;

    float r_in = r - 1.0f;
    float r_out = r + 0.8f;
    float r_in2 = (r_in > 0.0f) ? (r_in * r_in) : 0.0f;
    float r_out2 = r_out * r_out;

    for (int y = y0; y <= y1; y++) {
        float dy = ((float)y + 0.5f) - cy;
        float dy2 = dy * dy;
        uint16_t *row = fb + (size_t)y * PANEL_WIDTH;
        for (int x = x0; x <= x1; x++) {
            float dx = ((float)x + 0.5f) - cx;
            float d2 = dx * dx + dy2;
            if (d2 >= r_out2) continue;
            if (d2 <= r_in2) {
                row[x] = (alpha >= 252) ? color : blend565(row[x], color, alpha);
            } else {
                float d = sqrtf(d2);
                float cov = (r_out - d) / (r_out - r_in);
                if (cov > 1.0f) cov = 1.0f;
                if (cov > 0.0f) {
                    row[x] = blend565(row[x], color, (uint8_t)(cov * (float)alpha));
                }
            }
        }
    }
}

void gfx_fill_round_rect_aa(uint16_t *fb, float x, float y, float w, float h, float r, uint16_t color, uint8_t alpha) {
    if (w <= 0.5f || h <= 0.5f || alpha == 0) return;
    if (r > w * 0.5f) r = w * 0.5f;
    if (r > h * 0.5f) r = h * 0.5f;

    int x0 = (int)floorf(x - 1.0f);
    int x1 = (int)ceilf(x + w + 1.0f);
    int y0 = (int)floorf(y - 1.0f);
    int y1 = (int)ceilf(y + h + 1.0f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= PANEL_WIDTH) x1 = PANEL_WIDTH - 1;
    if (y1 >= PANEL_HEIGHT) y1 = PANEL_HEIGHT - 1;

    float cx = x + w * 0.5f;
    float cy = y + h * 0.5f;
    float hw = w * 0.5f - r;
    float hh = h * 0.5f - r;

    for (int py = y0; py <= y1; py++) {
        float dy = fabsf(((float)py + 0.5f) - cy) - hh;
        float qy = dy > 0.0f ? dy : 0.0f;
        uint16_t *row = fb + (size_t)py * PANEL_WIDTH;
        for (int px = x0; px <= x1; px++) {
            float dx = fabsf(((float)px + 0.5f) - cx) - hw;
            float qx = dx > 0.0f ? dx : 0.0f;
            float dist = sqrtf(qx * qx + qy * qy) - r;
            if (dist >= 0.8f) continue;
            if (dist <= -0.8f) {
                row[px] = (alpha >= 252) ? color : blend565(row[px], color, alpha);
            } else {
                float cov = (0.8f - dist) / 1.6f;
                if (cov > 1.0f) cov = 1.0f;
                if (cov > 0.0f) {
                    row[px] = blend565(row[px], color, (uint8_t)(cov * (float)alpha));
                }
            }
        }
    }
}

void gfx_draw_line_aa(uint16_t *fb, float x0, float y0, float x1, float y1, float half_w, uint16_t color, uint8_t alpha) {
    if (alpha == 0) return;
    float minx = (x0 < x1 ? x0 : x1) - half_w - 2.0f;
    float maxx = (x0 > x1 ? x0 : x1) + half_w + 2.0f;
    float miny = (y0 < y1 ? y0 : y1) - half_w - 2.0f;
    float maxy = (y0 > y1 ? y0 : y1) + half_w + 2.0f;

    int ix0 = (int)floorf(minx); if (ix0 < 0) ix0 = 0;
    int ix1 = (int)ceilf(maxx);  if (ix1 >= PANEL_WIDTH) ix1 = PANEL_WIDTH - 1;
    int iy0 = (int)floorf(miny); if (iy0 < 0) iy0 = 0;
    int iy1 = (int)ceilf(maxy);  if (iy1 >= PANEL_HEIGHT) iy1 = PANEL_HEIGHT - 1;

    float vx = x1 - x0, vy = y1 - y0;
    float len2 = vx * vx + vy * vy;
    float inv_len2 = (len2 > 1e-4f) ? (1.0f / len2) : 0.0f;

    for (int py = iy0; py <= iy1; py++) {
        float fy = (float)py + 0.5f - y0;
        uint16_t *row = fb + (size_t)py * PANEL_WIDTH;
        for (int px = ix0; px <= ix1; px++) {
            float fx = (float)px + 0.5f - x0;
            float t = (fx * vx + fy * vy) * inv_len2;
            if (t < 0.0f) t = 0.0f; else if (t > 1.0f) t = 1.0f;
            float dx = fx - vx * t;
            float dy = fy - vy * t;
            float d = sqrtf(dx * dx + dy * dy);
            if (d >= half_w + 1.0f) continue;
            if (d <= half_w - 0.5f) {
                row[px] = blend565(row[px], color, alpha);
            } else {
                float cov = (half_w + 1.0f - d) / 1.5f;
                if (cov > 1.0f) cov = 1.0f;
                if (cov > 0.0f) {
                    row[px] = blend565(row[px], color, (uint8_t)(cov * (float)alpha));
                }
            }
        }
    }
}

/* Compact 5x7 ASCII font (printable 0x20..0x7E) */
static const uint8_t s_font5x7[95][5] = {
    {0x00,0x00,0x00,0x00,0x00}, /* ' ' */
    {0x00,0x00,0x5F,0x00,0x00}, /* '!' */
    {0x00,0x07,0x00,0x07,0x00}, /* '"' */
    {0x14,0x7F,0x14,0x7F,0x14}, /* '#' */
    {0x24,0x2A,0x7F,0x2A,0x12}, /* '$' */
    {0x23,0x13,0x08,0x64,0x62}, /* '%' */
    {0x36,0x49,0x55,0x22,0x50}, /* '&' */
    {0x00,0x05,0x03,0x00,0x00}, /* ''' */
    {0x00,0x1C,0x22,0x41,0x00}, /* '(' */
    {0x00,0x41,0x22,0x1C,0x00}, /* ')' */
    {0x14,0x08,0x3E,0x08,0x14}, /* '*' */
    {0x08,0x08,0x3E,0x08,0x08}, /* '+' */
    {0x00,0x50,0x30,0x00,0x00}, /* ',' */
    {0x08,0x08,0x08,0x08,0x08}, /* '-' */
    {0x00,0x60,0x60,0x00,0x00}, /* '.' */
    {0x20,0x10,0x08,0x04,0x02}, /* '/' */
    {0x3E,0x51,0x49,0x45,0x3E}, /* '0' */
    {0x00,0x42,0x7F,0x40,0x00}, /* '1' */
    {0x42,0x61,0x51,0x49,0x46}, /* '2' */
    {0x21,0x41,0x45,0x4B,0x31}, /* '3' */
    {0x18,0x14,0x12,0x7F,0x10}, /* '4' */
    {0x27,0x45,0x45,0x45,0x39}, /* '5' */
    {0x3C,0x4A,0x49,0x49,0x30}, /* '6' */
    {0x01,0x71,0x09,0x05,0x03}, /* '7' */
    {0x36,0x49,0x49,0x49,0x36}, /* '8' */
    {0x06,0x49,0x49,0x29,0x1E}, /* '9' */
    {0x00,0x36,0x36,0x00,0x00}, /* ':' */
    {0x00,0x56,0x36,0x00,0x00}, /* ';' */
    {0x08,0x14,0x22,0x41,0x00}, /* '<' */
    {0x14,0x14,0x14,0x14,0x14}, /* '=' */
    {0x00,0x41,0x22,0x14,0x08}, /* '>' */
    {0x02,0x01,0x51,0x09,0x06}, /* '?' */
    {0x32,0x49,0x79,0x41,0x3E}, /* '@' */
    {0x7E,0x11,0x11,0x11,0x7E}, /* 'A' */
    {0x7F,0x49,0x49,0x49,0x36}, /* 'B' */
    {0x3E,0x41,0x41,0x41,0x22}, /* 'C' */
    {0x7F,0x41,0x41,0x22,0x1C}, /* 'D' */
    {0x7F,0x49,0x49,0x49,0x41}, /* 'E' */
    {0x7F,0x09,0x09,0x09,0x01}, /* 'F' */
    {0x3E,0x41,0x49,0x49,0x7A}, /* 'G' */
    {0x7F,0x08,0x08,0x08,0x7F}, /* 'H' */
    {0x00,0x41,0x7F,0x41,0x00}, /* 'I' */
    {0x20,0x40,0x41,0x3F,0x01}, /* 'J' */
    {0x7F,0x08,0x14,0x22,0x41}, /* 'K' */
    {0x7F,0x40,0x40,0x40,0x40}, /* 'L' */
    {0x7F,0x02,0x0C,0x02,0x7F}, /* 'M' */
    {0x7F,0x04,0x08,0x10,0x7F}, /* 'N' */
    {0x3E,0x41,0x41,0x41,0x3E}, /* 'O' */
    {0x7F,0x09,0x09,0x09,0x06}, /* 'P' */
    {0x3E,0x41,0x51,0x21,0x5E}, /* 'Q' */
    {0x7F,0x09,0x19,0x29,0x46}, /* 'R' */
    {0x46,0x49,0x49,0x49,0x31}, /* 'S' */
    {0x01,0x01,0x7F,0x01,0x01}, /* 'T' */
    {0x3F,0x40,0x40,0x40,0x3F}, /* 'U' */
    {0x1F,0x20,0x40,0x20,0x1F}, /* 'V' */
    {0x3F,0x40,0x38,0x40,0x3F}, /* 'W' */
    {0x63,0x14,0x08,0x14,0x63}, /* 'X' */
    {0x07,0x08,0x70,0x08,0x07}, /* 'Y' */
    {0x61,0x51,0x49,0x45,0x43}, /* 'Z' */
    {0x00,0x7F,0x41,0x41,0x00}, /* '[' */
    {0x02,0x04,0x08,0x10,0x20}, /* '\' */
    {0x00,0x41,0x41,0x7F,0x00}, /* ']' */
    {0x04,0x02,0x01,0x02,0x04}, /* '^' */
    {0x40,0x40,0x40,0x40,0x40}, /* '_' */
    {0x00,0x01,0x02,0x04,0x00}, /* '`' */
    {0x20,0x54,0x54,0x54,0x78}, /* 'a' */
    {0x7F,0x48,0x44,0x44,0x38}, /* 'b' */
    {0x38,0x44,0x44,0x44,0x20}, /* 'c' */
    {0x38,0x44,0x44,0x48,0x7F}, /* 'd' */
    {0x38,0x54,0x54,0x54,0x18}, /* 'e' */
    {0x08,0x7E,0x09,0x01,0x02}, /* 'f' */
    {0x0C,0x52,0x52,0x52,0x3E}, /* 'g' */
    {0x7F,0x08,0x04,0x04,0x78}, /* 'h' */
    {0x00,0x44,0x7D,0x40,0x00}, /* 'i' */
    {0x20,0x40,0x44,0x3D,0x00}, /* 'j' */
    {0x7F,0x10,0x28,0x44,0x00}, /* 'k' */
    {0x00,0x41,0x7F,0x40,0x00}, /* 'l' */
    {0x7C,0x04,0x18,0x04,0x78}, /* 'm' */
    {0x7C,0x08,0x04,0x04,0x78}, /* 'n' */
    {0x38,0x44,0x44,0x44,0x38}, /* 'o' */
    {0x7C,0x14,0x14,0x14,0x08}, /* 'p' */
    {0x08,0x14,0x14,0x18,0x7C}, /* 'q' */
    {0x7C,0x08,0x04,0x04,0x08}, /* 'r' */
    {0x48,0x54,0x54,0x54,0x20}, /* 's' */
    {0x04,0x3F,0x44,0x40,0x20}, /* 't' */
    {0x3C,0x40,0x40,0x20,0x7C}, /* 'u' */
    {0x1C,0x20,0x40,0x20,0x1C}, /* 'v' */
    {0x3C,0x40,0x30,0x40,0x3C}, /* 'w' */
    {0x44,0x28,0x10,0x28,0x44}, /* 'x' */
    {0x0C,0x50,0x50,0x50,0x3C}, /* 'y' */
    {0x44,0x64,0x54,0x4C,0x44}, /* 'z' */
    {0x00,0x08,0x36,0x41,0x00}, /* '{' */
    {0x00,0x00,0x7F,0x00,0x00}, /* '|' */
    {0x00,0x41,0x36,0x08,0x00}, /* '}' */
    {0x10,0x08,0x08,0x10,0x08}, /* '~' */
};

int gfx_text_width_5x7(const char *str, int scale) {
    if (!str || !str[0] || scale <= 0) return 0;
    size_t len = strlen(str);
    return (int)len * 6 * scale - scale;
}

void gfx_draw_text_5x7(uint16_t *fb, int x, int y, const char *str, int scale, uint16_t color, uint8_t alpha) {
    if (!fb || !str || scale <= 0 || alpha == 0) return;
    int cx = x;
    for (const unsigned char *p = (const unsigned char *)str; *p; p++) {
        unsigned char ch = *p;
        if (ch < 0x20 || ch > 0x7E) ch = '?';
        const uint8_t *cols = s_font5x7[ch - 0x20];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (1u << row)) {
                    for (int sy = 0; sy < scale; sy++) {
                        for (int sx = 0; sx < scale; sx++) {
                            gfx_blend_px(fb, cx + col * scale + sx, y + row * scale + sy, color, alpha);
                        }
                    }
                }
            }
        }
        cx += 6 * scale;
    }
}

void gfx_draw_text_centered(uint16_t *fb, int cx, int y, const char *str, int scale, uint16_t color, uint8_t alpha) {
    int w = gfx_text_width_5x7(str, scale);
    gfx_draw_text_5x7(fb, cx - w / 2, y, str, scale, color, alpha);
}

/*
 * Minimalist geometric anti-aliased vector stroke font (4x6 coordinate grid).
 * Coordinates encoded as pairs of nibbles (x:0..4, y:0..6); 0xFF = pen-up break; 0xFE = end.
 */
static const char *smooth_glyph_strokes(char ch) {
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
    /* Each polyline is pairs of digits '0'..'4' (x) and '0'..'6' (y), separated by ';' */
    switch (ch) {
        case '0': return "103041453616050110";
        case '1': return "112026;1636";
        case '2': return "01103041420646";
        case '3': return "01103041423323;334445361605";
        case '4': return "36300444";
        case '5': return "400003334445361605";
        case '6': return "4130100105163645443303";
        case '7': return "004016";
        case '8': return "13020110304142331304051636454433";
        case '9': return "0516364541301001021343";
        case 'A': return "062046;1434";
        case 'B': return "06003041423303;3344453606";
        case 'C': return "4130100105163645";
        case 'D': return "06002041452606";
        case 'E': return "40000646;0333";
        case 'F': return "400006;0333";
        case 'G': return "41301001051636454323";
        case 'H': return "0006;4046;0343";
        case 'I': return "1030;2026;1636";
        case 'J': return "3035261605";
        case 'K': return "0006;400346";
        case 'L': return "000646";
        case 'M': return "0600234046";
        case 'N': return "06004640";
        case 'O': return "103041453616050110";
        case 'P': return "06003041423303";
        case 'Q': return "103041453616050110;2446";
        case 'R': return "06003041423303;2346";
        case 'S': return "413010010213334445361605";
        case 'T': return "0040;2026";
        case 'U': return "000516364540";
        case 'V': return "002640";
        case 'W': return "0016233640";
        case 'X': return "0046;4006";
        case 'Y': return "002340;2326";
        case 'Z': return "00400646";
        case ':': return "2222;2525";
        case '.': return "2626";
        case '-': return "0343";
        case '/': return "0640";
        case '%': return "0111;0640;3545";
        case '+': return "2125;0343";
        case '!': return "2024;2626";
        case '*': return "2323"; /* center dot separator */
        default:  return "";
    }
}

float gfx_text_width_smooth(const char *str, float height) {
    if (!str || !str[0] || height <= 0.0f) return 0.0f;
    size_t len = strlen(str);
    float cw = height * 0.62f;
    float gap = height * 0.24f;
    return (float)len * (cw + gap) - gap;
}

void gfx_draw_text_smooth(uint16_t *fb, float x, float y, const char *str,
                          float height, float stroke_w, uint16_t color, uint8_t alpha) {
    if (!fb || !str || height <= 0.0f || alpha == 0) return;
    float sx = (height * 0.62f) / 4.0f;
    float sy = height / 6.0f;
    float step = height * 0.86f;
    float cx = x;
    for (const char *p = str; *p; p++) {
        const char *g = smooth_glyph_strokes(*p);
        float px = 0.0f, py = 0.0f;
        bool has_prev = false;
        while (*g) {
            if (*g == ';') {
                has_prev = false;
                g++;
                continue;
            }
            if (!g[1]) break;
            float gx = cx + (float)(g[0] - '0') * sx;
            float gy = y  + (float)(g[1] - '0') * sy;
            if (has_prev) {
                gfx_draw_line_aa(fb, px, py, gx, gy, stroke_w * 0.5f, color, alpha);
            } else if (!g[2] || g[2] == ';') {
                gfx_fill_circle_aa(fb, gx, gy, stroke_w * 0.65f, color, alpha);
            }
            px = gx;
            py = gy;
            has_prev = true;
            g += 2;
        }
        cx += step;
    }
}

void gfx_draw_text_smooth_centered(uint16_t *fb, float cx, float y, const char *str,
                                   float height, float stroke_w, uint16_t color, uint8_t alpha) {
    float w = gfx_text_width_smooth(str, height);
    gfx_draw_text_smooth(fb, cx - w * 0.5f, y, str, height, stroke_w, color, alpha);
}

/* Built-in procedural holographic prism crystal standby animation */
void gfx_render_standby(uint16_t *fb, float t_sec, bool wifi_on, bool wifi_ap,
                        const char *wifi_ssid, const char *wifi_ip) {
    gfx_clear(fb);

    float cx = 240.0f;
    float cy = 225.0f + sinf(t_sec * 1.9f) * 18.0f;
    float pulse = 0.5f + 0.5f * sinf(t_sec * 2.4f);

    /* Soft holographic core glow */
    gfx_fill_circle_aa(fb, cx, cy, 98.0f + pulse * 14.0f, gfx_rgb565(30, 80, 200), 34);
    gfx_fill_circle_aa(fb, cx, cy, 62.0f + pulse * 8.0f,  gfx_rgb565(80, 190, 255), 55);
    gfx_fill_circle_aa(fb, cx, cy, 26.0f + pulse * 5.0f,  gfx_rgb565(220, 245, 255), 140);

    /* Rotating 3D wireframe cube (LumiCube emblem) */
    static const float verts[8][3] = {
        {-1,-1,-1}, { 1,-1,-1}, { 1, 1,-1}, {-1, 1,-1},
        {-1,-1, 1}, { 1,-1, 1}, { 1, 1, 1}, {-1, 1, 1},
    };
    static const int edges[12][2] = {
        {0,1},{1,2},{2,3},{3,0},
        {4,5},{5,6},{6,7},{7,4},
        {0,4},{1,5},{2,6},{3,7},
    };

    float ay = t_sec * 0.85f;
    float ax = 0.55f + sinf(t_sec * 0.6f) * 0.28f;
    float cy_r = cosf(ay), sy_r = sinf(ay);
    float cx_r = cosf(ax), sx_r = sinf(ax);

    float px[8], py[8];
    float scale = 72.0f;
    for (int i = 0; i < 8; i++) {
        float x = verts[i][0], y = verts[i][1], z = verts[i][2];
        float x1 = x * cy_r - z * sy_r;
        float z1 = x * sy_r + z * cy_r;
        float y2 = y * cx_r - z1 * sx_r;
        float z2 = y * sx_r + z1 * cx_r;
        float persp = 3.6f / (3.6f - z2 * 0.45f);
        px[i] = cx + x1 * scale * persp;
        py[i] = cy + y2 * scale * persp;
    }

    uint16_t cyan   = gfx_rgb565(72, 230, 255);
    uint16_t violet = gfx_rgb565(190, 120, 255);
    uint16_t white  = gfx_rgb565(240, 250, 255);

    for (int e = 0; e < 12; e++) {
        int a = edges[e][0], b = edges[e][1];
        uint16_t col = (e < 4) ? cyan : (e < 8 ? violet : white);
        gfx_draw_line_aa(fb, px[a], py[a], px[b], py[b], 2.4f, col, 225);
    }
    for (int i = 0; i < 8; i++) {
        gfx_fill_circle_aa(fb, px[i], py[i], 4.5f, white, 240);
    }

    /* Orbiting luminous starlight particles */
    for (int i = 0; i < 6; i++) {
        float ang = t_sec * 1.15f + (float)i * 1.0471975f;
        float ox = cx + cosf(ang) * 126.0f;
        float oy = cy + sinf(ang) * 44.0f;
        float rad = 4.0f + 2.5f * sinf(t_sec * 3.0f + (float)i);
        uint16_t pcol = (i & 1) ? gfx_rgb565(255, 200, 90) : gfx_rgb565(110, 240, 255);
        gfx_fill_circle_aa(fb, ox, oy, rad + 4.0f, pcol, 60);
        gfx_fill_circle_aa(fb, ox, oy, rad, pcol, 240);
    }

    /* Brand & Wi-Fi guidance */
    gfx_draw_text_centered(fb, 240, 355, "LUMICUBE", 3, gfx_rgb565(220, 238, 255), 235);
    if (wifi_on && wifi_ip && wifi_ip[0]) {
        char buf[64];
        if (wifi_ap && wifi_ssid && wifi_ssid[0]) {
            snprintf(buf, sizeof(buf), "AP: %s", wifi_ssid);
            gfx_draw_text_centered(fb, 240, 392, buf, 2, gfx_rgb565(110, 240, 175), 230);
            snprintf(buf, sizeof(buf), "http://%s", wifi_ip);
            gfx_draw_text_centered(fb, 240, 416, buf, 2, gfx_rgb565(140, 210, 255), 230);
        } else {
            snprintf(buf, sizeof(buf), "http://%s", wifi_ip);
            gfx_draw_text_centered(fb, 240, 392, buf, 2, gfx_rgb565(110, 240, 175), 230);
            gfx_draw_text_centered(fb, 240, 416, "http://lumicube.local", 2, gfx_rgb565(140, 210, 255), 210);
        }
    } else {
        gfx_draw_text_centered(fb, 240, 395, "NO CLIPS - HOLD BOOT 1.5s", 2, gfx_rgb565(150, 170, 200), 200);
        gfx_draw_text_centered(fb, 240, 418, "FOR WI-FI UPLOAD", 2, gfx_rgb565(110, 210, 255), 200);
    }
}

static const char *mode_label(prism_mode_t m) {
    switch (m) {
        case PRISM_MODE_USB_SIDE: return "PRISM:USB";
        case PRISM_MODE_DIRECT:   return "DIRECT";
        case PRISM_MODE_KEY_SIDE:
        default:                  return "PRISM:KEY";
    }
}

void gfx_render_hud(uint16_t *fb, const hud_info_t *info) {
    if (!fb || !info) return;

    /* Top bar */
    gfx_fill_round_rect_aa(fb, 36, 28, 408, 56, 16, gfx_rgb565(14, 18, 28), 210);

    char left[32] = "--:--";
    if (info->rtc.valid) {
        snprintf(left, sizeof(left), "%02d:%02d", info->rtc.hour, info->rtc.minute);
    }
    gfx_draw_text_5x7(fb, 54, 48, left, 2, gfx_rgb565(235, 242, 252), 245);

    gfx_draw_text_centered(fb, 240, 48, mode_label(info->prism_mode), 2, gfx_rgb565(110, 220, 255), 240);

    char bat_str[24] = "BAT --";
    uint16_t bat_col = gfx_rgb565(100, 235, 145);
    if (info->bat.valid) {
        snprintf(bat_str, sizeof(bat_str), "%u%%%s", info->bat.percent,
                 info->bat.charging ? "+" : "");
        if (info->bat.percent <= 15 && !info->bat.charging) {
            bat_col = gfx_rgb565(255, 95, 95);
        } else if (info->bat.charging) {
            bat_col = gfx_rgb565(255, 210, 80);
        }
    }
    int bw = gfx_text_width_5x7(bat_str, 2);
    gfx_draw_text_5x7(fb, 426 - bw, 48, bat_str, 2, bat_col, 245);

    /* Bottom info card */
    gfx_fill_round_rect_aa(fb, 36, 364, 408, 86, 16, gfx_rgb565(14, 18, 28), 215);

    char clip_line[64];
    if (info->clip_name && info->clip_name[0] && info->clip_count > 0) {
        snprintf(clip_line, sizeof(clip_line), "[%d/%d] %.26s",
                 info->clip_index + 1, info->clip_count, info->clip_name);
    } else {
        snprintf(clip_line, sizeof(clip_line), "Standby (0 clips)");
    }
    gfx_draw_text_centered(fb, 240, 378, clip_line, 2, gfx_rgb565(240, 245, 255), 245);

    char sub1[64];
    if (info->wifi_on && info->wifi_ip && info->wifi_ip[0]) {
        if (info->wifi_ap_mode) {
            snprintf(sub1, sizeof(sub1), "AP %.18s | %.16s",
                     info->wifi_ssid ? info->wifi_ssid : "LumiCube", info->wifi_ip);
        } else {
            snprintf(sub1, sizeof(sub1), "WIFI %.24s", info->wifi_ip);
        }
    } else {
        snprintf(sub1, sizeof(sub1), "WIFI OFF  BRI %u%%", (unsigned)(info->brightness * 100 / 255));
    }
    gfx_draw_text_centered(fb, 240, 404, sub1, 2, gfx_rgb565(135, 215, 255), 230);

    char sub2[48];
    if (info->sleep_enabled) {
        snprintf(sub2, sizeof(sub2), "SLEEP %02u:00-%02u:00", info->sleep_start, info->sleep_end);
    } else {
        snprintf(sub2, sizeof(sub2), "SLEEP OFF");
    }
    gfx_draw_text_centered(fb, 240, 428, sub2, 1, gfx_rgb565(155, 170, 195), 220);
}

void gfx_render_toast(uint16_t *fb, const char *line1, const char *line2) {
    if (!fb || !line1) return;
    int h = (line2 && line2[0]) ? 64 : 44;
    int y = 440 - h;
    gfx_fill_round_rect_aa(fb, 60, (float)y, 360, (float)h, 16, gfx_rgb565(16, 22, 34), 225);
    gfx_draw_text_centered(fb, 240, y + 14, line1, 2, gfx_rgb565(240, 248, 255), 250);
    if (line2 && line2[0]) {
        gfx_draw_text_centered(fb, 240, y + 38, line2, 2, gfx_rgb565(115, 225, 255), 235);
    }
}

void gfx_render_wifi_card(uint16_t *fb, bool ap_mode, const char *ssid, const char *ip) {
    if (!fb) return;
    gfx_fill_round_rect_aa(fb, 34, 160, 412, 160, 20, gfx_rgb565(12, 18, 30), 232);
    gfx_draw_text_centered(fb, 240, 180, ap_mode ? "WI-FI SETUP (AP)" : "WI-FI MANAGER",
                           2, gfx_rgb565(100, 240, 170), 250);

    char line1[48];
    snprintf(line1, sizeof(line1), "SSID: %.24s", (ssid && ssid[0]) ? ssid : "Connecting...");
    gfx_draw_text_centered(fb, 240, 218, line1, 2, gfx_rgb565(235, 242, 252), 245);

    char line2[48];
    snprintf(line2, sizeof(line2), "http://%.32s", (ip && ip[0]) ? ip : "...");
    gfx_draw_text_centered(fb, 240, 250, line2, 2, gfx_rgb565(120, 215, 255), 250);

    gfx_draw_text_centered(fb, 240, 286, ap_mode ? "Connect AP to configure" : "or http://lumicube.local",
                           2, gfx_rgb565(165, 180, 205), 220);
}

void gfx_render_low_battery(uint16_t *fb, uint8_t percent) {
    if (!fb) return;
    char buf[32];
    snprintf(buf, sizeof(buf), "LOW BATTERY %u%%", percent);
    gfx_fill_round_rect_aa(fb, 110, 26, 260, 38, 14, gfx_rgb565(75, 14, 18), 225);
    gfx_draw_text_centered(fb, 240, 38, buf, 2, gfx_rgb565(255, 140, 140), 250);
}

void gfx_render_shutdown(uint16_t *fb) {
    gfx_clear(fb);
    gfx_fill_circle_aa(fb, 240, 210, 44, gfx_rgb565(255, 95, 95), 55);
    gfx_fill_circle_aa(fb, 240, 210, 32, gfx_rgb565(255, 120, 120), 220);
    gfx_fill_circle_aa(fb, 240, 210, 24, gfx_rgb565(0, 0, 0), 255);
    gfx_draw_line_aa(fb, 240, 174, 240, 210, 4.0f, gfx_rgb565(255, 140, 140), 250);
    gfx_draw_text_centered(fb, 240, 280, "SHUTTING DOWN...", 2, gfx_rgb565(235, 240, 248), 245);
}

typedef struct {
    uint16_t primary;
    uint16_t secondary;
    uint16_t glow;
} holo_theme_t;

static holo_theme_t get_theme(uint8_t theme_id) {
    switch (theme_id) {
        case 1:  /* Amber Gold */
            return (holo_theme_t){ gfx_rgb565(255, 205, 90), gfx_rgb565(255, 130, 50), gfx_rgb565(210, 120, 20) };
        case 2:  /* Cyber Violet */
            return (holo_theme_t){ gfx_rgb565(215, 135, 255), gfx_rgb565(100, 215, 255), gfx_rgb565(135, 55, 225) };
        case 3:  /* Pure White */
            return (holo_theme_t){ gfx_rgb565(245, 250, 255), gfx_rgb565(165, 185, 210), gfx_rgb565(120, 140, 170) };
        case 0:  /* Cyan (default) */
        default:
            return (holo_theme_t){ gfx_rgb565(85, 230, 255), gfx_rgb565(170, 125, 255), gfx_rgb565(25, 115, 225) };
    }
}

static void gfx_radial_glow(uint16_t *fb, float cx, float cy, float max_r, uint16_t color, uint8_t peak_alpha) {
    /* 4-step concentric soft falloff avoids visible hard disc edges in an NPBS prism */
    static const float radii[4]  = { 1.00f, 0.72f, 0.46f, 0.24f };
    static const float weights[4] = { 0.18f, 0.26f, 0.34f, 0.42f };
    for (int i = 0; i < 4; i++) {
        uint8_t a = (uint8_t)((float)peak_alpha * weights[i]);
        if (a > 0) gfx_fill_circle_aa(fb, cx, cy, max_r * radii[i], color, a);
    }
}

static int day_of_week(int y, int m, int d) {
    static const int t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 1 || m > 12) return 0;
    if (m < 3) y -= 1;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

void gfx_render_clock(uint16_t *fb, float t_sec, const rtc_time_t *rtc,
                      const battery_status_t *bat, uint8_t theme_id) {
    gfx_clear(fb);
    holo_theme_t th = get_theme(theme_id);

    float cy = 240.0f + sinf(t_sec * 1.1f) * 8.0f;
    float cx = 240.0f;

    /* Subtle holographic aura behind the clock ring */
    gfx_fill_circle_aa(fb, cx, cy, 186.0f, th.glow, 22);
    gfx_fill_circle_aa(fb, cx, cy, 162.0f, gfx_rgb565(0, 0, 0), 240);

    /* 60-tick orbital second ring */
    int cur_sec = (rtc && rtc->valid) ? rtc->second : ((int)t_sec % 60);
    for (int i = 0; i < 60; i++) {
        float ang = ((float)i / 60.0f) * 6.2831853f - 1.5707963f;
        float r0 = (i % 5 == 0) ? 168.0f : 174.0f;
        float r1 = 182.0f;
        float x0 = cx + cosf(ang) * r0, y0 = cy + sinf(ang) * r0;
        float x1 = cx + cosf(ang) * r1, y1 = cy + sinf(ang) * r1;
        bool active = (i <= cur_sec);
        uint8_t a = active ? ((i % 5 == 0) ? 235 : 155) : ((i % 5 == 0) ? 55 : 28);
        gfx_draw_line_aa(fb, x0, y0, x1, y1, (i % 5 == 0) ? 1.8f : 1.0f,
                         active ? th.primary : th.secondary, a);
    }

    /* Orbiting luminous second bead */
    float sec_f = (rtc && rtc->valid) ? (float)rtc->second : fmodf(t_sec, 60.0f);
    float bead_ang = (sec_f / 60.0f) * 6.2831853f - 1.5707963f;
    float bx = cx + cosf(bead_ang) * 176.0f;
    float by = cy + sinf(bead_ang) * 176.0f;
    gfx_fill_circle_aa(fb, bx, by, 10.0f, th.primary, 75);
    gfx_fill_circle_aa(fb, bx, by, 4.5f, gfx_rgb565(250, 253, 255), 250);

    /* Main HH:MM digits */
    char hhmm[16] = "--:--";
    char ss[8] = "--";
    char date_str[32] = "SYNC VIA WI-FI";
    static const char *wdays[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
    if (rtc && rtc->valid) {
        snprintf(hhmm, sizeof(hhmm), "%02d:%02d", rtc->hour, rtc->minute);
        snprintf(ss, sizeof(ss), "%02d", rtc->second);
        int wd = day_of_week(rtc->year, rtc->month, rtc->day);
        if (wd < 0 || wd > 6) wd = 0;
        snprintf(date_str, sizeof(date_str), "%04d-%02d-%02d %s",
                 rtc->year, rtc->month, rtc->day, wdays[wd]);
    }

    float ty = cy - 30.0f;
    gfx_draw_text_smooth_centered(fb, 240.0f, ty, hhmm, 54.0f, 5.0f, th.glow, 85);
    gfx_draw_text_smooth_centered(fb, 240.0f, ty, hhmm, 54.0f, 3.2f, th.primary, 250);

    /* Seconds & date in sleek smooth vector stroke */
    gfx_draw_text_smooth_centered(fb, 240.0f, cy + 44.0f, ss, 20.0f, 2.0f, th.secondary, 230);
    gfx_draw_text_smooth_centered(fb, 240.0f, cy - 78.0f, date_str, 15.0f, 1.5f, gfx_rgb565(215, 228, 245), 215);

    /* Battery status at bottom of ring */
    if (bat && bat->valid) {
        char bstr[24];
        snprintf(bstr, sizeof(bstr), "BAT %u%%%s", bat->percent, bat->charging ? "+" : "");
        uint16_t bcol = (bat->percent <= 15 && !bat->charging)
                        ? gfx_rgb565(255, 95, 95)
                        : gfx_rgb565(135, 235, 165);
        gfx_draw_text_smooth_centered(fb, 240.0f, cy + 92.0f, bstr, 14.0f, 1.4f, bcol, 210);
    }
}

void gfx_render_memo(uint16_t *fb, float t_sec, const char *title,
                     const char *sub, uint8_t theme_id) {
    gfx_clear(fb);
    holo_theme_t th = get_theme(theme_id);

    const char *t = (title && title[0]) ? title : "FOCUS";
    const char *s = (sub && sub[0]) ? sub : "";

    float dy = sinf(t_sec * 1.45f) * 14.0f;
    float pulse = 0.5f + 0.5f * sinf(t_sec * 2.2f);
    float cy = 240.0f + dy;

    /* Soft holographic center glow */
    gfx_radial_glow(fb, 240.0f, cy, 145.0f + pulse * 18.0f, th.glow, 42);

    /* Floating neon corner brackets */
    float bx0 = 56.0f, bx1 = 424.0f;
    float by0 = cy - 92.0f, by1 = cy + 92.0f;
    float arm = 26.0f;
    uint8_t ba = (uint8_t)(165 + pulse * 75);
    gfx_draw_line_aa(fb, bx0, by0, bx0 + arm, by0, 2.0f, th.secondary, ba);
    gfx_draw_line_aa(fb, bx0, by0, bx0, by0 + arm, 2.0f, th.secondary, ba);
    gfx_draw_line_aa(fb, bx1, by0, bx1 - arm, by0, 2.0f, th.secondary, ba);
    gfx_draw_line_aa(fb, bx1, by0, bx1, by0 + arm, 2.0f, th.secondary, ba);
    gfx_draw_line_aa(fb, bx0, by1, bx0 + arm, by1, 2.0f, th.secondary, ba);
    gfx_draw_line_aa(fb, bx0, by1, bx0, by1 - arm, 2.0f, th.secondary, ba);
    gfx_draw_line_aa(fb, bx1, by1, bx1 - arm, by1, 2.0f, th.secondary, ba);
    gfx_draw_line_aa(fb, bx1, by1, bx1, by1 - arm, 2.0f, th.secondary, ba);

    /* Auto-scale title to fit cleanly inside 360px */
    size_t tlen = strlen(t);
    int scale = 6;
    if (tlen > 14) scale = 3;
    else if (tlen > 10) scale = 4;
    else if (tlen > 7) scale = 5;

    int ty = (int)cy - (s[0] ? (7 * scale / 2 + 14) : (7 * scale / 2));
    gfx_draw_text_centered(fb, 240, ty + 3, t, scale, th.glow, 95);
    gfx_draw_text_centered(fb, 240, ty, t, scale, th.primary, 250);

    if (s[0]) {
        int sscale = (strlen(s) > 22) ? 2 : 3;
        gfx_draw_text_centered(fb, 240, (int)cy + 34, s, sscale, gfx_rgb565(225, 236, 250), 225);
    }

    /* Gentle drifting starlight particles */
    for (int i = 0; i < 6; i++) {
        float ang = t_sec * 0.7f + (float)i * 1.0471975f;
        float px = 240.0f + cosf(ang) * 165.0f;
        float py = cy + sinf(ang * 1.3f) * 115.0f;
        float r = 2.8f + 1.8f * sinf(t_sec * 2.5f + (float)i);
        gfx_fill_circle_aa(fb, px, py, r + 3.0f, th.primary, 50);
        gfx_fill_circle_aa(fb, px, py, r, gfx_rgb565(245, 250, 255), 225);
    }
}

void gfx_render_ambient(uint16_t *fb, float t_sec, uint8_t style, uint8_t theme_id) {
    gfx_clear(fb);
    holo_theme_t th = get_theme(theme_id);
    const float cx = 240.0f, cy = 240.0f;

    if (style == 1) {
        /* Style 1: 3D Warp Starfield */
        gfx_radial_glow(fb, cx, cy, 105.0f + 16.0f * sinf(t_sec * 1.6f), th.glow, 52);
        gfx_radial_glow(fb, cx, cy, 32.0f, th.primary, 65);

        const int N = 48;
        for (int i = 0; i < N; i++) {
            float seed = (float)i * 1.6180339f;
            float ang = fmodf(seed * 6.2831853f + t_sec * 0.08f, 6.2831853f);
            float z = 1.0f - fmodf(t_sec * 0.42f + (float)i / (float)N, 1.0f);
            if (z < 0.06f) z = 0.06f;
            float r1 = 18.0f / z;
            float r0 = 18.0f / (z + 0.085f);
            if (r0 > 245.0f) continue;

            float c = cosf(ang), s = sinf(ang);
            float x0 = cx + c * r0, y0 = cy + s * r0;
            float x1 = cx + c * r1, y1 = cy + s * r1;
            uint8_t a = (uint8_t)(235.0f * (1.0f - z * 0.82f));
            uint16_t col = (i % 3 == 0) ? gfx_rgb565(245, 250, 255)
                         : (i % 3 == 1) ? th.primary : th.secondary;
            gfx_draw_line_aa(fb, x0, y0, x1, y1, 0.9f + (1.0f - z) * 1.6f, col, a);
            gfx_fill_circle_aa(fb, x1, y1, 1.5f + (1.0f - z) * 2.2f, gfx_rgb565(250, 253, 255), a);
        }
        return;
    }

    if (style == 2) {
        /* Style 2: Hologram Vinyl + Harmonic EQ */
        float spin = t_sec * 1.35f;
        float beat = 0.5f + 0.5f * sinf(t_sec * 3.8f);

        gfx_radial_glow(fb, cx, cy, 188.0f, th.glow, 36);
        /* Concentric glowing vinyl grooves */
        const float rings[4] = { 150.0f, 122.0f, 94.0f, 68.0f };
        for (int r = 0; r < 4; r++) {
            float rad = rings[r];
            int segs = 40;
            for (int i = 0; i < segs; i++) {
                float a0 = spin * (r % 2 ? -0.6f : 1.0f) + (float)i * 6.2831853f / (float)segs;
                float a1 = a0 + 6.2831853f / (float)segs * 0.72f;
                /* Subtle specular highlight arc on rotating vinyl */
                float spec = 0.5f + 0.5f * cosf(a0 * 2.0f - t_sec * 1.8f);
                uint8_t al = (uint8_t)(48 + spec * 110);
                uint16_t c = (r == 0) ? th.primary : th.secondary;
                gfx_draw_line_aa(fb, cx + cosf(a0) * rad, cy + sinf(a0) * rad,
                                 cx + cosf(a1) * rad, cy + sinf(a1) * rad, 1.2f, c, al);
            }
        }

        /* 36 radial harmonic equalizer bars around perimeter */
        for (int i = 0; i < 36; i++) {
            float ang = (float)i * 6.2831853f / 36.0f + t_sec * 0.25f;
            float wave = 0.5f + 0.5f * sinf(t_sec * 4.2f + (float)i * 0.55f)
                               * cosf(t_sec * 2.1f - (float)i * 0.35f);
            float len = 10.0f + wave * 34.0f;
            float r0 = 162.0f;
            float r1 = r0 + len;
            uint16_t col = (i & 1) ? th.primary : th.secondary;
            gfx_draw_line_aa(fb, cx + cosf(ang) * r0, cy + sinf(ang) * r0,
                             cx + cosf(ang) * r1, cy + sinf(ang) * r1, 2.2f, col, 220);
        }

        /* Pulsing holographic center spindle */
        gfx_fill_circle_aa(fb, cx, cy, 42.0f + beat * 5.0f, th.primary, 65);
        gfx_fill_circle_aa(fb, cx, cy, 26.0f, th.secondary, 185);
        gfx_fill_circle_aa(fb, cx, cy, 9.0f, gfx_rgb565(0, 0, 0), 255);
        gfx_fill_circle_aa(fb, cx, cy, 4.0f, gfx_rgb565(245, 250, 255), 235);
        return;
    }

    /* Style 0 (default): Aurora Orbital Ribbons */
    gfx_radial_glow(fb, cx, cy, 150.0f + 16.0f * sinf(t_sec * 1.4f), th.glow, 44);

    const int segs = 44;
    for (int rib = 0; rib < 3; rib++) {
        float phase = t_sec * (0.65f + (float)rib * 0.22f) + (float)rib * 2.094395f;
        uint16_t col = (rib == 0) ? th.primary : (rib == 1) ? th.secondary : gfx_rgb565(235, 245, 255);
        float px = 0.0f, py = 0.0f;
        for (int i = 0; i <= segs; i++) {
            float u = (float)i / (float)segs * 6.2831853f;
            float rx = 148.0f + 24.0f * sinf(u * 2.0f + phase);
            float ry = 104.0f + 36.0f * cosf(u * 3.0f - phase * 0.8f);
            float x = cx + cosf(u + phase * 0.4f) * rx * cosf(phase * 0.25f)
                         - sinf(u) * ry * sinf(phase * 0.25f);
            float y = cy + sinf(u + phase * 0.3f) * ry * cosf(phase * 0.25f)
                         + cosf(u * 2.0f) * 32.0f * sinf(phase * 0.5f);
            if (i > 0) {
                float glow_w = (rib == 2) ? 1.5f : 2.6f;
                gfx_draw_line_aa(fb, px, py, x, y, glow_w + 2.5f, th.glow, 55);
                gfx_draw_line_aa(fb, px, py, x, y, glow_w, col, 215);
            }
            px = x;
            py = y;
        }
    }

    /* Floating bokeh fireflies */
    for (int i = 0; i < 8; i++) {
        float ang = t_sec * (0.55f + 0.1f * (float)(i % 3)) + (float)i * 0.785398f;
        float rad = 115.0f + 55.0f * sinf(t_sec * 0.9f + (float)i * 1.3f);
        float ox = cx + cosf(ang) * rad;
        float oy = cy + sinf(ang * 1.25f) * rad * 0.78f;
        float r = 2.6f + 2.2f * sinf(t_sec * 2.8f + (float)i);
        uint16_t pc = (i & 1) ? th.primary : th.secondary;
        gfx_fill_circle_aa(fb, ox, oy, r + 4.0f, pc, 55);
        gfx_fill_circle_aa(fb, ox, oy, r, gfx_rgb565(250, 253, 255), 235);
    }
}
