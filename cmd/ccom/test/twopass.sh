#!/bin/sh
# Compiles every test and unit with b6ccom in one pass and in two (-1 writes the
# IR, -2 generates from it), and says where the text differs:
#
#   twopass.sh            KEEP=1 twopass.sh  keeps the files and names the directory
#
# Only the assembly text is compared: a source with errors writes no IR, and an
# error the code generator finds is reported without the source line in pass 2.
root=$(cd "$(dirname "$0")/../../.." && pwd)
b=$root/build/cmd
cc=$b/ccom/b6ccom
tmp=$(mktemp -d) || exit 2
[ -n "$KEEP" ] && echo "$tmp" || trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/in" "$tmp/a" "$tmp/b"
for f in "$root"/cmd/ccom/test/run/*.p2c "$root"/cmd/ccom/test/bad/*.p2c; do
    n=$(basename "$f" .p2c)
    if grep -q '^#include' "$f"; then
        "$b/cpp/b6cpp" -I"$root/build/rootfs/usr/include" "$f" "$tmp/in/$n.p2c" || exit 2
    else
        cp "$f" "$tmp/in/$n.p2c"
    fi
done
for u in $(ls "$root"/cmd/ccom/*.def | sed 's|.*/||; s|\.def$||') workmain; do
    sh "$root/cmd/ccom/unit.sh" $u >"$tmp/in/unit-$u.p2c"
done
bad=0
for f in "$tmp"/in/*.p2c; do
    n=$(basename "$f" .p2c)
    "$cc" "$f" "$tmp/a/$n.s" >"$tmp/a/$n.err" 2>&1
    "$cc" -1 "$f" "$tmp/b/$n.ir" >"$tmp/b/$n.err" 2>&1 &&
        "$cc" -2 "$tmp/b/$n.ir" "$tmp/b/$n.s" >>"$tmp/b/$n.err" 2>&1
    [ -e "$tmp/a/$n.s" ] || [ -e "$tmp/b/$n.s" ] || continue
    if ! cmp -s "$tmp/a/$n.s" "$tmp/b/$n.s"; then
        echo "DIFFERS: $n"
        bad=1
    fi
done
[ $bad = 0 ] && echo "same on $(ls "$tmp"/in | wc -l) inputs"
exit $bad
