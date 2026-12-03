// Bytes through a fat char pointer.  c$ldb: A = the pointer, returns the byte.
// c$stb: the byte is on the stack and the pointer in A, the reverse of b$stb,
// because the compiler evaluates the value first.
//
    .text
    .globl c$ldb, c$stb
c$ldb:
 15 atx
    ati 14
 14 xta
 15 asx -1
 15 utm -1
    aax #0377
 13 uj
c$stb:
    ati 14              // the word's address
    asn 64+44
    aax #7
    ati 11              // the byte's number, from the right
 15 xta -1
    aax #0377
    utc left
 11 asx
 15 atx                 // byte, byte in place
 14 xta
    utc hole
 11 aax
 15 aox
 14 atx
 15 xta
    aax #0377           // the value of the assignment
 13 uj

    .data
left:
    .word 0'40
    .word 0'34
    .word 0'30
    .word 0'24
    .word 0'20
    .word 0'14
hole:
    .word 07777'7777'7777'7400
    .word 07777'7777'7760'0377
    .word 07777'7777'0017'7777
    .word 07777'7400'7777'7777
    .word 07760'0377'7777'7777
    .word 00017'7777'7777'7777
