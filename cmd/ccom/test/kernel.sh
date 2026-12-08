#!/bin/sh
# How far is the kernel from compiling under ccom?  Preprocesses each kernel
# source as kernel/CMakeLists.txt does (-DKERNEL -Iinclude), compiles it with
# b6ccom, and prints the errors per file and their tally by number.
#
#   kernel.sh [file.c ...]          default: the C sources of the kernel's KSRC list
#
# KEEP=1 keeps the work directory (printed first): x.p2c, x.err per file.
# NATIVE=1 compiles with the native passes instead, ccom1 and ccom2 built by
# native.sh and run under b6sim, and also checks that their text is b6ccom's.
# A file that takes more than 20 s (NATIVE: 600 s) is reported as HANG.
#
# LINK=1 (implies NATIVE) then builds a kernel of it in build/kernel-ccom/: the
# native text assembled, the assembly objects of the regular build added, linked
# as kernel/CMakeLists.txt links, libccom.a before -lruntime; and compares its
# size with build/kernel/unix's, in all and file by file.  The ctests
# ccom_kernel_* boot it (kerntest.sh).
. "$(dirname "$0")/common.sh"
[ -n "$LINK" ] && NATIVE=1
if [ -n "$LINK" ]; then
    tmp=$root/build/kernel-ccom
    rm -rf "$tmp" && mkdir -p "$tmp" || exit 2
else
    mktmp
fi
if [ $# -eq 0 ]; then
    set -- $(ksrc | grep '\.c$')
fi
export B6CPP="$b/cpp/b6cpp"
if [ -n "$NATIVE" ]; then
    mkdir "$tmp/nat" && sh "$w/native.sh" "$root/build" "$tmp/nat" >/dev/null || exit 2
fi
total=0
for f in "$@"; do
    n=$(echo "$f" | tr / _ | sed 's/\.c$//')
    if ! "$b/cc/b6cc" -E -DKERNEL -I"$root/include" "$root/kernel/$f" \
            -o "$tmp/$n.p2c" 2>"$tmp/$n.err"; then
        echo "$f: cpp failed"; continue
    fi
    if [ -n "$NATIVE" ]; then
        timeout 600 "$b/sim/b6sim" "$tmp/nat/ccom1" "$tmp/$n.p2c" "$tmp/$n.ir" >"$tmp/$n.err" 2>&1 &&
            timeout 600 "$b/sim/b6sim" "$tmp/nat/ccom2" "$tmp/$n.ir" "$tmp/$n.s" >>"$tmp/$n.err" 2>&1
        rc=$?
        "$b/ccom/b6ccom" "$tmp/$n.p2c" "$tmp/$n.host.s" >/dev/null 2>&1
        [ $rc = 0 ] && ! cmp -s "$tmp/$n.s" "$tmp/$n.host.s" && echo "Error: text differs from b6ccom's" >>"$tmp/$n.err"
    else
        timeout 20 "$b/ccom/b6ccom" "$tmp/$n.p2c" "$tmp/$n.s" >"$tmp/$n.err" 2>&1
        rc=$?
    fi
    k=$(grep -ac '^Error' "$tmp/$n.err")
    total=$((total + k))
    [ $rc = 124 ] && k="$k HANG"
    echo "$f: $k"
done
echo "total: $total"
cat "$tmp"/*.err | grep -a '^Error' | sed 's/  */ /g' | sort | uniq -c | sort -rn
[ -n "$LINK" ] || exit 0
[ "$total" = 0 ] || { echo "not linked: there were errors"; exit 1; }
k=$root/build/kernel
cd "$tmp" || exit 2
for f in "$@"; do
    n=$(echo "$f" | tr / _ | sed 's/\.c$//')
    "$b/as/b6as" "$n.s" -o "$(basename "$f" .c).o" || exit 1
done
for o in brz uarea seg usermem switch besm6; do
    [ -e "$k/$o.o" ] || { echo "$k/$o.o is missing: run make"; exit 2; }
    cp "$k/$o.o" .
done
objs=""
for f in "$@" brz.o uarea.o seg.o usermem.o switch.o; do
    objs="$objs $(basename "$f" .c | sed 's/\.o$//').o"
done
"$b/ar/b6ar" cr libunix.a $objs && "$b/ranlib/b6ranlib" libunix.a || exit 1
rt=$(cachevar B6RUNTIME_LIB)
"$b/ld/b6ld" besm6.o libunix.a "$root/build/cmd/ccom/lib/libccom.a" -o unix \
    -L"$(dirname "$rt")" -lruntime || exit 1
"$b/nm/b6nm" -n unix >unix.nm
echo
echo "b6cc:"; "$b/size/b6size" -w "$k/unix"
echo "ccom:"; "$b/size/b6size" -w unix
"$b/size/b6size" -w "$k/unix" unix | awk 'NR == 2 { for (i = 1; i <= 5; i++) a[i] = $i }
    NR == 3 { printf "ccom - b6cc: const %+d, text %+d, data %+d, bss %+d, all %+d words\n",
              $1 - a[1], $2 - a[2], $3 - a[3], $4 - a[4], $5 - a[5]
              printf "below KEND (054000 = 22528): b6cc %d, ccom %d\n", 22528 - a[5], 22528 - $5 }'
echo
# Text alone: b6cc makes an uninitialized variable a common, which its .o does
# not count, and ccom puts it in the module's data.
echo "per file, text words: b6cc, ccom, difference"
for f in "$@"; do
    o=$(basename "$f" .c).o
    "$b/size/b6size" -w "$k/$o" "$o" | awk -v f="$f" 'NR == 2 { a = $2 } NR == 3 { print a, $2, $2 - a, f }'
done | sort -k3 -n | awk '{ printf "  %-14s %6d %6d %+6d\n", $4, $1, $2, $3; s1 += $1; s2 += $2 }
    END { printf "  %-14s %6d %6d %+6d\n", "all C", s1, s2, s2 - s1 }'
