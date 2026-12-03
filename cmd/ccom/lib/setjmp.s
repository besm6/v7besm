// setjmp and longjmp for programs that contain code from ccom, which keeps
// things in r1..r5 where b6cc and libc's pair keep nothing.  libccom.a is
// searched before libc.a, so these serve the whole program.
//
// The eight words of a jmp_buf: r15 << 15 | r13, then r1 .. r7.
//
    .text
    .globl setjmp, longjmp
setjmp:
    ati 14
    ita 15
    asn 64-15
 15 atx
    ita 13
 15 aox
 14 atx
    ita 1
 14 atx 1
    ita 2
 14 atx 2
    ita 3
 14 atx 3
    ita 4
 14 atx 4
    ita 5
 14 atx 5
    ita 6
 14 atx 6
    ita 7
 14 atx 7
    xta
 13 uj

longjmp:
 15 wtc -1
 14 vtm
 15 atx                 // val
 14 wtc
 13 vtm
 14 xta
    asn 64+15
    ati 12              // the stack to return to
 14 wtc 1
  1 vtm
 14 wtc 2
  2 vtm
 14 wtc 3
  3 vtm
 14 wtc 4
  4 vtm
 14 wtc 5
  5 vtm
 14 wtc 6
  6 vtm
 14 wtc 7
  7 vtm
 15 xta
 12 mtj 15
    ntr 7
    aox                 // omega logical, for the test of val
    u1a ljgo
    xta #01
ljgo:
 13 uj
