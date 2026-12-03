#!/bin/sh
# Compare b6ccom's code generation with the original host compiler's.
#
#   compare-base.sh <b6ccom> <pas2c-metamorph dir> [bindir of b6as, b6size]
#
# Every positive test and both halves of the work compiler go through
# `b6ccom -W' and the original `base'; the two Dubna object modules must be
# identical byte for byte, and the text must assemble to exactly the code words
# the compiler counted, because branches are written as routine+N.  It holds only until the C ABI retarget.
ccom=$1 src=$2
[ -n "$3" ] && PATH=$3/as:$3/size:$PATH
[ -x "$ccom" ] && [ -x "$src/base" ] || { echo "usage: $0 b6ccom pas2c-dir" >&2; exit 2; }
tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT
same=0 both=0 bad=0
for f in "$src"/tests/*.p2c "$src/work.p2c" "$src/workmain.p2c"; do
    [ -e "${f%.p2c}.should_fail" ] && continue
    [ -e "${f%.p2c}.diagnostics" ] && continue
    sed 's/{/<:/g;s/}/:>/g' <"$f" | python3 "$src/preprocess.py" >"$tmp/in"
    rm -f "$tmp/b.o" "$tmp/c.o" "$tmp/c.s"
    "$src/base" "$tmp/in" "$tmp/b.o" >/dev/null 2>&1; rb=$?
    "$ccom" -W "$tmp/c.o" "$tmp/in" "$tmp/c.s" >/dev/null 2>&1; rc=$?
    if [ $rb -ne $rc ]; then
        echo "status $rb/$rc: $f"; bad=$((bad+1))
    elif [ $rb -ne 0 ]; then
        echo "both reject: $f"; both=$((both+1))
    elif ! cmp -s "$tmp/b.o" "$tmp/c.o"; then
        echo "object differs: $f"; bad=$((bad+1))
    elif ! b6as "$tmp/c.s" -o "$tmp/a.o" >"$tmp/err" 2>&1; then
        echo "b6as: $f: $(head -1 "$tmp/err")"; bad=$((bad+1))
    elif n=$(sed -n 's/.*sizes: cmds=\([0-9]*\).*/\1/p' "$tmp/c.s")
         t=$(b6size -w "$tmp/a.o" | awk 'NR == 2 { print $2 }')
         [ "$n" != "$t" ]; then
        echo "layout: compiler counted $n words, b6as made $t: $f"; bad=$((bad+1))
    else
        same=$((same+1))
    fi
done
echo "$same identical, $both rejected by both, $bad bad"
[ $bad -eq 0 ]
