/* SPDX-License-Identifier: MIT */
#ifndef WEIOS_ICONS_H
#define WEIOS_ICONS_H

#include "types.h"

enum {
    ICON_GLOBE, ICON_SHIELD, ICON_TERM, ICON_INFO, ICON_FOLDER, ICON_WIFI,
    ICON_GEAR, ICON_LOCK, ICON_BACK, ICON_FWD, ICON_RELOAD,
    ICON_CLOSE, ICON_MIN, ICON_MAX, ICON_LOGO,
    ICON_COUNT
};

#define ICON_SIZES 4

typedef struct {
    const u8 *px;
    short size;
} IconMask;

extern const IconMask g_icons[ICON_COUNT][ICON_SIZES];

/* blend an icon mask with the given colour */
void icon_draw(int id, int size, int x, int y, u32 color, int alpha);
void icon_draw_center(int id, int size, int cx, int cy, u32 color, int alpha);

#endif
