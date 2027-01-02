# Copyright (C) 2011, 2012, 2013 The uOFW team
# See the file COPYING for copying permission.

# The original is written in assembly, too.

#include "common_asm.h"

/* SceThread */
#define THREAD_ID           192
#define THREAD_STACK_BOTTOM 200

    .text
    .set noat
    .set noreorder

##
# Kernel_Library_293B45B8
# s32 sceKernelGetThreadId(void)
##
    .align 6
/* Subroutine sceKernelGetThreadId - Address 0x00000240 */
    .global sceKernelGetThreadId
    .type sceKernelGetThreadId, @function
    .ent sceKernelGetThreadId
sceKernelGetThreadId:
    lui         $at, %hi(g_thread)
    lw          $at, %lo(g_thread)($at)
    beqz        $at, .Lininterrupt
     nop
    jr          $ra
     lw          $v0, THREAD_ID($at)
    .end sceKernelGetThreadId
    .size sceKernelGetThreadId, . - sceKernelGetThreadId

##
# Kernel_Library_D13BDE95
# s32 _sceKernelCheckThreadStack(void)
# The space left on the stack. With less than 64 bytes (or in an interrupt) ThreadManForUser has to answer.
##
/* Subroutine _sceKernelCheckThreadStack - Address 0x00000258 */
    .global _sceKernelCheckThreadStack
    .type _sceKernelCheckThreadStack, @function
    .ent _sceKernelCheckThreadStack
_sceKernelCheckThreadStack:
    lui         $at, %hi(g_thread)
    lw          $at, %lo(g_thread)($at)
    beqz        $at, .Lkernelcheck
     nop
    lw          $v0, THREAD_STACK_BOTTOM($at)
    subu        $v0, $sp, $v0
    slti        $at, $v0, 64
    bnez        $at, .Lkernelcheck
     nop
    jr          $ra
     nop
.Lkernelcheck:
    j           sceKernelCheckThreadStack
     nop
    /* SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT */
.Lininterrupt:
    lui         $v0, 0x8002
    ori         $v0, $v0, 0x64
    jr          $ra
     nop
    .end _sceKernelCheckThreadStack
    .size _sceKernelCheckThreadStack, . - _sceKernelCheckThreadStack
