// c$nw: P2C's malloc(words).  r14 = the size, returns a plain word address.
//
    .text
    .globl c$nw
c$nw:
    its 13
    its 14              // junk, return address; A = words
 14 vtm -1
 13 vjm ccnew
 15 atx                 // ... block
 15 xta -2
    ati 13
 15 xta -1
 15 utm -3
 13 uj
