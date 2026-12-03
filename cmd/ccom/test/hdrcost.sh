#!/bin/sh
# What a header's declarations cost the compiler's arena.
#
#   hdrcost.sh [header ...]          default: stdio.h
#
# Preprocesses a file including them against the staged /usr/include, bends
# what P2C cannot yet read (struct tags, const, double, prototypes that are not
# marked extern, the predeclared printf), and prints the arena peak of a program
# with them less that of one without.  stdio.h and string.h get through for now.
root=$(cd "$(dirname "$0")/../../.." && pwd)
b=$root/build/cmd
tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT
[ $# -eq 0 ] && set -- stdio.h
main='int main(int argc, char **argv) { return 0; }'
for h; do echo "#include <$h>"; done >"$tmp/h.c"
"$b/cpp/b6cpp" -I"$root/build/rootfs/usr/include" "$tmp/h.c" >"$tmp/h.i" || exit 1
grep -v '^#' "$tmp/h.i" | grep -v '^ *$' |
    sed -e 's/struct [_a-zA-Z][_a-zA-Z0-9]* *{/struct {/' -e 's/const //g' \
        -e 's/\<double\>/float/g' -e '/^int printf(/d' -e '/(.*);/s/^/extern /' \
        >"$tmp/x.p2c"
echo "$main" >>"$tmp/x.p2c"
echo "$main" >"$tmp/y.p2c"
arena() { "$b/ccom/b6ccom" -V "$1" "$tmp/out.s" 2>&1 | grep -a '^arena\|^Error' | sed 's/^arena \([0-9]*\).*/\1/'; }
with=$(arena "$tmp/x.p2c") without=$(arena "$tmp/y.p2c")
case "$with" in
*Error*) echo "$with"; exit 1 ;;
esac
echo "$*: $((with - without)) words"
