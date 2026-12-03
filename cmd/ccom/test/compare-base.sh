#!/bin/sh
# Compare b6ccom's code generation with the original host compiler's.
#
#   compare-base.sh <b6ccom> <pas2c-metamorph dir> [build/cmd]
#
# Every positive test and both halves of the work compiler go through
# `b6ccom -W' and the original `base'; the two Dubna object modules must be
# identical byte for byte, and checkwords.py must find that b6as made the same
# program of the text.  It holds only until the C ABI retarget.
ccom=$1 src=$2 here=$(dirname "$0")
[ -n "$3" ] && PATH=$3/as:$PATH
[ -x "$ccom" ] && [ -x "$src/base" ] || { echo "usage: $0 b6ccom pas2c-dir" >&2; exit 2; }
tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT
same=0 both=0 bad=0
for f in "$src"/tests/*.p2c "$src/work.p2c" "$src/workmain.p2c"; do
    [ -e "${f%.p2c}.should_fail" ] && continue
    [ -e "${f%.p2c}.diagnostics" ] && continue
    sed 's/{/<:/g;s/}/:>/g' <"$f" | python3 "$src/preprocess.py" >"$tmp/in"
    rm -f "$tmp/b.o" "$tmp/c.obj" "$tmp/c.s"
    "$src/base" "$tmp/in" "$tmp/b.o" >/dev/null 2>&1; rb=$?
    "$ccom" -W "$tmp/c.obj" "$tmp/in" "$tmp/c.s" >"$tmp/out" 2>/dev/null; rc=$?
    if [ $rb -ne $rc ]; then
        echo "status $rb/$rc: $f"; bad=$((bad+1))
    elif [ $rb -ne 0 ]; then
        echo "both reject: $f"; both=$((both+1))
    elif ! cmp -s "$tmp/b.o" "$tmp/c.obj"; then
        echo "object differs: $f"; bad=$((bad+1))
    elif ! b6as "$tmp/c.s" -o "$tmp/a.o" >"$tmp/err" 2>&1; then
        echo "b6as: $f: $(head -1 "$tmp/err")"; bad=$((bad+1))
    elif ! python3 "$here/checkwords.py" "$tmp/c.obj" "$tmp/a.o" "$tmp/out" >"$tmp/err"; then
        echo "words differ: $f"; cat "$tmp/err"; bad=$((bad+1))
    else
        same=$((same+1))
    fi
done
echo "$same identical, $both rejected by both, $bad bad"
[ $bad -eq 0 ]
