# Copyright (C) 2011, 2012, 2013 The uOFW team
# See the file COPYING for copying permission.

# The original is written in assembly, too.

#include "common_asm.h"

    .text
    .set noat
    .set noreorder

##
# Replaces sceGeListUpdateStallAddr() in a patched game (Gensou Suikoden I & II).
# s32 sceGe_lazy_31129B95(s32 dlId, void *stall)
# While the same display list gets new stall addresses, only g_lazy.stall is updated; the real function runs on
# every g_lazy.max-th (100) call, for another list and for stall == NULL.
##
    .align 6
/* Subroutine sceGe_lazy_31129B95 - Address 0x00000140 */
    .global sceGe_lazy_31129B95
    .type sceGe_lazy_31129B95, @function
    .ent sceGe_lazy_31129B95
sceGe_lazy_31129B95:
    lui         $at, %hi(g_lazy)
    lw          $v0, %lo(g_lazy)($at)
    bne         $a0, $v0, .Lsend
     nop
    beqz        $a1, .Lsend
     sw          $a1, %lo(g_lazy + 4)($at)
    lw          $v1, %lo(g_lazy + 8)($at)
    lw          $a2, %lo(g_lazy + 12)($at)
    addiu       $v1, $v1, 1
    sw          $v1, %lo(g_lazy + 8)($at)
    sltu        $v1, $v1, $a2
    beqz        $v1, .Lsend
     nop
    jr          $ra
     move        $v0, $zero
.Lsend:
    addiu       $sp, $sp, -16
    sw          $a0, 0($sp)
    sw          $a1, 4($sp)
    bltz        $v0, .Lupdate
     sw          $ra, 8($sp)
    lw          $a3, %lo(g_lazy + 4)($at)
.Lresetlast:
    ll          $a2, %lo(g_lazy)($at)
    bne         $a2, $v0, .Lupdate
     li          $v1, -1
    sc          $v1, %lo(g_lazy)($at)
    beqz        $v1, .Lresetlast
     nop
    move        $a0, $a2
    jal         sub_00000208
     move        $a1, $a3
    lw          $a0, 0($sp)
    lw          $a1, 4($sp)
.Lupdate:
    jal         sub_00000208
     nop
    bltz        $v0, .Lend
     nop
    lw          $a0, 0($sp)
    lui         $at, %hi(g_lazy)
.Lsetlazy:
    ll          $v1, %lo(g_lazy)($at)
    bgez        $v1, .Lend
     move        $v1, $a0
    sc          $v1, %lo(g_lazy)($at)
    beqz        $v1, .Lsetlazy
     nop
    lw          $a1, 4($sp)
    sw          $a1, %lo(g_lazy + 4)($at)
    sw          $zero, %lo(g_lazy + 8)($at)
.Lend:
    lw          $ra, 8($sp)
    jr          $ra
     addiu       $sp, $sp, 16
    .end sceGe_lazy_31129B95
    .size sceGe_lazy_31129B95, . - sceGe_lazy_31129B95

##
# The syscall instruction is patched at runtime by ge.prx to run sceGeListUpdateStallAddr() and
# has a cache line of its own.
##
/* Subroutine sub_00000208 - Address 0x00000208 */
    .global sub_00000208
    .type sub_00000208, @function
    .ent sub_00000208
sub_00000208:
    jr          $ra
     syscall     0x0
    .end sub_00000208
    .size sub_00000208, . - sub_00000208
