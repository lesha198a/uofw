# Copyright (C) 2011, 2012, 2013 The uOFW team
# See the file COPYING for copying permission.

# The original is written in assembly, too.

#include "common_asm.h"

    .text
    .set noat
    .set noreorder

##
# Kernel_Library_1839852A
# void *sceKernelMemcpy(void *dst, const void *src, SceSize size)
# Full cache lines of the destination are created in the cache ("cache 0x18") and not read from memory first. Only
# for 128 bytes and more, and only if the destination is in user space (the upper 3 bits are 0).
##
    .align 6
/* Subroutine sceKernelMemcpy - Address 0x00000540 */
    .global sceKernelMemcpy
    .type sceKernelMemcpy, @function
    .ent sceKernelMemcpy
sceKernelMemcpy:
    move        $t2, $a1
    move        $v1, $a0
    beq         $a0, $a1, .Lcpyend
     addu        $t3, $a0, $a2
    sltiu       $a3, $a2, 8
    beqz        $a3, .Lcpylarge
     andi        $a3, $a0, 0x3
.Lcpytail:
    beq         $v1, $t3, .Lcpyend
     nop
.Lcpybyte:
    lbu         $t4, 0($t2)
    sb          $t4, 0($v1)
    addiu       $v1, $v1, 1
    bne         $v1, $t3, .Lcpybyte
     addiu       $t2, $t2, 1
.Lcpyend:
    jr          $ra
     move        $v0, $a0
.Lcpylarge:
    bnezl       $a3, .Lcpyaligndst
     li          $v1, 4
.Lcpydstaligned:
    move        $a1, $v1
    ins         $a1, $zero, 0, 29
    bnez        $a1, .Lcpywords
     sltiu       $a3, $a2, 128
    bnez        $a3, .Lcpywords
     addiu       $a1, $v1, 63
    andi        $a2, $t2, 0x3
    bnez        $a2, .Lcpyunaligned
     ins         $a1, $zero, 0, 6
    beql        $a1, $v1, .Lcpylines
     move        $a1, $t3
.Lcpyheadword:
    lw          $at, 0($t2)
    addiu       $t2, $t2, 4
    addiu       $v1, $v1, 4
    bne         $v1, $a1, .Lcpyheadword
     sw          $at, -4($v1)
    move        $a1, $t3
.Lcpylines:
    ins         $a1, $zero, 0, 6
.Lcpyline:
    cache       0x18, 0($v1)
    lw          $at, 0($t2)
    lw          $a3, 4($t2)
    lw          $t0, 8($t2)
    lw          $t1, 12($t2)
    sw          $at, 0($v1)
    sw          $a3, 4($v1)
    sw          $t0, 8($v1)
    sw          $t1, 12($v1)
    lw          $at, 16($t2)
    lw          $a3, 20($t2)
    lw          $t0, 24($t2)
    lw          $t1, 28($t2)
    sw          $at, 16($v1)
    sw          $a3, 20($v1)
    sw          $t0, 24($v1)
    sw          $t1, 28($v1)
    lw          $at, 32($t2)
    lw          $a3, 36($t2)
    lw          $t0, 40($t2)
    lw          $t1, 44($t2)
    sw          $at, 32($v1)
    sw          $a3, 36($v1)
    sw          $t0, 40($v1)
    sw          $t1, 44($v1)
    lw          $at, 48($t2)
    lw          $a3, 52($t2)
    lw          $t0, 56($t2)
    lw          $t1, 60($t2)
    sw          $at, 48($v1)
    sw          $a3, 52($v1)
    addiu       $v1, $v1, 64
    sw          $t0, -8($v1)
    addiu       $t2, $t2, 64
    bne         $v1, $a1, .Lcpyline
     sw          $t1, -4($v1)
.Lcpylinesend:
    beq         $a1, $t3, .Lcpyend
     nop
    move        $v1, $a1
.Lcpywords:
    move        $a2, $t3
    ins         $a2, $zero, 0, 2
    beq         $v1, $a2, .Lcpywordsend
     move        $a1, $v1
.Lcpyword:
    addiu       $a1, $a1, 4
    lwl         $t1, 3($t2)
    lwr         $t1, 0($t2)
    addiu       $t2, $t2, 4
    bne         $a1, $a2, .Lcpyword
     sw          $t1, -4($a1)
.Lcpywordsend:
    j           .Lcpytail
     move        $v1, $a1
.Lcpyunaligned:
    beql        $a1, $v1, .Lcpyunlines
     move        $a1, $t3
.Lcpyunheadword:
    lwl         $at, 3($t2)
    lwr         $at, 0($t2)
    addiu       $t2, $t2, 4
    addiu       $v1, $v1, 4
    bne         $v1, $a1, .Lcpyunheadword
     sw          $at, -4($v1)
    move        $a1, $t3
.Lcpyunlines:
    ins         $a1, $zero, 0, 6
.Lcpyunline:
    cache       0x18, 0($v1)
    lwl         $at, 3($t2)
    lwr         $at, 0($t2)
    lwl         $a3, 7($t2)
    lwr         $a3, 4($t2)
    lwl         $t0, 11($t2)
    lwr         $t0, 8($t2)
    lwl         $t1, 15($t2)
    lwr         $t1, 12($t2)
    sw          $at, 0($v1)
    sw          $a3, 4($v1)
    sw          $t0, 8($v1)
    sw          $t1, 12($v1)
    lwl         $at, 19($t2)
    lwr         $at, 16($t2)
    lwl         $a3, 23($t2)
    lwr         $a3, 20($t2)
    lwl         $t0, 27($t2)
    lwr         $t0, 24($t2)
    lwl         $t1, 31($t2)
    lwr         $t1, 28($t2)
    sw          $at, 16($v1)
    sw          $a3, 20($v1)
    sw          $t0, 24($v1)
    sw          $t1, 28($v1)
    lwl         $at, 35($t2)
    lwr         $at, 32($t2)
    lwl         $a3, 39($t2)
    lwr         $a3, 36($t2)
    lwl         $t0, 43($t2)
    lwr         $t0, 40($t2)
    lwl         $t1, 47($t2)
    lwr         $t1, 44($t2)
    sw          $at, 32($v1)
    sw          $a3, 36($v1)
    sw          $t0, 40($v1)
    sw          $t1, 44($v1)
    lwl         $at, 51($t2)
    lwr         $at, 48($t2)
    lwl         $a3, 55($t2)
    lwr         $a3, 52($t2)
    lwl         $t0, 59($t2)
    lwr         $t0, 56($t2)
    lwl         $t1, 63($t2)
    lwr         $t1, 60($t2)
    sw          $at, 48($v1)
    sw          $a3, 52($v1)
    addiu       $v1, $v1, 64
    sw          $t0, -8($v1)
    addiu       $t2, $t2, 64
    bne         $v1, $a1, .Lcpyunline
     sw          $t1, -4($v1)
    j           .Lcpylinesend
     nop
.Lcpyaligndst:
    subu        $t0, $v1, $a3
    lwl         $at, 3($a1)
    lwr         $at, 0($a1)
    swr         $at, 0($a0)
    addu        $t2, $a1, $t0
    j           .Lcpydstaligned
     addu        $v1, $a0, $t0
    .end sceKernelMemcpy
    .size sceKernelMemcpy, . - sceKernelMemcpy

##
# Kernel_Library_A089ECA4
# void *sceKernelMemset(void *dst, s32 val, SceSize size)
# With the same use of the cache as sceKernelMemcpy(), for more than 256 bytes.
##
/* Subroutine sceKernelMemset - Address 0x000007B8 */
    .global sceKernelMemset
    .type sceKernelMemset, @function
    .ent sceKernelMemset
sceKernelMemset:
    sltiu       $a3, $a2, 8
    beqz        $a3, .Lsetlarge
     addu        $v1, $a0, $a2
    beq         $a0, $v1, .Lsetend
     move        $v0, $a0
.Lsetbyte:
    addiu       $v0, $v0, 1
    bne         $v0, $v1, .Lsetbyte
     sb          $a1, -1($v0)
.Lsetend:
    jr          $ra
     move        $v0, $a0
.Lsetlarge:
    addiu       $t0, $a0, 3
    move        $a3, $t0
    ins         $a1, $a1, 8, 8
    ins         $a3, $zero, 0, 2
    beq         $a3, $a0, .Lsethead
     ins         $a1, $a1, 16, 16
    swr         $a1, 0($a0)
    subu        $t1, $a3, $a0
    subu        $a2, $a2, $t1
.Lsethead:
    andi        $t2, $v1, 0x3
    beqzl       $t2, .Lsetdstaligned
     move        $v1, $t0
    swl         $a1, -1($v1)
    move        $v1, $t0
.Lsetdstaligned:
    ins         $v1, $zero, 0, 29
    bnez        $v1, .Lsetwords
     ins         $a2, $zero, 0, 2
    sltiu       $t0, $a2, 257
    bnez        $t0, .Lsetwords
     addiu       $t0, $a3, 63
    ins         $t0, $zero, 0, 6
    beq         $t0, $a3, .Lsetrest
     addu        $a2, $a3, $a2
    subu        $t5, $t0, $a3
    andi        $t4, $t5, 0x4
    bnez        $t4, .Lsetheadodd
     addu        $v0, $a3, $t5
.Lsetheadword:
    sw          $a1, 0($a3)
    addiu       $a3, $a3, 8
.Lsetheadnext:
    bne         $a3, $v0, .Lsetheadword
     sw          $a1, -4($a3)
.Lsetrest:
    andi        $v1, $a2, 0x3F
    beqz        $v1, .Lsetline
     nop
    subu        $a2, $a2, $v1
    andi        $t6, $v1, 0x4
    move        $a3, $a2
    bnez        $t6, .Lsetrestodd
     addu        $v1, $a2, $v1
.Lsetrestword:
    sw          $a1, 0($a3)
    addiu       $a3, $a3, 8
.Lsetrestnext:
    bne         $a3, $v1, .Lsetrestword
     sw          $a1, -4($a3)
.Lsetline:
    cache       0x18, 0($t0)
    sw          $a1, 0($t0)
    sw          $a1, 4($t0)
    sw          $a1, 8($t0)
    sw          $a1, 12($t0)
    sw          $a1, 16($t0)
    sw          $a1, 20($t0)
    sw          $a1, 24($t0)
    sw          $a1, 28($t0)
    sw          $a1, 32($t0)
    sw          $a1, 36($t0)
    sw          $a1, 40($t0)
    sw          $a1, 44($t0)
    sw          $a1, 48($t0)
    sw          $a1, 52($t0)
    sw          $a1, 56($t0)
    addiu       $t0, $t0, 64
    bne         $t0, $a2, .Lsetline
     sw          $a1, -4($t0)
    j           .Lsetend
     nop
.Lsetrestodd:
    j           .Lsetrestnext
     addiu       $a3, $a2, 4
.Lsetheadodd:
    j           .Lsetheadnext
     addiu       $a3, $a3, 4
.Lsetwords:
    andi        $t3, $a2, 0x4
    move        $v1, $a3
    bnez        $t3, .Lsetwordodd
     addu        $a2, $a3, $a2
.Lsetword:
    sw          $a1, 0($v1)
    addiu       $v1, $v1, 8
.Lsetwordnext:
    bne         $v1, $a2, .Lsetword
     sw          $a1, -4($v1)
    j           .Lsetend
     nop
.Lsetwordodd:
    j           .Lsetwordnext
     addiu       $v1, $a3, 4
    .end sceKernelMemset
    .size sceKernelMemset, . - sceKernelMemset
