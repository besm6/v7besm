#!/bin/sh
# The fixpoint: the native compiler, its two passes built by native.sh out of
# its own units and run under b6sim, must write the text b6ccom writes, and the
# messages b6ccom -1 and -2 print, of its own units and of every file named.
#
#   self.sh [-k dir] file.p2c ...
#
# With -k the passes are kept in dir, as ccom1 and ccom2, with what each
# compiler wrote.
root=$(cd "$(dirname "$0")/../../.." && pwd)
dir=
[ "$1" = -k ] && { dir=$(cd "$2" && pwd); shift 2; }
[ -z "$dir" ] && { dir=$(mktemp -d) || exit 2; trap 'rm -rf "$dir"' EXIT; }
b=$root/build/cmd
export B6CCOMERR=$root/cmd/ccom/ccom.err
sh "$root/cmd/ccom/native.sh" "$root/build" "$dir" || exit 1
units=
for u in lex out types expr gen parse stmt cgstmt decl work irw main1 irr; do
    units="$units $dir/$u.p2c"
done
bad=0
for f in $units "$@"; do
    n=$(basename "$f" .p2c)
    rm -f "$dir/$n.ref" "$dir/$n.nat" "$dir/$n.hir" "$dir/$n.nir"
    timeout 20 "$b/ccom/b6ccom" "$f" "$dir/$n.ref" >/dev/null 2>&1
    timeout 20 "$b/ccom/b6ccom" -1 "$f" "$dir/$n.hir" >"$dir/$n.rout" 2>&1
    [ -f "$dir/$n.hir" ] &&
        timeout 20 "$b/ccom/b6ccom" -2 "$dir/$n.hir" /dev/null >>"$dir/$n.rout" 2>&1
    timeout 300 "$b/sim/b6sim" "$dir/ccom1" "$f" "$dir/$n.nir" >"$dir/$n.nout" 2>&1
    [ -f "$dir/$n.nir" ] &&
        timeout 300 "$b/sim/b6sim" "$dir/ccom2" "$dir/$n.nir" "$dir/$n.nat" >>"$dir/$n.nout" 2>&1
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
