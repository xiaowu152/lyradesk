/* SPDX-License-Identifier: MIT */
#ifndef LYRA_APPGRID_H
#define LYRA_APPGRID_H

#include "types.h"

#define APP_MAX 64
#define APP_GUI 0
#define APP_TUI 1
#define APP_CLI 2

typedef struct {
    char name[32];       /* file name, used for the icon letter */
    char label[48];      /* shown under the icon */
    char exec[256];      /* absolute path */
    int type;
} AppEntry;

/* reads /usr/share/app/*.entry; returns how many are grid-worthy */
int  app_scan(AppEntry *out, int max);
const char *app_type_name(int type);

/* geometry: 4 x 3 per page */
int  app_page_count(int n);
int  app_hit(int n, int page, int x, int y, int w, int h);
int  appgrid_run_fb(int kbd, int mouse);

void app_draw(int n, AppEntry *apps, int page, int hover, int sel,
              int w, int h, int off_y);

#endif
