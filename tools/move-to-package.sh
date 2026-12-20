#!/bin/bash
# After installing the atlas-directory package: put away the personal install
# (make install, install-save-dialog, install-show-in-folder, install-desktop in
# ~/.local and ~/.config), so the package's Atlas is the one that runs.
#
# Nothing is deleted: the files are moved to ~/.local/share/atlas-personal-install-<date>/
# with their paths kept. Your settings, arrangements, places and state
# (~/.config/atlas, ~/.local/state/atlas, the rest of ~/.local/share/atlas) stay.
# Takes effect fully at the next login.
set -euo pipefail
[ -x /usr/bin/atlas ] || { echo "the atlas-directory package isn't installed (no /usr/bin/atlas)" >&2; exit 1; }
H=$HOME
B="$H/.local/share/atlas-personal-install-$(date +%Y%m%d-%H%M%S)"
items=(
  .local/bin/atlas
  .local/lib/atlas
  .local/libexec/atlas-show
  .local/libexec/atlas-portal
  .local/share/applications/atlas.desktop
  .local/share/applications/atlas-trash.desktop
  .local/share/icons/hicolor/scalable/apps/atlas.svg
  .local/share/doc/atlas
  .local/share/atlas/looks/burrows
  .local/share/atlas/looks/expedition
  .config/autostart/atlas-desktop.desktop
  .config/systemd/user/atlas-show.service
  .local/share/dbus-1/services/org.freedesktop.FileManager1.service
  .local/share/dbus-1/services/org.freedesktop.impl.portal.desktop.atlas.service
  .config/systemd/user/xdg-desktop-portal.service.d/atlas.conf
  .config/environment.d/50-atlas-portal.conf
  .local/share/xdg-desktop-portal/portals
  .config/xdg-desktop-portal/x-cinnamon-portals.conf
)
systemctl --user disable --now atlas-show.service 2>/dev/null || true
moved=0
for i in "${items[@]}"; do
  [ -e "$H/$i" ] || [ -L "$H/$i" ] || continue
  mkdir -p "$B/$(dirname "$i")"
  mv "$H/$i" "$B/$i"
  echo "moved ~/$i"
  moved=$((moved + 1))
done
# the Save-dialog lines in ~/.xsessionrc (the package sets these for the Orrery session)
if [ -f "$H/.xsessionrc" ] && grep -q 'Atlas as the Save dialog' "$H/.xsessionrc"; then
  mkdir -p "$B" && cp "$H/.xsessionrc" "$B/.xsessionrc"
  sed -i '/Atlas as the Save dialog/,/GTK_USE_PORTAL=1/d' "$H/.xsessionrc"
  [ -s "$H/.xsessionrc" ] || rm -f "$H/.xsessionrc"
  echo "took Atlas's lines out of ~/.xsessionrc (copy in the backup)"
fi
systemctl --user daemon-reload
update-desktop-database "$H/.local/share/applications" 2>/dev/null || true
busctl --user call org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus ReloadConfig >/dev/null 2>&1 || true
echo "$moved put away in $B"
echo "Log out and back in to finish: the desktop icons and the Save dialog then come from the package."
