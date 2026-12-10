// Routine entry and exit for the code ccom generates.
//
//      its 13              ; push the last argument, A = return address
//   13 vjm c$K             ; K = nesting level 2..5; c$zK without parameters
//   15 utm locals
//    1 vtm .Lglob          ; level 2 only
//
// Entered with r14 = -(words passed); c$zK, c$22 and c$23 set it themselves,
// to -1, -2 and -3, for a routine whose callers leave the count out.  Leaves r6 = the first argument,
// rK = the first local, R = 7.  Below the locals stand the saved registers:
//
//      arg 1 .. arg n, r13, r6, r5, r4, r3, r2, r1 / locals
//
// Without parameters the garbage `its 13' pushed stands in for an argument,
// as in b$save0.  `uj c$rK' returns A, restores all seven and pops the
// arguments.  r7 is never touched.
//
    .text
    .globl c$z2, c$z3, c$z4, c$z5, c$2, c$3, c$4, c$5, c$22, c$23
    .globl c$r2, c$r3, c$r4, c$r5
c$23:
 14 vtm -3
    uj c$2
c$22:
 14 vtm -2
    uj c$2
c$z2:
 14 vtm -1
c$2:
 11 vtm s2
    uj save
c$z3:
 14 vtm -1
c$3:
 11 vtm s3
    uj save
c$z4:
 14 vtm -1
c$4:
 11 vtm s4
    uj save
c$z5:
 14 vtm -1
c$5:
 11 vtm s5
save:
 15 j+m 14
    its 6
    its 5
    its 4
    its 3
    its 2
    its 1
    its
 14 mtj 6
    ntr 7
 11 uj
s2:
 15 mtj 2
 13 uj
s3:
 15 mtj 3
 13 uj
s4:
 15 mtj 4
 13 uj
s5:
 15 mtj 5
 13 uj

c$r2:
  2 mtj 14
    uj ret
c$r3:
  3 mtj 14
    uj ret
c$r4:
  4 mtj 14
    uj ret
c$r5:
  5 mtj 14
ret:
  6 mtj 11
 14 mtj 15
 14 stx -8              // the result goes to the last argument's slot ...
    sti 1
    sti 2
    sti 3
    sti 4
    sti 5
    sti 6
    sti 13              // ... and comes back here
 11 mtj 15
    ntr 7
 13 uj
