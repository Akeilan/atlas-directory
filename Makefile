# Filescape: make && ./filescape [FOLDER]
PKGS    = sdl2 epoxy freetype2 fontconfig gdk-pixbuf-2.0 gio-2.0 cairo
CFLAGS ?= -O2 -g
CFLAGS += -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation $(shell pkg-config --cflags $(PKGS))
LDLIBS  = $(shell pkg-config --libs $(PKGS)) -lm -lpthread
SRC     = $(wildcard src/*.c)

filescape: $(SRC) $(wildcard src/*.h)
	$(CC) $(CFLAGS) -o $@ $(SRC) $(LDLIBS)

clean:
	rm -f filescape
.PHONY: clean

# put it in your own menu (no root needed)
install: filescape
	install -Dm755 filescape $(HOME)/.local/bin/filescape
	mkdir -p $(HOME)/.local/share/applications
	sed 's|^Exec=filescape|Exec=$(HOME)/.local/bin/filescape|' filescape.desktop > $(HOME)/.local/share/applications/filescape.desktop
	install -Dm644 $(HOME)/.local/share/retro-theme/dock-icons/filescape.svg \
		$(HOME)/.local/share/icons/hicolor/scalable/apps/filescape.svg
	-update-desktop-database $(HOME)/.local/share/applications
.PHONY: install
