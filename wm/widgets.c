/* SPDX-License-Identifier: MIT */
/* widgets.c - desktop widgets: the table, the panel, and the eyes.
 *
 * A widget is not a window.  It is painted on the wallpaper, so it sits
 * under every window, cannot take focus, and needs no decoration.  The
 * table below is also the list the panel shows: adding a widget means one
 * row and one branch in widget_draw().  Position and on/off live in
 * /root/.config/lyra/widgets.conf as "id on x y".
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <math.h>
#include <unistd.h>

#include "wm.h"

/* Desktop widgets.  Not windows: drawn on the wallpaper, so they sit under
   every window, cannot steal focus, and need no decoration.  This table is
   also the list the panel shows - adding a widget means one row plus one
   case in widget_draw().  Position and on/off live in
   /root/.config/lyra/widgets.conf, so they survive a reboot. */
typedef struct {
    const char *id;
    const char *name;
    int w, h;                   /* nominal box: hit test and drag bounds */
    int x, y;                   /* top-left; -1 = not placed yet */
    int on;
} Widget;

static Widget widgets[] = {
    { "eyes", "眼睛", 176, 96, -1, -1, 1 },
};
static int nwidgets = (int)(sizeof widgets / sizeof widgets[0]);
static int wpanel_on, wpanel_sel;
static int eye_lx = -1, eye_ly = -1;

#define WIDGET_CONF "/root/.config/lyra/widgets.conf"

static void widget_clamp(Widget *w) {
    if (w->x < 8) w->x = 8;
    if (w->x > sw - w->w - 8) w->x = sw - w->w - 8;
    if (w->y < 150) w->y = 150;
    if (w->y > dock_dy - w->h - 12) w->y = dock_dy - w->h - 12;
}

static void widget_defaults(void) {
    for (int i = 0; i < nwidgets; i++) {
        if (widgets[i].x < 0) {
            /* above the dock, right of centre - where the eyes used to sit */
            widgets[i].x = sw - 220;
            widgets[i].y = dock_dy - 126;
        }
        widget_clamp(&widgets[i]);
    }
}

void widgets_load(void) {
    FILE *f = fopen(WIDGET_CONF, "r");
    if (f) {
        char id[32];
        int on, x, y;
        while (fscanf(f, "%31s %d %d %d", id, &on, &x, &y) == 4)
            for (int i = 0; i < nwidgets; i++)
                if (!strcmp(widgets[i].id, id)) {
                    widgets[i].on = on;
                    widgets[i].x = x;
                    widgets[i].y = y;
                }
        fclose(f);
    }
    widget_defaults();
}

static void widget_save(void) {
    mkdir("/root/.config", 0755);
    mkdir("/root/.config/lyra", 0755);
    FILE *f = fopen(WIDGET_CONF, "w");
    if (!f) return;
    for (int i = 0; i < nwidgets; i++)
        fprintf(f, "%s %d %d %d\n", widgets[i].id, widgets[i].on,
                widgets[i].x, widgets[i].y);
    fclose(f);
}

static void eyes_draw_at(const Widget *w) {
    int cx = w->x + w->w / 2, cy = w->y + w->h / 2;
    int gap = 80, r = 34;
    if (eye_lx < 0) { eye_lx = sw / 2; eye_ly = sh / 2; }
    for (int i = 0; i < 2; i++) {
        int ex = cx + (i ? gap / 2 : -gap / 2);
        fill_circle(ex, cy, r + 3, 0x2a344e);
        fill_circle(ex, cy, r, 0xf2f5fa);
        float dx = (float)(eye_lx - ex), dy = (float)(eye_ly - cy);
        float d = sqrtf(dx * dx + dy * dy);
        if (d < 1.0f) d = 1.0f;
        float lim = (float)(r - 12);
        int px = ex + (int)(dx / d * lim);
        int py = cy + (int)(dy / d * lim);
        fill_circle(px, py, 11, 0x1b2a44);
        fill_circle(px - 3, py - 3, 3, 0xffffff);
    }
}

static void widget_draw(int i) {
    if (!widgets[i].on) return;
    if (!strcmp(widgets[i].id, "eyes")) eyes_draw_at(&widgets[i]);
}

void widgets_draw(void) {
    for (int i = 0; i < nwidgets; i++) widget_draw(i);
}

int widgets_eyes_on(void) {
    for (int i = 0; i < nwidgets; i++)
        if (!strcmp(widgets[i].id, "eyes") && widgets[i].on) return 1;
    return 0;
}

int widget_hit(int mx, int my) {
    for (int i = nwidgets - 1; i >= 0; i--) {
        Widget *w = &widgets[i];
        if (!w->on) continue;
        if (mx >= w->x && mx < w->x + w->w &&
            my >= w->y && my < w->y + w->h) return i;
    }
    return -1;
}

/* the panel: the list the user was promised, one row per widget */
static void wpanel_geom(int *x, int *y, int *w, int *h) {
    *w = 520;
    *h = 104 + nwidgets * 60 + 44;
    *x = (sw - *w) / 2;
    *y = (sh - *h) / 2 - 30;
}

static int wpanel_hit(int mx, int my) {
    int x, y, w, h;
    wpanel_geom(&x, &y, &w, &h);
    if (mx < x || mx >= x + w || my < y || my >= y + h) return -1;
    int i = (my - (y + 102)) / 60;
    if (i >= 0 && i < nwidgets && my >= y + 102 && my < y + 102 + nwidgets * 60)
        return i;
    return -2;                  /* inside the card, but not on a row */
}

void widgets_panel_draw(void) {
    if (!wpanel_on) return;
    int x, y, w, h;
    wpanel_geom(&x, &y, &w, &h);
    fill_round_alpha(x + 3, y + 12, w, h, 20, 0x000000, 110);
    fill_round(x, y, w, h, 18, 0x141b2b);
    stroke_round(x, y, w, h, 18, 0x2a344e, 255);
    fill_rect(x + 24, y + 88, w - 48, 1, 0x232c40);

    /* brand is latin-only, so a Chinese title has to use the head atlas */
    draw_text(x + 28, y + 20, "桌面小组件", C_TEXTC, &g_font_head);
    draw_text(x + 28, y + 60, "拖动可移动 · 这里能开关 · 以后还会有更多",
              C_DIMC, &g_font_body);

    for (int i = 0; i < nwidgets; i++) {
        int iy = y + 102 + i * 60;
        if (i == wpanel_sel) {
            fill_round(x + 16, iy, w - 32, 52, 12, 0x1d2740);
            fill_round(x + 16, iy + 14, 3, 24, 2, C_ACC);
        }
        /* a small pair of eyes as the row's glyph */
        fill_circle(x + 46, iy + 26, 15, 0x2a344e);
        fill_circle(x + 46, iy + 26, 12, 0xf2f5fa);
        fill_circle(x + 43, iy + 26, 5, 0x1b2a44);
        fill_circle(x + 72, iy + 26, 15, 0x2a344e);
        fill_circle(x + 72, iy + 26, 12, 0xf2f5fa);
        fill_circle(x + 69, iy + 26, 5, 0x1b2a44);

        draw_text(x + 104, iy + 12, widgets[i].name, C_TEXTC, &g_font_body);

        int on = widgets[i].on;
        int px = x + w - 116, py = iy + 13;
        fill_round(px, py, 84, 28, 14, on ? 0x14362b : 0x232c40);
        draw_text(px + (84 - text_width(on ? "开启" : "关闭", &g_font_body)) / 2,
                  py + 5, on ? "开启" : "关闭",
                  on ? 0x4fd0a4 : 0x7a8aac, &g_font_body);
    }

    draw_text(x + 28, y + h - 30,
              "↑↓ 选择 · Enter 开关 · 右键桌面可再打开 · Esc 关闭",
              C_DIMC, &g_font_body);
}

void widgets_panel_open(void) {
    wpanel_on = 1;
    if (wpanel_sel >= nwidgets) wpanel_sel = 0;
    draw_base();
    publish();
}

static void wpanel_close(void) {
    if (!wpanel_on) return;
    wpanel_on = 0;
    draw_base();
    publish();
}

static void widget_toggle(int i) {
    if (i < 0 || i >= nwidgets) return;
    widgets[i].on = !widgets[i].on;
    widget_save();
    draw_base();
    publish();
}

void widget_drag(int i, int rx, int ry) {
    Widget *w = &widgets[i];
    int ox = rx - w->x, oy = ry - w->y;
    XGrabPointer(dpy, root, False, PointerMotionMask | ButtonReleaseMask,
                 GrabModeAsync, GrabModeAsync, None, cur, CurrentTime);
    for (;;) {
        XEvent m;
        XMaskEvent(dpy, PointerMotionMask | ButtonReleaseMask, &m);
        if (m.type == MotionNotify) {
            int nx = m.xmotion.x_root - ox;
            int ny = m.xmotion.y_root - oy;
            if (nx < 8) nx = 8;
            if (nx > sw - w->w - 8) nx = sw - w->w - 8;
            if (ny < 150) ny = 150;
            if (ny > dock_dy - w->h - 12) ny = dock_dy - w->h - 12;
            if (nx == w->x && ny == w->y) continue;
            w->x = nx;
            w->y = ny;
            draw_base();
            publish();
        } else if (m.type == ButtonRelease) {
            break;
        }
    }
    XUngrabPointer(dpy, CurrentTime);
    widget_save();
}

int widgets_panel_active(void) { return wpanel_on; }

void widgets_panel_click(int x, int y) {
    int h = wpanel_hit(x, y);
    if (h >= 0) { wpanel_sel = h; widget_toggle(h); }
    else if (h == -1) wpanel_close();
}

int widgets_panel_key(KeyCode k) {
    if (k == XKeysymToKeycode(dpy, XK_Escape) ||
        k == XKeysymToKeycode(dpy, XK_w) ||
        k == XKeysymToKeycode(dpy, XK_W)) { wpanel_close(); return 1; }
    if (k == XKeysymToKeycode(dpy, XK_Up) && wpanel_sel > 0) wpanel_sel--;
    if (k == XKeysymToKeycode(dpy, XK_Down) && wpanel_sel + 1 < nwidgets) wpanel_sel++;
    if (k == XKeysymToKeycode(dpy, XK_Return) ||
        k == XKeysymToKeycode(dpy, XK_space)) { widget_toggle(wpanel_sel); return 1; }
    draw_base();
    publish();
    return 1;
}

/* The eyes follow the pointer.  Returns 1 when they moved far enough to
   be worth a repaint; the wm owns the decision to actually redraw. */
int widgets_pointer(int x, int y) {
    if (eye_lx < 0) { eye_lx = x; eye_ly = y; return 0; }
    int dx = x - eye_lx, dy = y - eye_ly;
    if (dx * dx + dy * dy < 64) return 0;
    eye_lx = x;
    eye_ly = y;
    return 1;
}
