#!/bin/sh
# Compiles every test and unit with b6ccom in one pass and in two (-1 writes the
# IR, -2 generates from it), and says where the text differs:
#
#   twopass.sh            KEEP=1 twopass.sh  keeps the files and names the directory
#
# Only the assembly text is compared: a source with errors writes no IR, and an
# error the code generator finds is reported without the source line in pass 2.
. "$(dirname "$0")/common.sh"
cc=$b/ccom/b6ccom
mktmp
mkdir "$tmp/in" "$tmp/a" "$tmp/b"
gather "$tmp/in"
bad=0
for f in "$tmp"/in/*.p2c; do
    n=$(basename "$f" .p2c)
    "$cc" "$f" "$tmp/a/$n.s" >"$tmp/a/$n.err" 2>&1
    "$cc" -1 "$f" "$tmp/b/$n.ir" >"$tmp/b/$n.err" 2>&1 &&
        "$cc" -2 "$tmp/b/$n.ir" "$tmp/b/$n.s" >>"$tmp/b/$n.err" 2>&1
    [ -e "$tmp/a/$n.s" ] || [ -e "$tmp/b/$n.s" ] || continue
    if ! cmp -s "$tmp/a/$n.s" "$tmp/b/$n.s"; then
        echo "DIFFERS: $n"
        bad=1
    fi
done
[ $bad = 0 ] && echo "same on $(ls "$tmp"/in | wc -l) inputs"
exit $bad
