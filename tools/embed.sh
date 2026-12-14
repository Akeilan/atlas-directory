#!/bin/sh
# embed.sh FILE... : the files as C strings, for the look built into Atlas.
# Each becomes look_file_<name> (dots and slashes as _), and the table
# look_files[] maps "shaders/box.frag" to it.
set -e
echo "/* made by tools/embed.sh from looks/solar: don't edit */"
for f in "$@"; do
    rel=${f#looks/solar/}
    id=$(printf '%s' "$rel" | tr './-' '___')
    printf 'static const char look_file_%s[] = {' "$id"
    od -An -v -tx1 "$f" | tr -s ' \n' ' ' | sed 's/ \([0-9a-f][0-9a-f]\)/0x\1,/g'
    echo '0};'
done
echo 'static const struct { const char *name, *text; } look_files[] = {'
for f in "$@"; do
    rel=${f#looks/solar/}
    id=$(printf '%s' "$rel" | tr './-' '___')
    printf '    {"%s", look_file_%s},\n' "$rel" "$id"
done
echo '};'
