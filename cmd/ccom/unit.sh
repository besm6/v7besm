#!/bin/sh
# One of the compiler's own compilation units, as the compiler reads it.
#
#   unit.sh lex|out|types|expr|gen|parse|stmt|cgstmt|decl|work|irw|irr|main1 >file.p2c
#
# It is the unit preprocessed: defs.h and the headers of the other units it
# uses, and <besm6.h> from B6INCDIR, where the C compiler installed it.  B6CPP
# names the preprocessor, the build tree's b6cpp otherwise.
cd "$(dirname "$0")" || exit 1
exec "${B6CPP:-../../build/cmd/cpp/b6cpp}" \
    -I"${B6INCDIR:-$HOME/.local/share/besm6/include}" "$1.p2c"
