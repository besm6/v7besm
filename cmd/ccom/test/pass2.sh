#!/bin/sh
# The native second pass against the host's: ccom2, built from the units by
# native.sh and run under b6sim on the IR b6ccom -1 writes, must write the text
# b6ccom -2 writes from it, byte for byte, of every test and unit.
#
#   pass2.sh            KEEP=1 pass2.sh  keeps the files and names the directory
root=$(cd "$(dirname "$0")/../../.." && pwd)
b=$root/build/cmd
tmp=$(mktemp -d) || exit 2
[ -n "$KEEP" ] && echo "$tmp" || trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/nat" "$tmp/in" "$tmp/a" "$tmp/b"
sh "$root/cmd/ccom/native.sh" "$root/build" "$tmp/nat" >/dev/null || exit 2
for f in "$root"/cmd/ccom/test/run/*.p2c "$root"/cmd/ccom/test/bad/*.p2c; do
    n=$(basename "$f" .p2c)
    if grep -q '^#include' "$f"; then
        "$b/cpp/b6cpp" -I"$root/build/rootfs/usr/include" "$f" "$tmp/in/$n.p2c" || exit 2
    else
        cp "$f" "$tmp/in/$n.p2c"
    fi
done
for u in $(ls "$root"/cmd/ccom/*.def | sed 's|.*/||; s|\.def$||') workmain irw main1; do
    sh "$root/cmd/ccom/unit.sh" $u >"$tmp/in/unit-$u.p2c"
done
export B6CCOMERR="$root/cmd/ccom/ccom.err"
bad=0
for f in "$tmp"/in/*.p2c; do
    n=$(basename "$f" .p2c)
    "$b/ccom/b6ccom" -1 "$f" "$tmp/$n.ir" >/dev/null 2>&1 || continue
    "$b/ccom/b6ccom" -2 "$tmp/$n.ir" "$tmp/a/$n.s" >"$tmp/a/$n.err" 2>&1
    "$b/sim/b6sim" "$tmp/nat/ccom2" "$tmp/$n.ir" "$tmp/b/$n.s" >"$tmp/b/$n.err" 2>&1
    for x in s err; do
        [ -e "$tmp/a/$n.$x" ] || [ -e "$tmp/b/$n.$x" ] || continue
        if ! cmp -s "$tmp/a/$n.$x" "$tmp/b/$n.$x"; then
            echo "DIFFERS: $n.$x"
            bad=1
        fi
    done
done
[ $bad = 0 ] && echo "same on $(ls "$tmp"/in | wc -l) inputs"
exit $bad
