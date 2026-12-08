# What the scripts beside this one share; each sources it as
#
#   . "$(dirname "$0")/common.sh"
#
# root: the tree; b: the built tools; w: the compiler's sources.
root=$(cd "$(dirname "$0")/../../.." && pwd)
b=$root/build/cmd
w=$root/cmd/ccom
# Every unit of the compiler, as native.sh builds them.
UNITS="lex out types expr gen parse stmt cgstmt decl work irw main1 irr"
export B6CCOMERR=$w/ccom.err

# tmp: a scratch directory, removed at exit; with KEEP=1 kept, and named.
mktmp() {
    tmp=$(mktemp -d) || exit 2
    if [ -n "$KEEP" ]; then
        echo "$tmp"
    else
        trap 'rm -rf "$tmp"' EXIT
    fi
}

# tests dir: every test as a compiler is given it, a case that includes a
# header preprocessed first.
tests() {
    for f in "$w"/test/run/*.p2c "$w"/test/bad/*.p2c; do
        n=$(basename "$f" .p2c)
        if grep -q '^#include' "$f"; then
            "$b/cpp/b6cpp" -I"$root/build/rootfs/usr/include" "$f" "$1/$n.p2c" || exit 2
        else
            cp "$f" "$1/$n.p2c"
        fi
    done
}

# units dir [sources]: every unit as unit.sh makes it, as unit-x.p2c, of the
# compiler's sources or of those in another directory.
units() {
    for u in $UNITS; do
        [ -f "${2:-$w}/$u.p2c" ] || continue
        B6CPP=$b/cpp/b6cpp sh "${2:-$w}/unit.sh" $u >"$1/unit-$u.p2c" || exit 2
    done
}

# gather dir: the tests and the units.
gather() {
    tests "$1"
    units "$1"
}

# passes: the directory of the native passes the build made, ccom1 and ccom2,
# refused when a unit is newer than they are.
passes() {
    p=$root/build/cmd/ccom/rootfs
    [ -x "$p/ccom1" ] && [ -x "$p/ccom2" ] || { echo "no $p/ccom1, ccom2: run make" >&2; exit 2; }
    if [ -n "$(find "$w" -maxdepth 1 \( -name '*.p2c' -o -name '*.h' \) -newer "$p/ccom1")" ]; then
        echo "a unit is newer than $p/ccom1: run make" >&2
        exit 2
    fi
    echo "$p"
}

# ksrc: the kernel's sources, as kernel/CMakeLists.txt lists them.
ksrc() {
    sed -n '/^set(KSRC/,/)/p' "$root/kernel/CMakeLists.txt" | tr -d ')' | tr ' ' '\n' |
        grep '\.[csS]$'
}

# cachevar NAME: a value from the build's CMakeCache.txt.
cachevar() {
    sed -n "s/^$1:[A-Z]*=//p" "$root/build/CMakeCache.txt"
}
