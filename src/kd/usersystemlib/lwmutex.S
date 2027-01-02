# Copyright (C) 2011, 2012, 2013 The uOFW team
# See the file COPYING for copying permission.

# The original is written in assembly, too.

#include "common_asm.h"

/* SceLwMutex */
#define LWMUTEX_LOCK_COUNT  0
#define LWMUTEX_THREAD      4
#define LWMUTEX_FLAGS       8 /* bit 9: recursive */
#define LWMUTEX_WAITING     12
#define LWMUTEX_ID          16

/* SceThread */
#define THREAD_ID           192
#define THREAD_UNK196       196

    .text
    .set noat
    .set noreorder

##
# Kernel_Library_DC692EE3
# s32 sceKernelTryLockLwMutex(SceLwMutex *mutex, s32 count)
# Every error of sceKernelTryLockLwMutex_600() becomes SCE_ERROR_KERNEL_MUTEX_LOCKED (0x800201C4). $ra is kept in
# $t4, which that function does not use.
##
    .align 6
/* Subroutine sceKernelTryLockLwMutex - Address 0x000002C0 */
    .global sceKernelTryLockLwMutex
    .type sceKernelTryLockLwMutex, @function
    .ent sceKernelTryLockLwMutex
sceKernelTryLockLwMutex:
    move        $t4, $ra
    jal         sceKernelTryLockLwMutex_600
     nop
    lui         $t0, 0x8002
    ori         $t0, $t0, 0x1C4
    move        $ra, $t4
    jr          $ra
     movn        $v0, $t0, $v0
    .end sceKernelTryLockLwMutex
    .size sceKernelTryLockLwMutex, . - sceKernelTryLockLwMutex

##
# Kernel_Library_37431849
# s32 sceKernelTryLockLwMutex_600(SceLwMutex *mutex, s32 count)
# If another thread has the mutex, $v1 is 1 as well: the lock functions below look at it.
##
/* Subroutine sceKernelTryLockLwMutex_600 - Address 0x000002E0 */
    .global sceKernelTryLockLwMutex_600
    .type sceKernelTryLockLwMutex_600, @function
    .ent sceKernelTryLockLwMutex_600
sceKernelTryLockLwMutex_600:
    lui         $at, %hi(g_thread)
    lw          $at, %lo(g_thread)($at)
    beqz        $at, .Lininterrupt
     lw          $t3, LWMUTEX_ID($a0)
    blez        $a1, .Lillegalcount
     lw          $t0, LWMUTEX_THREAD($a0)
    bltz        $t3, .Lnotfound
     lw          $t1, THREAD_ID($at)
    lw          $t2, LWMUTEX_FLAGS($a0)
    beq         $t0, $t1, .Lownmutex
     ext         $t2, $t2, 9, 1
    bnez        $t0, .Lislocked
     xori        $t3, $a1, 0x1
    movn        $t3, $zero, $t2
    bnez        $t3, .Lillegalcount
     nop
.Ltrylock:
    ll          $t2, LWMUTEX_THREAD($a0)
    bnez        $t2, .Lislocked
     move        $t0, $t1
    sc          $t0, LWMUTEX_THREAD($a0)
    beqz        $t0, .Ltrylock
     move        $v0, $zero
    jr          $ra
     sw          $a1, LWMUTEX_LOCK_COUNT($a0)
.Lownmutex:
    beqz        $t2, .Lnotrecursive
     lw          $t0, LWMUTEX_LOCK_COUNT($a0)
    addu        $t0, $t0, $a1
    bltz        $t0, .Loverflow
     move        $v0, $zero
    jr          $ra
     sw          $t0, LWMUTEX_LOCK_COUNT($a0)
    /* SCE_ERROR_KERNEL_LWMUTEX_LOCKED */
.Lislocked:
    lui         $v0, 0x8002
    ori         $v0, $v0, 0x1CB
    jr          $ra
     li          $v1, 1
    .end sceKernelTryLockLwMutex_600
    .size sceKernelTryLockLwMutex_600, . - sceKernelTryLockLwMutex_600

##
# Kernel_Library_1FC64E09
# s32 sceKernelLockLwMutexCB(SceLwMutex *mutex, s32 count, SceUInt *timeout)
##
/* Subroutine sceKernelLockLwMutexCB - Address 0x0000036C */
    .global sceKernelLockLwMutexCB
    .type sceKernelLockLwMutexCB, @function
    .ent sceKernelLockLwMutexCB
sceKernelLockLwMutexCB:
    lui         $a3, %hi(_sceKernelLockLwMutexCB)
    j           .Llock
     ori         $a3, $a3, %lo(_sceKernelLockLwMutexCB)
    .end sceKernelLockLwMutexCB
    .size sceKernelLockLwMutexCB, . - sceKernelLockLwMutexCB

##
# Kernel_Library_BEA46419
# s32 sceKernelLockLwMutex(SceLwMutex *mutex, s32 count, SceUInt *timeout)
# $a3 is the function of ThreadManForUser to jump to if the mutex is locked.
##
/* Subroutine sceKernelLockLwMutex - Address 0x00000378 */
    .global sceKernelLockLwMutex
    .type sceKernelLockLwMutex, @function
    .ent sceKernelLockLwMutex
sceKernelLockLwMutex:
    lui         $a3, %hi(_sceKernelLockLwMutex)
    addiu       $a3, $a3, %lo(_sceKernelLockLwMutex)
.Llock:
    lui         $at, %hi(g_thread)
    lw          $at, %lo(g_thread)($at)
    beqz        $at, .Lininterrupt
     mfic        $v0, $0
    beqz        $v0, .Lcannotwait
     lw          $v0, THREAD_UNK196($at)
    bnez        $v0, .Lcannotwait
     move        $t7, $ra
    jal         sceKernelTryLockLwMutex_600
     move        $v1, $zero
    movz        $a3, $t7, $v1
    jr          $a3
     move        $ra, $t7
    .end sceKernelLockLwMutex
    .size sceKernelLockLwMutex, . - sceKernelLockLwMutex

##
# Kernel_Library_15B6446B
# s32 sceKernelUnlockLwMutex(SceLwMutex *mutex, s32 count)
##
/* Subroutine sceKernelUnlockLwMutex - Address 0x000003B4 */
    .global sceKernelUnlockLwMutex
    .type sceKernelUnlockLwMutex, @function
    .ent sceKernelUnlockLwMutex
sceKernelUnlockLwMutex:
    lui         $at, %hi(g_thread)
    lw          $at, %lo(g_thread)($at)
    beqz        $at, .Lininterrupt
     lw          $t3, LWMUTEX_ID($a0)
    blez        $a1, .Lillegalcount
     lw          $t2, LWMUTEX_FLAGS($a0)
    bltz        $t3, .Lnotfound
     lw          $t0, LWMUTEX_THREAD($a0)
    ext         $t2, $t2, 9, 1
    xori        $t3, $a1, 0x1
    movn        $t3, $zero, $t2
    bnez        $t3, .Lillegalcount
     lw          $t1, THREAD_ID($at)
    bne         $t0, $t1, .Lunlocked
     lw          $t0, LWMUTEX_LOCK_COUNT($a0)
    subu        $t1, $t0, $a1
    blez        $t1, .Lunlockall
     nop
    sw          $t1, LWMUTEX_LOCK_COUNT($a0)
    jr          $ra
     move        $v0, $zero
.Lunlockall:
    bltz        $t1, .Lunderflow
     nop
    sw          $zero, LWMUTEX_LOCK_COUNT($a0)
    ll          $t2, LWMUTEX_WAITING($a0)
    bnez        $t2, .Lwakeup
     move        $t1, $zero
    sc          $t1, LWMUTEX_THREAD($a0)
    beqz        $t1, .Lwakeup
     nop
    jr          $ra
     move        $v0, $zero
.Lwakeup:
    sw          $t0, LWMUTEX_LOCK_COUNT($a0)
    j           _sceKernelUnlockLwMutex
     nop
    .end sceKernelUnlockLwMutex
    .size sceKernelUnlockLwMutex, . - sceKernelUnlockLwMutex

##
# Kernel_Library_3AD10D4D
# s32 sceKernelQueryLwMutexLockCount(SceLwMutex *mutex)
# 0 if the current thread does not have the mutex.
##
/* Subroutine sceKernelQueryLwMutexLockCount - Address 0x00000440 */
    .global sceKernelQueryLwMutexLockCount
    .type sceKernelQueryLwMutexLockCount, @function
    .ent sceKernelQueryLwMutexLockCount
sceKernelQueryLwMutexLockCount:
    lui         $at, %hi(g_thread)
    lw          $at, %lo(g_thread)($at)
    beqz        $at, .Lininterrupt
     lw          $t0, LWMUTEX_ID($a0)
    bltz        $t0, .Lnotfound
     lw          $t0, LWMUTEX_THREAD($a0)
    lw          $t1, THREAD_ID($at)
    lw          $v0, LWMUTEX_LOCK_COUNT($a0)
    xor         $t0, $t0, $t1
    jr          $ra
     movn        $v0, $zero, $t0
    .end sceKernelQueryLwMutexLockCount
    .size sceKernelQueryLwMutexLockCount, . - sceKernelQueryLwMutexLockCount

##
# Kernel_Library_C1734599
# s32 sceKernelReferLwMutexStatus(SceLwMutex *mutex, SceKernelLwMutexInfo *info)
##
/* Subroutine sceKernelReferLwMutexStatus - Address 0x0000046C */
    .global sceKernelReferLwMutexStatus
    .type sceKernelReferLwMutexStatus, @function
    .ent sceKernelReferLwMutexStatus
sceKernelReferLwMutexStatus:
    j           sceKernelReferLwMutexStatusByID
     lw          $a0, LWMUTEX_ID($a0)
    /* SCE_ERROR_KERNEL_LWMUTEX_NOT_FOUND */
.Lnotfound:
    j           .Lerror
     li          $v0, 458
    /* SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT */
.Lininterrupt:
    j           .Lerror
     li          $v0, 100
    /* SCE_ERROR_KERNEL_ILLEGAL_COUNT */
.Lillegalcount:
    j           .Lerror
     li          $v0, 445
    /* SCE_ERROR_KERNEL_WAIT_CAN_NOT_WAIT */
.Lcannotwait:
    j           .Lerror
     li          $v0, 423
    /* SCE_ERROR_KERNEL_LWMUTEX_UNLOCKED */
.Lunlocked:
    j           .Lerror
     li          $v0, 460
    /* SCE_ERROR_KERNEL_LWMUTEX_LOCK_OVERFLOW */
.Loverflow:
    j           .Lerror
     li          $v0, 461
    /* SCE_ERROR_KERNEL_LWMUTEX_UNLOCK_UNDERFLOW */
.Lunderflow:
    j           .Lerror
     li          $v0, 462
    /* SCE_ERROR_KERNEL_LWMUTEX_RECURSIVE_NOT_ALLOWED */
.Lnotrecursive:
    li          $v0, 463
.Lerror:
    lui         $at, 0x8002
    jr          $ra
     or          $v0, $v0, $at
    .end sceKernelReferLwMutexStatus
    .size sceKernelReferLwMutexStatus, . - sceKernelReferLwMutexStatus
