#!/bin/sh
# How deep the native compiler's stack goes.
#
#   stack.sh file.p2c ...
#
# Links it with an entry helper that keeps the highest stack pointer and with
# an exit() that prints it.  Prints the peak in words, of 4096, and the arena's.
root=$(cd "$(dirname "$0")/../../.." && pwd)
tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT
b=$root/build/cmd w=$root/cmd/ccom lib=$root/build/lib/libc
export B6AS=$b/as/b6as B6LD=$b/ld/b6ld B6CPP=$b/cpp/b6cpp
for f in work workmain; do
    "$b/ccom/b6ccom" "$w/$f.p2c" "$tmp/$f.s" && "$b/as/b6as" "$tmp/$f.s" -o "$tmp/$f.o" || exit 1
done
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
"$b/ld/b6ld" "$lib/crt0.o" "$tmp/workmain.o" "$tmp/work.o" "$tmp/frame.o" "$tmp/stk.o" \
    -o "$tmp/ccom" "$b/ccom/lib/libccom.a" -L"$lib" -L"$HOME/.local/share/besm6/lib" \
    -lc -lruntime || exit 1
for f; do
    echo "$(basename "$f"): $("$b/sim/b6sim" "$tmp/ccom" -V "$f" "$tmp/out.s" 2>&1 | tail -2 | tr '\n' ' ')"
done
