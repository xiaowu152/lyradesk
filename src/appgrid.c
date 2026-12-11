/* SPDX-License-Identifier: MIT */
/* appgrid.c - the launchpad.
 *
 * Reads .entry files the package manager drops in /usr/share/app: three
 * lines, name, exec, type.  Nothing here knows what a package is; if the
 * file exists, the program is installed, and this page is where you can
 * start it without opening a terminal.
 */
#define _GNU_SOURCE
#include "appgrid.h"
#include "fb.h"
#include "font.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define C_BG      rgb(8, 10, 18)
#define C_BG2     rgb(17, 22, 38)
#define C_TEXT    rgb(232, 238, 250)
#define C_DIM     rgb(122, 138, 172)
#define C_ACCENT  rgb(88, 156, 240)

#ifdef FONT_LEAN
#define LETTER_FONT (&g_font_body)
#else
#define LETTER_FONT (&g_font_head)
#endif

static const u32 TILE[5] = {
    0x3a78dCu, 0x3ab48Cu, 0x8c6edCu, 0xdc9646u, 0x5a647du
};

const char *app_type_name(int type) {
    switch (type) {
    case APP_GUI: return "图形";
    case APP_TUI: return "终端";
    default:      return "命令";
    }
}

static int parse_type(const char *s) {
    if (!strncmp(s, "gui", 3)) return APP_GUI;
    if (!strncmp(s, "tui", 3)) return APP_TUI;
    return APP_CLI;
}

static int read_entry(const char *path, const char *name, AppEntry *e) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    memset(e, 0, sizeof *e);
    snprintf(e->name, sizeof e->name, "%s", name);
    snprintf(e->label, sizeof e->label, "%s", name);
    e->type = APP_CLI;

    char line[256];
    int ln = 0;
    while (fgets(line, sizeof line, f)) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        if (!line[0] || line[0] == '#') continue;
        if (ln == 1) {
            snprintf(e->exec, sizeof e->exec, "%s", line);
        } else if (ln >= 2) {
            if (!strncmp(line, "type=", 5)) e->type = parse_type(line + 5);
            else if (!strncmp(line, "name=", 5)) snprintf(e->label, sizeof e->label, "%s", line + 5);
        }
        ln++;
    }
    fclose(f);
    if (!e->exec[0]) snprintf(e->exec, sizeof e->exec, "/bin/%s", name);
    return 1;
}

int app_scan(AppEntry *out, int max) {
    const char *dir = "/usr/share/app";
    DIR *d = opendir(dir);
    int n = 0;
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) && n < max) {
            size_t l = strlen(de->d_name);
            if (l < 7 || strcmp(de->d_name + l - 6, ".entry")) continue;
            char path[320], name[64];
            snprintf(path, sizeof path, "%s/%s", dir, de->d_name);
            snprintf(name, sizeof name, "%.*s", (int)(l - 6), de->d_name);
            if (read_entry(path, name, &out[n])) n++;
        }
        closedir(d);
    }
    /* GUI programs the base system ships; a .entry in the same directory
       overrides nothing, it simply comes first because it is read above */
    return n;
}

/* ------------------------------------------------------------------ */
/* layout                                                              */
/* ------------------------------------------------------------------ */

#define COLS 4
#define ROWS 3
#define ICON 72
#define GAPX 40
#define GAPY 36

static int page_start(int page) { return page * COLS * ROWS; }

static void slot(int idx, int page, int w, int h, int *x, int *y, int *s) {
    int i = idx - page_start(page);
    int gw = COLS * ICON + (COLS - 1) * GAPX;
    int gh = ROWS * ICON + (ROWS - 1) * GAPY;
    int x0 = (w - gw) / 2;
    int y0 = (h - gh) / 2 - 10;
    *x = x0 + (i % COLS) * (ICON + GAPX);
    *y = y0 + (i / COLS) * (ICON + GAPY);
    *s = ICON;
}

int app_page_count(int n) {
    int per = COLS * ROWS;
    return n ? (n + per - 1) / per : 1;
}

int app_hit(int n, int page, int x, int y, int w, int h) {
    for (int i = page_start(page); i < n && i < page_start(page) + COLS * ROWS; i++) {
        int ix, iy, s;
        slot(i, page, w, h, &ix, &iy, &s);
        if (x >= ix - 12 && x < ix + s + 12 && y >= iy - 12 && y < iy + s + 12)
            return i;
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/* drawing                                                             */
/* ------------------------------------------------------------------ */

static u32 tile_colour(const char *name) {
    unsigned h = 5381;
    for (const char *p = name; *p; p++) h = h * 33 + (unsigned char)*p;
    return TILE[h % 5];
}

static void dashed_rect(int x, int y, int w, int h, u32 c) {
    for (int i = 0; i < w; i += 12) {
        int n = w - i < 8 ? w - i : 8;
        fill_rect(x + i, y, n, 1, c);
        fill_rect(x + i, y + h - 1, n, 1, c);
    }
    for (int i = 0; i < h; i += 12) {
        int n = h - i < 8 ? h - i : 8;
        fill_rect(x, y + i, 1, n, c);
        fill_rect(x + w - 1, y + i, 1, n, c);
    }
}

void app_draw(int n, AppEntry *apps, int page, int hover, int sel,
              int w, int h, int off_y) {
    vgrad(0, 0, w, h, C_BG, C_BG2);

    /* title */
    draw_text(64, 54 + off_y, "程序", C_TEXT, LETTER_FONT);
    char cnt[64];
    snprintf(cnt, sizeof cnt, "%d 个程序", n);
    int cw = text_width(cnt, &g_font_body);
    draw_text(w - 64 - cw, 58 + off_y, cnt, C_DIM, &g_font_body);

    if (n == 0) {
        const char *empty = "还没有程序。按 P 去组件目录装一个。";
        int tw = text_width(empty, &g_font_body);
        int bx = (w - 520) / 2, by = h / 2 - 80;
        dashed_rect(bx, by, 520, 160, rgb(42, 52, 78));
        draw_text((w - tw) / 2, by + 68 + off_y, empty, C_DIM, &g_font_body);
        return;
    }

    for (int i = page_start(page); i < n && i < page_start(page) + COLS * ROWS; i++) {
        int ix, iy, s;
        slot(i, page, w, h, &ix, &iy, &s);
        int on = (i == hover || i == sel);
        int size = on ? ICON * 108 / 100 : ICON;
        int cx = ix + ICON / 2, cy = iy + ICON / 2 + off_y;

        if (i == sel) {
            int r = 16;
            stroke_round(cx - size / 2 - 5, cy - size / 2 - 5,
                         size + 10, size + 10, r, C_ACCENT, 255);
            stroke_round(cx - size / 2 - 6, cy - size / 2 - 6,
                         size + 12, size + 12, r, C_ACCENT, 110);
        }

        int x = cx - size / 2, y = cy - size / 2;
        int r = 14 * size / ICON;
        fill_round_alpha(x + 1, y + 3, size, size, r, rgb(0, 0, 0), 90);
        fill_round(x, y, size, size, r, tile_colour(apps[i].name));

        char letter[2] = { (char)toupper((unsigned char)apps[i].name[0]), 0 };
        int lw = text_width(letter, LETTER_FONT);
        draw_text(cx - lw / 2, cy - 17, letter, rgb(255, 255, 255), LETTER_FONT);

        int tw = text_width(apps[i].label, &g_font_body);
        u32 lc = on ? rgb(255, 255, 255) : rgb(196, 208, 228);
        draw_text(ix + ICON / 2 - tw / 2, iy + ICON + 13 + off_y,
                  apps[i].label, lc, &g_font_body);
    }

    int pages = app_page_count(n);
    if (pages > 1) {
        int dot = 7, gap = 14;
        int total = pages * dot + (pages - 1) * gap;
        int x = (w - total) / 2, y = h - 46;
        for (int p = 0; p < pages; p++)
            fill_circle(x + p * (dot + gap) + dot / 2, y, dot / 2,
                        rgb(p == page ? 220 : 90, p == page ? 228 : 96,
                            p == page ? 245 : 120));
    }
}
