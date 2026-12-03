// c$mi: the signed low half of an integer product.  Called straight after
// `a*x', one operand having exponent 0100 and the other 0: the high half and
// the product's sign are in A, the low half in Y.  The mask is clear at bit 41
// only, so the sign stays A's and every other bit comes from Y.
//
    .text
    .globl c$mi
c$mi:
 15 atx
    yta 64
 15 aex -1
    aax #07757777777777777
 15 aex
 13 uj
