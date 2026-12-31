#include "common_asm.h"

/* Subroutine suspendIntr - Address 0x00011E40 */
    .globl suspendIntr
suspendIntr:
    mfic $v0, $0
    mtic $zr, $0
    beqz $v0, end
    nop
    nop

wait:
    nop
    nop
    nop
    nop

end:
    jr $ra
    nop
    sync
    nop

/* Subroutine resumeIntr - Address 0x00011E74 */
    .globl resumeIntr
resumeIntr:
    mtic $a0, $0
    j wait
    nop


