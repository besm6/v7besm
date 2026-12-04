#!/bin/sh
# One test of b6ccom.
#
#   run1.sh <ccom> <as> <ld> <sim> <crt0.o> <support.a> <libs> <case>
#
# <libs> is the rest of b6ld's command line.  <case>.p2c is under run/, and its
# program must print <case>.out and exit with <case>.status (0 when absent) --
# <case>.args are its arguments, <case>.p2c2 a second module -- or under bad/, and the compiler must say
# <case>.err and fail.  UPDATE=1 rewrites what is expected: review the diff.
# A case that says #include goes through $B6CPP $B6CPPFLAGS first, as cc does.
ccom=$1 as=$2 ld=$3 sim=$4 crt0=$5 support=$6 libs=$7 t=$8
b=$(basename "$t") rc=0
tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT
cd "$tmp" || exit 2
case $t in
*/bad/*)
    want=$t.err
    timeout 20 "$ccom" "$t.p2c" "$b.s" >got 2>&1
    [ $? -eq 1 ] || { cat got; echo "expected exit status 1"; exit 1; }
    ;;
*)
    want=$t.out
    src=$t.p2c
    if grep -q '^#include' "$src"; then
        "$B6CPP" $B6CPPFLAGS "$src" "$b.i" || exit 1
        src=$b.i
    fi
    "$ccom" "$src" "$b.s" || exit 1
    "$as" "$b.s" -o "$b.o" || exit 1
    second=
    if [ -f "$t.p2c2" ]; then
        second=${b}2.o
        "$ccom" "$t.p2c2" "${b}2.s" && "$as" "${b}2.s" -o "$second" || exit 1
    fi
    "$ld" "$crt0" "$b.o" $second "$support" -o "$b" $libs || exit 1
    args=; [ -f "$t.args" ] && args=$(cat "$t.args")
    "$sim" -l 100000000 "$b" $args >got 2>&1 </dev/null
    rc=$?
    ;;
esac
[ -n "$UPDATE" ] && cp got "$want"
status=0; [ -f "$t.status" ] && status=$(cat "$t.status")
[ $rc -eq "$status" ] || { cat got; echo "exit status $rc, expected $status"; exit 1; }
diff "$want" got
