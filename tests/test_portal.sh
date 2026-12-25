#!/bin/sh
# The Save dialog portal (portal/atlas-portal) on a bus of its own, with a stand-in
# for Atlas: what it answers when Atlas chooses, cancels, can't start, or gives
# nothing usable. No GTK backend is on this bus, so a save handed to "the usual
# dialog" fails there: the answer must then be 2 (an error), never 1 (cancelled).
# It never sees the desktop's own screen or bus: it runs on an Xvfb of its own and
# a bus that starts nothing by itself (no service folders), so neither the
# installed portal nor the GTK one can be started on it. Run by make test; nothing
# outside its own temp folder is touched.
set -u
here=$(cd "$(dirname "$0")/.." && pwd)
for c in dbus-run-session dbus-daemon gdbus xvfb-run python3; do
    command -v $c >/dev/null || { echo "portal: skipped (no $c)"; exit 0; }
done
if [ -z "${ATLAS_PORTAL_TEST_XVFB:-}" ]; then
    exec env -u DISPLAY -u WAYLAND_DISPLAY -u DBUS_SESSION_BUS_ADDRESS ATLAS_PORTAL_TEST_XVFB=1 xvfb-run -a sh "$0"
fi
case ${DISPLAY:-} in :0|:0.*|"") echo "portal: not on an Xvfb of its own (DISPLAY=${DISPLAY:-}): not run"; exit 1 ;; esac
t=$(mktemp -d "${TMPDIR:-/tmp}/atlas-portal-test.XXXXXX") || exit 1
trap 'rm -rf "$t"' EXIT
export HOME="$t/home" XDG_STATE_HOME="$t/state" XDG_CONFIG_HOME="$t/config" XDG_DATA_HOME="$t/data"
mkdir -p "$HOME"

# the stand-in: does what $t/how says
cat > "$t/atlas" <<'END'
#!/bin/sh
how=$(cat "$(dirname "$0")/how")
case $how in
    chosen)   echo "$HOME/a name.txt"; exit 0 ;;
    cancel)   exit 1 ;;
    nostart)  echo "SDL: no display" >&2; exit 3 ;;
    crash)    kill -SEGV $$ ;;
    empty)    exit 0 ;;
    relative) echo "a name.txt"; exit 0 ;;
esac
END
chmod +x "$t/atlas"

cat > "$t/bus.conf" <<END
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>session</type>
  <listen>unix:dir=$t</listen>
  <auth>EXTERNAL</auth>
  <policy context="default"><allow send_destination="*" eavesdrop="true"/><allow eavesdrop="true"/><allow own="*"/></policy>
</busconfig>
END

cat > "$t/run.sh" <<'END'
#!/bin/sh
ATLAS_BIN="$T/atlas" python3 -I "$HERE/portal/atlas-portal" &
p=$!
for i in $(seq 50); do
    gdbus introspect --session -d org.freedesktop.impl.portal.desktop.atlas -o /org/freedesktop/portal/desktop >/dev/null 2>&1 && break
    sleep 0.1
done
n=0
for how in chosen cancel nostart crash empty relative; do
    n=$((n + 1))
    echo "$how" > "$T/how"
    printf '%s ' "$how"
    timeout 10 gdbus call --session -d org.freedesktop.impl.portal.desktop.atlas -o /org/freedesktop/portal/desktop \
        -m org.freedesktop.impl.portal.FileChooser.SaveFile "/org/freedesktop/portal/desktop/request/1_1/t$n" \
        "test.app" "" "Save" "{'current_folder': <b'$HOME'>}" 2>/dev/null | tr '\n' ' '
    echo
done
kill $p
END
out=$(T="$t" HERE="$here" dbus-run-session --config-file="$t/bus.conf" -- sh "$t/run.sh" 2>"$t/log")

fail=0
check() {   # how, what the answer must start with, what it must hold
    line=$(printf '%s\n' "$out" | grep "^$1 ")
    case $line in
        "$1 $2"*"$3"*) echo "ok   portal: $1" ;;
        *) echo "FAIL portal: $1: wanted ($2 …$3…), got: $line"; fail=1 ;;
    esac
}
check chosen   "(uint32 0," "a%20name.txt"
check cancel   "(uint32 1," ""
check nostart  "(uint32 2," ""
check crash    "(uint32 2," ""
check empty    "(uint32 2," ""
check relative "(uint32 2," ""
[ $fail = 0 ] && echo "portal: all passed" || { echo "portal: FAILED"; cat "$t/log"; }
exit $fail
