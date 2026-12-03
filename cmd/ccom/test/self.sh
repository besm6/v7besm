#!/bin/sh
# Compile with the native compiler under b6sim, and with b6ccom, and compare.
#
#   self.sh [-k dir] file.p2c ...
#
# The native one is built from work.p2c and workmain.p2c as they stand; with -k
# it is kept in dir, as ccom, with its output and b6ccom's.
root=$(cd "$(dirname "$0")/../../.." && pwd)
dir=
[ "$1" = -k ] && { dir=$(cd "$2" && pwd); shift 2; }
[ -z "$dir" ] && { dir=$(mktemp -d) || exit 2; trap 'rm -rf "$dir"' EXIT; }
b=$root/build/cmd w=$root/cmd/ccom lib=$root/build/lib/libc
for f in work workmain; do
    "$b/ccom/b6ccom" "$w/$f.p2c" "$dir/$f.s" || exit 1
    "$b/as/b6as" "$dir/$f.s" -o "$dir/$f.o" || exit 1
done
"$b/ld/b6ld" "$lib/crt0.o" "$dir/workmain.o" "$dir/work.o" -o "$dir/ccom" \
    "$b/ccom/lib/libccom.a" -L"$lib" -L"$HOME/.local/share/besm6/lib" -lc -lruntime || exit 1
bad=0
for f; do
    n=$(basename "$f" .p2c)
    timeout 20 "$b/ccom/b6ccom" "$f" "$dir/$n.ref" >"$dir/$n.rout" 2>&1
    timeout 300 "$b/sim/b6sim" "$dir/ccom" "$f" "$dir/$n.nat" >"$dir/$n.nout" 2>&1
    [ -f "$dir/$n.ref" ] || : >"$dir/$n.ref"
    [ -f "$dir/$n.nat" ] || : >"$dir/$n.nat"
    if cmp -s "$dir/$n.ref" "$dir/$n.nat" && cmp -s "$dir/$n.rout" "$dir/$n.nout"; then
        echo "same $n"
    else
        echo "DIFFERS $n"
        bad=1
    fi
done
exit $bad
