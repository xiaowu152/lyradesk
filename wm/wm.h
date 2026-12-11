/* SPDX-License-Identifier: MIT */
#ifndef LYRA_WM_H
#define LYRA_WM_H

/* The bits of the window manager that the wallpaper modules need: the
   shared canvas primitives, the palette, the screen geometry, and the
   three calls back into the wm when they have changed something. */

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#include "../src/types.h"
#include "../src/fb.h"
/* Xlib owns the name Font (an XID).  Our glyph atlas is a different
   animal, so it travels under another name inside these files. */
#define Font LyraFont
#include "../src/font.h"
#undef Font
#include "../src/icons.h"

#define C_BGC    0x080a12u
#define C_BG2C   0x111626u
#define C_TEXTC  0xe8eefau
#define C_DIMC   0x7a8aacu
#define C_LINEC  0x2a344eu
#define C_ACC    0x589cf0u
#define C_FIELDC 0x121828u
#define C_TITLE  0x111626u

extern Display *dpy;
extern Window root;
extern Cursor cur;
extern int sw, sh, dock_dy;

long long now_ms(void);
void spawn(char *const argv[]);
void draw_base(void);
void publish(void);

/* wallpaper: desk icons */
extern int desk_sel, desk_click_i;
extern long long desk_click_t;
void desk_draw(void);
int desk_hit(int mx, int my);
void desk_open(int i);

/* wallpaper: desktop widgets and their panel */
void widgets_load(void);
void widgets_draw(void);
void widgets_panel_draw(void);
int widget_hit(int mx, int my);
int widgets_panel_active(void);
void widgets_panel_click(int x, int y);
int widgets_panel_key(KeyCode k);
void widgets_panel_open(void);
void widget_drag(int i, int rx, int ry);
int widgets_pointer(int x, int y);
int widgets_eyes_on(void);

#endif
