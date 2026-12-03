// c$tr: the real in A as an integer, truncated toward zero.
//
    .text
    .globl c$tr
c$tr:
    ntr 3
 15 atx                 // for its sign
    amx #0'64           // |value|, fraction gone
 15 avx                 // the sign back
    aex #0'64           // the integer exponent off
 13 uj
