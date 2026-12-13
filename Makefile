# Filescape: make && ./filescape [FOLDER]
PKGS    = sdl2 epoxy freetype2 fontconfig gdk-pixbuf-2.0 gio-2.0 gio-unix-2.0 cairo x11 libudev xfixes json-glib-1.0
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

# Filescape as the Save dialog of other programs (through xdg-desktop-portal).
# Opening files keeps the usual dialog. Undo with: make uninstall-save-dialog
PORTAL_CONF = $(HOME)/.config/xdg-desktop-portal/x-cinnamon-portals.conf
PORTALS     = $(HOME)/.local/share/xdg-desktop-portal/portals
DROPIN      = $(HOME)/.config/systemd/user/xdg-desktop-portal.service.d/filescape.conf
ENVD        = $(HOME)/.config/environment.d/50-filescape-portal.conf
install-save-dialog: install
	install -Dm755 portal/filescape-portal $(HOME)/.local/libexec/filescape-portal
	install -Dm644 portal/filescape.portal $(PORTALS)/filescape.portal
	# this portal version reads backends from one folder only: ours, with the system's linked in
	for f in /usr/share/xdg-desktop-portal/portals/*.portal; do ln -sfn $$f $(PORTALS)/; done
	install -Dm644 portal/portal-dir.conf $(DROPIN)
	systemctl --user daemon-reload
	mkdir -p $(HOME)/.local/share/dbus-1/services
	sed 's|@LIBEXEC@|$(HOME)/.local/libexec|' portal/org.freedesktop.impl.portal.desktop.filescape.service.in \
		> $(HOME)/.local/share/dbus-1/services/org.freedesktop.impl.portal.desktop.filescape.service
	mkdir -p $(dir $(PORTAL_CONF))
	{ cat /usr/share/xdg-desktop-portal/x-cinnamon-portals.conf; \
	  echo 'org.freedesktop.impl.portal.FileChooser=filescape;gtk;'; } > $(PORTAL_CONF)
	cp $(PORTAL_CONF) $(PORTALS)/    # with the folder set, the portal reads its settings from there
	# GTK programs that can ask the portal for file dialogs do so (from the next login)
	install -Dm644 portal/environment.conf $(ENVD)
	grep -q GDK_DEBUG=portals $(HOME)/.xsessionrc 2>/dev/null || \
		printf '%s\n' '# Filescape as the Save dialog (see $(ENVD))' 'export GDK_DEBUG=portals' 'export GTK_USE_PORTAL=1' >> $(HOME)/.xsessionrc
	systemctl --user restart xdg-desktop-portal
uninstall-save-dialog:
	rm -f $(ENVD)
	-sed -i '/Filescape as the Save dialog/,/GTK_USE_PORTAL=1/d' $(HOME)/.xsessionrc
	rm -f $(PORTAL_CONF) $(DROPIN) $(HOME)/.local/libexec/filescape-portal \
		$(HOME)/.local/share/dbus-1/services/org.freedesktop.impl.portal.desktop.filescape.service
	rm -rf $(PORTALS)
	systemctl --user daemon-reload
	systemctl --user restart xdg-desktop-portal
.PHONY: install-save-dialog uninstall-save-dialog

# Filescape for "Show in folder" (Firefox and other programs that ask the
# desktop's file manager to show a file). Undo with: make uninstall-show-in-folder
install-show-in-folder: install
	install -Dm755 show/filescape-show $(HOME)/.local/libexec/filescape-show
	install -Dm644 show/filescape-show.service $(HOME)/.config/systemd/user/filescape-show.service
	systemctl --user daemon-reload
	systemctl --user enable --now filescape-show.service
.PHONY: install-show-in-folder

uninstall-show-in-folder:
	-systemctl --user disable --now filescape-show.service
	rm -f $(HOME)/.config/systemd/user/filescape-show.service $(HOME)/.local/libexec/filescape-show
	systemctl --user daemon-reload
.PHONY: uninstall-show-in-folder
