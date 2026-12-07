#!/bin/sh
# Writes b6ccom's text for every test and unit into a directory, so that two
# compilers can be compared:
#
#   outdiff.sh dir [revision]    then, after the change,   outdiff.sh dir2 [revision]; diff -r dir dir2
#
# The units are compiled as unit.sh makes them, from the revision's sources
# when one is given -- so that a change to the units themselves compares the
# same input -- and from the working tree otherwise.
root=$(cd "$(dirname "$0")/../../.." && pwd)
w=$root/cmd/ccom
out=$1
[ -n "$out" ] || { echo "usage: $0 dir [revision]" >&2; exit 2; }
mkdir -p "$out" || exit 1
uw=$w
if [ -n "$2" ]; then
    src=$(mktemp -d) || exit 2
    trap 'rm -rf "$src"' EXIT
    git -C "$root" archive "$2" cmd/ccom | tar -x -C "$src" || exit 2
    uw=$src/cmd/ccom
fi
for f in "$w"/test/run/*.p2c "$w"/test/bad/*.p2c; do
    n=$(basename "$f" .p2c)
    "$root/build/cmd/ccom/b6ccom" "$f" "$out/$n.s" >"$out/$n.err" 2>&1
done
for u in lex out types expr gen parse stmt cgstmt decl work workmain; do
    [ -f "$uw/$u.p2c" ] || continue
    B6CPP=$root/build/cmd/cpp/b6cpp sh "$uw/unit.sh" $u >"$out/unit-$u.p2c"
    "$root/build/cmd/ccom/b6ccom" "$out/unit-$u.p2c" "$out/unit-$u.s" >"$out/unit-$u.err" 2>&1
    rm -f "$out/unit-$u.p2c"
done
