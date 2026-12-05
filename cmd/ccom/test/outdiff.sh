#!/bin/sh
# Writes b6ccom's text for every test and unit into a directory, so that two
# compilers can be compared:
#
#   outdiff.sh dir          then, after the change,   outdiff.sh dir2; diff -r dir dir2
#
# The units are compiled as unit.sh assembles them.
root=$(cd "$(dirname "$0")/../../.." && pwd)
w=$root/cmd/ccom
out=$1
[ -n "$out" ] || { echo "usage: $0 dir" >&2; exit 2; }
mkdir -p "$out" || exit 1
for f in "$w"/test/run/*.p2c "$w"/test/bad/*.p2c; do
    n=$(basename "$f" .p2c)
    "$root/build/cmd/ccom/b6ccom" "$f" "$out/$n.s" >"$out/$n.err" 2>&1
done
for u in lex out expr gen parse stmt decl work workmain; do
    sh "$w/unit.sh" $u >"$out/unit-$u.p2c"
    "$root/build/cmd/ccom/b6ccom" "$out/unit-$u.p2c" "$out/unit-$u.s" >"$out/unit-$u.err" 2>&1
    rm -f "$out/unit-$u.p2c"
done
