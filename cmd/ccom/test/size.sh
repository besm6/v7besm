#!/bin/sh
# What a P2C program costs on the machine: the go/no-go for work.p2c.
#
#   size.sh file.p2c ...
#
# Words of const, text, data and bss for each, and the compiler's arena peak
# while compiling it.  A program gets 28672 words: these, the libraries, stdio's
# buffers and the arena.
root=$(cd "$(dirname "$0")/../../.." && pwd)
tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT
for f; do
    "$root/build/cmd/ccom/b6ccom" -V "$f" "$tmp/x.s" 2>&1 | grep -a 'arena\|^Error'
    "$root/build/cmd/as/b6as" "$tmp/x.s" -o "$tmp/x.o" || exit 1
    "$root/build/cmd/size/b6size" -w "$tmp/x.o"
done
