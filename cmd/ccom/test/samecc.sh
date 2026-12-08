#!/bin/sh
# Does the native compiler still do what it did?  For a change to the
# compiler's own source that should not change its behaviour.
#
#   samecc.sh [revision]            default: HEAD
#
# Builds the two passes out of the revision's units with today's b6ccom, then
# runs them and the ones in the build tree, all under b6sim, on every test and
# on the revision's own units, and reports each text or message that differs.
# The fixpoint cannot tell: both compilers there compile the same source.
root=$(cd "$(dirname "$0")/../../.." && pwd)
b=$root/build/cmd
rev=${1:-HEAD}
tmp=$(mktemp -d) || exit 2
[ -n "$KEEP" ] && echo "$tmp" || trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/src" "$tmp/ref" "$tmp/in" "$tmp/a" "$tmp/b"
git -C "$root" archive "$rev" cmd/ccom | tar -x -C "$tmp/src" || exit 2
# Only the passes are wanted of it: the revision's other programs may not link
# with today's library.
sh "$tmp/src/cmd/ccom/native.sh" "$root/build" "$tmp/ref" >/dev/null 2>&1
[ -x "$tmp/ref/ccom1" ] && [ -x "$tmp/ref/ccom2" ] || exit 2
for f in "$root"/cmd/ccom/test/run/*.p2c "$root"/cmd/ccom/test/bad/*.p2c; do
    n=$(basename "$f" .p2c)
    if grep -q '^#include' "$f"; then
        "$b/cpp/b6cpp" -I"$root/build/rootfs/usr/include" "$f" "$tmp/in/$n.p2c" || exit 2
    else
        cp "$f" "$tmp/in/$n.p2c"
    fi
done
# The revision's units, as native.sh left them; not a one-pass compiler's
# x.one.p2c, which an older revision leaves too.
for f in "$tmp"/ref/*.p2c; do
    case $f in *.one.p2c) continue ;; esac
    cp "$f" "$tmp/in/unit-$(basename "$f")"
done
export B6CCOMERR="$root/cmd/ccom/ccom.err"
bad=0
for f in "$tmp"/in/*.p2c; do
    n=$(basename "$f" .p2c)
    for side in a b; do
        if [ $side = a ]; then p=$tmp/ref; else p=$root/build/cmd/ccom/rootfs; fi
        rm -f "$tmp/$side/$n.ir"
        timeout 300 "$b/sim/b6sim" "$p/ccom1" "$f" "$tmp/$side/$n.ir" >"$tmp/$side/$n.err" 2>&1
        [ -f "$tmp/$side/$n.ir" ] && timeout 300 "$b/sim/b6sim" "$p/ccom2" "$tmp/$side/$n.ir" \
            "$tmp/$side/$n.s" >>"$tmp/$side/$n.err" 2>&1
    done
    for x in s err; do
        # A compilation that fails leaves no text, on both sides alike.
        [ -e "$tmp/a/$n.$x" ] || [ -e "$tmp/b/$n.$x" ] || continue
        if ! cmp -s "$tmp/a/$n.$x" "$tmp/b/$n.$x"; then
            echo "DIFFERS: $n.$x"
            bad=1
        fi
    done
done
[ $bad = 0 ] && echo "same on $(ls "$tmp"/in | wc -l) inputs"
exit $bad
