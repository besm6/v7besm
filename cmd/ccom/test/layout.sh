#!/bin/sh
# The b6cc layout cross-check, test/layout.p2c, run by hand until it passes:
#
#   layout.sh
root=$(cd "$(dirname "$0")/../../.." && pwd)
b=$root/build
lib=${B6LIBDIR:-$HOME/.local/share/besm6/lib}
exec sh "$root/cmd/ccom/test/run1.sh" "$b/cmd/ccom/b6ccom" "$b/cmd/as/b6as" "$b/cmd/ld/b6ld" \
    "$b/cmd/sim/b6sim" "$b/lib/libc/crt0.o" "$b/cmd/ccom/test/libsupport.a" \
    "$b/cmd/ccom/lib/libccom.a -L$b/lib/libc -L$lib -lc -lruntime" "$root/cmd/ccom/test/layout"
