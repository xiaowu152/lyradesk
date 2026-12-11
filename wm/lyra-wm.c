/* SPDX-License-Identifier: MIT */
/* lyra-wm.c - the desk, as an X11 client.
 *
 * There is no new toolkit in here.  This links the same fb.c / font.c /
 * icons.c that draw the boot page and the login page, and points g_fb.buf
 * at an XImage instead of /dev/fb0.  Every pixel is still ours; X carries
 * them to the screen and hands back the events.
 *
 * What it does: reparents every top-level window into a Lyra frame with a
 * title bar, keeps a dock at the bottom of the root window, and launches
 * clients when a dock icon is clicked.
 *
 * Motion: X has no animation concept, so every animation here is either a
 * geometry tween on real windows (open, minimise, maximise) or a redraw of
 * the dock band at 60 Hz.  Nothing is composited, nothing is deferred - a
 * frame is a memcpy and one XPutImage of the strip that changed.
 */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <X11/extensions/shape.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <signal.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <math.h>

#include "../src/appgrid.h"
#include "wm.h"

#define TITLE_H  30
#define BORDER   1
#define RADIUS   14

/* The dock: five slots, always centred, never scrolled. */
#define DOCK_N     6
#define DOCK_ICON  40
#define DOCK_GAP   18
#define DOCK_PAD   28
#define DOCK_H     62
#define DOCK_MAG   0.62f    /* how much the icon under the cursor grows */
#define DOCK_SIGMA 78.0f    /* how far that growth reaches */

typedef struct {
    u32 *px;
    XImage *img;
    int w, h;
} Canvas;

typedef struct {
    Window frame, title, client;
    int x, y, w, h;
    int minimized;
    int maxed;
    int ox, oy, ow, oh;     /* geometry the green button goes back to */
    char name[128];
} Win;

/* Where a new window should appear from.  Set by a dock click, consumed by
   manage() when the client finally maps.  The stamp keeps a failed launch
   from hijacking some later window. */
typedef struct { int valid, x, y, w, h; long long stamp; } Origin;

long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

Display *dpy;
static int scr, depth;
int sw, sh;
Window root;
static GC gc;
Cursor cur;
static Canvas base, comp, bar;
/* The root's background pixmap.  It has to hold base *and* dock: every
   time a window moves off a piece of the desktop, X repaints that piece
   from here, and a pixmap without the dock makes the icons dissolve. */
static Pixmap rootpm;
static Win wins[64];
static int nwins;
static Window focused;
static Atom wm_delete, wm_protocols, wm_state;
static int dock_dx, dock_dw, dock_dh;
int dock_dy;
static int have_shape;

/* dock animation state: current scale, velocity, target, click pulse,
   and the launch hop that runs while a client is still starting up */
static float mag[DOCK_N], magv[DOCK_N], magt[DOCK_N], pulse[DOCK_N];
static int   hop_on[DOCK_N];
static long long hop_t0[DOCK_N];
static Origin g_from;
static int last_minute;
static int trace;

static const u32 dock_col[DOCK_N] = { 0x4a5568, 0x3a78dc, 0x3ab48c, 0x8c6edc,
                                      0xdc9646, 0x5a647d };
/* -1 is the launchpad: four little squares, drawn by hand */
static const int dock_glyph[DOCK_N] = { -1, ICON_GLOBE, ICON_TERM, ICON_FOLDER,
                                        ICON_WIFI, ICON_MIN };

/* ---------------------------------------------------------------- */
/* canvas: the framebuffer, redirected                             */
/* ---------------------------------------------------------------- */

static void canvas_alloc(Canvas *c, int w, int h) {
    c->w = w; c->h = h;
    c->px = calloc((size_t)w * h, 4);
    c->img = XCreateImage(dpy, DefaultVisual(dpy, scr), (unsigned)depth,
                          ZPixmap, 0, (char *)c->px, (unsigned)w, (unsigned)h,
                          32, 0);
}

static void canvas_begin(Canvas *c) {
    g_fb.buf = c->px;
    g_fb.w = c->w;
    g_fb.h = c->h;
    g_fb.pitch = c->w * 4;
    g_fb.bpp = 32;
    g_fb.rpos = 16; g_fb.gpos = 8; g_fb.bpos = 0;
    g_fb.ready = 1;
    fb_clip_reset();
}

/* ---------------------------------------------------------------- */
/* icons at arbitrary sizes                                         */
/* ---------------------------------------------------------------- */

/* The atlas ships four fixed sizes.  A dock that grows smoothly needs any
   size, so the 40 px master is sampled bilinearly instead. */
static void icon_draw_scaled(int id, int size, int cx, int cy, u32 color) {
    if (id < 0 || id >= ICON_COUNT || size < 2) return;
    const IconMask *m = &g_icons[id][0];
    int s = m->size;
    int x0 = cx - size / 2, y0 = cy - size / 2;
    float step = (float)s / (float)size;
    for (int j = 0; j < size; j++) {
        float fy = (j + 0.5f) * step - 0.5f;
        int jy = (int)floorf(fy), jy1 = jy + 1;
        float ty = fy - (float)jy;
        if (jy < 0) jy = 0;
        if (jy > s - 1) jy = s - 1;
        if (jy1 < 0) jy1 = 0;
        if (jy1 > s - 1) jy1 = s - 1;
        for (int i = 0; i < size; i++) {
            float fx = (i + 0.5f) * step - 0.5f;
            int ix = (int)floorf(fx), ix1 = ix + 1;
            float tx = fx - (float)ix;
            if (ix < 0) ix = 0;
            if (ix > s - 1) ix = s - 1;
            if (ix1 < 0) ix1 = 0;
            if (ix1 > s - 1) ix1 = s - 1;
            float a = m->px[jy * s + ix] * (1 - tx) * (1 - ty)
                    + m->px[jy * s + ix1] * tx * (1 - ty)
                    + m->px[jy1 * s + ix] * (1 - tx) * ty
                    + m->px[jy1 * s + ix1] * tx * ty;
            if (a < 2) continue;
            blend_px(x0 + i, y0 + j, color, (int)(a > 255 ? 255 : a));
        }
    }
}

/* the launchpad is an overlay owned by the wm: it draws on the same canvas
   as the wallpaper, so there is no second window to decorate */
static void draw_toast(void);
static int grid_on, grid_hover = -1, grid_sel, grid_page;
static int anim_on = 1;
static int toast_live;
static long long toast_t0;
static char toast[48];
static long long grid_t0;
static AppEntry apps[APP_MAX];
static int napps;

static int grid_offset(void) {
    if (!grid_on || !anim_on) return 0;
    long long dt = now_ms() - grid_t0;
    if (dt >= 220) return 0;
    float t = (float)dt / 220.0f;
    float e = 1.0f - powf(1.0f - t, 3.0f);
    return (int)(40.0f * (1.0f - e));
}

void draw_base(void) {
    canvas_begin(&base);

    vgrad(0, 0, sw, sh, C_BGC, C_BG2C);

    if (grid_on) {
        app_draw(napps, apps, grid_page, grid_hover, grid_sel, sw, sh,
                 grid_offset());
        draw_toast();
        return;
    }

    /* the mark is gone from the wallpaper: a wordmark is enough */
    draw_text(86, 78, "Lyra", C_TEXTC, &g_font_brand);
    draw_text(88, 146, "X11 会话 · 点图标启动 · F2 终端 · F3 恢复 · F1 退出", C_DIMC,
              &g_font_body);

    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    char clock[16];
    strftime(clock, sizeof clock, "%H:%M", tm);
    int tw = text_width(clock, &g_font_body);
    draw_text(sw - 34 - tw, 82, clock, C_DIMC, &g_font_body);

    char st[64];
    int nmin = 0;
    for (int i = 0; i < nwins; i++) nmin += wins[i].minimized;
    if (nmin)
        snprintf(st, sizeof st, "%d 个窗口 · %d 最小化", nwins, nmin);
    else
        snprintf(st, sizeof st, "%d 个窗口", nwins);
    int swd = text_width(st, &g_font_body);
    draw_text(sw - 34 - swd, 104, st, C_DIMC, &g_font_body);

    desk_draw();
    widgets_draw();
    widgets_panel_draw();
    draw_toast();
}

/* ---------------------------------------------------------------- */
/* dock                                                             */
/* ---------------------------------------------------------------- */

static void dock_geom(void) {
    dock_dw = DOCK_N * DOCK_ICON + (DOCK_N - 1) * DOCK_GAP + 2 * DOCK_PAD;
    dock_dh = DOCK_H;
    dock_dx = (sw - dock_dw) / 2;
    dock_dy = sh - 108;
}

/* Icon centres at rest - the magnification falloff is measured against
   these, not against the moving ones, or the layout would chase itself. */
static float dock_rest_center(int i) {
    float x0 = (float)(dock_dx + DOCK_PAD);
    return x0 + i * (DOCK_ICON + DOCK_GAP) + DOCK_ICON / 2.0f;
}

/* Sizes come first, positions follow from them.  That is what makes the
   neighbours slide aside instead of overlapping. */
/* A client takes a few hundred milliseconds to put its first window on
   the screen, and a dock that shows nothing for that long feels broken.
   The icon hops until the window arrives: the same answer macOS gives. */
static int dock_hop(int i) {
    if (!hop_on[i]) return 0;
    float t = (float)(now_ms() - hop_t0[i]) / 1000.0f;
    if (t > 2.2f) { hop_on[i] = 0; return 0; }
    return (int)(20.0f * fabsf(sinf(t * 9.0f)) * expf(-t * 1.1f));
}

static void dock_layout(int *xs, int *ys, int *ss) {
    float total = 0;
    for (int i = 0; i < DOCK_N; i++) total += DOCK_ICON * mag[i];
    total += DOCK_GAP * (DOCK_N - 1);

    float x = dock_dx + (dock_dw - total) / 2.0f;
    int by = dock_dy + dock_dh - 11;          /* icons sit on this line */
    for (int i = 0; i < DOCK_N; i++) {
        int s = (int)(DOCK_ICON * mag[i] + 0.5f);
        xs[i] = (int)(x + 0.5f);
        ys[i] = by - s - dock_hop(i);
        ss[i] = s;
        x += s + DOCK_GAP;
    }
}

static void draw_dock(void) {
    int xs[DOCK_N], ys[DOCK_N], ss[DOCK_N];
    dock_layout(xs, ys, ss);

    fill_round_alpha(dock_dx + 2, dock_dy + 8, dock_dw, dock_dh, 20, 0x000000, 80);
    fill_round(dock_dx, dock_dy, dock_dw, dock_dh, 20, 0x111625);
    fill_round_alpha(dock_dx, dock_dy, dock_dw, dock_dh, 20, 0xffffff, 7);
    stroke_round(dock_dx, dock_dy, dock_dw, dock_dh, 20, 0x262f46, 255);

    for (int i = 0; i < DOCK_N; i++) {
        int s = ss[i], x = xs[i], y = ys[i];
        int r = 12 * s / DOCK_ICON;
        if (r < 2) r = 2;

        /* the click ripple: a ring that leaves the icon and fades */
        if (pulse[i] > 0.02f) {
            int grow = (int)((1.0f - pulse[i]) * 16.0f);
            int a = (int)(150 * pulse[i]);
            stroke_round(x - grow, y - grow, s + 2 * grow, s + 2 * grow,
                         r + grow, 0xffffff, a);
        }

        fill_round_alpha(x + 1, y + 2, s, s, r, 0x000000, 90);
        fill_round(x, y, s, s, r, dock_col[i]);
        fill_round_alpha(x, y, s, s, r, 0xffffff, 16);
        if (dock_glyph[i] < 0) {
            int g = s * 12 / DOCK_ICON, gap = s * 4 / DOCK_ICON;
            int ox = x + (s - (2 * g + gap)) / 2;
            int oy = y + (s - (2 * g + gap)) / 2;
            for (int a = 0; a < 2; a++)
                for (int b = 0; b < 2; b++)
                    fill_round(ox + a * (g + gap), oy + b * (g + gap), g, g,
                               g / 4, 0xffffff);
        } else {
            icon_draw_scaled(dock_glyph[i], s * 28 / DOCK_ICON, x + s / 2,
                             y + s / 2, 0xffffff);
        }
    }
}

/* Only the strip above the dock is redrawn: the icons grow out of the bar,
   so the strip has to start well above it.  Everything below stays put. */
static void dock_flush(void) {
    if (grid_on) return;
    int y0 = dock_dy - 96;
    if (y0 < 0) y0 = 0;
    int hh = sh - y0;
    if (hh <= 0) return;

    memcpy(comp.px + (size_t)y0 * sw, base.px + (size_t)y0 * sw,
           (size_t)sw * hh * 4);
    canvas_begin(&comp);
    draw_dock();

    XPutImage(dpy, root, gc, comp.img, 0, y0, 0, y0, (unsigned)sw, (unsigned)hh);
    XPutImage(dpy, rootpm, gc, comp.img, 0, y0, 0, y0, (unsigned)sw, (unsigned)hh);
    XFlush(dpy);
}

void publish(void) {
    XPutImage(dpy, rootpm, gc, base.img, 0, 0, 0, 0, (unsigned)sw, (unsigned)sh);
    XClearWindow(dpy, root);
    dock_flush();
}

/* ---------------------------------------------------------------- */
/* dock motion                                                      */
/* ---------------------------------------------------------------- */

/* macOS reaches roughly one icon to each side; a gaussian of that width
   does the same thing without a special case per neighbour. */
static void dock_hover(int mx, int my) {
    int hot = my >= dock_dy - 40 && my <= sh &&
              mx >= dock_dx - 40 && mx <= dock_dx + dock_dw + 40;
    for (int i = 0; i < DOCK_N; i++) {
        if (!hot) { magt[i] = 1.0f; continue; }
        float d = (mx - dock_rest_center(i)) / DOCK_SIGMA;
        magt[i] = 1.0f + DOCK_MAG * expf(-d * d);
    }
}

static int anim_active(void) {
    if (toast_live && now_ms() - toast_t0 < 1600) return 1;
    if (grid_on && anim_on && now_ms() - grid_t0 < 230) return 1;
    for (int i = 0; i < DOCK_N; i++) {
        if (fabsf(mag[i] - magt[i]) > 0.002f) return 1;
        if (fabsf(magv[i]) > 0.002f) return 1;
        if (pulse[i] > 0.02f) return 1;
        if (hop_on[i]) return 1;
    }
    return 0;
}

/* A spring, not a lerp: the overshoot at the end is the whole reason the
   dock feels alive instead of merely animated.  The spring is stepped at a
   fixed 60 Hz regardless of how fast the machine actually draws - on a
   slow one the frames get skipped, not stretched. */
static void anim_step(long long dt_ms) {
    if (!anim_active()) return;
    if (toast_live && now_ms() - toast_t0 >= 1600) {
        toast_live = 0;
        draw_base();
        publish();
    }
    if (!anim_on) {
        for (int i = 0; i < DOCK_N; i++) { mag[i] = magt[i]; magv[i] = 0; pulse[i] = 0; hop_on[i] = 0; }
        return;
    }
    if (grid_on && now_ms() - grid_t0 < 230) {
        draw_base();
        publish();
        return;
    }
    int steps = (int)(dt_ms / 16);
    if (steps < 1) steps = 1;
    if (steps > 6) steps = 6;
    for (int k = 0; k < steps; k++) {
        for (int i = 0; i < DOCK_N; i++) {
            magv[i] += (magt[i] - mag[i]) * 0.30f;
            magv[i] *= 0.58f;
            mag[i] += magv[i];
            if (mag[i] < 1.0f) { mag[i] = 1.0f; if (magv[i] < 0) magv[i] = 0; }
            if (mag[i] > 2.0f) { mag[i] = 2.0f; if (magv[i] > 0) magv[i] = 0; }
            pulse[i] *= 0.88f;
        }
    }
    dock_flush();
}

/* ---------------------------------------------------------------- */
/* windows                                                          */
/* ---------------------------------------------------------------- */

/* The three lights go grey when the window is not focused - the same
   thing every desktop does, and the only honest way to say "typing will
   not land here". */
static u32 lit(u32 c, int active) {
    return active ? c : 0x3a4460u;
}

static void draw_title(Win *w, int active) {
    canvas_begin(&bar);
    fill_rect(0, 0, w->w, TITLE_H, C_TITLE);
    fill_rect(0, TITLE_H - 1, w->w, 1, C_LINEC);

    if (active) fill_rect(0, 0, w->w, 2, C_ACC);

    int cy = TITLE_H / 2;
    fill_circle(14, cy, 5, lit(0xff5f57, active));
    fill_circle(28, cy, 5, lit(0xfebc2e, active));
    fill_circle(42, cy, 5, lit(0x28c840, active));
    if (active) {
        blend_px(13, cy - 2, 0xffffff, 80);
        blend_px(27, cy - 2, 0xffffff, 80);
        blend_px(41, cy - 2, 0xffffff, 80);
    }

    int room = w->w - 70;
    /* body, not small: window titles carry Chinese, and the 11px atlas
       only has Latin in it */
    draw_text_clip(56, (TITLE_H - g_font_body.h) / 2 - 1, w->name,
                   C_TEXTC, &g_font_body, 56, room > 20 ? room : 20);

    XPutImage(dpy, w->title, gc, bar.img, 0, 0, 0, 0,
              (unsigned)w->w, TITLE_H);
}

static Win *find(Window c) {
    for (int i = 0; i < nwins; i++)
        if (wins[i].client == c || wins[i].frame == c || wins[i].title == c)
            return &wins[i];
    return NULL;
}

static void set_name(Win *w) {
    char *n = NULL;
    if (XFetchName(dpy, w->client, &n) && n) {
        snprintf(w->name, sizeof w->name, "%s", n);
        XFree(n);
    } else {
        snprintf(w->name, sizeof w->name, "window");
    }
}

static void focus(Win *w) {
    if (!w) {
        focused = 0;
        XSetInputFocus(dpy, root, RevertToPointerRoot, CurrentTime);
        for (int i = 0; i < nwins; i++) draw_title(&wins[i], 0);
        return;
    }
    if (focused == w->client) return;
    focused = w->client;
    XSetInputFocus(dpy, w->client, RevertToPointerRoot, CurrentTime);
    for (int i = 0; i < nwins; i++)
        draw_title(&wins[i], wins[i].client == focused);
}

static void close_win(Win *w) {
    Atom *proto = NULL;
    int n = 0;
    if (XGetWMProtocols(dpy, w->client, &proto, &n) && proto) {
        for (int i = 0; i < n; i++) {
            if (proto[i] == wm_delete) {
                XEvent ev = {0};
                ev.xclient.type = ClientMessage;
                ev.xclient.window = w->client;
                ev.xclient.message_type = wm_protocols;
                ev.xclient.format = 32;
                ev.xclient.data.l[0] = (long)wm_delete;
                ev.xclient.data.l[1] = CurrentTime;
                XSendEvent(dpy, w->client, False, NoEventMask, &ev);
                XFree(proto);
                return;
            }
        }
        XFree(proto);
    }
    XKillClient(dpy, w->client);
}

/* X top-level windows are rectangles; that is the protocol, not a
   choice.  A 1-bit shape mask is the way out: the corners outside the
   arc are simply never drawn, so the wallpaper shows through and the
   window has the same 14 px corners as the dock. */
static void shape_rect(Window win, int W, int H) {
    if (!have_shape) return;
    if (W < 8 || H < 8) {
        XShapeCombineMask(dpy, win, ShapeBounding, 0, 0, None, ShapeSet);
        return;
    }
    int r = RADIUS;
    if (2 * r > W) r = W / 2;
    if (2 * r > H) r = H / 2;

    Pixmap mask = XCreatePixmap(dpy, win, (unsigned)W, (unsigned)H, 1);
    GC mg = XCreateGC(dpy, mask, 0, NULL);
    XSetForeground(dpy, mg, 0);
    XFillRectangle(dpy, mask, mg, 0, 0, (unsigned)W, (unsigned)H);
    XSetForeground(dpy, mg, 1);
    XFillRectangle(dpy, mask, mg, r, 0, (unsigned)(W - 2 * r), (unsigned)H);
    XFillRectangle(dpy, mask, mg, 0, r, (unsigned)W, (unsigned)(H - 2 * r));
    XFillArc(dpy, mask, mg, 0, 0, (unsigned)(2 * r), (unsigned)(2 * r), 90 * 64, 90 * 64);
    XFillArc(dpy, mask, mg, W - 2 * r, 0, (unsigned)(2 * r), (unsigned)(2 * r), 0, 90 * 64);
    XFillArc(dpy, mask, mg, W - 2 * r, H - 2 * r, (unsigned)(2 * r), (unsigned)(2 * r), 270 * 64, 90 * 64);
    XFillArc(dpy, mask, mg, 0, H - 2 * r, (unsigned)(2 * r), (unsigned)(2 * r), 180 * 64, 90 * 64);

    XShapeCombineMask(dpy, win, ShapeBounding, 0, 0, mask, ShapeSet);
    XFreePixmap(dpy, mask);
    XFreeGC(dpy, mg);
}

static void apply_shape(Win *w) {
    shape_rect(w->frame, w->w + 2 * BORDER, w->h + TITLE_H + 2 * BORDER);
}

static void place(Win *w, int x, int y) {
    w->x = x; w->y = y;
    XMoveWindow(dpy, w->frame, x, y);
}

static void resize(Win *w, int cw, int ch) {
    if (cw < 1) cw = 1;
    if (ch < 1) ch = 1;
    w->w = cw; w->h = ch;
    XMoveResizeWindow(dpy, w->frame, w->x, w->y,
                      (unsigned)(cw + 2 * BORDER), (unsigned)(ch + TITLE_H + 2 * BORDER));
    XMoveResizeWindow(dpy, w->title, BORDER, BORDER, (unsigned)cw, TITLE_H);
    XMoveResizeWindow(dpy, w->client, BORDER, BORDER + TITLE_H, (unsigned)cw, (unsigned)ch);
    apply_shape(w);
    draw_title(w, w->client == focused);
}

/* ---------------------------------------------------------------- */
/* geometry animation                                               */
/* ---------------------------------------------------------------- */

/* One frame of a tween: move the frame, let the title follow, and crop the
   client by the frame's new bounds.  The client is only resized when the
   caller asks for it - an xterm that is resized 20 times in 240 ms spends
   the whole animation redrawing its grid. */
static void frame_geom(Win *w, int fx, int fy, int fw, int fh, int move_client) {
    if (fw < 6) fw = 6;
    if (fh < 6) fh = 6;
    XMoveResizeWindow(dpy, w->frame, fx, fy, (unsigned)fw, (unsigned)fh);

    int tw = fw - 2 * BORDER;
    int th = fh - 2 * BORDER;
    if (tw < 4) tw = 4;
    if (th < 4) th = 4;
    if (th > TITLE_H) th = TITLE_H;
    XMoveResizeWindow(dpy, w->title, BORDER, BORDER, (unsigned)tw, (unsigned)th);

    if (move_client) {
        int cw = fw - 2 * BORDER, ch = fh - TITLE_H - 2 * BORDER;
        if (cw < 1) cw = 1;
        if (ch < 1) ch = 1;
        XMoveResizeWindow(dpy, w->client, BORDER, BORDER + TITLE_H,
                          (unsigned)cw, (unsigned)ch);
    }
    shape_rect(w->frame, fw, fh);

    /* A growing window exposes fresh pixels in its title bar; without this
       the bar looks empty until the tween ends. */
    int keep = w->w;
    w->w = fw - 2 * BORDER;
    if (w->w < 1) w->w = 1;
    draw_title(w, w->client == focused);
    w->w = keep;
}

/* A tween is measured in milliseconds, not frames.  A machine slow enough
   to miss half the frames should still see the window arrive on time; it
   just arrives in fewer steps. */
static void tween_rect(Win *w, int ax, int ay, int aw, int ah,
                       int tx, int ty, int tw, int th, int ms, int move_client) {
    long long t0 = now_ms();
    for (;;) {
        long long el = now_ms() - t0;
        float t = el >= ms ? 1.0f : (float)el / (float)ms;
        float e = t * t * (3.0f - 2.0f * t);      /* smoothstep */
        int fx = ax + (int)((tx - ax) * e);
        int fy = ay + (int)((ty - ay) * e);
        int fw = aw + (int)((tw - aw) * e);
        int fh = ah + (int)((th - ah) * e);
        frame_geom(w, fx, fy, fw, fh, move_client);
        XFlush(dpy);
        if (el >= ms) break;
        usleep(8000);
    }
    w->x = tx; w->y = ty;
    w->w = tw - 2 * BORDER;
    w->h = th - TITLE_H - 2 * BORDER;
    resize(w, w->w, w->h);
}

static void tween(Win *w, int tx, int ty, int tw, int th, int ms, int move_client) {
    if (!anim_on) { frame_geom(w, tx, ty, tw, th, move_client); return; }
    tween_rect(w, w->x, w->y,
               w->w + 2 * BORDER, w->h + TITLE_H + 2 * BORDER,
               tx, ty, tw, th, ms, move_client);
}

static void raise_win(Win *w);

/* After a window leaves, someone has to hold the keyboard.  The
   topmost window still on screen is the one a person would click. */
static void focus_top(void) {
    Window r, p, *kids = NULL;
    unsigned n = 0;
    if (XQueryTree(dpy, root, &r, &p, &kids, &n)) {
        for (int i = (int)n - 1; i >= 0; i--) {
            Win *w = find(kids[i]);
            if (w && !w->minimized) { XFree(kids); focus(w); return; }
        }
        XFree(kids);
    }
    focused = 0;
    for (int i = 0; i < nwins; i++) draw_title(&wins[i], 0);
}

/* Yellow: the window leaves the screen but stays in wins[], so the dock
   and F3 can bring it back.  Hiding is a state of the frame, not the
   death of the client.  It leaves by collapsing into the dock, which is
   where a person would look for it. */
static void minimize(Win *w) {
    if (w->minimized) return;
    int gx = w->x, gy = w->y, gw = w->w, gh = w->h;
    int tx = dock_dx + dock_dw / 2 - 12;
    int ty = dock_dy + dock_dh / 2 - 12;

    tween(w, tx, ty, 24 - 2 * BORDER, 24 - TITLE_H - 2 * BORDER, 160, 0);
    /* put the frame back where it belongs before hiding it, so the yellow
       button is a trip, not a move */
    w->x = gx; w->y = gy; w->w = gw; w->h = gh;
    frame_geom(w, gx, gy, gw + 2 * BORDER, gh + TITLE_H + 2 * BORDER, 1);
    XUnmapWindow(dpy, w->frame);

    w->maxed = 0;
    w->minimized = 1;
    if (focused == w->client) {
        focused = 0;
        focus_top();
    }
    draw_base();
    publish();
}

static void restore(Win *w) {
    if (!w->minimized) return;
    w->minimized = 0;
    int tx = dock_dx + dock_dw / 2 - 12;
    int ty = dock_dy + dock_dh / 2 - 12;

    frame_geom(w, tx, ty, 24, 24, 0);
    XMapWindow(dpy, w->frame);
    XRaiseWindow(dpy, w->frame);
    XSync(dpy, False);
    focus(w);
    tween_rect(w, tx, ty, 24, 24,
               w->x, w->y, w->w + 2 * BORDER, w->h + TITLE_H + 2 * BORDER, 200, 0);

    draw_base();
    publish();
}

static void restore_last(void) {
    for (int i = nwins - 1; i >= 0; i--)
        if (wins[i].minimized) { restore(&wins[i]); return; }
}

/* Green: fill everything above the dock.  The dock stays visible, or the
   window would have no way back to the other applications. */
static void maximize(Win *w) {
    int nx = 6, ny = 6;
    int nw = sw - 12;
    /* stop short of the dock, or the green button would hide the very
       thing it is meant to leave in reach */
    int nh = dock_dy - 10 - ny - TITLE_H - 2 * BORDER;
    if (!w->maxed) {
        w->ox = w->x; w->oy = w->y; w->ow = w->w; w->oh = w->h;
        w->maxed = 1;
        tween(w, nx, ny, nw + 2 * BORDER, nh + TITLE_H + 2 * BORDER, 220, 0);
    } else {
        w->maxed = 0;
        tween(w, w->ox, w->oy, w->ow + 2 * BORDER, w->oh + TITLE_H + 2 * BORDER, 220, 0);
    }
    draw_title(w, w->client == focused);
}


/* Two identical xterms land on top of each other; a desktop should not
   hide a window the moment it opens.  Nudge until the corner is free. */
static void avoid_stack(int *x, int *y) {
    for (int pass = 0; pass < 12; pass++) {
        int clash = 0;
        for (int i = 0; i < nwins; i++) {
            int dx = wins[i].x - *x, dy = wins[i].y - *y;
            if (dx > -40 && dx < 40 && dy > -40 && dy < 40) { clash = 1; break; }
        }
        if (!clash) return;
        *x += 42;
        *y += 34;
    }
}

static Win *manage(Window c, int x, int y, int w, int h) {
    if (nwins >= (int)(sizeof wins / sizeof wins[0])) return NULL;

    Win *n = &wins[nwins++];
    memset(n, 0, sizeof *n);
    n->client = c;
    n->x = x; n->y = y; n->w = w; n->h = h;

    /* A window that came from a dock click is born the size of its icon
       and grows.  The frame is created small from the start, so there is
       never a frame at full size to flash. */
    int ox = x, oy = y, ow = w + 2 * BORDER, oh = h + TITLE_H + 2 * BORDER;
    int opening = g_from.valid && (now_ms() - g_from.stamp) < 8000;
    if (opening) {
        ox = g_from.x; oy = g_from.y;
        ow = g_from.w; oh = g_from.h;
    }
    g_from.valid = 0;

    n->frame = XCreateSimpleWindow(dpy, root, ox, oy,
                                   (unsigned)ow, (unsigned)oh,
                                   0, C_LINEC, C_LINEC);
    n->title = XCreateSimpleWindow(dpy, n->frame, BORDER, BORDER,
                                   (unsigned)(ow - 2 * BORDER), TITLE_H,
                                   0, 0, C_TITLE);

    XSelectInput(dpy, n->title,
                 ButtonPressMask | ButtonReleaseMask | ExposureMask);
    XSelectInput(dpy, n->frame, SubstructureNotifyMask | ExposureMask);
    XSelectInput(dpy, c, PropertyChangeMask | StructureNotifyMask);

    set_name(n);
    XAddToSaveSet(dpy, c);
    XReparentWindow(dpy, c, n->frame, BORDER, BORDER + TITLE_H);
    shape_rect(n->frame, ow, oh);

    XMapWindow(dpy, n->title);
    XMapWindow(dpy, n->frame);
    /* While it grows, the frame is a card and nothing else.  A client that
       is already drawing would be cropped to a keyhole and look like
       shredded text; the content arrives when the window has its size. */
    if (!opening) XMapWindow(dpy, c);

    for (int i = 0; i < DOCK_N; i++) hop_on[i] = 0;

    if (trace) fprintf(stderr, "[wm] map %dx%d at %d,%d\n", w, h, x, y);

    if (opening) {
        tween_rect(n, ox, oy, ow, oh,
                   x, y, w + 2 * BORDER, h + TITLE_H + 2 * BORDER, 260, 0);
        XMapWindow(dpy, c);
    } else {
        resize(n, w, h);
    }

    /* XMapWindow is a request: focusing before the server has made the
       window viewable fails with BadMatch, and the new window then never
       sees a key.  Sync first, then hand it the keyboard. */
    XSync(dpy, False);
    XSetInputFocus(dpy, c, RevertToPointerRoot, CurrentTime);
    focused = c;

    /* the window that was focused a moment ago has to lose its colours */
    for (int i = 0; i < nwins; i++)
        draw_title(&wins[i], wins[i].client == focused);
    draw_base();
    publish();
    if (trace) fprintf(stderr, "[wm] open %dx%d at %d,%d\n", w, h, x, y);
    return n;
}

static void unmanage(Win *w) {
    int i = (int)(w - wins);
    Window c = w->client;
    if (w->frame) XDestroyWindow(dpy, w->frame);
    if (i < nwins - 1) memmove(&wins[i], &wins[i + 1], (size_t)(nwins - i - 1) * sizeof(Win));
    nwins--;
    if (focused == c) focused = 0;
    draw_base();
    publish();
}

static void raise_win(Win *w) {
    XRaiseWindow(dpy, w->frame);
    focus(w);
}

/* ---------------------------------------------------------------- */
/* launching                                                        */
/* ---------------------------------------------------------------- */

void spawn(char *const argv[]) {
    pid_t p = fork();
    if (p == 0) {
        setsid();
        /* a forked child inherits init's environment, which has never
           needed TERM; xterm's own child does */
        setenv("TERM", "xterm", 1);
        setenv("DISPLAY", ":0", 1);
        execv(argv[0], argv);
        _exit(127);
    }
}

static void grid_open(void) {
    XSetInputFocus(dpy, root, RevertToPointerRoot, CurrentTime);
    int n = app_scan(apps, APP_MAX);
    int keep = 0;
    for (int i = 0; i < n; i++)
        if (apps[i].type != APP_CLI) apps[keep++] = apps[i];
    napps = keep;
    grid_on = 1;
    grid_t0 = now_ms();
    grid_hover = -1;
    grid_sel = 0;
    grid_page = 0;
    draw_base();
    publish();
}

static void grid_close(void) {
    if (!grid_on) return;
    grid_on = 0;
    grid_hover = -1;
    draw_base();
    publish();
}

static void grid_launch(int i) {
    if (i < 0 || i >= napps) return;
    if (apps[i].type == APP_GUI) {
        char *av[] = { apps[i].exec, NULL };
        spawn(av);
    } else if (apps[i].type == APP_TUI) {
        char *av[] = { "/usr/bin/lyra-term", apps[i].exec, NULL };
        spawn(av);
        return;              /* the grid stays behind: closing the term
                                lands you back on the same page */
    }
    grid_close();
}

static void dock_click(int x, int y) {
    int xs[DOCK_N], ys[DOCK_N], ss[DOCK_N];
    dock_layout(xs, ys, ss);

    int hit = -1;
    for (int i = 0; i < DOCK_N; i++)
        if (x >= xs[i] - 2 && x < xs[i] + ss[i] + 2 &&
            y >= ys[i] - 2 && y < ys[i] + ss[i] + 2) { hit = i; break; }
    if (hit < 0) {
        if (x < dock_dx || x >= dock_dx + dock_dw) return;
        if (y < dock_dy || y >= dock_dy + dock_dh) return;
        int i = (x - dock_dx - DOCK_PAD) / (DOCK_ICON + DOCK_GAP);
        if (i < 0) i = 0;
        if (i >= DOCK_N) i = DOCK_N - 1;
        hit = i;
    }

    pulse[hit] = 1.0f;
    hop_on[hit] = 1;
    hop_t0[hit] = now_ms();
    g_from = (Origin){ 1, xs[hit], ys[hit], ss[hit], ss[hit], now_ms() };

    static char *term[] = { "/usr/bin/xterm", "-geometry", "84x24+140+120",
                            "-bg", "#0b1220", "-fg", "#e8edf7", "-fn", "fixed", NULL };
    static char *store[] = { "/usr/bin/lyra-store", NULL };
    static char *fm[]   = { "/usr/bin/lyra-fm", NULL };

    switch (hit) {
    case 0: grid_open(); g_from.valid = 0; break;
    case 1: spawn(store); break;
    case 2: spawn(term); break;
    case 3: spawn(fm);   break;
    case 5: restore_last(); g_from.valid = 0; break;  /* last slot is the way back */
    default: g_from.valid = 0; break;
    }
}

/* ---------------------------------------------------------------- */
/* events                                                           */
/* ---------------------------------------------------------------- */

static int on_xerror(Display *d, XErrorEvent *e) {
    (void)d;
    if (e->error_code != BadWindow && e->error_code != BadMatch)
        fprintf(stderr, "lyra-wm: X error %d\n", e->error_code);
    return 0;
}

static volatile sig_atomic_t child_pending;

static void child_signal(int sig) {
    (void)sig;
    child_pending = 1;
}

static void toggle_anim(void) {
    anim_on = !anim_on;
    int f = open("/etc/lyra/anim", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (f >= 0) {
        char b[4]; int n = snprintf(b, sizeof b, "%d\n", anim_on);
        (void)!write(f, b, n);
        close(f);
    }
    snprintf(toast, sizeof toast, "动画：%s", anim_on ? "开" : "关");
    toast_live = 1;
    toast_t0 = now_ms();
    draw_base();
    publish();
}

static void draw_toast(void) {
    if (!toast_live) return;
    int tw = text_width(toast, &g_font_body);
    int bx = (sw - tw) / 2, by = sh - 150;
    fill_round_alpha(bx - 18, by - 10, tw + 36, 36, 12, 0x111625, 220);
    draw_text(bx, by, toast, C_TEXTC, &g_font_body);
}

static void handle(XEvent *ev) {
    switch (ev->type) {

    case MapRequest: {
        XWindowAttributes wa;
        if (!XGetWindowAttributes(dpy, ev->xmaprequest.window, &wa)) break;
        if (wa.override_redirect) {
            XMapWindow(dpy, ev->xmaprequest.window);
            break;
        }
        Win *w = find(ev->xmaprequest.window);        if (w) {
            if (w->minimized) { restore(w); break; }
            XMapWindow(dpy, w->frame);
            raise_win(w);
            break;
        }
        int x = wa.x, y = wa.y;
        if (x <= 0 || y <= 0) {
            x = 120 + nwins * 28;
            y = 110 + nwins * 28;
        }
        avoid_stack(&x, &y);
        manage(ev->xmaprequest.window, x, y,
               wa.width > 0 ? wa.width : 640,
               wa.height > 0 ? wa.height : 400);
        break;
    }

    case ConfigureRequest: {
        XConfigureRequestEvent *e = &ev->xconfigurerequest;
        Win *w = find(e->window);
        if (!w) {
            XWindowChanges ch = { .x = e->x, .y = e->y, .width = e->width,
                                  .height = e->height, .border_width = e->border_width,
                                  .sibling = e->above, .stack_mode = e->detail };
            XConfigureWindow(dpy, e->window, (unsigned)e->value_mask, &ch);
            break;
        }
        XWindowChanges ch = {0};
        unsigned mask = 0;
        if (e->value_mask & CWWidth)  { ch.width = e->width; mask |= CWWidth; }
        if (e->value_mask & CWHeight) { ch.height = e->height; mask |= CWHeight; }
        if (mask) resize(w, ch.width ? ch.width : w->w, ch.height ? ch.height : w->h);
        break;
    }

    case DestroyNotify:
        if (nwins) { Win *w = find(ev->xdestroywindow.window); if (w) unmanage(w); }
        break;

    case UnmapNotify:
        /* an iconified or withdrawn client: keep the frame, just hide it */
        break;

    case PropertyNotify:
        if (ev->xproperty.atom == XA_WM_NAME) {
            Win *w = find(ev->xproperty.window);
            if (w) { set_name(w); draw_title(w, w->client == focused); }
        }
        break;

    case Expose:
        if (ev->xexpose.count == 0) {
            Win *w = NULL;
            for (int i = 0; i < nwins; i++)
                if (wins[i].title == ev->xexpose.window) w = &wins[i];
            if (w) draw_title(w, w->client == focused);
        }
        break;

    case MotionNotify:
        if (grid_on && ev->xmotion.window == root) {
            int h = app_hit(napps, grid_page, ev->xmotion.x,
                            ev->xmotion.y - grid_offset(), sw, sh);
            if (h != grid_hover) {
                grid_hover = h;
                draw_base();
                publish();
            }
            break;
        }
        if (ev->xmotion.window == root)
            dock_hover(ev->xmotion.x, ev->xmotion.y);
        break;

    case LeaveNotify:
        if (ev->xcrossing.window == root && ev->xcrossing.mode == NotifyNormal)
            dock_hover(-10000, -10000);
        break;

    case ButtonPress: {
        if (grid_on && ev->xbutton.window == root) {
            int h = app_hit(napps, grid_page, ev->xbutton.x,
                            ev->xbutton.y - grid_offset(), sw, sh);
            if (h >= 0) { grid_sel = h; grid_launch(h); }
            else grid_close();
            break;
        }
        if (widgets_panel_active() && ev->xbutton.window == root) {
            widgets_panel_click(ev->xbutton.x, ev->xbutton.y);
            break;
        }
        if (ev->xbutton.window == root) {
            focus(NULL);
            if (ev->xbutton.button == Button3) { widgets_panel_open(); break; }
            int wi = widget_hit(ev->xbutton.x, ev->xbutton.y);
            if (wi >= 0) {
                widget_drag(wi, ev->xbutton.x_root, ev->xbutton.y_root);
                break;
            }
            int di = desk_hit(ev->xbutton.x, ev->xbutton.y);
            if (di >= 0) {
                long long t = now_ms();
                if (di == desk_click_i && t - desk_click_t < 450) {
                    desk_click_i = -1;
                    desk_sel = di;
                    desk_open(di);
                } else {
                    desk_click_i = di;
                    desk_click_t = t;
                    desk_sel = di;
                }
                draw_base();
                publish();
                break;
            }
            int was = desk_sel;
            desk_sel = -1;
            desk_click_i = -1;
            if (was >= 0) { draw_base(); publish(); }
            dock_click(ev->xbutton.x, ev->xbutton.y);
            break;
        }
        Win *w = find(ev->xbutton.window);
        if (!w) break;
        raise_win(w);
        if (ev->xbutton.window != w->title) break;

        /* left to right: close, minimize, maximize */
        int bx = ev->xbutton.x;
        if (bx < 21)      { close_win(w); break; }
        else if (bx < 35) { minimize(w);  break; }
        else if (bx < 49) { maximize(w);  break; }

        /* drag */
        XGrabPointer(dpy, w->title, False,
                     PointerMotionMask | ButtonReleaseMask,
                     GrabModeAsync, GrabModeAsync, None, cur, CurrentTime);
        int ox = ev->xbutton.x_root - w->x;
        int oy = ev->xbutton.y_root - w->y;
        for (;;) {
            XEvent m;
            XMaskEvent(dpy, PointerMotionMask | ButtonReleaseMask, &m);
            if (m.type == MotionNotify) {
                place(w, m.xmotion.x_root - ox, m.xmotion.y_root - oy);
            } else if (m.type == ButtonRelease) {
                break;
            }
        }
        XUngrabPointer(dpy, CurrentTime);
        break;
    }

    case KeyPress: {
        KeyCode k = ev->xkey.keycode;
        if (k == XKeysymToKeycode(dpy, XK_F5)) { toggle_anim(); break; }
        if (widgets_panel_active() && widgets_panel_key(k)) break;
        if (grid_on) {
            if (k == XKeysymToKeycode(dpy, XK_Escape) ||
                k == XKeysymToKeycode(dpy, XK_a) ||
                k == XKeysymToKeycode(dpy, XK_A)) { grid_close(); break; }
            if (k == XKeysymToKeycode(dpy, XK_Left)  && grid_sel > 0) grid_sel--;
            if (k == XKeysymToKeycode(dpy, XK_Right) && grid_sel + 1 < napps) grid_sel++;
            if (k == XKeysymToKeycode(dpy, XK_Up)    && grid_sel >= 4) grid_sel -= 4;
            if (k == XKeysymToKeycode(dpy, XK_Down)  && grid_sel + 4 < napps) grid_sel += 4;
            if (k == XKeysymToKeycode(dpy, XK_Prior) && grid_page > 0) {
                grid_page--; grid_sel = grid_page * 12;
            }
            if (k == XKeysymToKeycode(dpy, XK_Next) && (grid_page + 1) * 12 < napps) {
                grid_page++; grid_sel = grid_page * 12;
            }
            if (k == XKeysymToKeycode(dpy, XK_Return)) { grid_launch(grid_sel); break; }
            if (grid_sel >= napps) grid_sel = napps ? napps - 1 : 0;
            grid_page = grid_sel / 12;
            draw_base();
            publish();
            break;
        }
        if ((k == XKeysymToKeycode(dpy, XK_a) || k == XKeysymToKeycode(dpy, XK_A)) &&
            !focused) {
            grid_open();
            break;
        }
        if ((k == XKeysymToKeycode(dpy, XK_w) || k == XKeysymToKeycode(dpy, XK_W)) &&
            !focused) {
            widgets_panel_open();
            break;
        }
        if (k == XKeysymToKeycode(dpy, XK_F2)) {
            /* the keyboard path takes the same road as the click: the
               terminal grows out of the terminal icon */
            int xs[DOCK_N], ys[DOCK_N], ss[DOCK_N];
            dock_layout(xs, ys, ss);
            pulse[2] = 1.0f;
            hop_on[2] = 1;
            hop_t0[2] = now_ms();
            g_from = (Origin){ 2, xs[2], ys[2], ss[2], ss[2], now_ms() };
            static char *term[] = { "/usr/bin/xterm", "-geometry", "84x24+140+120",
                                    "-bg", "#0b1220", "-fg", "#e8edf7", "-fn", "fixed", NULL };
            spawn(term);
        } else if (k == XKeysymToKeycode(dpy, XK_F3)) {
            restore_last();
        } else if (k == XKeysymToKeycode(dpy, XK_F1)) {
            XCloseDisplay(dpy);
            exit(0);
        } else if (k == XKeysymToKeycode(dpy, XK_F4)) {
            /* The installer is an X client now.  It only makes sense when
               the disc is in the drive: an installed system that pressed
               F4 should be told that, not dropped into a wizard that cannot
               find /media/boot/vmlinuz. */
            int have_inst = access("/usr/bin/lyra-install", X_OK) == 0;
            int have_cd = access("/media/boot/vmlinuz", F_OK) == 0;
            if (have_inst && have_cd) {
                static char *inst[] = { "/usr/bin/lyra-install", NULL };
                spawn(inst);
            } else if (!have_inst) {
                int f = open("/tmp/wm.install", O_WRONLY | O_CREAT | O_TRUNC, 0644);
                if (f >= 0) close(f);
                XCloseDisplay(dpy);
                exit(0);
            } else {
                snprintf(toast, sizeof toast, "没有安装光盘");
                toast_live = 1;
                toast_t0 = now_ms();
                draw_base();
                publish();
            }
        }
        break;
    }

    case ButtonRelease:
        break;

    default:
        break;
    }
}

/* ---------------------------------------------------------------- */
/* main                                                             */
/* ---------------------------------------------------------------- */

int main(void) {
    dpy = XOpenDisplay(NULL);
    if (!dpy) {
        fprintf(stderr, "lyra-wm: cannot open display\n");
        return 1;
    }
    scr = DefaultScreen(dpy);
    root = RootWindow(dpy, scr);
    sw = DisplayWidth(dpy, scr);
    sh = DisplayHeight(dpy, scr);
    depth = DefaultDepth(dpy, scr);
    XSetErrorHandler(on_xerror);

    int shape_ev, shape_err;
    have_shape = XShapeQueryExtension(dpy, &shape_ev, &shape_err);

    wm_protocols = XInternAtom(dpy, "WM_PROTOCOLS", False);
    wm_delete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
    wm_state = XInternAtom(dpy, "WM_STATE", False);

    XSelectInput(dpy, root,
                 SubstructureRedirectMask | SubstructureNotifyMask |
                 ButtonPressMask | StructureNotifyMask | KeyPressMask |
                 PointerMotionMask | EnterWindowMask | LeaveWindowMask);

    gc = XCreateGC(dpy, root, 0, NULL);

    /* F2 is the launcher hotkey: the dock is a rectangle, and so is this.
       F3 is the way back from the yellow button. */
    XGrabKey(dpy, XKeysymToKeycode(dpy, XK_F2), AnyModifier, root,
             True, GrabModeAsync, GrabModeAsync);
    XGrabKey(dpy, XKeysymToKeycode(dpy, XK_F3), AnyModifier, root,
             True, GrabModeAsync, GrabModeAsync);
    /* F1 hands the screen back to init, which puts the framebuffer
       desktop up again.  A session has to have a way out. */
    XGrabKey(dpy, XKeysymToKeycode(dpy, XK_F1), AnyModifier, root,
             True, GrabModeAsync, GrabModeAsync);
    /* F4 opens the installer as another window.  If this branch has no
       lyra-install, F4 still ends the session and asks init for the
       framebuffer one; a live disc without an install button may as well
       not have one. */
    XGrabKey(dpy, XKeysymToKeycode(dpy, XK_F4), AnyModifier, root,
             True, GrabModeAsync, GrabModeAsync);
    cur = XCreateFontCursor(dpy, XC_left_ptr);
    XDefineCursor(dpy, root, cur);

    trace = getenv("LYRA_WM_TRACE") != NULL;
    /* Reap children in the loop instead of SIG_IGN: an ignored SIGCHLD is
       inherited across exec, and it makes system()/popen() in every child
       (the installer's cpio, the store's lyrapkg) return -1 even though
       the command ran. */
    signal(SIGCHLD, child_signal);

    canvas_alloc(&base, sw, sh);
    canvas_alloc(&comp, sw, sh);
    canvas_alloc(&bar, sw, TITLE_H);
    rootpm = XCreatePixmap(dpy, root, (unsigned)sw, (unsigned)sh, (unsigned)depth);
    XSetWindowBackgroundPixmap(dpy, root, rootpm);

    dock_geom();
    widgets_load();
    for (int i = 0; i < DOCK_N; i++) { mag[i] = 1.0f; magt[i] = 1.0f; }
    last_minute = (int)(time(NULL) / 60);

    /* adopt anything that was already mapped */
    Window r, parent, *kids = NULL;
    unsigned nkids = 0;
    if (XQueryTree(dpy, root, &r, &parent, &kids, &nkids)) {
        for (unsigned i = 0; i < nkids; i++) {
            XWindowAttributes wa;
            if (!XGetWindowAttributes(dpy, kids[i], &wa)) continue;
            if (wa.override_redirect || wa.map_state != IsViewable) continue;
            g_from.valid = 0;
            manage(kids[i], wa.x, wa.y, wa.width, wa.height);
        }
        if (kids) XFree(kids);
    }

    {
        FILE *af = fopen("/etc/lyra/anim", "r");
        if (af) { int v = 1; if (fscanf(af, "%d", &v) == 1) anim_on = v; fclose(af); }
    }
    draw_base();
    publish();

    /* One loop, two clocks: X events when there are any, a 60 Hz tick when
       something on screen is still moving.  With nothing moving the loop
       blocks in XNextEvent and costs nothing. */
    long long tick = now_ms();
    for (;;) {
        if (child_pending) {
            child_pending = 0;
            while (waitpid(-1, NULL, WNOHANG) > 0) { }
        }
        if (!XPending(dpy)) {
            if (!anim_active()) {
                if ((int)(time(NULL) / 60) != last_minute) {
                    last_minute = (int)(time(NULL) / 60);
                    draw_base();
                    publish();
                    continue;
                }
                /* wait for an event, but wake ten times a second: the eyes
                   follow the pointer even when it is over a window, and a
                   motion event would never reach the root there */
                fd_set fs;
                FD_ZERO(&fs);
                FD_SET(ConnectionNumber(dpy), &fs);
                struct timeval tv = { 0, 100000 };
                if (select(ConnectionNumber(dpy) + 1, &fs, NULL, NULL, &tv) == 0) {
                    Window rr, cr;
                    int rx, ry, wx, wy;
                    unsigned mask;
                    if (XQueryPointer(dpy, root, &rr, &cr, &rx, &ry, &wx, &wy, &mask)) {
                        if (widgets_pointer(rx, ry) && widgets_eyes_on()) {
                            draw_base();
                            publish();
                        }
                    }
                    continue;
                }
                XEvent ev;
                XNextEvent(dpy, &ev);
                handle(&ev);
                continue;
            }
            usleep(15000);
        }
        while (XPending(dpy)) {
            XEvent ev;
            XNextEvent(dpy, &ev);
            handle(&ev);
        }
        long long now = now_ms();
        anim_step(now - tick);
        tick = now;
    }
    return 0;
}
