/* SPDX-License-Identifier: MIT */
#ifndef WEIOS_FB_H
#define WEIOS_FB_H

#include "types.h"

typedef struct {
    u32 *hw;          /* hardware framebuffer */
    u32 *buf;         /* back buffer */
    int w, h;
    int pitch;        /* hw pitch in bytes */
    int bpp;
    int rpos, gpos, bpos;
    int ready;
} fb_t;

extern fb_t g_fb;

int  fb_init(void *mb_info);
void fb_flush(void);
void fb_flush_rect(int x, int y, int w, int h);
void fb_clear(u32 c);
void fb_clip_set(int x, int y, int w, int h);
void fb_clip_reset(void);
extern int g_clip[4];

static inline u32 rgb(int r, int g, int b) {
    return ((u32)r << g_fb.rpos) | ((u32)g << g_fb.gpos) | ((u32)b << g_fb.bpos);
}
static inline u32 rgb_hex(u32 c) {
    return rgb((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
}
static inline void px(int x, int y, u32 c) {
    if ((unsigned)x < (unsigned)g_fb.w && (unsigned)y < (unsigned)g_fb.h)
        g_fb.buf[y * g_fb.w + x] = c;
}
static inline u32 px_get(int x, int y) {
    if ((unsigned)x < (unsigned)g_fb.w && (unsigned)y < (unsigned)g_fb.h)
        return g_fb.buf[y * g_fb.w + x];
    return 0;
}
void blend_px(int x, int y, u32 c, int a);   /* a: 0..255 */
void fill_rect(int x, int y, int w, int h, u32 c);
void blend_rect(int x, int y, int w, int h, u32 c, int a);
void fill_round(int x, int y, int w, int h, int r, u32 c);
void fill_round_alpha(int x, int y, int w, int h, int r, u32 c, int a);
void stroke_round(int x, int y, int w, int h, int r, u32 c, int a);
void fill_circle(int cx, int cy, int r, u32 c);
void fill_circle_alpha(int cx, int cy, int r, u32 c, int a);
void vgrad(int x, int y, int w, int h, u32 top, u32 bot);
void hline(int x, int y, int w, u32 c);
void vline(int x, int y, int h, u32 c);
void draw_line(int x0, int y0, int x1, int y1, u32 c);
void draw_circle(int cx, int cy, int r, u32 c);
void copy_rect(int dx, int dy, int sx, int sy, int w, int h);
void fb_cursor_warp(int x, int y);
void fb_cursor_move(int dx, int dy);
int  fb_cursor_x(void);
int  fb_cursor_y(void);
void scroll_rect(int x, int y, int w, int h, int dy);

#endif
