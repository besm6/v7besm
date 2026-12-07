#!/bin/sh
# Compile with the native compiler under b6sim, and with b6ccom, and compare.
#
#   self.sh [-k dir] file.p2c ...
#
# The native one is built from its own units as they stand, and they are always
# compiled and compared first.  With -k it is kept in dir, as ccom, along with
# its output and b6ccom's.
root=$(cd "$(dirname "$0")/../../.." && pwd)
dir=
[ "$1" = -k ] && { dir=$(cd "$2" && pwd); shift 2; }
[ -z "$dir" ] && { dir=$(mktemp -d) || exit 2; trap 'rm -rf "$dir"' EXIT; }
b=$root/build/cmd
export B6CCOMERR=$root/cmd/ccom/ccom.err
sh "$root/cmd/ccom/native.sh" "$root/build" "$dir" || exit 1
set -- "$dir/lex.one.p2c" "$dir/out.one.p2c" "$dir/expr.one.p2c" "$dir/types.one.p2c" "$dir/gen.one.p2c" "$dir/parse.one.p2c" "$dir/stmt.one.p2c" "$dir/cgstmt.one.p2c" "$dir/decl.one.p2c" "$dir/work.one.p2c" "$dir/workmain.one.p2c" "$@"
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
