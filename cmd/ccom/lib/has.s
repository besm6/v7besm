// int has(unsigned set, int elt): whether bit elt of set is one, counted from
// the left, as P2C's set literals are.  0 for an elt outside 0..63.
//
    .text
    .globl has
has:
    ati 14
    aax #07777777777777700
    u1a none
    xta #04000000000000000
 14 asn 64
 15 aax
 13 uza
    xta #01
 13 uj
none:
 15 utm -1
    xta
 13 uj
