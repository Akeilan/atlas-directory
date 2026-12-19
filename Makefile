# Atlas: make && ./atlas [FOLDER]
PKGS    = sdl2 epoxy freetype2 fontconfig gdk-pixbuf-2.0 gio-2.0 gio-unix-2.0 cairo x11 libudev xfixes xrender json-glib-1.0 librsvg-2.0
CFLAGS ?= -O2 -g
CFLAGS += -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation $(shell pkg-config --cflags $(PKGS))
LDLIBS  = $(shell pkg-config --libs $(PKGS)) -lm -lpthread
SRC     = $(wildcard src/*.c)

all: atlas
.PHONY: all

# The Solar look is built in, from looks/solar; other looks are folders like it.
LOOK    = looks/solar/look.ini $(sort $(wildcard looks/solar/shaders/*))
LOOKS_SHIPPED = expedition burrows
LAYOUTS_SHIPPED = radial village
src/look_builtin.h: $(LOOK) tools/embed.sh
	tools/embed.sh $(LOOK) > $@

atlas: $(SRC) $(wildcard src/*.h) $(wildcard src/*.inc) src/look_builtin.h
	$(CC) $(CFLAGS) -DCITY_BUILTIN -o $@ $(SRC) $(LDLIBS) -ldl

# City as a layout library of its own: how any layout is built (atlas_layout.h).
# Atlas doesn't need it (City is built in); the tests load it to check the interface.
layouts/city.so: src/layout.c src/layout.h src/atlas_layout.h src/tree.h src/look.h
	@mkdir -p layouts
	$(CC) $(CFLAGS) -fPIC -shared -fvisibility=hidden -o $@ src/layout.c -lm
# the example layout in docs/making-a-layout.md: built by make test, so a change
# to the interface that would break it shows
layouts/terraces.so: examples/layouts/terraces.c src/layout.h src/atlas_layout.h src/tree.h src/look.h
	@mkdir -p layouts
	$(CC) $(CFLAGS) -fPIC -shared -fvisibility=hidden -o $@ examples/layouts/terraces.c -lm
# a test layout: a radial tree
layouts/radial.so: examples/layouts/radial.c src/layout.h src/atlas_layout.h src/tree.h src/look.h
	@mkdir -p layouts
	$(CC) $(CFLAGS) -fPIC -shared -fvisibility=hidden -o $@ examples/layouts/radial.c -lm

# Village: each folder a village green, its subfolders' round it (goes with the Burrows look)
layouts/village.so: examples/layouts/village.c src/layout.h src/atlas_layout.h src/tree.h src/look.h
	@mkdir -p layouts
	$(CC) $(CFLAGS) -fPIC -shared -fvisibility=hidden -o $@ examples/layouts/village.c -lm

clean:
	rm -f atlas src/look_builtin.h layouts/city.so layouts/terraces.so layouts/radial.so layouts/village.so
	rm -rf tests/bin
.PHONY: clean

# Tests that need no window: make test. Each one makes its own temp folder and
# removes it again; the Trash test points XDG_DATA_HOME there.
TESTS = tests/bin/test_tree tests/bin/test_layout tests/bin/test_layout_lib tests/bin/test_slow tests/bin/test_trash tests/bin/test_mesh
test: $(TESTS)
	@fail=0; for t in $(TESTS); do $$t || fail=1; done; \
	if [ $$fail = 0 ]; then echo "all tests passed"; else echo "TESTS FAILED"; exit 1; fi
.PHONY: test

tests/bin/test_tree: tests/test_tree.c tests/check.h src/tree.c src/tree.h
	@mkdir -p tests/bin
	$(CC) $(CFLAGS) -o $@ tests/test_tree.c src/tree.c
LAYOUT_TEST = tests/test_layout.c tests/check.h src/layout.c src/layout.h src/atlas_layout.h src/layouts.c src/layouts.h \
              src/tree.c src/tree.h src/look.c src/look.h src/look_builtin.h
tests/bin/test_layout: $(LAYOUT_TEST)
	@mkdir -p tests/bin
	$(CC) $(CFLAGS) -DCITY_BUILTIN -o $@ tests/test_layout.c src/layout.c src/layouts.c src/tree.c src/look.c $(LDLIBS) -ldl
tests/bin/test_layout_lib: $(LAYOUT_TEST) layouts/city.so layouts/terraces.so layouts/radial.so layouts/village.so
	@mkdir -p tests/bin
	$(CC) $(CFLAGS) -DCITY_BUILTIN -DLIB='"layouts/city.so"' -o $@ tests/test_layout.c src/layout.c src/layouts.c src/tree.c src/look.c $(LDLIBS) -ldl
tests/bin/test_slow: tests/test_slow.c tests/check.h src/slow.c src/slow.h
	@mkdir -p tests/bin
	$(CC) $(CFLAGS) -o $@ tests/test_slow.c src/slow.c $(LDLIBS)
tests/bin/test_trash: tests/test_trash.c tests/check.h src/trash.c src/trash.h
	@mkdir -p tests/bin
	$(CC) $(CFLAGS) -o $@ tests/test_trash.c src/trash.c
tests/bin/test_mesh: tests/test_mesh.c tests/check.h src/mesh.c src/mesh.h $(wildcard looks/*/meshes/*.obj) $(wildcard looks/*/meshes/carriers/*.obj) $(wildcard looks/*/meshes/scenery/*.obj)
	@mkdir -p tests/bin
	$(CC) $(CFLAGS) -o $@ tests/test_mesh.c src/mesh.c -lm

# put it in your own menu (no root needed)
install: atlas $(LAYOUTS_SHIPPED:%=layouts/%.so)
	install -Dm755 atlas $(HOME)/.local/bin/atlas
	mkdir -p $(HOME)/.local/share/applications
	sed 's|^Exec=atlas|Exec=$(HOME)/.local/bin/atlas|' atlas.desktop > $(HOME)/.local/share/applications/atlas.desktop
	sed 's|^Exec=atlas|Exec=$(HOME)/.local/bin/atlas|' atlas-trash.desktop > $(HOME)/.local/share/applications/atlas-trash.desktop
	-update-desktop-database $(HOME)/.local/share/applications 2>/dev/null
	install -Dm644 icons/atlas.svg $(HOME)/.local/share/icons/hicolor/scalable/apps/atlas.svg
	# Solar, to start a look of your own from: copy it to ~/.local/share/atlas/looks/<name>
	rm -rf $(HOME)/.local/share/doc/atlas/solar
	mkdir -p $(HOME)/.local/share/doc/atlas $(HOME)/.local/share/atlas/looks
	cp -r looks/solar $(HOME)/.local/share/doc/atlas/solar
	# the looks that come with Atlas (replaced on each install: make your own under another name)
	for l in $(LOOKS_SHIPPED); do rm -rf $(HOME)/.local/share/atlas/looks/$$l && mkdir -p $(HOME)/.local/share/atlas/looks/$$l && \
	  cp -r looks/$$l/look.ini $$(ls -d looks/$$l/shaders looks/$$l/symbols looks/$$l/meshes 2>/dev/null) $(HOME)/.local/share/atlas/looks/$$l/; done
	# the layouts that come with Atlas (City is built in)
	mkdir -p $(HOME)/.local/lib/atlas/layouts
	for l in $(LAYOUTS_SHIPPED); do install -m644 layouts/$$l.so $(HOME)/.local/lib/atlas/layouts/$$l.so; done
	-update-desktop-database $(HOME)/.local/share/applications
.PHONY: install

# Atlas as the Save dialog of other programs (through xdg-desktop-portal).
# Opening files keeps the usual dialog. Undo with: make uninstall-save-dialog
PORTAL_CONF = $(HOME)/.config/xdg-desktop-portal/x-cinnamon-portals.conf
PORTALS     = $(HOME)/.local/share/xdg-desktop-portal/portals
DROPIN      = $(HOME)/.config/systemd/user/xdg-desktop-portal.service.d/atlas.conf
ENVD        = $(HOME)/.config/environment.d/50-atlas-portal.conf
install-save-dialog: install
	install -Dm755 portal/atlas-portal $(HOME)/.local/libexec/atlas-portal
	install -Dm644 portal/atlas.portal $(PORTALS)/atlas.portal
	# this portal version reads backends from one folder only: ours, with the system's linked in
	for f in /usr/share/xdg-desktop-portal/portals/*.portal; do ln -sfn $$f $(PORTALS)/; done
	install -Dm644 portal/portal-dir.conf $(DROPIN)
	systemctl --user daemon-reload
	mkdir -p $(HOME)/.local/share/dbus-1/services
	sed 's|@LIBEXEC@|$(HOME)/.local/libexec|' portal/org.freedesktop.impl.portal.desktop.atlas.service.in \
		> $(HOME)/.local/share/dbus-1/services/org.freedesktop.impl.portal.desktop.atlas.service
	mkdir -p $(dir $(PORTAL_CONF))
	{ cat /usr/share/xdg-desktop-portal/x-cinnamon-portals.conf; \
	  echo 'org.freedesktop.impl.portal.FileChooser=atlas;gtk;'; } > $(PORTAL_CONF)
	cp $(PORTAL_CONF) $(PORTALS)/    # with the folder set, the portal reads its settings from there
	# and Orrery's own (Ubuntu's portal 1.18 looks for them only in that folder)
	[ ! -f /usr/share/xdg-desktop-portal/orrery-portals.conf ] || cp /usr/share/xdg-desktop-portal/orrery-portals.conf $(PORTALS)/
	# GTK programs that can ask the portal for file dialogs do so (from the next login)
	install -Dm644 portal/environment.conf $(ENVD)
	grep -q GDK_DEBUG=portals $(HOME)/.xsessionrc 2>/dev/null || \
		printf '%s\n' '# Atlas as the Save dialog (see $(ENVD))' 'export GDK_DEBUG=portals' 'export GTK_USE_PORTAL=1' >> $(HOME)/.xsessionrc
	systemctl --user restart xdg-desktop-portal
uninstall-save-dialog:
	rm -f $(ENVD)
	-sed -i '/Atlas as the Save dialog/,/GTK_USE_PORTAL=1/d' $(HOME)/.xsessionrc
	rm -f $(PORTAL_CONF) $(DROPIN) $(HOME)/.local/libexec/atlas-portal \
		$(HOME)/.local/share/dbus-1/services/org.freedesktop.impl.portal.desktop.atlas.service
	rm -rf $(PORTALS)
	systemctl --user daemon-reload
	systemctl --user restart xdg-desktop-portal
.PHONY: install-save-dialog uninstall-save-dialog

# Atlas for "Show in folder" (Firefox and other programs that ask the
# desktop's file manager to show a file). Undo with: make uninstall-show-in-folder
install-show-in-folder: install
	install -Dm755 show/atlas-show $(HOME)/.local/libexec/atlas-show
	install -Dm644 show/atlas-show.service $(HOME)/.config/systemd/user/atlas-show.service
	install -Dm644 show/org.freedesktop.FileManager1.service $(HOME)/.local/share/dbus-1/services/org.freedesktop.FileManager1.service
	systemctl --user daemon-reload
	systemctl --user enable --now atlas-show.service
.PHONY: install-show-in-folder

uninstall-show-in-folder:
	-systemctl --user disable --now atlas-show.service
	rm -f $(HOME)/.config/systemd/user/atlas-show.service $(HOME)/.local/libexec/atlas-show
	rm -f $(HOME)/.local/share/dbus-1/services/org.freedesktop.FileManager1.service
	systemctl --user daemon-reload
.PHONY: uninstall-show-in-folder

# Atlas draws the desktop's icons, in place of nemo-desktop. Undo with: make uninstall-desktop
# Nemo's own desktop is switched off the way Cinnamon expects (org.nemo.desktop
# show-desktop-icons), so the session no longer starts it. The SolarBase live
# wallpaper, if it's there, is updated so it doesn't start nemo-desktop again.
AUTOSTART = $(HOME)/.config/autostart/atlas-desktop.desktop
SOLAR    ?= $(HOME)/src/solarbase
WALLPAPER = $(HOME)/.local/share/retro-theme/live-wallpaper.py
install-desktop: install
	mkdir -p $(dir $(AUTOSTART))
	printf '%s\n' '[Desktop Entry]' 'Type=Application' 'Name=Atlas desktop' \
		'Comment=The desktop icons, drawn by Atlas' \
		'Exec=$(HOME)/.local/bin/atlas --desktop' 'NoDisplay=true' \
		'X-GNOME-Autostart-enabled=true' 'X-GNOME-AutoRestart=true' > $(AUTOSTART)
	if [ -f $(WALLPAPER) ] && [ -f $(SOLAR)/retro-theme/live-wallpaper.py ]; then \
		install -m755 $(SOLAR)/retro-theme/live-wallpaper.py $(WALLPAPER); fi
	gsettings set org.nemo.desktop show-desktop-icons false   # nemo-desktop leaves
	setsid $(HOME)/.local/bin/atlas --desktop >/dev/null 2>&1 </dev/null &
uninstall-desktop:
	rm -f $(AUTOSTART)
	-$(HOME)/.local/bin/atlas --desktop-quit
	gsettings set org.nemo.desktop show-desktop-icons true
	pgrep -x nemo-desktop >/dev/null || (setsid nemo-desktop >/dev/null 2>&1 </dev/null &)
.PHONY: install-desktop uninstall-desktop
