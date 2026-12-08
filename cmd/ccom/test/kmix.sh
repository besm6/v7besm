#!/bin/sh
# Boot a kernel that mixes ccom's objects with b6cc's, to find which file ccom
# gets wrong.  Takes ccom's objects from build/kernel-ccom/ (made by
# `LINK=1 kernel.sh') for the files named, b6cc's from build/kernel/ for the
# rest, links as kernel/CMakeLists.txt does and runs kernel/test's boot
# dialogue on it.  Prints PASS or FAIL and exits 0 or 1.  ccom's objects are
# assembled afresh from its text with each name it cut to eight characters
# written out in full, as b6cc's objects have it, so that any mix links.
#
#   kmix.sh file.c ...          e.g. kmix.sh sys1.c dev/tty.c
#
# CMD=1 runs kcmd.ini instead, which also has the shell run `date'; WRITE=1
# kwrite.ini, which writes a file on a writable copy of the root.
#
# Works in build/kernel-mix/.
root=$(cd "$(dirname "$0")/../../.." && pwd)
b=$root/build/cmd
k=$root/build/kernel
c=$root/build/kernel-ccom
w=$root/build/kernel-mix
[ -e "$c/unix" ] || { echo "$c/unix is missing: run LINK=1 kernel.sh"; exit 2; }
rm -rf "$w" && mkdir -p "$w/test" && cd "$w" || exit 2
# The names longer than eight characters, from b6cc's image: a sed script
# turning each cut name back into the whole one.
awk 'length($NF) > 8 && $NF !~ /\./ { print $NF }' "$k/unix.nm" | sort -u |
    awk '{ printf "s/\\<%s\\>/%s/g\n", substr($0, 1, 8), $0 }' >long.sed
objs=""
for f in $(sed -n '/^set(KSRC/,/)/p' "$root/kernel/CMakeLists.txt" | tr -d ')' | tr ' ' '\n' |
           grep '\.[csS]$'); do
    o=$(basename "$f" | sed 's/\.[csS]$//').o
    src=$k
    for m in "$@"; do
        [ "$m" = "$f" ] && src=$c
    done
    if [ "$src" = "$c" ]; then
        n=$(echo "$f" | tr / _ | sed 's/\.c$//')
        sed -f long.sed "$c/$n.s" >"$n.s" && "$b/as/b6as" "$n.s" -o "$o" || exit 2
    else
        cp "$src/$o" . || exit 2
    fi
    objs="$objs $o"
done
cp "$k/besm6.o" . || exit 2
"$b/ar/b6ar" cr libunix.a $objs && "$b/ranlib/b6ranlib" libunix.a || exit 2
rt=$(sed -n 's/^B6RUNTIME_LIB:FILEPATH=//p' "$root/build/CMakeCache.txt")
"$b/ld/b6ld" besm6.o libunix.a "$root/build/cmd/ccom/lib/libccom.a" -o unix \
    -L"$(dirname "$rt")" -lruntime || exit 2
"$b/nm/b6nm" -n unix >unix.nm
cd test || exit 2
cmake=$(sed -n 's/^CMAKE_COMMAND:INTERNAL=//p' "$root/build/CMakeCache.txt")
if [ -n "$WRITE" ]; then
    cp "$root/cmd/ccom/test/kwrite.ini" boot.ini
    cp "$k/test/root.img" w.img &&
        "$b/fsutil/b6fsutil" -S --volume=3085 w.img root3085.disk >/dev/null || exit 2
elif [ -n "$CMD" ]; then
    cp "$root/cmd/ccom/test/kcmd.ini" boot.ini
else
    "$cmake" -DNM=../unix.nm -DSYMS=spin -DIN="$root/kernel/test/boot.ini.in" \
        -DOUT=boot.ini -P "$root/kernel/test/genboot.cmake" >/dev/null || exit 2
fi
ln -s "$k/test/root3072.disk" .
besm6=$(sed -n 's/^BESM6:FILEPATH=//p' "$root/build/CMakeCache.txt")
timeout 300 "$besm6" boot.ini >boot.log 2>&1
if grep -aq "PASS: boot\|PASS: date\|PASS: a file" boot.log; then
    echo PASS
    exit 0
fi
echo FAIL
exit 1
