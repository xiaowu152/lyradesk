/* SPDX-License-Identifier: MIT */
#include "font.h"
#include "fb.h"
#include "font_data.h"
#include "font_cjk.h"

extern const unsigned char g_font_small_bits[];
extern const unsigned short g_font_small_adv[];
extern const unsigned int g_font_small_cp[];
extern const int g_font_small_count, g_font_small_w, g_font_small_h, g_font_small_base;

extern const unsigned char g_font_body_bits[];
extern const unsigned short g_font_body_adv[];
extern const unsigned int g_font_body_cp[];
extern const int g_font_body_count, g_font_body_w, g_font_body_h, g_font_body_base;

extern const unsigned char g_font_head_bits[];
extern const unsigned short g_font_head_adv[];
extern const unsigned int g_font_head_cp[];
extern const int g_font_head_count, g_font_head_w, g_font_head_h, g_font_head_base;

extern const unsigned char g_font_mono_bits[];
extern const unsigned short g_font_mono_adv[];
extern const unsigned int g_font_mono_cp[];
extern const int g_font_mono_count, g_font_mono_w, g_font_mono_h, g_font_mono_base;

extern const unsigned char g_font_cjk_bits[];
extern const unsigned short g_font_cjk_adv[];
extern const unsigned int g_font_cjk_cp[];

extern const unsigned char g_font_brand_bits[];
extern const unsigned short g_font_brand_adv[];
extern const unsigned int g_font_brand_cp[];
extern const int g_font_brand_count, g_font_brand_w, g_font_brand_h, g_font_brand_base;

#define FONT_OBJ(lc, uc) { g_font_##lc##_bits, g_font_##lc##_adv, g_font_##lc##_cp, \
                      G_FONT_##uc##_COUNT, G_FONT_##uc##_W, G_FONT_##uc##_H, \
                      (G_FONT_##uc##_W + 1) / 2, G_FONT_##uc##_BASE }

const Font g_font_small = FONT_OBJ(small, SMALL);
const Font g_font_body  = FONT_OBJ(body, BODY);
#ifndef FONT_LEAN
const Font g_font_head  = FONT_OBJ(head, HEAD);
#endif
const Font g_font_mono  = FONT_OBJ(mono, MONO);
const Font g_font_brand = FONT_OBJ(brand, BRAND);

/* The terminal's CJK face: fixed 16px cells, so a double-width glyph covers
   exactly two 8px cells.  Only the terminal uses it. */
const Font g_font_term_cjk = {
    g_font_cjk_bits, g_font_cjk_adv, g_font_cjk_cp,
    G_FONT_CJK_COUNT, G_FONT_CJK_W, G_FONT_CJK_H,
    (G_FONT_CJK_W + 1) / 2, G_FONT_CJK_BASE,
};

int font_line_height(const Font *f) { return f->h; }

int utf8_decode(const char *s, u32 *cp) {
    const u8 *p = (const u8*)s;
    if (p[0] < 0x80) { *cp = p[0]; return p[0] ? 1 : 0; }
    if ((p[0] & 0xE0) == 0xC0 && p[1]) { *cp = ((p[0] & 0x1F) << 6) | (p[1] & 0x3F); return 2; }
    if ((p[0] & 0xF0) == 0xE0 && p[1] && p[2]) {
        *cp = ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); return 3; }
    if ((p[0] & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) {
        *cp = ((p[0] & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F); return 4; }
    *cp = '?'; return 1;
}

int font_glyph(const Font *f, u32 cp) {
    int lo = 0, hi = f->count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (f->cp[mid] == cp) return mid;
        if (f->cp[mid] < cp) lo = mid + 1; else hi = mid - 1;
    }
    return -1;
}

/* blend one coverage sample (0..15) of `color` onto the back buffer */
static inline void cov_px(int x, int y, u32 color, int cov) {
    u32 *p = &g_fb.buf[y * g_fb.w + x];
    if (cov >= 15) { *p = color; return; }
    int a = cov * 17;
    u32 d = *p;
    int dr = (d >> g_fb.rpos) & 0xFF, dg = (d >> g_fb.gpos) & 0xFF, db = (d >> g_fb.bpos) & 0xFF;
    int sr = (color >> g_fb.rpos) & 0xFF, sg = (color >> g_fb.gpos) & 0xFF,
        sb = (color >> g_fb.bpos) & 0xFF;
    *p = rgb((sr * a + dr * (255 - a)) / 255,
             (sg * a + dg * (255 - a)) / 255,
             (sb * a + db * (255 - a)) / 255);
}

static void draw_glyph(int x, int y, const Font *f, int gi, u32 color,
                       int cx0, int cx1, int alpha) {
    const u8 *bits = f->bits + (size_t)gi * f->stride * f->h;
    for (int j = 0; j < f->h; j++) {
        int py = y + j;
        if ((unsigned)py >= (unsigned)g_fb.h) continue;
        if (py < g_clip[1] || py >= g_clip[3]) continue;
        const u8 *row = bits + j * f->stride;
        for (int i = 0; i < f->w; i++) {
            int b = row[i >> 1];
            int cov = (i & 1) ? (b & 15) : (b >> 4);
            if (!cov) continue;
            if (alpha != 255) cov = cov * alpha / 255;
            if (!cov) continue;
            int pxx = x + i;
            if (pxx < cx0 || pxx >= cx1) continue;
            if ((unsigned)pxx >= (unsigned)g_fb.w) continue;
            if (pxx < g_clip[0] || pxx >= g_clip[2]) continue;
            cov_px(pxx, py, color, cov);
        }
    }
}

int text_width(const char *s, const Font *f) {
    int w = 0;
    while (*s) {
        u32 cp; int n = utf8_decode(s, &cp);
        if (!n) break;
        s += n;
        if (cp == '\n') continue;
        int gi = font_glyph(f, cp);
        w += gi >= 0 ? f->adv[gi] : f->w / 2;
    }
    return w;
}

int draw_text(int x, int y, const char *s, u32 color, const Font *f) {
    return draw_text_clip(x, y, s, color, f, -100000, 100000);
}

int draw_char(int x, int y, u32 cp, u32 color, const Font *f, int bold) {
    int gi = font_glyph(f, cp);
    if (gi < 0) return f->w / 2;
    draw_glyph(x, y, f, gi, color, -100000, 100000, 255);
    if (bold) draw_glyph(x + 1, y, f, gi, color, -100000, 100000, 210);
    return f->adv[gi] + (bold ? 1 : 0);
}

int draw_text_clip(int x, int y, const char *s, u32 color, const Font *f, int cx0, int cx1) {
    int x0 = x;
    while (*s) {
        u32 cp; int n = utf8_decode(s, &cp);
        if (!n) break;
        s += n;
        if (cp == '\n') continue;
        int gi = font_glyph(f, cp);
        if (gi < 0) continue;
        if (x >= cx1) break;
        if (x + f->w > cx0)
            draw_glyph(x, y, f, gi, color, cx0, cx1, 255);
        x += f->adv[gi];
    }
    return x - x0;
}

int draw_text_bold(int x, int y, const char *s, u32 color, const Font *f) {
    int w = draw_text(x, y, s, color, f);
    draw_text(x + 1, y, s, color, f);
    return w + 1;
}

int draw_text_max(int x, int y, const char *s, u32 color, const Font *f, int max_w, int *fit) {
    int x0 = x;
    if (fit) *fit = 1;
    while (*s) {
        u32 cp; int n = utf8_decode(s, &cp);
        if (!n) break;
        s += n;
        int gi = font_glyph(f, cp);
        int adv = gi >= 0 ? f->adv[gi] : f->w / 2;
        if (x + adv > x0 + max_w) {
            if (fit) *fit = 0;
            break;
        }
        if (gi >= 0) draw_glyph(x, y, f, gi, color, -100000, 100000, 255);
        x += adv;
    }
    return x - x0;
}

/* legacy integer scaling, kept for callers that still ask for it */
static void draw_glyph_scaled(int x, int y, const Font *f, int gi, u32 color,
                              int num, int den, int cx0, int cx1) {
    const u8 *bits = f->bits + (size_t)gi * f->stride * f->h;
    int dw = f->w * num / den, dh = f->h * num / den;
    for (int j = 0; j < dh; j++) {
        int sy = j * den / num;
        int py = y + j;
        if ((unsigned)py >= (unsigned)g_fb.h) continue;
        if (py < g_clip[1] || py >= g_clip[3]) continue;
        for (int i = 0; i < dw; i++) {
            int sx = i * den / num;
            int b = bits[sy * f->stride + (sx >> 1)];
            int cov = (sx & 1) ? (b & 15) : (b >> 4);
            if (!cov) continue;
            int pxx = x + i;
            if (pxx < cx0 || pxx >= cx1) continue;
            if ((unsigned)pxx >= (unsigned)g_fb.w) continue;
            if (pxx < g_clip[0] || pxx >= g_clip[2]) continue;
            cov_px(pxx, py, color, cov);
        }
    }
}

int draw_text_scaled(int x, int y, const char *s, u32 color, const Font *f,
                     int num, int den, int bold) {
    int x0 = x;
    if (num == 1 && den == 1) {
        if (bold) return draw_text_bold(x, y, s, color, f);
        return draw_text(x, y, s, color, f);
    }
    while (*s) {
        u32 cp; int n = utf8_decode(s, &cp);
        if (!n) break;
        s += n;
        int gi = font_glyph(f, cp);
        if (gi < 0) continue;
        draw_glyph_scaled(x, y, f, gi, color, num, den, -100000, 100000);
        if (bold) draw_glyph_scaled(x + 1, y, f, gi, color, num, den, -100000, 100000);
        x += f->adv[gi] * num / den;
    }
    return x - x0;
}

int text_width_scaled(const char *s, const Font *f, int num, int den) {
    int w = 0;
    while (*s) {
        u32 cp; int n = utf8_decode(s, &cp);
        if (!n) break;
        s += n;
        int gi = font_glyph(f, cp);
        w += (gi >= 0 ? f->adv[gi] : f->w / 2) * num / den;
    }
    return w;
}
