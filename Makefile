# LyraDesk - the desktop layer of Lyra, standalone.
#
# Pure C and Xlib: no toolkit, no compositor.  Every pixel is drawn with
# fb.c / font.c / icons.c into an XImage that fills the root window.
#
#   make            -> ./lyradesk
#   make install    -> $(DESTDIR)/usr/bin/lyradesk
#   make clean

CC      ?= gcc
CFLAGS  ?= -O2 -Wall -Wextra -Wno-unused-parameter
CPPFLAGS += -Isrc
LDLIBS  := -lX11 -lXext -lm

SRC := wm/lyra-wm.c wm/desk.c wm/widgets.c \
       src/fb.c src/font.c src/icons.c src/icons_data.c \
       src/font_data.c src/font_cjk.c src/appgrid.c
HDR := wm/wm.h src/types.h src/fb.h src/font.h src/icons.h src/appgrid.h

lyradesk: $(SRC) $(HDR)
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ $(SRC) $(LDLIBS)
	strip $@

install: lyradesk
	install -Dm755 lyradesk $(DESTDIR)/usr/bin/lyradesk

clean:
	rm -f lyradesk

.PHONY: install clean
