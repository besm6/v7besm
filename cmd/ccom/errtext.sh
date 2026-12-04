#!/bin/sh
# The error texts of ccom.err, "n text" a line, as pasmitxt()'s initializers:
#
#   errtext.sh ccom.err >errtext.inc
sed 's/^\([0-9]*\) \(.*\)$/{\1, "\2"},/' "$1"
