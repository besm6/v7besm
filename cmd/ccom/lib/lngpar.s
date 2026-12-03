// c$lngpar: stream a wide struct argument onto the stack.
// A = the word to push first, r14 = the first word to load, r12 = -K.
// Pushes A and [r14] .. [r14+K-1], and leaves [r14+K] in A.
//
    .text
    .globl c$lngpar
c$lngpar:
 14 xts
 14 utm 1
 12 vlm c$lngpar
 13 uj
