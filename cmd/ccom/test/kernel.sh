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
root=$(cd "$(dirname "$0")/../../.." && pwd)
b=$root/build/cmd
tmp=$(mktemp -d) || exit 2
[ -n "$KEEP" ] && echo "$tmp" || trap 'rm -rf "$tmp"' EXIT
if [ $# -eq 0 ]; then
    set -- $(sed -n '/^set(KSRC/,/)/p' "$root/kernel/CMakeLists.txt" |
             tr ' ' '\n' | grep '\.c$')
fi
export B6CPP="$b/cpp/b6cpp"
export B6CCOMERR="$root/cmd/ccom/ccom.err"
if [ -n "$NATIVE" ]; then
    mkdir "$tmp/nat" && sh "$root/cmd/ccom/native.sh" "$root/build" "$tmp/nat" >/dev/null || exit 2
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
