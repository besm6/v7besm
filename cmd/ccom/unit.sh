#!/bin/sh
# One of the compiler's own compilation units, as the compiler reads it.
#
#   unit.sh [-1] lex|out|types|expr|gen|parse|stmt|cgstmt|decl|work|workmain|irw|irr|main1 >file.p2c
#
# Plain, it is the unit preprocessed: defs.h and the headers of the other units
# it uses (never its own: ccom refuses a variable declared extern and then
# defined).  B6CPP names the preprocessor, the build tree's b6cpp otherwise.
#
# With -1 it is what the one-pass ccom reads, whose arena cannot hold every
# declaration of the headers: the unit's text after the declarations it
# reaches -- of defs.h, as defs.awk cuts it, and a line a name of the headers
# it includes, their preprocessor lines left out.  Each name declared takes
# words of the compiler's arena.
cd "$(dirname "$0")" || exit 1
if [ "$1" != -1 ]; then
    exec "${B6CPP:-../../build/cmd/cpp/b6cpp}" "$1.p2c"
fi
shift
case $1 in
workmain|main1) exec cat $1.p2c ;;
esac
tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT
grep -v '^#include "' "$1.p2c" >"$tmp/unit"
grep -v '^#' defs.h >"$tmp/defs"
for h in $(sed -n 's/^#include "\(.*\)\.h"$/\1/p' "$1.p2c"); do
    [ "$h" = defs ] || grep -v '^#' "$h.h"
done | awk -v unit="$tmp/unit" '
    BEGIN {
        while ((getline line <unit) > 0) {
            n = split(line, w, /[^A-Za-z0-9_$]+/)
            for (i = 1; i <= n; i++)
                used[w[i]] = 1
        }
    }
    /^extern/ {
        name = $0
        sub(/[[(;].*/, "", name)
        sub(/.*[ *]/, "", name)
        if (!(name in used))
            next
    }
    { print }' >"$tmp/decls"
awk -f defs.awk -v unit="$tmp/unit" -v defs="$tmp/defs" <"$tmp/decls"
cat "$tmp/decls" "$tmp/unit"
