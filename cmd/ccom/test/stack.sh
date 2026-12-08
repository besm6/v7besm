#!/bin/sh
# How deep each native pass's stack goes.
#
#   stack.sh file.p2c ...
#
# Links it with an entry helper that keeps the highest stack pointer and with
# an exit() that prints it.  Prints each pass's peak in words, of 4096, and its arena's.
root=$(cd "$(dirname "$0")/../../.." && pwd)
tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT
b=$root/build/cmd w=$root/cmd/ccom
export B6CCOMERR=$root/cmd/ccom/ccom.err
export B6AS=$b/as/b6as B6LD=$b/ld/b6ld B6CPP=$b/cpp/b6cpp
# At the label `save' A holds a return address and r10 is free.
sed 's/^save:$/save:\
    ati 10\
    ita 15\
    utc stkmax\
    a-x\
    u1a level\
    ita 15\
    utc stkmax\
    atx\
level:\
    ita 10/' "$w/lib/frame.s" >"$tmp/frame.s"
cat >"$tmp/stk.c" <<'EOF'
#include <stdio.h>
#include <unistd.h>
int stkmax = 070000;
extern void _cleanup(void);
void exit(int code)
{
    printf("stack %d words\n", stkmax - 070000);
    _cleanup();
    _exit(code);
}
EOF
"$b/as/b6as" "$tmp/frame.s" -o "$tmp/frame.o" || exit 1
(cd "$tmp" && b6cc -c -I "$root/include" stk.c) || exit 1
sh "$w/native.sh" "$root/build" "$tmp" frame.o stk.o || exit 1
for f; do
    p1=$("$b/sim/b6sim" "$tmp/ccom1" -V "$f" "$tmp/x.ir" 2>&1 | tail -2 | tr '\n' ' ')
    p2=$("$b/sim/b6sim" "$tmp/ccom2" -V "$tmp/x.ir" "$tmp/out.s" 2>&1 | tail -2 | tr '\n' ' ')
    echo "$(basename "$f"): pass 1: $p1 pass 2: $p2"
done
