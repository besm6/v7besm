// Calls to libccom's helpers in the forms b6ccom emits, for cclib.c.
//
    .text
    .globl f0, f1, f3, regs, ldar, rr, star, ldb, stb, peq, pge, mi, tr, nw, lng

// int f0(void): 7, whatever is passed
f0:
    its 13
 13 vjm c$z2
 15 utm 3
    xta #7
    uj c$r2

// int f1(int a): a + 1
f1:
    its 13
 13 vjm c$2
 15 utm 3
  2 xta -8
    a+x #1
    uj c$r2

// int f3(int a, int b, int c): a nested g(x) returns 100a + 10b + c + x, x = 1000
f3:
    its 13
 13 vjm c$2
 15 utm 5
    xta #01750
 14 vtm -1
 13 vjm g
  2 atx
  2 xta
    uj c$r2
g:
    its 13
 13 vjm c$3
 15 utm 2
  2 xta -10             // f3's a: three arguments and seven saved words down
 15 atx
    xta #0144
 13 vjm b$mul
  3 atx
  2 xta -9
 15 atx
    xta #012
 13 vjm b$mul
  3 a+x
  2 a+x -8
  3 a+x -8
    uj c$r3

// int regs(void): 0 if f3 preserves r1..r7 and r15
regs:
    its 13
 13 vjm c$z2
 15 utm 1
 15 mtj 5
  1 vtm 0101
  3 vtm 0103
  4 vtm 0104
    xta #1
    xts #2
    xts #3
 14 vtm -3
 13 vjm f3
    ita 15
 15 atx
    ita 5
 15 aex
    u1a bad
    ita 1
    aex #0101
    u1a bad
    ita 3
    aex #0103
    u1a bad
    ita 4
    aex #0104
    u1a bad
    xta
    uj c$r2
bad:
    xta #1
    uj c$r2

// int ldar(int *a, int i): 8-bit element, right justified; rr: left justified
ldar:
    its 13
 13 vjm c$2
  2 wtc -9
 14 vtm
 11 vtm c$08
  2 xta -8
 13 vjm c$ldar
    uj c$r2
rr:
    its 13
 13 vjm c$2
  2 wtc -9
 14 vtm
 11 vtm c$08
  2 xta -8
 13 vjm c$rr
    uj c$r2
// int star(int *a, int i, int v)
star:
    its 13
 13 vjm c$2
 15 utm 1
  2 xta -8
 15 atx
  2 wtc -10
 14 vtm
 11 vtm c$08
  2 xta -9
 13 vjm c$star
    uj c$r2

// int ldb(char *p); int stb(char *p, int c)
ldb:
    its 13
 13 vjm c$2
  2 xta -8
 13 vjm c$ldb
    uj c$r2
stb:
    its 13
 13 vjm c$2
  2 xta -8
 15 atx
  2 xta -9
 13 vjm c$stb
    uj c$r2

// int peq(int *a, int *b), pge: three words
peq:
    its 13
 13 vjm c$2
  2 wtc -9
 12 vtm
  2 wtc -8
 14 vtm
 11 vtm -2
 13 vjm p$eq
    uj c$r2
pge:
    its 13
 13 vjm c$2
  2 wtc -9
 12 vtm
  2 wtc -8
 14 vtm
 11 vtm -2
 13 vjm p$ge
    uj c$r2

// int mi(int a, int b): the product as genFullExpr forms it
mi:
    its 13
 13 vjm c$2
  2 xta -9
    aex #0'40
  2 a*x -8
 13 vjm c$mi
    uj c$r2

// int tr(double x)
tr:
    its 13
 13 vjm c$2
  2 xta -8
 13 vjm c$tr
    uj c$r2

// int *nw(int words)
nw:
    its 13
 13 vjm c$2
  2 wtc -8
 14 vtm
 13 vjm c$nw
    uj c$r2

// int lng(int a, int *s): a + 2 s[0] + 4 s[1] + 8 s[2] from the stack
lng:
    its 13
 13 vjm c$2
 15 utm 1
  2 wtc -8
 14 vtm
 12 vtm -2
  2 xta -9
 13 vjm c$lngpar
 15 atx                 // a, s[0], s[1], s[2]
    asn 64-1
 15 a+x -2
    asn 64-1
 15 a+x -3
    asn 64-1
 15 a+x -4
 15 utm -4
    uj c$r2
