#!/bin/sh
# Compare the two formats of `char *': what each operation costs.
#
#   run.sh [v7besm root]
#
# Builds main.c and ops.s, checks every operation, then counts instructions
# from b6sim's trace, averaged over the six offsets, the frame left out.
root=$(cd "${1:-$(dirname "$0")/../../../..}" && pwd)
here=$(cd "$(dirname "$0")" && pwd)
b=$root/build/cmd lib=$root/build/lib/libc
export B6AS=$b/as/b6as B6LD=$b/ld/b6ld B6CPP=$b/cpp/b6cpp
tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT
cd "$tmp" || exit 2
b6cc -c -I "$root/include" "$here/main.c" || exit 1
for f in "$here/ops.s" "$root/cmd/ccom/lib/packed.s" "$root/cmd/ccom/lib/ptr.s" "$root/cmd/ccom/lib/width.s"; do
    $B6AS "$f" -o "$(basename "$f" .s).o" || exit 1
done
$B6LD "$lib/crt0.o" main.o ops.o packed.o ptr.o width.o -o cp \
    -L"$lib" -L"$HOME/.local/share/vcc/besm6/lib" -lc -lruntime || exit 1
"$b/sim/b6sim" cp || exit 1
"$b/nm/b6nm" cp >nm
for k in 0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16; do
    "$b/sim/b6sim" -d --trace=tr.$k cp $k 1
done
python3 - <<'P'
import re
sym = {l.split()[2]: int(l.split()[0], 8) for l in open('nm') if len(l.split()) == 3}
names = ['nullop'] + [f + o for f in ('fat', 'flat')
         for o in ('load', 'inc', 'dec', 'stb', 'add', 'cmp', 'sub', 'conv')]
res = {}
for k, n in enumerate(names):
    on, ins, mul, div, calls = False, 0, 0, 0, 0
    for l in open(f'tr.{k}'):
        m = re.match(r'([0-7]{5}) ([LR]): .*? (\S+)(?: \S+)?$', l)
        if not m:
            continue
        pc = int(m[1], 8)
        if pc == sym[n] and m[2] == 'L':
            on, calls = True, calls + 1
        if pc == sym['b$ret']:
            on = False
        if on:
            ins += 1
            mul += 'a*x' in l
            div += 'a/x' in l
    assert calls == 6, (n, calls)
    res[n] = (ins / 6, mul / 6, div / 6)
z = res['nullop'][0]
print('operation   fat: insns mul div     flat: insns mul div')
for o in ('load', 'stb', 'inc', 'dec', 'add', 'sub', 'cmp', 'conv'):
    a, b = res['fat' + o], res['flat' + o]
    print(f'{o:10} {a[0]-z:10.1f} {a[1]:3.0f} {a[2]:3.0f} {b[0]-z:15.1f} {b[1]:3.0f} {b[2]:3.0f}')
P
