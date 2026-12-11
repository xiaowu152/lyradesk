/* SPDX-License-Identifier: MIT */
#include "icons.h"
#include "fb.h"

static int size_idx(int s) {
    if (s <= 12) return 3;
    if (s <= 22) return 2;
    if (s <= 28) return 1;
    return 0;
}

void icon_draw(int id, int size, int x, int y, u32 color, int alpha) {
    if (id < 0 || id >= ICON_COUNT) return;
    const IconMask *m = &g_icons[id][size_idx(size)];
    if (alpha <= 0) return;
    for (int j = 0; j < m->size; j++) {
        int py = y + j;
        if ((unsigned)py >= (unsigned)g_fb.h) continue;
        if (py < g_clip[1] || py >= g_clip[3]) continue;
        const u8 *row = m->px + j * m->size;
        for (int i = 0; i < m->size; i++) {
            int cov = row[i];
            if (!cov) continue;
            int pxx = x + i;
            if ((unsigned)pxx >= (unsigned)g_fb.w) continue;
            if (pxx < g_clip[0] || pxx >= g_clip[2]) continue;
            blend_px(pxx, py, color, cov * alpha / 255);
        }
    }
}

void icon_draw_center(int id, int size, int cx, int cy, u32 color, int alpha) {
    int s = g_icons[id][size_idx(size)].size;
    icon_draw(id, size, cx - s / 2, cy - s / 2, color, alpha);
}
