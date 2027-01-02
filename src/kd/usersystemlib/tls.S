# Copyright (C) 2011, 2012, 2013 The uOFW team
# See the file COPYING for copying permission.

# The original is written in assembly, too.

#include "common_asm.h"

/* SceThread */
#define THREAD_UNK196       196

    .text
    .set noat
    .set noreorder

##
# Kernel_Library_FA835CDE
# void *sceKernelGetTlsAddr(SceUID uid)
# $k0 is the thread control block. The address is allocated at the first call.
##
    .align 6
/* Subroutine sceKernelGetTlsAddr - Address 0x000004C0 */
    .global sceKernelGetTlsAddr
    .type sceKernelGetTlsAddr, @function
    .ent sceKernelGetTlsAddr
sceKernelGetTlsAddr:
    beqz        $k0, .Lnull
     mfic        $v0, $0
    beqz        $v0, .Lnull
     lw          $v0, THREAD_UNK196($k0)
    bnez        $v0, .Lnull
     ext         $v0, $a0, 3, 4
    bltz        $a0, .Lnull
     addiu       $v0, $v0, 16
    sll         $v0, $v0, 2
    addu        $v0, $v0, $k0
    lw          $v0, 0($v0)
    beqz        $v0, .Lalloc
     nop
    jr          $ra
     nop
.Lalloc:
    addiu       $sp, $sp, -16
    sw          $ra, 4($sp)
    move        $a1, $sp
    jal         _sceKernelAllocateTlspl
     move        $a2, $zero
    bltzl       $v0, .Lallocend
     move        $v0, $zero
    lw          $v0, 0($sp)
.Lallocend:
    lw          $ra, 4($sp)
    jr          $ra
     addiu       $sp, $sp, 16
    /* In an interrupt, with interrupts disabled or for a bad id. */
.Lnull:
    jr          $ra
     move        $v0, $zero
    .end sceKernelGetTlsAddr
    .size sceKernelGetTlsAddr, . - sceKernelGetTlsAddr
