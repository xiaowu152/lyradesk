/* SPDX-License-Identifier: MIT */
#ifndef WEIOS_FONT_H
#define WEIOS_FONT_H

#include "types.h"

/* A 4-bit anti-aliased glyph atlas.  Two coverage values are packed per
   byte, high nibble first. */
typedef struct {
    const u8 *bits;
    const u16 *adv;
    const u32 *cp;
    int count, w, h, stride, base;
} Font;

extern const Font g_font_small;   /* 11px UI labels */
extern const Font g_font_body;    /* 16px text, latin + gb2312 */
#ifndef FONT_LEAN
extern const Font g_font_head;    /* 24px headings, latin + gb2312 level 1 */
#endif
extern const Font g_font_mono;    /* 13px terminal */
extern const Font g_font_brand;   /* 46px latin display */
extern const Font g_font_term_cjk;/* 16x17, GB2312 level 1, terminal only */

int  utf8_decode(const char *s, u32 *cp);           /* returns bytes consumed */
int  font_glyph(const Font *f, u32 cp);             /* index or -1 */
int  text_width(const char *s, const Font *f);
int  draw_text(int x, int y, const char *s, u32 color, const Font *f);
int  draw_text_bold(int x, int y, const char *s, u32 color, const Font *f);
int  draw_text_clip(int x, int y, const char *s, u32 color, const Font *f,
                    int cx0, int cx1);
int  draw_text_max(int x, int y, const char *s, u32 color, const Font *f,
                   int max_w, int *fit);
int  draw_char(int x, int y, u32 cp, u32 color, const Font *f, int bold);
int  font_line_height(const Font *f);
int  draw_text_scaled(int x, int y, const char *s, u32 color, const Font *f,
                      int num, int den, int bold);
int  text_width_scaled(const char *s, const Font *f, int num, int den);

#endif
