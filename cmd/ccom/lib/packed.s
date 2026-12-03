// Elements of packed arrays with a variable index: c$ldar loads a right
// justified element, c$rr a left justified one, c$star stores.
// A = the index, r14 = the array, r11 = its width table (width.s); c$star's
// value is on the stack, and is popped.
//
    .text
    .globl c$ldar, c$rr, c$star
c$ldar:
 12 vtm ldar
    uj split
c$rr:
 12 vtm rr
    uj split
c$star:
 12 vtm star
split:                  // r14 += index / n, r10 = index % n
    ntr 3
    aox #0'64
 15 atx
 11 a*x
    ati 10
 10 j+m 14
 11 a*x 1
    yta 64
 15 x-a
    ati 10
 12 uj
ldar:
 14 xta
 10 utc
 11 asx 5
 11 aax 2
 13 uj
rr:
 14 xta
 10 utc
 11 asx 5
 11 wtc 3
    asx -2
    yta
 13 uj
star:
 15 xta -1
 11 wtc 3
 10 asx
 15 atx -1
 14 aex
 11 wtc 4
 10 aax
 15 aex
 14 atx
 13 uj
