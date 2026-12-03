// Stepping and ordering fat char pointers, faster than b$pinc, b$pdec and
// b$pdiff.  c$inc, c$dec: A = the pointer.  c$cmp: p on the stack, q in A; the
// sign of the result is that of p - q, and no more than that.
//
    .text
    .globl c$inc, c$dec, c$cmp
// Fat ++: the offset goes down by one; past 0 the borrow clears the marker.
// With the marker still there it is done.  Leaves omega multiplicative: a
// condition must follow with an operation of its own.
c$inc:
    arx #07377777777777777
 13 uza
    arx #03000000000000001
 13 uj
// Fat --: three up, two down; from 5 the carry clears the marker.  Omega as
// after c$inc.
c$dec:
    arx #01400000000000000
    u1a decw
    arx #06777777777777777
 13 uj
decw:
    arx #03777777777777776
 13 uj
// Fat p ? q: 8 * word - offset of each, subtracted.
c$cmp:
 15 atx
    asn 64+44
    aax #7
 15 atx
 15 xta -2
    asn 64-3
    aax #0777770
 15 a-x
 15 atx
 15 xta -3
    asn 64+44
    aax #7
 15 atx
 15 xta -4
    asn 64-3
    aax #0777770
 15 a-x
 15 a-x -1
 15 utm -3
    aox
 13 uj
