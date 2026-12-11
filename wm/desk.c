/* SPDX-License-Identifier: MIT */
/* desk.c - the desktop as a place, not a picture.
 *
 * Fixed doors to the home, the filesystem and the disc, then whatever
 * lives in /root/Desktop.  Drawn on the wm's wallpaper canvas, so every
 * window covers the icons without any stacking work.  Double click hands
 * a path to lyra-fm; the click handling itself lives in lyra-wm.c.
 */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "wm.h"

/* The desktop is a place, not a picture: fixed doors to the home, the
   filesystem and the disc, then whatever lives in /root/Desktop.  Double
   click opens the file manager on that path. */

#define DESK_MAX 48
#define DI_W     100
#define DI_H     104

typedef struct {
    char label[40];
    char path[512];
    int  kind;                  /* 0 folder, 1 file, 2 disc */
} DeskIcon;

static DeskIcon desk[DESK_MAX];
static int ndesk;
int desk_sel = -1;
static long long desk_scan_t;
long long desk_click_t;
int desk_click_i = -1;

static void desk_add(const char *label, const char *path, int kind) {
    if (ndesk >= DESK_MAX) return;
    snprintf(desk[ndesk].label, sizeof desk[ndesk].label, "%s", label);
    snprintf(desk[ndesk].path, sizeof desk[ndesk].path, "%s", path);
    desk[ndesk].kind = kind;
    ndesk++;
}

static int desk_cmp(const void *a, const void *b) {
    const DeskIcon *x = a, *y = b;
    if (x->kind != y->kind) return (x->kind == 0) ? -1 : 1;
    return strcasecmp(x->label, y->label);
}

static void desk_scan(void) {
    long long t = now_ms();
    if (desk_scan_t && t - desk_scan_t < 1200) return;
    desk_scan_t = t;
    ndesk = 0;
    desk_add("主目录", "/root", 0);
    desk_add("桌面", "/root/Desktop", 0);
    desk_add("文件系统", "/", 0);
    if (access("/media/boot", F_OK) == 0) desk_add("光盘", "/media", 2);

    int fixed = ndesk;
    DIR *d = opendir("/root/Desktop");
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) && ndesk < DESK_MAX) {
            if (e->d_name[0] == '.') continue;
            char p[600];
            snprintf(p, sizeof p, "/root/Desktop/%s", e->d_name);
            struct stat st;
            if (stat(p, &st) != 0) continue;
            desk_add(e->d_name, p, S_ISDIR(st.st_mode) ? 0 : 1);
        }
        closedir(d);
        qsort(&desk[fixed], (size_t)(ndesk - fixed), sizeof(DeskIcon), desk_cmp);
    }
}

static void desk_pos(int i, int *x, int *y) {
    *x = 40 + (i % 5) * DI_W;
    *y = 196 + (i / 5) * DI_H;
}

int desk_hit(int mx, int my) {
    for (int i = 0; i < ndesk; i++) {
        int x, y;
        desk_pos(i, &x, &y);
        if (mx >= x + 4 && mx < x + DI_W - 4 && my >= y + 2 && my < y + DI_H - 6)
            return i;
    }
    return -1;
}

static void desk_file_glyph(int cx, int cy) {
    int w = 30, h = 38, x = cx - w / 2, y = cy - h / 2;
    fill_round(x, y, w, h, 3, 0xdfe6f2);
    fill_rect(x + w - 10, y, 10, 10, 0x9fb0cc);
    for (int i = 0; i < 3; i++)
        fill_rect(x + 6, y + 16 + i * 7, w - 12, 2, 0x8b95ab);
}

void desk_draw(void) {
    desk_scan();
    for (int i = 0; i < ndesk; i++) {
        int x, y;
        desk_pos(i, &x, &y);
        if (y + DI_H > dock_dy - 8) break;

        if (i == desk_sel) {
            fill_round(x + 6, y + 2, DI_W - 12, DI_H - 10, 12, 0x1b2538);
            fill_round(x + 6, y + 14, 3, 42, 2, C_ACC);
        }
        int tx = x + (DI_W - 60) / 2, ty = y + 8;
        fill_round(tx, ty, 60, 60, 16, 0x141b2b);
        stroke_round(tx, ty, 60, 60, 16, 0x27324a, 255);
        if (desk[i].kind == 0) {
            icon_draw_center(ICON_FOLDER, 32, tx + 30, ty + 30, 0xe0b054, 255);
        } else if (desk[i].kind == 2) {
            fill_circle(tx + 30, ty + 30, 20, 0x9fb0cc);
            fill_circle(tx + 30, ty + 30, 11, 0x141b2b);
            fill_circle(tx + 30, ty + 30, 4, 0x6e7b8f);
        } else {
            desk_file_glyph(tx + 30, ty + 30);
        }
        draw_text_max(x + (DI_W - 88) / 2, y + 76, desk[i].label, C_TEXTC,
                      &g_font_body, 88, NULL);
    }
}

void desk_open(int i) {
    if (i < 0 || i >= ndesk) return;
    char *av[] = { "/usr/bin/lyra-fm", desk[i].path, NULL };
    spawn(av);
}
