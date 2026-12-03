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
 15 atx                 // byte, pointer
 15 xta -2              // A = the byte
 15 atx                 // byte, pointer, byte
 15 xta -2
 15 atx -3              // pointer, pointer, byte
 15 xta                 // A = the byte
 15 utm -1              // pointer
    uj b$stb            // pops it
