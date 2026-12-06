#!/bin/sh
# Build the native compiler out of its own units, with b6ccom.
#
#   native.sh <build directory> <output directory> [object ...]
#
# Leaves each unit's source, .s and .o there, and ccom, and ccom1 and ccom2,
# its two passes.  Objects named replace the library's members of the same
# names.
root=$(cd "$(dirname "$0")/../.." && pwd)
bld=$(cd "$1" && pwd) dir=$(cd "$2" && pwd)
shift 2
b=$bld/cmd
for u in lex out types expr gen parse stmt cgstmt decl work workmain irw main1 irr; do
    sh "$root/cmd/ccom/unit.sh" $u >"$dir/$u.p2c" || exit 1
    "$b/ccom/b6ccom" "$dir/$u.p2c" "$dir/$u.s" || exit 1
    "$b/as/b6as" "$dir/$u.s" -o "$dir/$u.o" || exit 1
done
cd "$dir" || exit 1
"$b/ld/b6ld" "$bld/lib/libc/crt0.o" workmain.o work.o decl.o cgstmt.o stmt.o parse.o gen.o expr.o types.o out.o lex.o "$@" -o ccom \
    "$b/ccom/lib/libccom.a" -L"$bld/lib/libc" -L"${B6LIBDIR:-$HOME/.local/share/besm6/lib}" -lc -lruntime
"$b/ld/b6ld" "$bld/lib/libc/crt0.o" main1.o work.o decl.o stmt.o parse.o expr.o types.o lex.o irw.o "$@" -o ccom1 \
    "$b/ccom/lib/libccom.a" -L"$bld/lib/libc" -L"${B6LIBDIR:-$HOME/.local/share/besm6/lib}" -lc -lruntime
"$b/ld/b6ld" "$bld/lib/libc/crt0.o" irr.o cgstmt.o gen.o types.o out.o "$@" -o ccom2 \
    "$b/ccom/lib/libccom.a" -L"$bld/lib/libc" -L"${B6LIBDIR:-$HOME/.local/share/besm6/lib}" -lc -lruntime
