#!/bin/sh
# Run the P2C suite through b6ccom, libc and b6sim, and sort the outcomes.
#
#   triage.sh <pas2c-metamorph dir> <work dir> [test ...]
#
# Expected output is compared without regard to case or spacing, the originals
# being in KOI-7 from another printf.  A tool for porting, not a test.
root=$(cd "$(dirname "$0")/../../.." && pwd)
src=$1 out=$2; shift 2
b=$root/build/cmd lib=$root/build/lib/libc
mkdir -p "$out"
[ $# -eq 0 ] && set -- $(cd "$src/tests" && ls *.p2c | sed 's/\.p2c$//')
export B6AS=$b/as/b6as B6LD=$b/ld/b6ld B6CPP=$b/cpp/b6cpp
(cd "$out" && b6cc -c -I "$root/include" "$root/cmd/ccom/test/support.c") || exit 1
norm() { tr a-z A-Z <"$1" | tr -s ' \n\t' '\n' | sed '/^$/d'; }
for t; do
    f=$src/tests/$t
    [ -e "$f.should_fail" ] || [ -e "$f.diagnostics" ] && continue
    o=$out/$t
    rm -f "$o".*
    sed 's/{/<:/g;s/}/:>/g' <"$f.p2c" | python3 "$src/preprocess.py" >"$o.in"
    if ! timeout 10 "$b/ccom/b6ccom" "$o.in" "$o.s" >"$o.cc" 2>&1; then r=compile
    elif ! "$b/as/b6as" "$o.s" -o "$o.o" >"$o.err" 2>&1; then r=assemble
    elif ! "$b/ld/b6ld" "$lib/crt0.o" "$o.o" "$out/support.o" -o "$o.out" "$b/ccom/lib/libccom.a" \
        -L"$lib" -L"$HOME/.local/share/vcc/besm6/lib" -lc -lruntime >"$o.err" 2>&1; then r=link
    else
        in=/dev/null; [ -e "$f.input" ] && in=$f.input
        (cd "$out" && timeout 20 "$b/sim/b6sim" -l 50000000 "$o.out" <$in >"$o.got" 2>"$o.err"); rc=$?
        norm "$o.got" >"$o.n1"
        [ -e "$f.expected" ] && norm "$f.expected" >"$o.n2" || : >"$o.n2"
        if grep -q 'b6sim: error' "$o.err"; then r=crash
        elif cmp -s "$o.n1" "$o.n2"; then r=ok
        else r=differs; fi
    fi
    echo "$r $t $(head -1 "$o.err" 2>/dev/null | cut -c1-90)"
done
