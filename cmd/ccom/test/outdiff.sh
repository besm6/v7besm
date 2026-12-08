#!/bin/sh
# Writes b6ccom's text for every test and unit into a directory, so that two
# compilers can be compared:
#
#   outdiff.sh dir [revision]    then, after the change,   outdiff.sh dir2 [revision]; diff -r dir dir2
#
# The units are compiled as unit.sh makes them, from the revision's sources
# when one is given -- so that a change to the units themselves compares the
# same input -- and from the working tree otherwise.
. "$(dirname "$0")/common.sh"
out=$1
[ -n "$out" ] || { echo "usage: $0 dir [revision]" >&2; exit 2; }
mkdir -p "$out" || exit 1
uw=$w
mktmp
if [ -n "$2" ]; then
    git -C "$root" archive "$2" cmd/ccom | tar -x -C "$tmp" || exit 2
    uw=$tmp/cmd/ccom
fi
mkdir "$tmp/in"
tests "$tmp/in"
units "$tmp/in" "$uw"
for f in "$tmp"/in/*.p2c; do
    n=$(basename "$f" .p2c)
    "$b/ccom/b6ccom" "$f" "$out/$n.s" >"$out/$n.err" 2>&1
done
