#!/bin/sh
# One of the compiler's own compilation units, as a single source.
#
#   unit.sh lex|out|types|expr|gen|parse|stmt|cgstmt|decl|work|workmain|irw|irr|main1 >file.p2c
#
# The language has no include: a unit is the shared declarations, what it uses
# of what the other units offer -- a line a name -- and its own text.  Names it
# does not reach are left out, of the .def lines and of defs.p2c (defs.awk):
# each would take words of the compiler's arena.
cd "$(dirname "$0")" || exit 1
case $1 in
workmain|main1) exec cat $1.p2c ;;
esac
tmp=$(mktemp) || exit 2
trap 'rm -f "$tmp"' EXIT
# irr, the second pass's reader, sees the code generator's units alone: it
# defines what the parser's would.
units="lex out types expr gen parse stmt cgstmt decl work"
[ "$1" = irr ] && units="out types gen cgstmt"
for u in $units; do
    # irw stands in for cgstmt, whose routines it defines itself.
    [ "$u" = "$1" ] || [ "$1.$u" = irw.cgstmt ] || cat "$u.def"
done | awk -v unit="$1.p2c" '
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
    { print }' >"$tmp"
awk -f defs.awk -v unit="$1.p2c" -v defs=defs.p2c <"$tmp"
cat "$tmp" "$1.p2c"
