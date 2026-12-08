#!/bin/sh
# A native pass against the host's, under b6sim, of every test and unit:
#
#   pass.sh 1       ccom1 must write the IR b6ccom -1 writes, and its messages
#   pass.sh 2       ccom2, given b6ccom -1's IR, must write the text b6ccom -2
#                   writes, and its messages
#
# The passes are the build's (make first).  KEEP=1 keeps the files and names
# the directory.
. "$(dirname "$0")/common.sh"
n=$1
case $n in 1|2) ;; *) echo "usage: $0 1|2" >&2; exit 2 ;; esac
p=$(passes) || exit 2
mktmp
mkdir "$tmp/in" "$tmp/a" "$tmp/b"
gather "$tmp/in"
bad=0
for f in "$tmp"/in/*.p2c; do
    m=$(basename "$f" .p2c)
    if [ $n = 1 ]; then
        x=ir
        "$b/ccom/b6ccom" -1 "$f" "$tmp/a/$m.ir" >"$tmp/a/$m.err" 2>&1
        "$b/sim/b6sim" "$p/ccom1" "$f" "$tmp/b/$m.ir" >"$tmp/b/$m.err" 2>&1
    else
        x=s
        "$b/ccom/b6ccom" -1 "$f" "$tmp/$m.ir" >/dev/null 2>&1 || continue
        "$b/ccom/b6ccom" -2 "$tmp/$m.ir" "$tmp/a/$m.s" >"$tmp/a/$m.err" 2>&1
        "$b/sim/b6sim" "$p/ccom2" "$tmp/$m.ir" "$tmp/b/$m.s" >"$tmp/b/$m.err" 2>&1
    fi
    for e in $x err; do
        [ -e "$tmp/a/$m.$e" ] || [ -e "$tmp/b/$m.$e" ] || continue
        if ! cmp -s "$tmp/a/$m.$e" "$tmp/b/$m.$e"; then
            echo "DIFFERS: $m.$e"
            bad=1
        fi
    done
done
[ $bad = 0 ] && echo "same on $(ls "$tmp"/in | wc -l) inputs"
exit $bad
