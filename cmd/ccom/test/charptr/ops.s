// The two formats of `char *' measured against each other: see run.sh.
// fat<op> has the word address and the offset in the exponent, flat<op> is a
// byte index.  Every one takes two words and returns one; null<op> is the frame.
//
    .text
    .globl fatload, fatinc, fatdec, fatstb, fatadd, fatcmp, fatsub, fatconv
    .globl nullop, flatload, flatinc, flatdec, flatstb, flatadd, flatcmp, flatsub, flatconv
// Common shape: args a, b in memory at r6, 6+1; r14 = -2.

nullop:
    its 13
 13 vjm b$save
    uj b$ret

// *p, inline
fatload:
    its 13
 13 vjm b$save
  6 wtc
    xta
  6 asx
    aax #0377
    uj b$ret
flatload:
    its 13
 13 vjm b$save
  6 xta
 13 vjm l$ldb
    uj b$ret

// ++p
fatinc:
    its 13
 13 vjm b$save
  6 xta
 13 vjm c$inc
    uj b$ret
flatinc:
    its 13
 13 vjm b$save
  6 xta
    a+x #1
    aox
    uj b$ret

// --p
fatdec:
    its 13
 13 vjm b$save
  6 xta
 13 vjm c$dec
    uj b$ret
flatdec:
    its 13
 13 vjm b$save
  6 xta
    a-x #1
    aox
    uj b$ret

// *p = c
fatstb:
    its 13
 13 vjm b$save
  6 xta
  6 xts 1
 13 vjm b$stb
    uj b$ret
flatstb:
    its 13
 13 vjm b$save
  6 xta 1
  6 xts
 14 vtm
 11 vtm c$08
 13 vjm c$star
    ntr 7
    uj b$ret

// p + n
fatadd:
    its 13
 13 vjm b$save
  6 xta
  6 xts 1
 13 vjm b$padd
    uj b$ret
flatadd:
    its 13
 13 vjm b$save
  6 xta
  6 a+x 1
    aox
    uj b$ret

// p < q as the sign of the difference
fatcmp:
    its 13
 13 vjm b$save
  6 xta
  6 xts 1
 13 vjm c$cmp
    uj b$ret
flatcmp:
    its 13
 13 vjm b$save
  6 xta
  6 a-x 1
    aox
    uj b$ret

// p - q
fatsub:
    its 13
 13 vjm b$save
  6 xta
  6 xts 1
 13 vjm b$pdiff
    uj b$ret
flatsub:
    its 13
 13 vjm b$save
  6 xta
  6 a-x 1
    aox
    uj b$ret

// (char *)wordptr
fatconv:
    its 13
 13 vjm b$save
  6 xta
    aox #0'64
    uj b$ret
flatconv:
    its 13
 13 vjm b$save
  6 xta
    a*x #04000000000000006
    yta 64
    uj b$ret

// Flat load: one multiply by 1/6 gives the word in A and, in the top of Y, a
// fraction telling the byte.
l$ldb:
    ntr 3
    aox #0'64
    a*x #04002525252525253
    ati 14
    yta 64
    asn 64+37
    aax #7
    ati 11
 14 xta
    utc sh
 11 asx
    aax #0377
 13 uj
    .data
sh: .word 06400000000000000, 06000000000000000, 05400000000000000, 0
    .word 05000000000000000, 04400000000000000, 04000000000000000, 0
