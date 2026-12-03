// Multiword values: p$eq is 1 when [r12] and [r14] are equal, p$ge when the
// first is not below the second as a string of unsigned words, 0 otherwise.
// r11 = 1 - words.
//
    .text
    .globl p$eq, p$ge
p$eq:
 12 xta
 14 aex
    u1a no
 12 utm 1
 14 utm 1
 11 vlm p$eq
yes:
    xta #1
 13 uj
p$ge:
 12 xta
 14 aex
    u1a differ
 12 utm 1
 14 utm 1
 11 vlm p$ge
    uj yes
differ:
 12 xta
    aex #07777777777777777
 14 arx
    u1a no
    uj yes
no:
    xta
 13 uj
