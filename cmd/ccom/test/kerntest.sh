#!/bin/sh
# The booting kernel tests on a kernel built by ccom: ctests ccom_kernel_*.
#
#   kerntest.sh build                          kernel.sh LINK=1: build/kernel-ccom/unix
#   kerntest.sh boot  B6FSUTIL BESM6 TTYHOST   kernel/test's boot dialogue on it
#   kerntest.sh multi B6FSUTIL BESM6 TTYHOST   kernel/test/run-multi.sh on it
#   kerntest.sh core  B6FSUTIL BESM6 TTYHOST   kernel/test/run-core.sh on it
#
# Each test runs in build/kernel-ccom/<name>/, so the dialogue's `../unix' is
# the ccom image; the disks are the regular build's, in build/kernel/test.
root=$(cd "$(dirname "$0")/../../.." && pwd)
kc=$root/build/kernel-ccom
kt=$root/build/kernel/test
src=$root/kernel/test
what=$1
if [ "$what" = build ]; then
    LINK=1 sh "$root/cmd/ccom/test/kernel.sh" || exit 1
    cp "$root/build/kernel/date.ini" "$kc/" || exit 1
    exit 0
fi
b6fsutil=$2 besm6=$3 ttyhost=$4
[ -f "$kc/unix" ] || { echo "kerntest.sh: no $kc/unix: run ccom_kernel_build"; exit 1; }
rm -rf "$kc/$what" && mkdir "$kc/$what" && cd "$kc/$what" || exit 1
case $what in
boot)
    cmake=$(sed -n 's/^CMAKE_COMMAND:INTERNAL=//p' "$root/build/CMakeCache.txt")
    "$cmake" -DNM=../unix.nm -DSYMS=spin -DIN="$src/boot.ini.in" \
        -DOUT=boot.ini -P "$src/genboot.cmake" || exit 1
    ln -s "$kt/root3072.disk" . &&
        "$besm6" boot.ini ;;
multi)
    ln -s "$kt/root.img" "$kt/usr.img" . &&
        sh "$src/run-multi.sh" "$b6fsutil" "$besm6" "$src" "$ttyhost" ;;
core)
    ln -s "$kt/root.img" "$kt/test3077.disk" . &&
        sh "$src/run-core.sh" "$b6fsutil" "$besm6" "$src" ;;
*)
    echo "kerntest.sh: build, boot, multi or core" >&2; exit 2 ;;
esac
