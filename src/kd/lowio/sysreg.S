/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * lowio, sysreg: resets, bus clocks, clocks, I/O enables and related system registers (0xBC100000).
 *
 * This part of the original is hand-written assembly: the functions jump to the shared functions sysreg...Control
 * with the mask in $a0 and the new state in $a1 (1: set the bits, 0: clear them), and these keep their arguments and
 * the result on the stack. They return 1 if one of the bits was set before, else 0. The C prototypes of the exported
 * functions are in lowio_sysreg.h.
 *
 * The comment before each function is the same function in C. It is only for reading: compiled, it behaves the same
 * (except where noted) but is not identical to the original.
 */

#define SCE_ERROR_INVALID_INDEX     0x80000102

    .set noreorder
    .set noat

    /* The original's move is addu; the current assembler's is or. */
    .macro move rd, rs
    addu    \rd, \rs, $zero
    .endm

    .macro return_error error
    lui     $v0, \error >> 16
    ori     $v0, $v0, \error & 0xFFFF
    jr      $ra
    nop
    .endm

    /* A named section: .text itself would be aligned on 16 bytes. */
    .section .text.sysreg, "ax", @progbits
    .p2align 2

    .globl sceSysregTopResetEnable
    .globl sceSysregScResetEnable
    .globl sceSysregMeResetEnable
    .globl sceSysregMeResetDisable
    .globl sceSysregAwResetEnable
    .globl sceSysregAwResetDisable
    .globl sceSysregVmeResetEnable
    .globl sceSysregVmeResetDisable
    .globl sceSysregAvcResetEnable
    .globl sceSysregAvcResetDisable
    .globl sceSysregUsbResetEnable
    .globl sceSysregUsbResetDisable
    .globl sceSysregAtaResetEnable
    .globl sceSysregAtaResetDisable
    .globl sceSysregMsifResetEnable
    .globl sceSysregMsifResetDisable
    .globl sceSysregKirkResetEnable
    .globl sceSysregKirkResetDisable
    .globl sceSysregAtahddResetEnable
    .globl sceSysregAtahddResetDisable
    .globl sceSysregUsbhostResetEnable
    .globl sceSysregUsbhostResetDisable
    .globl sceSysreg_driver_C6C75585
    .globl sceSysreg_driver_0995F8F6
    .globl sceSysreg_driver_72887197
    .globl sceSysreg_driver_32E02FDF
    .globl sceSysreg_driver_73B3E52D
    .globl sceSysregMeBusClockEnable
    .globl sceSysregMeBusClockDisable
    .globl sceSysregAwRegABusClockEnable
    .globl sceSysregAwRegABusClockDisable
    .globl sceSysregAwRegBBusClockEnable
    .globl sceSysregAwRegBBusClockDisable
    .globl sceSysregAwEdramBusClockEnable
    .globl sceSysregAwEdramBusClockDisable
    .globl sysregDmacplusBusClockEnable
    .globl sysregDmacplusBusClockDisable
    .globl sysregBusClockBit5Enable
    .globl sysregBusClockBit5Disable
    .globl sceSysregKirkBusClockEnable
    .globl sceSysregKirkBusClockDisable
    .globl sceSysregAtaBusClockEnable
    .globl sceSysregAtaBusClockDisable
    .globl sceSysregUsbBusClockEnable
    .globl sceSysregUsbBusClockDisable
    .globl sceSysregMsifBusClockEnable
    .globl sceSysregMsifBusClockDisable
    .globl sceSysregEmcddrBusClockEnable
    .globl sceSysregEmcddrBusClockDisable
    .globl sceSysregEmcsmBusClockEnable
    .globl sceSysregEmcsmBusClockDisable
    .globl sceSysregApbBusClockEnable
    .globl sceSysregApbBusClockDisable
    .globl sceSysregAudioBusClockEnable
    .globl sceSysregAudioBusClockDisable
    .globl sceSysregAtahddBusClockEnable
    .globl sceSysregAtahddBusClockDisable
    .globl sceSysregUsbhostBusClockEnable
    .globl sceSysregUsbhostBusClockDisable
    .globl sceSysreg_driver_3BB0B2C8
    .globl sceSysreg_driver_76E57DC6
    .globl sceSysregAtaClkEnable
    .globl sceSysregAtaClkDisable
    .globl sceSysregAtahddClkEnable
    .globl sceSysregAtahddClkDisable
    .globl sceSysregUsbhostClkEnable
    .globl sceSysregUsbhostClkDisable
    .globl sceSysregMsifClkEnable
    .globl sceSysregMsifClkDisable
    .globl sceSysreg_driver_A7C82BDD
    .globl sceSysreg_driver_FF0E07B1
    .globl sceSysregSpiClkEnable
    .globl sceSysregSpiClkDisable
    .globl sceSysregUartClkEnable
    .globl sceSysregUartClkDisable
    .globl sceSysregApbTimerClkEnable
    .globl sceSysregApbTimerClkDisable
    .globl sceSysregAudioClkEnable
    .globl sceSysregAudioClkDisable
    .globl sysregLcdcClkEnable
    .globl sysregLcdcClkDisable
    .globl sysregPwmClkEnable
    .globl sysregPwmClkDisable
    .globl sysregClk2Bit20Enable
    .globl sysregClk2Bit20Disable
    .globl sysregI2cClkEnable
    .globl sysregI2cClkDisable
    .globl sceSysregSircsClkEnable
    .globl sceSysregSircsClkDisable
    .globl sceSysregGpioClkEnable
    .globl sceSysregGpioClkDisable
    .globl sceSysregAudioClkoutClkEnable
    .globl sceSysregAudioClkoutClkDisable
    .globl sceSysreg_driver_F9C93DD4
    .globl sceSysreg_driver_B6296512
    .globl sceSysreg_driver_FC0131A7
    .globl sceSysreg_driver_C9585F8E
    .globl sceSysreg_driver_68AE6434
    .globl sceSysreg_driver_14EB1393
    .globl sceSysregUsbClkEnable
    .globl sceSysregUsbClkDisable
    .globl sceSysregEmcsmIoEnable
    .globl sceSysregEmcsmIoDisable
    .globl sceSysregUsbIoEnable
    .globl sceSysregUsbIoDisable
    .globl sceSysregAtaIoEnable
    .globl sceSysregAtaIoDisable
    .globl sceSysregMsifIoEnable
    .globl sceSysregMsifIoDisable
    .globl sysregLcdcIoEnable
    .globl sysregLcdcIoDisable
    .globl sceSysregAudioIoEnable
    .globl sceSysregAudioIoDisable
    .globl sysregI2cIoEnable
    .globl sysregI2cIoDisable
    .globl sceSysregSircsIoEnable
    .globl sceSysregSircsIoDisable
    .globl sceSysregAudioClkoutIoEnable
    .globl sceSysregAudioClkoutIoDisable
    .globl sysregUnsupported1
    .globl sysregUnsupported2
    .globl sysregPwmIoEnable
    .globl sysregPwmIoDisable
    .globl sceSysregAtahddIoEnable
    .globl sceSysregAtahddIoDisable
    .globl sceSysregUartIoEnable
    .globl sceSysregUartIoDisable
    .globl sceSysregSpiIoEnable
    .globl sceSysregSpiIoDisable
    .globl sceSysreg_driver_19F4C92D
    .globl sceSysreg_driver_DA5B5ED9
    .globl sceSysreg_driver_0607A4C4
    .globl sceSysreg_driver_803E5F37
    .globl sysregIo8000Enable
    .globl sysregIo8000Disable
    .globl sysregIo80000000Enable
    .globl sysregIo80000000Disable
    .globl sceSysregGpioIoEnable
    .globl sceSysregGpioIoDisable
    .globl sceSysreg_driver_33EE43F0
    .globl sceSysreg_driver_6DA9347D
    .globl sceSysreg_driver_9E2F8FD5
    .globl sceSysreg_driver_4C0BED71
    .globl sceSysreg_driver_1561BCD2
    .globl sceSysreg_driver_9275DD37
    .globl sceSysreg_driver_84E0F197
    .globl sceSysregUsbGetConnectStatus
    .globl sceSysregUsbQueryIntr
    .globl sceSysregUsbAcquireIntr
    .globl sceSysregUsbhostQueryIntr
    .globl sceSysregUsbhostAcquireIntr
    .globl sceSysregMsifGetConnectStatus
    .globl sceSysregMsifQueryConnectIntr
    .globl sceSysregMsifAcquireConnectIntr
    .globl sceSysregInterruptToOther
    .globl sceSysregSemaTryLock
    .globl sceSysregSemaUnlock
    .globl sceSysreg_driver_1E62714E
    .globl sceSysreg_driver_554E97F7

/* Subroutine sceSysregTopResetEnable - Address 0x00000000 */
/*
 * s32 sceSysregTopResetEnable(void)
 * {
 *     return sysregResetControl(0x1, 1);
 * }
 */
    .ent sceSysregTopResetEnable
sceSysregTopResetEnable:
    li      $a0, 1
    j       sysregResetControl
    li      $a1, 1
    .end sceSysregTopResetEnable

/* Subroutine sceSysregScResetEnable - Address 0x0000000C */
/*
 * s32 sceSysregScResetEnable(void)
 * {
 *     return sysregResetControl(0x2, 1);
 * }
 */
    .ent sceSysregScResetEnable
sceSysregScResetEnable:
    li      $a0, 2
    j       sysregResetControl
    li      $a1, 1
    .end sceSysregScResetEnable

/* Subroutine sceSysregMeResetEnable - Address 0x00000018 */
/*
 * s32 sceSysregMeResetEnable(void)
 * {
 *     return sysregResetControl(0x4, 1);
 * }
 */
    .ent sceSysregMeResetEnable
sceSysregMeResetEnable:
    li      $a0, 4
    j       sysregResetControl
    li      $a1, 1
    .end sceSysregMeResetEnable

/* Subroutine sceSysregMeResetDisable - Address 0x00000024 */
/*
 * s32 sceSysregMeResetDisable(void)
 * {
 *     return sysregResetControl(0x4, 0);
 * }
 */
    .ent sceSysregMeResetDisable
sceSysregMeResetDisable:
    li      $a0, 4
    j       sysregResetControl
    li      $a1, 0
    .end sceSysregMeResetDisable

/* Subroutine sceSysregAwResetEnable - Address 0x00000030 */
/*
 * s32 sceSysregAwResetEnable(void)
 * {
 *     return sysregResetControl(0x8, 1);
 * }
 */
    .ent sceSysregAwResetEnable
sceSysregAwResetEnable:
    li      $a0, 8
    j       sysregResetControl
    li      $a1, 1
    .end sceSysregAwResetEnable

/* Subroutine sceSysregAwResetDisable - Address 0x0000003C */
/*
 * s32 sceSysregAwResetDisable(void)
 * {
 *     return sysregResetControl(0x8, 0);
 * }
 */
    .ent sceSysregAwResetDisable
sceSysregAwResetDisable:
    li      $a0, 8
    j       sysregResetControl
    li      $a1, 0
    .end sceSysregAwResetDisable

/* Subroutine sceSysregVmeResetEnable - Address 0x00000048 */
/*
 * s32 sceSysregVmeResetEnable(void)
 * {
 *     return sysregResetControl(0x10, 1);
 * }
 */
    .ent sceSysregVmeResetEnable
sceSysregVmeResetEnable:
    li      $a0, 0x10
    j       sysregResetControl
    li      $a1, 1
    .end sceSysregVmeResetEnable

/* Subroutine sceSysregVmeResetDisable - Address 0x00000054 */
/*
 * s32 sceSysregVmeResetDisable(void)
 * {
 *     return sysregResetControl(0x10, 0);
 * }
 */
    .ent sceSysregVmeResetDisable
sceSysregVmeResetDisable:
    li      $a0, 0x10
    j       sysregResetControl
    li      $a1, 0
    .end sceSysregVmeResetDisable

/* Subroutine sceSysregAvcResetEnable - Address 0x00000060 */
/*
 * s32 sceSysregAvcResetEnable(void)
 * {
 *     return sysregResetControl(0x20, 1);
 * }
 */
    .ent sceSysregAvcResetEnable
sceSysregAvcResetEnable:
    li      $a0, 0x20
    j       sysregResetControl
    li      $a1, 1
    .end sceSysregAvcResetEnable

/* Subroutine sceSysregAvcResetDisable - Address 0x0000006C */
/*
 * s32 sceSysregAvcResetDisable(void)
 * {
 *     return sysregResetControl(0x20, 0);
 * }
 */
    .ent sceSysregAvcResetDisable
sceSysregAvcResetDisable:
    li      $a0, 0x20
    j       sysregResetControl
    li      $a1, 0
    .end sceSysregAvcResetDisable

/* Subroutine sceSysregUsbResetEnable - Address 0x00000078 */
/*
 * s32 sceSysregUsbResetEnable(void)
 * {
 *     return sysregResetControl(0x40, 1);
 * }
 */
    .ent sceSysregUsbResetEnable
sceSysregUsbResetEnable:
    li      $a0, 0x40
    j       sysregResetControl
    li      $a1, 1
    .end sceSysregUsbResetEnable

/* Subroutine sceSysregUsbResetDisable - Address 0x00000084 */
/*
 * s32 sceSysregUsbResetDisable(void)
 * {
 *     return sysregResetControl(0x40, 0);
 * }
 */
    .ent sceSysregUsbResetDisable
sceSysregUsbResetDisable:
    li      $a0, 0x40
    j       sysregResetControl
    li      $a1, 0
    .end sceSysregUsbResetDisable

/* Subroutine sceSysregAtaResetEnable - Address 0x00000090 */
/*
 * s32 sceSysregAtaResetEnable(void)
 * {
 *     return sysregResetControl(0x80, 1);
 * }
 */
    .ent sceSysregAtaResetEnable
sceSysregAtaResetEnable:
    li      $a0, 0x80
    j       sysregResetControl
    li      $a1, 1
    .end sceSysregAtaResetEnable

/* Subroutine sceSysregAtaResetDisable - Address 0x0000009C */
/*
 * s32 sceSysregAtaResetDisable(void)
 * {
 *     return sysregResetControl(0x80, 0);
 * }
 */
    .ent sceSysregAtaResetDisable
sceSysregAtaResetDisable:
    li      $a0, 0x80
    j       sysregResetControl
    li      $a1, 0
    .end sceSysregAtaResetDisable

/* Subroutine sceSysregMsifResetEnable - Address 0x000000A8 */
/*
 * s32 sceSysregMsifResetEnable(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregResetControl(0x100 << no, 1);
 * }
 */
    .ent sceSysregMsifResetEnable
sceSysregMsifResetEnable:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    li      $a1, 0x100
    sllv    $a0, $a1, $a0
    j       sysregResetControl
    li      $a1, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregMsifResetEnable

/* Subroutine sceSysregMsifResetDisable - Address 0x000000D4 */
/*
 * s32 sceSysregMsifResetDisable(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregResetControl(0x100 << no, 0);
 * }
 */
    .ent sceSysregMsifResetDisable
sceSysregMsifResetDisable:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    li      $a1, 0x100
    sllv    $a0, $a1, $a0
    j       sysregResetControl
    li      $a1, 0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregMsifResetDisable

/* Subroutine sceSysregKirkResetEnable - Address 0x00000100 */
/*
 * s32 sceSysregKirkResetEnable(void)
 * {
 *     return sysregResetControl(0x400, 1);
 * }
 */
    .ent sceSysregKirkResetEnable
sceSysregKirkResetEnable:
    li      $a0, 0x400
    j       sysregResetControl
    li      $a1, 1
    .end sceSysregKirkResetEnable

/* Subroutine sceSysregKirkResetDisable - Address 0x0000010C */
/*
 * s32 sceSysregKirkResetDisable(void)
 * {
 *     return sysregResetControl(0x400, 0);
 * }
 */
    .ent sceSysregKirkResetDisable
sceSysregKirkResetDisable:
    li      $a0, 0x400
    j       sysregResetControl
    li      $a1, 0
    .end sceSysregKirkResetDisable

/* Subroutine sceSysregAtahddResetEnable - Address 0x00000118 */
/*
 * s32 sceSysregAtahddResetEnable(void)
 * {
 *     return sysregResetControl(0x1000, 1);
 * }
 */
    .ent sceSysregAtahddResetEnable
sceSysregAtahddResetEnable:
    li      $a0, 0x1000
    j       sysregResetControl
    li      $a1, 1
    .end sceSysregAtahddResetEnable

/* Subroutine sceSysregAtahddResetDisable - Address 0x00000124 */
/*
 * s32 sceSysregAtahddResetDisable(void)
 * {
 *     return sysregResetControl(0x1000, 0);
 * }
 */
    .ent sceSysregAtahddResetDisable
sceSysregAtahddResetDisable:
    li      $a0, 0x1000
    j       sysregResetControl
    li      $a1, 0
    .end sceSysregAtahddResetDisable

/* Subroutine sceSysregUsbhostResetEnable - Address 0x00000130 */
/*
 * s32 sceSysregUsbhostResetEnable(void)
 * {
 *     return sysregResetControl(0x2000, 1);
 * }
 */
    .ent sceSysregUsbhostResetEnable
sceSysregUsbhostResetEnable:
    li      $a0, 0x2000
    j       sysregResetControl
    li      $a1, 1
    .end sceSysregUsbhostResetEnable

/* Subroutine sceSysregUsbhostResetDisable - Address 0x0000013C */
/*
 * s32 sceSysregUsbhostResetDisable(void)
 * {
 *     return sysregResetControl(0x2000, 0);
 * }
 */
    .ent sceSysregUsbhostResetDisable
sceSysregUsbhostResetDisable:
    li      $a0, 0x2000
    j       sysregResetControl
    li      $a1, 0
    .end sceSysregUsbhostResetDisable

/* Subroutine sceSysreg_driver_C6C75585 - Address 0x00000148 */
/*
 * s32 sceSysreg_driver_C6C75585(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregResetControl(0x4000 << no, 1);
 * }
 */
    .ent sceSysreg_driver_C6C75585
sceSysreg_driver_C6C75585:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    li      $a1, 0x4000
    sllv    $a0, $a1, $a0
    j       sysregResetControl
    li      $a1, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysreg_driver_C6C75585

/* Subroutine sceSysreg_driver_0995F8F6 - Address 0x00000174 */
/*
 * s32 sceSysreg_driver_0995F8F6(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregResetControl(0x4000 << no, 0);
 * }
 */
    .ent sceSysreg_driver_0995F8F6
sceSysreg_driver_0995F8F6:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    li      $a1, 0x4000
    sllv    $a0, $a1, $a0
    j       sysregResetControl
    li      $a1, 0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysreg_driver_0995F8F6

/* Subroutine sceSysreg_driver_72887197 - Address 0x000001A0 */
/*
 * s32 sceSysreg_driver_72887197(void)
 * {
 *     return sysregResetControl(0x10000, 1);
 * }
 */
    .ent sceSysreg_driver_72887197
sceSysreg_driver_72887197:
    lui     $a0, 0x1
    j       sysregResetControl
    li      $a1, 1
    .end sceSysreg_driver_72887197

/* Subroutine sceSysreg_driver_32E02FDF - Address 0x000001AC */
/*
 * s32 sceSysreg_driver_32E02FDF(void)
 * {
 *     return sysregResetControl(0x10000, 0);
 * }
 */
    .ent sceSysreg_driver_32E02FDF
sceSysreg_driver_32E02FDF:
    lui     $a0, 0x1
    j       sysregResetControl
    li      $a1, 0
    .end sceSysreg_driver_32E02FDF

/* Subroutine sysregResetControl - Address 0x000001B8 */
/*
 * static s32 sysregResetControl(u32 mask, s32 set)
 * {
 *     s32 oldIntr = sceKernelCpuSuspendIntr();
 *     u32 val = HW(0xBC10004C);
 *     s32 wasSet = (val & mask) != 0;
 *
 *     if (set)
 *         val |= mask;
 *     else
 *         val &= ~mask;
 *     HW(0xBC10004C) = val;
 *     sceKernelCpuResumeIntr(oldIntr);
 *     return wasSet;
 * }
 */
    .ent sysregResetControl
sysregResetControl:
    addiu   $sp, $sp, -16
    sw      $ra, 0($sp)
    sw      $a0, 4($sp)
    jal     sceKernelCpuSuspendIntr
    sw      $a1, 8($sp)
    lw      $a0, 4($sp)
    lw      $a1, 8($sp)
    lui     $t0, 0xBC10
    lw      $t1, 0x4C($t0)
    and     $t2, $t1, $a0
    xor     $t3, $t1, $t2
    sltu    $t2, $zero, $t2
    sw      $t2, 12($sp)
    or      $t1, $t1, $a0
    movz    $t1, $t3, $a1
    move    $a0, $v0
    jal     sceKernelCpuResumeIntr
    sw      $t1, 0x4C($t0)
    lw      $ra, 0($sp)
    lw      $v0, 12($sp)
    jr      $ra
    addiu   $sp, $sp, 16
    .end sysregResetControl

/* Subroutine sceSysreg_driver_73B3E52D - Address 0x00000210 */
/*
 * s32 sceSysreg_driver_73B3E52D(void)
 * {
 *     return (HW(0xBC10004C) >> 16) & 0x1;
 * }
 */
    .ent sceSysreg_driver_73B3E52D
sceSysreg_driver_73B3E52D:
    lui     $v0, 0xBC10
    lw      $v0, 0x4C($v0)
    jr      $ra
    ext     $v0, $v0, 16, 1
    .end sceSysreg_driver_73B3E52D

/* Subroutine sceSysregMeBusClockEnable - Address 0x00000220 */
/*
 * s32 sceSysregMeBusClockEnable(void)
 * {
 *     return sysregBusClockControl(0x1, 1);
 * }
 */
    .ent sceSysregMeBusClockEnable
sceSysregMeBusClockEnable:
    li      $a0, 1
    j       sysregBusClockControl
    li      $a1, 1
    .end sceSysregMeBusClockEnable

/* Subroutine sceSysregMeBusClockDisable - Address 0x0000022C */
/*
 * s32 sceSysregMeBusClockDisable(void)
 * {
 *     return sysregBusClockControl(0x1, 0);
 * }
 */
    .ent sceSysregMeBusClockDisable
sceSysregMeBusClockDisable:
    li      $a0, 1
    j       sysregBusClockControl
    li      $a1, 0
    .end sceSysregMeBusClockDisable

/* Subroutine sceSysregAwRegABusClockEnable - Address 0x00000238 */
/*
 * s32 sceSysregAwRegABusClockEnable(void)
 * {
 *     return sysregBusClockControl(0x2, 1);
 * }
 */
    .ent sceSysregAwRegABusClockEnable
sceSysregAwRegABusClockEnable:
    li      $a0, 2
    j       sysregBusClockControl
    li      $a1, 1
    .end sceSysregAwRegABusClockEnable

/* Subroutine sceSysregAwRegABusClockDisable - Address 0x00000244 */
/*
 * s32 sceSysregAwRegABusClockDisable(void)
 * {
 *     return sysregBusClockControl(0x2, 0);
 * }
 */
    .ent sceSysregAwRegABusClockDisable
sceSysregAwRegABusClockDisable:
    li      $a0, 2
    j       sysregBusClockControl
    li      $a1, 0
    .end sceSysregAwRegABusClockDisable

/* Subroutine sceSysregAwRegBBusClockEnable - Address 0x00000250 */
/*
 * s32 sceSysregAwRegBBusClockEnable(void)
 * {
 *     return sysregBusClockControl(0x4, 1);
 * }
 */
    .ent sceSysregAwRegBBusClockEnable
sceSysregAwRegBBusClockEnable:
    li      $a0, 4
    j       sysregBusClockControl
    li      $a1, 1
    .end sceSysregAwRegBBusClockEnable

/* Subroutine sceSysregAwRegBBusClockDisable - Address 0x0000025C */
/*
 * s32 sceSysregAwRegBBusClockDisable(void)
 * {
 *     return sysregBusClockControl(0x4, 0);
 * }
 */
    .ent sceSysregAwRegBBusClockDisable
sceSysregAwRegBBusClockDisable:
    li      $a0, 4
    j       sysregBusClockControl
    li      $a1, 0
    .end sceSysregAwRegBBusClockDisable

/* Subroutine sceSysregAwEdramBusClockEnable - Address 0x00000268 */
/*
 * s32 sceSysregAwEdramBusClockEnable(void)
 * {
 *     return sysregBusClockControl(0x8, 1);
 * }
 */
    .ent sceSysregAwEdramBusClockEnable
sceSysregAwEdramBusClockEnable:
    li      $a0, 8
    j       sysregBusClockControl
    li      $a1, 1
    .end sceSysregAwEdramBusClockEnable

/* Subroutine sceSysregAwEdramBusClockDisable - Address 0x00000274 */
/*
 * s32 sceSysregAwEdramBusClockDisable(void)
 * {
 *     return sysregBusClockControl(0x8, 0);
 * }
 */
    .ent sceSysregAwEdramBusClockDisable
sceSysregAwEdramBusClockDisable:
    li      $a0, 8
    j       sysregBusClockControl
    li      $a1, 0
    .end sceSysregAwEdramBusClockDisable

/* Subroutine sysregDmacplusBusClockEnable - Address 0x00000280 */
/*
 * s32 sysregDmacplusBusClockEnable(void)
 * {
 *     return sysregBusClockControl(0x10, 1);
 * }
 */
    .ent sysregDmacplusBusClockEnable
sysregDmacplusBusClockEnable:
    li      $a0, 0x10
    j       sysregBusClockControl
    li      $a1, 1
    .end sysregDmacplusBusClockEnable

/* Subroutine sysregDmacplusBusClockDisable - Address 0x0000028C */
/*
 * s32 sysregDmacplusBusClockDisable(void)
 * {
 *     return sysregBusClockControl(0x10, 0);
 * }
 */
    .ent sysregDmacplusBusClockDisable
sysregDmacplusBusClockDisable:
    li      $a0, 0x10
    j       sysregBusClockControl
    li      $a1, 0
    .end sysregDmacplusBusClockDisable

/* Subroutine sysregBusClockBit5Enable - Address 0x00000298 */
/*
 * s32 sysregBusClockBit5Enable(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregBusClockControl(0x20 << no, 1);
 * }
 */
    .ent sysregBusClockBit5Enable
sysregBusClockBit5Enable:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    li      $a1, 0x20
    sllv    $a0, $a1, $a0
    j       sysregBusClockControl
    li      $a1, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sysregBusClockBit5Enable

/* Subroutine sysregBusClockBit5Disable - Address 0x000002C4 */
/*
 * s32 sysregBusClockBit5Disable(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregBusClockControl(0x20 << no, 0);
 * }
 */
    .ent sysregBusClockBit5Disable
sysregBusClockBit5Disable:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    li      $a1, 0x20
    sllv    $a0, $a1, $a0
    j       sysregBusClockControl
    li      $a1, 0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sysregBusClockBit5Disable

/* Subroutine sceSysregKirkBusClockEnable - Address 0x000002F0 */
/*
 * s32 sceSysregKirkBusClockEnable(void)
 * {
 *     return sysregBusClockControl(0x80, 1);
 * }
 */
    .ent sceSysregKirkBusClockEnable
sceSysregKirkBusClockEnable:
    li      $a0, 0x80
    j       sysregBusClockControl
    li      $a1, 1
    .end sceSysregKirkBusClockEnable

/* Subroutine sceSysregKirkBusClockDisable - Address 0x000002FC */
/*
 * s32 sceSysregKirkBusClockDisable(void)
 * {
 *     return sysregBusClockControl(0x80, 0);
 * }
 */
    .ent sceSysregKirkBusClockDisable
sceSysregKirkBusClockDisable:
    li      $a0, 0x80
    j       sysregBusClockControl
    li      $a1, 0
    .end sceSysregKirkBusClockDisable

/* Subroutine sceSysregAtaBusClockEnable - Address 0x00000308 */
/*
 * s32 sceSysregAtaBusClockEnable(void)
 * {
 *     return sysregBusClockControl(0x100, 1);
 * }
 */
    .ent sceSysregAtaBusClockEnable
sceSysregAtaBusClockEnable:
    li      $a0, 0x100
    j       sysregBusClockControl
    li      $a1, 1
    .end sceSysregAtaBusClockEnable

/* Subroutine sceSysregAtaBusClockDisable - Address 0x00000314 */
/*
 * s32 sceSysregAtaBusClockDisable(void)
 * {
 *     return sysregBusClockControl(0x100, 0);
 * }
 */
    .ent sceSysregAtaBusClockDisable
sceSysregAtaBusClockDisable:
    li      $a0, 0x100
    j       sysregBusClockControl
    li      $a1, 0
    .end sceSysregAtaBusClockDisable

/* Subroutine sceSysregUsbBusClockEnable - Address 0x00000320 */
/*
 * s32 sceSysregUsbBusClockEnable(void)
 * {
 *     return sysregBusClockControl(0x200, 1);
 * }
 */
    .ent sceSysregUsbBusClockEnable
sceSysregUsbBusClockEnable:
    li      $a0, 0x200
    j       sysregBusClockControl
    li      $a1, 1
    .end sceSysregUsbBusClockEnable

/* Subroutine sceSysregUsbBusClockDisable - Address 0x0000032C */
/*
 * s32 sceSysregUsbBusClockDisable(void)
 * {
 *     return sysregBusClockControl(0x200, 0);
 * }
 */
    .ent sceSysregUsbBusClockDisable
sceSysregUsbBusClockDisable:
    li      $a0, 0x200
    j       sysregBusClockControl
    li      $a1, 0
    .end sceSysregUsbBusClockDisable

/* Subroutine sceSysregMsifBusClockEnable - Address 0x00000338 */
/*
 * s32 sceSysregMsifBusClockEnable(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregBusClockControl(0x400 << no, 1);
 * }
 */
    .ent sceSysregMsifBusClockEnable
sceSysregMsifBusClockEnable:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    li      $a1, 0x400
    sllv    $a0, $a1, $a0
    j       sysregBusClockControl
    li      $a1, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregMsifBusClockEnable

/* Subroutine sceSysregMsifBusClockDisable - Address 0x00000364 */
/*
 * s32 sceSysregMsifBusClockDisable(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregBusClockControl(0x400 << no, 0);
 * }
 */
    .ent sceSysregMsifBusClockDisable
sceSysregMsifBusClockDisable:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    li      $a1, 0x400
    sllv    $a0, $a1, $a0
    j       sysregBusClockControl
    li      $a1, 0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregMsifBusClockDisable

/* Subroutine sceSysregEmcddrBusClockEnable - Address 0x00000390 */
/*
 * s32 sceSysregEmcddrBusClockEnable(void)
 * {
 *     return sysregBusClockControl(0x1000, 1);
 * }
 */
    .ent sceSysregEmcddrBusClockEnable
sceSysregEmcddrBusClockEnable:
    li      $a0, 0x1000
    j       sysregBusClockControl
    li      $a1, 1
    .end sceSysregEmcddrBusClockEnable

/* Subroutine sceSysregEmcddrBusClockDisable - Address 0x0000039C */
/*
 * s32 sceSysregEmcddrBusClockDisable(void)
 * {
 *     return sysregBusClockControl(0x1000, 0);
 * }
 */
    .ent sceSysregEmcddrBusClockDisable
sceSysregEmcddrBusClockDisable:
    li      $a0, 0x1000
    j       sysregBusClockControl
    li      $a1, 0
    .end sceSysregEmcddrBusClockDisable

/* Subroutine sceSysregEmcsmBusClockEnable - Address 0x000003A8 */
/*
 * s32 sceSysregEmcsmBusClockEnable(void)
 * {
 *     return sysregBusClockControl(0x2000, 1);
 * }
 */
    .ent sceSysregEmcsmBusClockEnable
sceSysregEmcsmBusClockEnable:
    li      $a0, 0x2000
    j       sysregBusClockControl
    li      $a1, 1
    .end sceSysregEmcsmBusClockEnable

/* Subroutine sceSysregEmcsmBusClockDisable - Address 0x000003B4 */
/*
 * s32 sceSysregEmcsmBusClockDisable(void)
 * {
 *     return sysregBusClockControl(0x2000, 0);
 * }
 */
    .ent sceSysregEmcsmBusClockDisable
sceSysregEmcsmBusClockDisable:
    li      $a0, 0x2000
    j       sysregBusClockControl
    li      $a1, 0
    .end sceSysregEmcsmBusClockDisable

/* Subroutine sceSysregApbBusClockEnable - Address 0x000003C0 */
/*
 * s32 sceSysregApbBusClockEnable(void)
 * {
 *     return sysregBusClockControl(0x4000, 1);
 * }
 */
    .ent sceSysregApbBusClockEnable
sceSysregApbBusClockEnable:
    li      $a0, 0x4000
    j       sysregBusClockControl
    li      $a1, 1
    .end sceSysregApbBusClockEnable

/* Subroutine sceSysregApbBusClockDisable - Address 0x000003CC */
/*
 * s32 sceSysregApbBusClockDisable(void)
 * {
 *     return sysregBusClockControl(0x4000, 0);
 * }
 */
    .ent sceSysregApbBusClockDisable
sceSysregApbBusClockDisable:
    li      $a0, 0x4000
    j       sysregBusClockControl
    li      $a1, 0
    .end sceSysregApbBusClockDisable

/* Subroutine sceSysregAudioBusClockEnable - Address 0x000003D8 */
/*
 * s32 sceSysregAudioBusClockEnable(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregBusClockControl(0x8000 << no, 1);
 * }
 */
    .ent sceSysregAudioBusClockEnable
sceSysregAudioBusClockEnable:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    li      $a1, 0x8000
    sllv    $a0, $a1, $a0
    j       sysregBusClockControl
    li      $a1, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregAudioBusClockEnable

/* Subroutine sceSysregAudioBusClockDisable - Address 0x00000404 */
/*
 * s32 sceSysregAudioBusClockDisable(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregBusClockControl(0x8000 << no, 0);
 * }
 */
    .ent sceSysregAudioBusClockDisable
sceSysregAudioBusClockDisable:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    li      $a1, 0x8000
    sllv    $a0, $a1, $a0
    j       sysregBusClockControl
    li      $a1, 0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregAudioBusClockDisable

/* Subroutine sceSysregAtahddBusClockEnable - Address 0x00000430 */
/*
 * s32 sceSysregAtahddBusClockEnable(void)
 * {
 *     return sysregBusClockControl(0x20000, 1);
 * }
 */
    .ent sceSysregAtahddBusClockEnable
sceSysregAtahddBusClockEnable:
    lui     $a0, 0x2
    j       sysregBusClockControl
    li      $a1, 1
    .end sceSysregAtahddBusClockEnable

/* Subroutine sceSysregAtahddBusClockDisable - Address 0x0000043C */
/*
 * s32 sceSysregAtahddBusClockDisable(void)
 * {
 *     return sysregBusClockControl(0x20000, 0);
 * }
 */
    .ent sceSysregAtahddBusClockDisable
sceSysregAtahddBusClockDisable:
    lui     $a0, 0x2
    j       sysregBusClockControl
    li      $a1, 0
    .end sceSysregAtahddBusClockDisable

/* Subroutine sceSysregUsbhostBusClockEnable - Address 0x00000448 */
/*
 * s32 sceSysregUsbhostBusClockEnable(void)
 * {
 *     return sysregBusClockControl(0x40000, 1);
 * }
 */
    .ent sceSysregUsbhostBusClockEnable
sceSysregUsbhostBusClockEnable:
    lui     $a0, 0x4
    j       sysregBusClockControl
    li      $a1, 1
    .end sceSysregUsbhostBusClockEnable

/* Subroutine sceSysregUsbhostBusClockDisable - Address 0x00000454 */
/*
 * s32 sceSysregUsbhostBusClockDisable(void)
 * {
 *     return sysregBusClockControl(0x40000, 0);
 * }
 */
    .ent sceSysregUsbhostBusClockDisable
sceSysregUsbhostBusClockDisable:
    lui     $a0, 0x4
    j       sysregBusClockControl
    li      $a1, 0
    .end sceSysregUsbhostBusClockDisable

/* Subroutine sceSysreg_driver_3BB0B2C8 - Address 0x00000460 */
/*
 * s32 sceSysreg_driver_3BB0B2C8(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregBusClockControl(0x80000 << no, 1);
 * }
 */
    .ent sceSysreg_driver_3BB0B2C8
sceSysreg_driver_3BB0B2C8:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    lui     $a1, 0x8
    sllv    $a0, $a1, $a0
    j       sysregBusClockControl
    li      $a1, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysreg_driver_3BB0B2C8

/* Subroutine sceSysreg_driver_76E57DC6 - Address 0x0000048C */
/*
 * s32 sceSysreg_driver_76E57DC6(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregBusClockControl(0x80000 << no, 0);
 * }
 */
    .ent sceSysreg_driver_76E57DC6
sceSysreg_driver_76E57DC6:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    lui     $a1, 0x8
    sllv    $a0, $a1, $a0
    j       sysregBusClockControl
    li      $a1, 0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysreg_driver_76E57DC6

/* Subroutine sysregBusClockControl - Address 0x000004B8 */
/*
 * static s32 sysregBusClockControl(u32 mask, s32 set)
 * {
 *     s32 oldIntr = sceKernelCpuSuspendIntr();
 *     u32 val = HW(0xBC100050);
 *     s32 wasSet = (val & mask) != 0;
 *
 *     if (set)
 *         val |= mask;
 *     else
 *         val &= ~mask;
 *     HW(0xBC100050) = val;
 *     sceKernelCpuResumeIntr(oldIntr);
 *     return wasSet;
 * }
 */
    .ent sysregBusClockControl
sysregBusClockControl:
    addiu   $sp, $sp, -16
    sw      $ra, 0($sp)
    sw      $a0, 4($sp)
    jal     sceKernelCpuSuspendIntr
    sw      $a1, 8($sp)
    lw      $a0, 4($sp)
    lw      $a1, 8($sp)
    lui     $t0, 0xBC10
    lw      $t1, 0x50($t0)
    and     $t2, $t1, $a0
    xor     $t3, $t1, $t2
    sltu    $t2, $zero, $t2
    sw      $t2, 12($sp)
    or      $t1, $t1, $a0
    movz    $t1, $t3, $a1
    move    $a0, $v0
    jal     sceKernelCpuResumeIntr
    sw      $t1, 0x50($t0)
    lw      $ra, 0($sp)
    lw      $v0, 12($sp)
    jr      $ra
    addiu   $sp, $sp, 16
    .end sysregBusClockControl

/* Subroutine sceSysregAtaClkEnable - Address 0x00000510 */
/*
 * s32 sceSysregAtaClkEnable(void)
 * {
 *     return sysregClk1Control(0x1, 1);
 * }
 */
    .ent sceSysregAtaClkEnable
sceSysregAtaClkEnable:
    li      $a0, 1
    j       sysregClk1Control
    li      $a1, 1
    .end sceSysregAtaClkEnable

/* Subroutine sceSysregAtaClkDisable - Address 0x0000051C */
/*
 * s32 sceSysregAtaClkDisable(void)
 * {
 *     return sysregClk1Control(0x1, 0);
 * }
 */
    .ent sceSysregAtaClkDisable
sceSysregAtaClkDisable:
    li      $a0, 1
    j       sysregClk1Control
    li      $a1, 0
    .end sceSysregAtaClkDisable

/* Subroutine sceSysregAtahddClkEnable - Address 0x00000528 */
/*
 * s32 sceSysregAtahddClkEnable(void)
 * {
 *     return sysregClk1Control(0x2, 1);
 * }
 */
    .ent sceSysregAtahddClkEnable
sceSysregAtahddClkEnable:
    li      $a0, 2
    j       sysregClk1Control
    li      $a1, 1
    .end sceSysregAtahddClkEnable

/* Subroutine sceSysregAtahddClkDisable - Address 0x00000534 */
/*
 * s32 sceSysregAtahddClkDisable(void)
 * {
 *     return sysregClk1Control(0x2, 0);
 * }
 */
    .ent sceSysregAtahddClkDisable
sceSysregAtahddClkDisable:
    li      $a0, 2
    j       sysregClk1Control
    li      $a1, 0
    .end sceSysregAtahddClkDisable

/* Subroutine sceSysregUsbhostClkEnable - Address 0x00000540 */
/*
 * s32 sceSysregUsbhostClkEnable(void)
 * {
 *     return sysregClk1Control(0x10000, 1);
 * }
 */
    .ent sceSysregUsbhostClkEnable
sceSysregUsbhostClkEnable:
    lui     $a0, 0x1
    j       sysregClk1Control
    li      $a1, 1
    .end sceSysregUsbhostClkEnable

/* Subroutine sceSysregUsbhostClkDisable - Address 0x0000054C */
/*
 * s32 sceSysregUsbhostClkDisable(void)
 * {
 *     return sysregClk1Control(0x10000, 0);
 * }
 */
    .ent sceSysregUsbhostClkDisable
sceSysregUsbhostClkDisable:
    lui     $a0, 0x1
    j       sysregClk1Control
    li      $a1, 0
    .end sceSysregUsbhostClkDisable

/* Subroutine sceSysregMsifClkEnable - Address 0x00000558 */
/*
 * s32 sceSysregMsifClkEnable(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregClk1Control(0x100 << no, 1);
 * }
 */
    .ent sceSysregMsifClkEnable
sceSysregMsifClkEnable:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    li      $a1, 0x100
    sllv    $a0, $a1, $a0
    j       sysregClk1Control
    li      $a1, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregMsifClkEnable

/* Subroutine sceSysregMsifClkDisable - Address 0x00000584 */
/*
 * s32 sceSysregMsifClkDisable(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregClk1Control(0x100 << no, 0);
 * }
 */
    .ent sceSysregMsifClkDisable
sceSysregMsifClkDisable:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    li      $a1, 0x100
    sllv    $a0, $a1, $a0
    j       sysregClk1Control
    li      $a1, 0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregMsifClkDisable

/* Subroutine sceSysreg_driver_A7C82BDD - Address 0x000005B0 */
/*
 * s32 sceSysreg_driver_A7C82BDD(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregClk1Control(0x1000000 << no, 1);
 * }
 */
    .ent sceSysreg_driver_A7C82BDD
sceSysreg_driver_A7C82BDD:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    lui     $a1, 0x100
    sllv    $a0, $a1, $a0
    j       sysregClk1Control
    li      $a1, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysreg_driver_A7C82BDD

/* Subroutine sceSysreg_driver_FF0E07B1 - Address 0x000005DC */
/*
 * s32 sceSysreg_driver_FF0E07B1(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregClk1Control(0x1000000 << no, 0);
 * }
 */
    .ent sceSysreg_driver_FF0E07B1
sceSysreg_driver_FF0E07B1:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    lui     $a1, 0x100
    sllv    $a0, $a1, $a0
    j       sysregClk1Control
    li      $a1, 0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysreg_driver_FF0E07B1

/* Subroutine sceSysregSpiClkEnable - Address 0x00000608 */
/*
 * s32 sceSysregSpiClkEnable(s32 no)
 * {
 *     if (no < 0 || no >= 6)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregClk2Control(0x1 << no, 1);
 * }
 */
    .ent sceSysregSpiClkEnable
sceSysregSpiClkEnable:
    bltz    $a0, 1f
    slti    $a1, $a0, 6
    beqz    $a1, 1f
    li      $a1, 1
    sllv    $a0, $a1, $a0
    j       sysregClk2Control
    li      $a1, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregSpiClkEnable

/* Subroutine sceSysregSpiClkDisable - Address 0x00000634 */
/*
 * s32 sceSysregSpiClkDisable(s32 no)
 * {
 *     if (no < 0 || no >= 6)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregClk2Control(0x1 << no, 0);
 * }
 */
    .ent sceSysregSpiClkDisable
sceSysregSpiClkDisable:
    bltz    $a0, 1f
    slti    $a1, $a0, 6
    beqz    $a1, 1f
    li      $a1, 1
    sllv    $a0, $a1, $a0
    j       sysregClk2Control
    li      $a1, 0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregSpiClkDisable

/* Subroutine sceSysregUartClkEnable - Address 0x00000660 */
/*
 * s32 sceSysregUartClkEnable(s32 no)
 * {
 *     if (no < 0 || no >= 6)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregClk2Control(0x40 << no, 1);
 * }
 */
    .ent sceSysregUartClkEnable
sceSysregUartClkEnable:
    bltz    $a0, 1f
    slti    $a1, $a0, 6
    beqz    $a1, 1f
    li      $a1, 0x40
    sllv    $a0, $a1, $a0
    j       sysregClk2Control
    li      $a1, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregUartClkEnable

/* Subroutine sceSysregUartClkDisable - Address 0x0000068C */
/*
 * s32 sceSysregUartClkDisable(s32 no)
 * {
 *     if (no < 0 || no >= 6)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregClk2Control(0x40 << no, 0);
 * }
 */
    .ent sceSysregUartClkDisable
sceSysregUartClkDisable:
    bltz    $a0, 1f
    slti    $a1, $a0, 6
    beqz    $a1, 1f
    li      $a1, 0x40
    sllv    $a0, $a1, $a0
    j       sysregClk2Control
    li      $a1, 0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregUartClkDisable

/* Subroutine sceSysregApbTimerClkEnable - Address 0x000006B8 */
/*
 * s32 sceSysregApbTimerClkEnable(s32 no)
 * {
 *     if (no < 0 || no >= 4)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregClk2Control(0x1000 << no, 1);
 * }
 */
    .ent sceSysregApbTimerClkEnable
sceSysregApbTimerClkEnable:
    bltz    $a0, 1f
    slti    $a1, $a0, 4
    beqz    $a1, 1f
    li      $a1, 0x1000
    sllv    $a0, $a1, $a0
    j       sysregClk2Control
    li      $a1, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregApbTimerClkEnable

/* Subroutine sceSysregApbTimerClkDisable - Address 0x000006E4 */
/*
 * s32 sceSysregApbTimerClkDisable(s32 no)
 * {
 *     if (no < 0 || no >= 4)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregClk2Control(0x1000 << no, 0);
 * }
 */
    .ent sceSysregApbTimerClkDisable
sceSysregApbTimerClkDisable:
    bltz    $a0, 1f
    slti    $a1, $a0, 4
    beqz    $a1, 1f
    li      $a1, 0x1000
    sllv    $a0, $a1, $a0
    j       sysregClk2Control
    li      $a1, 0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregApbTimerClkDisable

/* Subroutine sceSysregAudioClkEnable - Address 0x00000710 */
/*
 * s32 sceSysregAudioClkEnable(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregClk2Control(0x10000 << no, 1);
 * }
 */
    .ent sceSysregAudioClkEnable
sceSysregAudioClkEnable:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    lui     $a1, 0x1
    sllv    $a0, $a1, $a0
    j       sysregClk2Control
    li      $a1, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregAudioClkEnable

/* Subroutine sceSysregAudioClkDisable - Address 0x0000073C */
/*
 * s32 sceSysregAudioClkDisable(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregClk2Control(0x10000 << no, 0);
 * }
 */
    .ent sceSysregAudioClkDisable
sceSysregAudioClkDisable:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    lui     $a1, 0x1
    sllv    $a0, $a1, $a0
    j       sysregClk2Control
    li      $a1, 0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregAudioClkDisable

/* Subroutine sysregLcdcClkEnable - Address 0x00000768 */
/*
 * s32 sysregLcdcClkEnable(void)
 * {
 *     return sysregClk2Control(0x40000, 1);
 * }
 */
    .ent sysregLcdcClkEnable
sysregLcdcClkEnable:
    lui     $a0, 0x4
    j       sysregClk2Control
    li      $a1, 1
    .end sysregLcdcClkEnable

/* Subroutine sysregLcdcClkDisable - Address 0x00000774 */
/*
 * s32 sysregLcdcClkDisable(void)
 * {
 *     return sysregClk2Control(0x40000, 0);
 * }
 */
    .ent sysregLcdcClkDisable
sysregLcdcClkDisable:
    lui     $a0, 0x4
    j       sysregClk2Control
    li      $a1, 0
    .end sysregLcdcClkDisable

/* Subroutine sysregPwmClkEnable - Address 0x00000780 */
/*
 * s32 sysregPwmClkEnable(void)
 * {
 *     return sysregClk2Control(0x80000, 1);
 * }
 */
    .ent sysregPwmClkEnable
sysregPwmClkEnable:
    lui     $a0, 0x8
    j       sysregClk2Control
    li      $a1, 1
    .end sysregPwmClkEnable

/* Subroutine sysregPwmClkDisable - Address 0x0000078C */
/*
 * s32 sysregPwmClkDisable(void)
 * {
 *     return sysregClk2Control(0x80000, 0);
 * }
 */
    .ent sysregPwmClkDisable
sysregPwmClkDisable:
    lui     $a0, 0x8
    j       sysregClk2Control
    li      $a1, 0
    .end sysregPwmClkDisable

/* Subroutine sysregClk2Bit20Enable - Address 0x00000798 */
/*
 * s32 sysregClk2Bit20Enable(void)
 * {
 *     return sysregClk2Control(0x100000, 1);
 * }
 */
    .ent sysregClk2Bit20Enable
sysregClk2Bit20Enable:
    lui     $a0, 0x10
    j       sysregClk2Control
    li      $a1, 1
    .end sysregClk2Bit20Enable

/* Subroutine sysregClk2Bit20Disable - Address 0x000007A4 */
/*
 * s32 sysregClk2Bit20Disable(void)
 * {
 *     return sysregClk2Control(0x100000, 0);
 * }
 */
    .ent sysregClk2Bit20Disable
sysregClk2Bit20Disable:
    lui     $a0, 0x10
    j       sysregClk2Control
    li      $a1, 0
    .end sysregClk2Bit20Disable

/* Subroutine sysregI2cClkEnable - Address 0x000007B0 */
/*
 * s32 sysregI2cClkEnable(void)
 * {
 *     return sysregClk2Control(0x200000, 1);
 * }
 */
    .ent sysregI2cClkEnable
sysregI2cClkEnable:
    lui     $a0, 0x20
    j       sysregClk2Control
    li      $a1, 1
    .end sysregI2cClkEnable

/* Subroutine sysregI2cClkDisable - Address 0x000007BC */
/*
 * s32 sysregI2cClkDisable(void)
 * {
 *     return sysregClk2Control(0x200000, 0);
 * }
 */
    .ent sysregI2cClkDisable
sysregI2cClkDisable:
    lui     $a0, 0x20
    j       sysregClk2Control
    li      $a1, 0
    .end sysregI2cClkDisable

/* Subroutine sceSysregSircsClkEnable - Address 0x000007C8 */
/*
 * s32 sceSysregSircsClkEnable(void)
 * {
 *     return sysregClk2Control(0x400000, 1);
 * }
 */
    .ent sceSysregSircsClkEnable
sceSysregSircsClkEnable:
    lui     $a0, 0x40
    j       sysregClk2Control
    li      $a1, 1
    .end sceSysregSircsClkEnable

/* Subroutine sceSysregSircsClkDisable - Address 0x000007D4 */
/*
 * s32 sceSysregSircsClkDisable(void)
 * {
 *     return sysregClk2Control(0x400000, 0);
 * }
 */
    .ent sceSysregSircsClkDisable
sceSysregSircsClkDisable:
    lui     $a0, 0x40
    j       sysregClk2Control
    li      $a1, 0
    .end sceSysregSircsClkDisable

/* Subroutine sceSysregGpioClkEnable - Address 0x000007E0 */
/*
 * s32 sceSysregGpioClkEnable(void)
 * {
 *     return sysregClk2Control(0x800000, 1);
 * }
 */
    .ent sceSysregGpioClkEnable
sceSysregGpioClkEnable:
    lui     $a0, 0x80
    j       sysregClk2Control
    li      $a1, 1
    .end sceSysregGpioClkEnable

/* Subroutine sceSysregGpioClkDisable - Address 0x000007EC */
/*
 * s32 sceSysregGpioClkDisable(void)
 * {
 *     return sysregClk2Control(0x800000, 0);
 * }
 */
    .ent sceSysregGpioClkDisable
sceSysregGpioClkDisable:
    lui     $a0, 0x80
    j       sysregClk2Control
    li      $a1, 0
    .end sceSysregGpioClkDisable

/* Subroutine sceSysregAudioClkoutClkEnable - Address 0x000007F8 */
/*
 * s32 sceSysregAudioClkoutClkEnable(void)
 * {
 *     return sysregClk2Control(0x1000000, 1);
 * }
 */
    .ent sceSysregAudioClkoutClkEnable
sceSysregAudioClkoutClkEnable:
    lui     $a0, 0x100
    j       sysregClk2Control
    li      $a1, 1
    .end sceSysregAudioClkoutClkEnable

/* Subroutine sceSysregAudioClkoutClkDisable - Address 0x00000804 */
/*
 * s32 sceSysregAudioClkoutClkDisable(void)
 * {
 *     return sysregClk2Control(0x1000000, 0);
 * }
 */
    .ent sceSysregAudioClkoutClkDisable
sceSysregAudioClkoutClkDisable:
    lui     $a0, 0x100
    j       sysregClk2Control
    li      $a1, 0
    .end sceSysregAudioClkoutClkDisable

/* Subroutine sceSysreg_driver_F9C93DD4 - Address 0x00000810 */
/*
 * s32 sceSysreg_driver_F9C93DD4(void)
 * {
 *     return sysregClk2Control(0x2000000, 1);
 * }
 */
    .ent sceSysreg_driver_F9C93DD4
sceSysreg_driver_F9C93DD4:
    lui     $a0, 0x200
    j       sysregClk2Control
    li      $a1, 1
    .end sceSysreg_driver_F9C93DD4

/* Subroutine sceSysreg_driver_B6296512 - Address 0x0000081C */
/*
 * s32 sceSysreg_driver_B6296512(void)
 * {
 *     return sysregClk2Control(0x2000000, 0);
 * }
 */
    .ent sceSysreg_driver_B6296512
sceSysreg_driver_B6296512:
    lui     $a0, 0x200
    j       sysregClk2Control
    li      $a1, 0
    .end sceSysreg_driver_B6296512

/* Subroutine sysregClk1Control - Address 0x00000828 */
/*
 * static s32 sysregClk1Control(u32 mask, s32 set)
 * {
 *     s32 oldIntr = sceKernelCpuSuspendIntr();
 *     u32 val = HW(0xBC100054);
 *     s32 wasSet = (val & mask) != 0;
 *
 *     if (set)
 *         val |= mask;
 *     else
 *         val &= ~mask;
 *     HW(0xBC100054) = val;
 *     sceKernelCpuResumeIntr(oldIntr);
 *     return wasSet;
 * }
 */
    .ent sysregClk1Control
sysregClk1Control:
    addiu   $sp, $sp, -16
    sw      $ra, 0($sp)
    sw      $a0, 4($sp)
    jal     sceKernelCpuSuspendIntr
    sw      $a1, 8($sp)
    lw      $a0, 4($sp)
    lw      $a1, 8($sp)
    lui     $t0, 0xBC10
    lw      $t1, 0x54($t0)
    and     $t2, $t1, $a0
    xor     $t3, $t1, $t2
    sltu    $t2, $zero, $t2
    sw      $t2, 12($sp)
    or      $t1, $t1, $a0
    movz    $t1, $t3, $a1
    move    $a0, $v0
    jal     sceKernelCpuResumeIntr
    sw      $t1, 0x54($t0)
    lw      $ra, 0($sp)
    lw      $v0, 12($sp)
    jr      $ra
    addiu   $sp, $sp, 16
    .end sysregClk1Control

/* Subroutine sysregClk2Control - Address 0x00000880 */
/*
 * static s32 sysregClk2Control(u32 mask, s32 set)
 * {
 *     s32 oldIntr = sceKernelCpuSuspendIntr();
 *     u32 val = HW(0xBC100058);
 *     s32 wasSet = (val & mask) != 0;
 *
 *     if (set)
 *         val |= mask;
 *     else
 *         val &= ~mask;
 *     HW(0xBC100058) = val;
 *     sceKernelCpuResumeIntr(oldIntr);
 *     return wasSet;
 * }
 */
    .ent sysregClk2Control
sysregClk2Control:
    addiu   $sp, $sp, -16
    sw      $ra, 0($sp)
    sw      $a0, 4($sp)
    jal     sceKernelCpuSuspendIntr
    sw      $a1, 8($sp)
    lw      $a0, 4($sp)
    lw      $a1, 8($sp)
    lui     $t0, 0xBC10
    lw      $t1, 0x58($t0)
    and     $t2, $t1, $a0
    xor     $t3, $t1, $t2
    sltu    $t2, $zero, $t2
    sw      $t2, 12($sp)
    or      $t1, $t1, $a0
    movz    $t1, $t3, $a1
    move    $a0, $v0
    jal     sceKernelCpuResumeIntr
    sw      $t1, 0x58($t0)
    lw      $ra, 0($sp)
    lw      $v0, 12($sp)
    jr      $ra
    addiu   $sp, $sp, 16
    .end sysregClk2Control

/* Subroutine sceSysreg_driver_FC0131A7 - Address 0x000008D8 */
/*
 * s32 sceSysreg_driver_FC0131A7(void)
 * {
 *     return sysregUsbClkSourceControl(1);
 * }
 */
    .ent sceSysreg_driver_FC0131A7
sceSysreg_driver_FC0131A7:
    j       sysregUsbClkSourceControl
    li      $a0, 1
    .end sceSysreg_driver_FC0131A7

/* Subroutine sceSysreg_driver_C9585F8E - Address 0x000008E0 */
/*
 * s32 sceSysreg_driver_C9585F8E(void)
 * {
 *     return sysregUsbClkSourceControl(0);
 * }
 */
    .ent sceSysreg_driver_C9585F8E
sceSysreg_driver_C9585F8E:
    j       sysregUsbClkSourceControl
    li      $a0, 0
    .end sceSysreg_driver_C9585F8E

/* Subroutine sceSysreg_driver_68AE6434 - Address 0x000008E8 */
/*
 * s32 sceSysreg_driver_68AE6434(void)
 * {
 *     return sysregUsbClkSourceControl(3);
 * }
 */
    .ent sceSysreg_driver_68AE6434
sceSysreg_driver_68AE6434:
    j       sysregUsbClkSourceControl
    li      $a0, 3
    .end sceSysreg_driver_68AE6434

/* Subroutine sceSysreg_driver_14EB1393 - Address 0x000008F0 */
/*
 * s32 sceSysreg_driver_14EB1393(void)
 * {
 *     return sysregUsbClkSourceControl(2);
 * }
 */
    .ent sceSysreg_driver_14EB1393
sceSysreg_driver_14EB1393:
    j       sysregUsbClkSourceControl
    li      $a0, 2
    .end sceSysreg_driver_14EB1393

/*
 * Subroutine sysregUsbClkSourceControl - Address 0x000008F8
 *
 * flags: bit 0 = enable, bit 1 = second clock set. The original returns a stack slot it never writes.
 */
/*
 * static s32 sysregUsbClkSourceControl(s32 flags)
 * {
 *     s32 oldIntr = sceKernelCpuSuspendIntr();
 *     u32 val = HW(0xBC100054);
 *     u32 mask1 = 0x90;
 *     u32 mask2 = 0x10080;
 *
 *     if ((u32)HW(0xBC100040) >> 31) {
 *         mask1 = 0x10;
 *         mask2 = 0x04010010;
 *     }
 *     if ((flags >> 1) & 0x1)
 *         mask1 = mask2;
 *
 *     if (flags & 0x1)
 *         val |= mask1;
 *     else
 *         val &= ~mask1;
 *     HW(0xBC100054) = val;
 *     sceKernelCpuResumeIntr(oldIntr);
 *     return 0;
 * }
 */
    .ent sysregUsbClkSourceControl
sysregUsbClkSourceControl:
    addiu   $sp, $sp, -16
    sw      $ra, 0($sp)
    jal     sceKernelCpuSuspendIntr
    sw      $a0, 4($sp)
    lw      $a0, 4($sp)
    lui     $t0, 0xBC10
    lw      $t1, 0x54($t0)
    li      $t2, 0x90
    lui     $t3, 0x1
    ori     $t3, $t3, 0x80
    li      $t4, 0x10
    lui     $t5, 0x401
    ori     $t5, $t5, 0x10
    lw      $a1, 0x40($t0)
    ext     $a1, $a1, 31, 1
    movn    $t2, $t4, $a1
    movn    $t3, $t5, $a1
    ext     $a1, $a0, 1, 1
    movn    $t2, $t3, $a1
    nor     $t3, $t2, $t2
    and     $t1, $t1, $t3
    or      $t2, $t1, $t2
    andi    $a1, $a0, 0x1
    movn    $t1, $t2, $a1
    sw      $t1, 0x54($t0)
    jal     sceKernelCpuResumeIntr
    move    $a0, $v0
    lw      $ra, 0($sp)
    lw      $v0, 12($sp)
    jr      $ra
    addiu   $sp, $sp, 16
    .end sysregUsbClkSourceControl

/* Subroutine sceSysregUsbClkEnable - Address 0x00000974 */
/*
 * s32 sceSysregUsbClkEnable(u32 mask)
 * {
 *     return sysregUsbClkFieldControl(mask, 1);
 * }
 */
    .ent sceSysregUsbClkEnable
sceSysregUsbClkEnable:
    j       sysregUsbClkFieldControl
    li      $a1, 1
    .end sceSysregUsbClkEnable

/* Subroutine sceSysregUsbClkDisable - Address 0x0000097C */
/*
 * s32 sceSysregUsbClkDisable(u32 mask)
 * {
 *     return sysregUsbClkFieldControl(mask, 0);
 * }
 */
    .ent sceSysregUsbClkDisable
sceSysregUsbClkDisable:
    j       sysregUsbClkFieldControl
    li      $a1, 0
    .end sceSysregUsbClkDisable

/*
 * Subroutine sysregUsbClkFieldControl - Address 0x00000984
 *
 * Both paths of the original set the mask bits, so "set" has no effect (disable does not clear them).
 */
/*
 * static s32 sysregUsbClkFieldControl(u32 mask, s32 set)
 * {
 *     s32 oldIntr = sceKernelCpuSuspendIntr();
 *     u32 val = HW(0xBC100054);
 *     u32 field = (val >> 4) & 0xF;
 *     u32 newField;
 *
 *     if (set)
 *         newField = field | mask;
 *     else
 *         newField = field | mask;
 *     HW(0xBC100054) = (val & ~0xF0) | ((newField & 0xF) << 4);
 *     sceKernelCpuResumeIntr(oldIntr);
 *     return field;
 * }
 */
    .ent sysregUsbClkFieldControl
sysregUsbClkFieldControl:
    addiu   $sp, $sp, -16
    sw      $ra, 0($sp)
    sw      $a0, 4($sp)
    jal     sceKernelCpuSuspendIntr
    sw      $a1, 8($sp)
    lw      $a0, 4($sp)
    lw      $a1, 8($sp)
    lui     $t0, 0xBC10
    lw      $t1, 0x54($t0)
    ext     $t2, $t1, 4, 4
    sw      $t2, 12($sp)
    or      $t3, $t2, $a0
    xor     $t4, $t2, $t3
    or      $t4, $t2, $a0
    movz    $t4, $t3, $a1
    ins     $t1, $t4, 4, 4
    sw      $t1, 0x54($t0)
    jal     sceKernelCpuResumeIntr
    move    $a0, $v0
    lw      $ra, 0($sp)
    lw      $v0, 12($sp)
    jr      $ra
    addiu   $sp, $sp, 16
    .end sysregUsbClkFieldControl

/* Subroutine sceSysregEmcsmIoEnable - Address 0x000009E0 */
/*
 * s32 sceSysregEmcsmIoEnable(void)
 * {
 *     return sysregIoControl(0x2, 1);
 * }
 */
    .ent sceSysregEmcsmIoEnable
sceSysregEmcsmIoEnable:
    li      $a0, 2
    j       sysregIoControl
    li      $a1, 1
    .end sceSysregEmcsmIoEnable

/* Subroutine sceSysregEmcsmIoDisable - Address 0x000009EC */
/*
 * s32 sceSysregEmcsmIoDisable(void)
 * {
 *     return sysregIoControl(0x2, 0);
 * }
 */
    .ent sceSysregEmcsmIoDisable
sceSysregEmcsmIoDisable:
    li      $a0, 2
    j       sysregIoControl
    li      $a1, 0
    .end sceSysregEmcsmIoDisable

/* Subroutine sceSysregUsbIoEnable - Address 0x000009F8 */
/*
 * s32 sceSysregUsbIoEnable(void)
 * {
 *     return sysregIoControl(0x4, 1);
 * }
 */
    .ent sceSysregUsbIoEnable
sceSysregUsbIoEnable:
    li      $a0, 4
    j       sysregIoControl
    li      $a1, 1
    .end sceSysregUsbIoEnable

/* Subroutine sceSysregUsbIoDisable - Address 0x00000A04 */
/*
 * s32 sceSysregUsbIoDisable(void)
 * {
 *     return sysregIoControl(0x4, 0);
 * }
 */
    .ent sceSysregUsbIoDisable
sceSysregUsbIoDisable:
    li      $a0, 4
    j       sysregIoControl
    li      $a1, 0
    .end sceSysregUsbIoDisable

/* Subroutine sceSysregAtaIoEnable - Address 0x00000A10 */
/*
 * s32 sceSysregAtaIoEnable(void)
 * {
 *     return sysregIoControl(0x8, 1);
 * }
 */
    .ent sceSysregAtaIoEnable
sceSysregAtaIoEnable:
    li      $a0, 8
    j       sysregIoControl
    li      $a1, 1
    .end sceSysregAtaIoEnable

/* Subroutine sceSysregAtaIoDisable - Address 0x00000A1C */
/*
 * s32 sceSysregAtaIoDisable(void)
 * {
 *     return sysregIoControl(0x8, 0);
 * }
 */
    .ent sceSysregAtaIoDisable
sceSysregAtaIoDisable:
    li      $a0, 8
    j       sysregIoControl
    li      $a1, 0
    .end sceSysregAtaIoDisable

/* Subroutine sceSysregMsifIoEnable - Address 0x00000A28 */
/*
 * s32 sceSysregMsifIoEnable(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregIoControl(0x10 << no, 1);
 * }
 */
    .ent sceSysregMsifIoEnable
sceSysregMsifIoEnable:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    li      $a1, 0x10
    sllv    $a0, $a1, $a0
    j       sysregIoControl
    li      $a1, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregMsifIoEnable

/* Subroutine sceSysregMsifIoDisable - Address 0x00000A54 */
/*
 * s32 sceSysregMsifIoDisable(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregIoControl(0x10 << no, 0);
 * }
 */
    .ent sceSysregMsifIoDisable
sceSysregMsifIoDisable:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    li      $a1, 0x10
    sllv    $a0, $a1, $a0
    j       sysregIoControl
    li      $a1, 0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregMsifIoDisable

/* Subroutine sysregLcdcIoEnable - Address 0x00000A80 */
/*
 * s32 sysregLcdcIoEnable(void)
 * {
 *     return sysregIoControl(0x40, 1);
 * }
 */
    .ent sysregLcdcIoEnable
sysregLcdcIoEnable:
    li      $a0, 0x40
    j       sysregIoControl
    li      $a1, 1
    .end sysregLcdcIoEnable

/* Subroutine sysregLcdcIoDisable - Address 0x00000A8C */
/*
 * s32 sysregLcdcIoDisable(void)
 * {
 *     return sysregIoControl(0x40, 0);
 * }
 */
    .ent sysregLcdcIoDisable
sysregLcdcIoDisable:
    li      $a0, 0x40
    j       sysregIoControl
    li      $a1, 0
    .end sysregLcdcIoDisable

/* Subroutine sceSysregAudioIoEnable - Address 0x00000A98 */
/*
 * s32 sceSysregAudioIoEnable(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregIoControl(0x80 << no, 1);
 * }
 */
    .ent sceSysregAudioIoEnable
sceSysregAudioIoEnable:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    li      $a1, 0x80
    sllv    $a0, $a1, $a0
    j       sysregIoControl
    li      $a1, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregAudioIoEnable

/* Subroutine sceSysregAudioIoDisable - Address 0x00000AC4 */
/*
 * s32 sceSysregAudioIoDisable(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregIoControl(0x80 << no, 0);
 * }
 */
    .ent sceSysregAudioIoDisable
sceSysregAudioIoDisable:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    li      $a1, 0x80
    sllv    $a0, $a1, $a0
    j       sysregIoControl
    li      $a1, 0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregAudioIoDisable

/* Subroutine sysregI2cIoEnable - Address 0x00000AF0 */
/*
 * s32 sysregI2cIoEnable(void)
 * {
 *     return sysregIoControl(0x200, 1);
 * }
 */
    .ent sysregI2cIoEnable
sysregI2cIoEnable:
    li      $a0, 0x200
    j       sysregIoControl
    li      $a1, 1
    .end sysregI2cIoEnable

/* Subroutine sysregI2cIoDisable - Address 0x00000AFC */
/*
 * s32 sysregI2cIoDisable(void)
 * {
 *     return sysregIoControl(0x200, 0);
 * }
 */
    .ent sysregI2cIoDisable
sysregI2cIoDisable:
    li      $a0, 0x200
    j       sysregIoControl
    li      $a1, 0
    .end sysregI2cIoDisable

/* Subroutine sceSysregSircsIoEnable - Address 0x00000B08 */
/*
 * s32 sceSysregSircsIoEnable(void)
 * {
 *     return sysregIoControl(0x400, 1);
 * }
 */
    .ent sceSysregSircsIoEnable
sceSysregSircsIoEnable:
    li      $a0, 0x400
    j       sysregIoControl
    li      $a1, 1
    .end sceSysregSircsIoEnable

/* Subroutine sceSysregSircsIoDisable - Address 0x00000B14 */
/*
 * s32 sceSysregSircsIoDisable(void)
 * {
 *     return sysregIoControl(0x400, 0);
 * }
 */
    .ent sceSysregSircsIoDisable
sceSysregSircsIoDisable:
    li      $a0, 0x400
    j       sysregIoControl
    li      $a1, 0
    .end sceSysregSircsIoDisable

/* Subroutine sceSysregAudioClkoutIoEnable - Address 0x00000B20 */
/*
 * s32 sceSysregAudioClkoutIoEnable(void)
 * {
 *     return sysregIoControl(0x800, 1);
 * }
 */
    .ent sceSysregAudioClkoutIoEnable
sceSysregAudioClkoutIoEnable:
    li      $a0, 0x800
    j       sysregIoControl
    li      $a1, 1
    .end sceSysregAudioClkoutIoEnable

/* Subroutine sceSysregAudioClkoutIoDisable - Address 0x00000B2C */
/*
 * s32 sceSysregAudioClkoutIoDisable(void)
 * {
 *     return sysregIoControl(0x800, 0);
 * }
 */
    .ent sceSysregAudioClkoutIoDisable
sceSysregAudioClkoutIoDisable:
    li      $a0, 0x800
    j       sysregIoControl
    li      $a1, 0
    .end sceSysregAudioClkoutIoDisable

/* Subroutine sysregUnsupported1 - Address 0x00000B38 */
/*
 * s32 sysregUnsupported1(void)
 * {
 *     return SCE_ERROR_NOT_SUPPORTED;
 * }
 */
    .ent sysregUnsupported1
sysregUnsupported1:
    lui     $v0, 0x8000
    ori     $v0, $v0, 0x4
    jr      $ra
    nop
    .end sysregUnsupported1

/* Subroutine sysregUnsupported2 - Address 0x00000B48 */
/*
 * s32 sysregUnsupported2(void)
 * {
 *     return SCE_ERROR_NOT_SUPPORTED;
 * }
 */
    .ent sysregUnsupported2
sysregUnsupported2:
    lui     $v0, 0x8000
    ori     $v0, $v0, 0x4
    jr      $ra
    nop
    .end sysregUnsupported2

/* Subroutine sysregPwmIoEnable - Address 0x00000B58 */
/*
 * s32 sysregPwmIoEnable(void)
 * {
 *     return sysregIoControl(0x2000, 1);
 * }
 */
    .ent sysregPwmIoEnable
sysregPwmIoEnable:
    li      $a0, 0x2000
    j       sysregIoControl
    li      $a1, 1
    .end sysregPwmIoEnable

/* Subroutine sysregPwmIoDisable - Address 0x00000B64 */
/*
 * s32 sysregPwmIoDisable(void)
 * {
 *     return sysregIoControl(0x2000, 0);
 * }
 */
    .ent sysregPwmIoDisable
sysregPwmIoDisable:
    li      $a0, 0x2000
    j       sysregIoControl
    li      $a1, 0
    .end sysregPwmIoDisable

/* Subroutine sceSysregAtahddIoEnable - Address 0x00000B70 */
/*
 * s32 sceSysregAtahddIoEnable(void)
 * {
 *     return sysregIoControl(0x4000, 1);
 * }
 */
    .ent sceSysregAtahddIoEnable
sceSysregAtahddIoEnable:
    li      $a0, 0x4000
    j       sysregIoControl
    li      $a1, 1
    .end sceSysregAtahddIoEnable

/* Subroutine sceSysregAtahddIoDisable - Address 0x00000B7C */
/*
 * s32 sceSysregAtahddIoDisable(void)
 * {
 *     return sysregIoControl(0x4000, 0);
 * }
 */
    .ent sceSysregAtahddIoDisable
sceSysregAtahddIoDisable:
    li      $a0, 0x4000
    j       sysregIoControl
    li      $a1, 0
    .end sceSysregAtahddIoDisable

/* Subroutine sceSysregUartIoEnable - Address 0x00000B88 */
/*
 * s32 sceSysregUartIoEnable(s32 no)
 * {
 *     if (no < 0 || no >= 6)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregIoControl(0x10000 << no, 1);
 * }
 */
    .ent sceSysregUartIoEnable
sceSysregUartIoEnable:
    bltz    $a0, 1f
    slti    $a1, $a0, 6
    beqz    $a1, 1f
    lui     $a1, 0x1
    sllv    $a0, $a1, $a0
    j       sysregIoControl
    li      $a1, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregUartIoEnable

/* Subroutine sceSysregUartIoDisable - Address 0x00000BB4 */
/*
 * s32 sceSysregUartIoDisable(s32 no)
 * {
 *     if (no < 0 || no >= 6)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregIoControl(0x10000 << no, 0);
 * }
 */
    .ent sceSysregUartIoDisable
sceSysregUartIoDisable:
    bltz    $a0, 1f
    slti    $a1, $a0, 6
    beqz    $a1, 1f
    lui     $a1, 0x1
    sllv    $a0, $a1, $a0
    j       sysregIoControl
    li      $a1, 0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregUartIoDisable

/* Subroutine sceSysregSpiIoEnable - Address 0x00000BE0 */
/*
 * s32 sceSysregSpiIoEnable(s32 no)
 * {
 *     if (no < 0 || no >= 6)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregIoControl(0x1000000 << no, 1);
 * }
 */
    .ent sceSysregSpiIoEnable
sceSysregSpiIoEnable:
    bltz    $a0, 1f
    slti    $a1, $a0, 6
    beqz    $a1, 1f
    lui     $a1, 0x100
    sllv    $a0, $a1, $a0
    j       sysregIoControl
    li      $a1, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregSpiIoEnable

/* Subroutine sceSysregSpiIoDisable - Address 0x00000C0C */
/*
 * s32 sceSysregSpiIoDisable(s32 no)
 * {
 *     if (no < 0 || no >= 6)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregIoControl(0x1000000 << no, 0);
 * }
 */
    .ent sceSysregSpiIoDisable
sceSysregSpiIoDisable:
    bltz    $a0, 1f
    slti    $a1, $a0, 6
    beqz    $a1, 1f
    lui     $a1, 0x100
    sllv    $a0, $a1, $a0
    j       sysregIoControl
    li      $a1, 0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregSpiIoDisable

/* Subroutine sceSysreg_driver_19F4C92D - Address 0x00000C38 */
/*
 * s32 sceSysreg_driver_19F4C92D(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregIoControl(0x400000 << no, 1);
 * }
 */
    .ent sceSysreg_driver_19F4C92D
sceSysreg_driver_19F4C92D:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    lui     $a1, 0x40
    sllv    $a0, $a1, $a0
    j       sysregIoControl
    li      $a1, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysreg_driver_19F4C92D

/* Subroutine sceSysreg_driver_DA5B5ED9 - Address 0x00000C64 */
/*
 * s32 sceSysreg_driver_DA5B5ED9(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregIoControl(0x400000 << no, 0);
 * }
 */
    .ent sceSysreg_driver_DA5B5ED9
sceSysreg_driver_DA5B5ED9:
    bltz    $a0, 1f
    slti    $a1, $a0, 2
    beqz    $a1, 1f
    lui     $a1, 0x40
    sllv    $a0, $a1, $a0
    j       sysregIoControl
    li      $a1, 0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysreg_driver_DA5B5ED9

/* Subroutine sceSysreg_driver_0607A4C4 - Address 0x00000C90 */
/*
 * s32 sceSysreg_driver_0607A4C4(void)
 * {
 *     return sysregIoControl(0x40000000, 1);
 * }
 */
    .ent sceSysreg_driver_0607A4C4
sceSysreg_driver_0607A4C4:
    lui     $a0, 0x4000
    j       sysregIoControl
    li      $a1, 1
    .end sceSysreg_driver_0607A4C4

/* Subroutine sceSysreg_driver_803E5F37 - Address 0x00000C9C */
/*
 * s32 sceSysreg_driver_803E5F37(void)
 * {
 *     return sysregIoControl(0x40000000, 0);
 * }
 */
    .ent sceSysreg_driver_803E5F37
sceSysreg_driver_803E5F37:
    lui     $a0, 0x4000
    j       sysregIoControl
    li      $a1, 0
    .end sceSysreg_driver_803E5F37

/* Subroutine sysregIo8000Enable - Address 0x00000CA8 */
/*
 * s32 sysregIo8000Enable(void)
 * {
 *     return sysregIoControl(0x8000, 1);
 * }
 */
    .ent sysregIo8000Enable
sysregIo8000Enable:
    li      $a0, 0x8000
    j       sysregIoControl
    li      $a1, 1
    .end sysregIo8000Enable

/* Subroutine sysregIo8000Disable - Address 0x00000CB4 */
/*
 * s32 sysregIo8000Disable(void)
 * {
 *     return sysregIoControl(0x8000, 0);
 * }
 */
    .ent sysregIo8000Disable
sysregIo8000Disable:
    li      $a0, 0x8000
    j       sysregIoControl
    li      $a1, 0
    .end sysregIo8000Disable

/* Subroutine sysregIo80000000Enable - Address 0x00000CC0 */
/*
 * s32 sysregIo80000000Enable(void)
 * {
 *     return sysregIoControl(0x80000000, 1);
 * }
 */
    .ent sysregIo80000000Enable
sysregIo80000000Enable:
    lui     $a0, 0x8000
    j       sysregIoControl
    li      $a1, 1
    .end sysregIo80000000Enable

/* Subroutine sysregIo80000000Disable - Address 0x00000CCC */
/*
 * s32 sysregIo80000000Disable(void)
 * {
 *     return sysregIoControl(0x80000000, 0);
 * }
 */
    .ent sysregIo80000000Disable
sysregIo80000000Disable:
    lui     $a0, 0x8000
    j       sysregIoControl
    li      $a1, 0
    .end sysregIo80000000Disable

/* Subroutine sysregIoControl - Address 0x00000CD8 */
/*
 * static s32 sysregIoControl(u32 mask, s32 set)
 * {
 *     s32 oldIntr = sceKernelCpuSuspendIntr();
 *     u32 val = HW(0xBC100078);
 *     s32 wasSet = (val & mask) != 0;
 *
 *     if (set)
 *         val |= mask;
 *     else
 *         val &= ~mask;
 *     HW(0xBC100078) = val;
 *     sceKernelCpuResumeIntr(oldIntr);
 *     return wasSet;
 * }
 */
    .ent sysregIoControl
sysregIoControl:
    addiu   $sp, $sp, -16
    sw      $ra, 0($sp)
    sw      $a0, 4($sp)
    jal     sceKernelCpuSuspendIntr
    sw      $a1, 8($sp)
    lw      $a0, 4($sp)
    lw      $a1, 8($sp)
    lui     $t0, 0xBC10
    lw      $t1, 0x78($t0)
    and     $t2, $t1, $a0
    xor     $t3, $t1, $t2
    sltu    $t2, $zero, $t2
    sw      $t2, 12($sp)
    or      $t1, $t1, $a0
    movz    $t1, $t3, $a1
    move    $a0, $v0
    jal     sceKernelCpuResumeIntr
    sw      $t1, 0x78($t0)
    lw      $ra, 0($sp)
    lw      $v0, 12($sp)
    jr      $ra
    addiu   $sp, $sp, 16
    .end sysregIoControl

/* Subroutine sceSysregGpioIoEnable - Address 0x00000D30 */
/*
 * s32 sceSysregGpioIoEnable(s32 no)
 * {
 *     if (no < 0 || no >= 32)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregGpioIoControl(0x1 << no, 1);
 * }
 */
    .ent sceSysregGpioIoEnable
sceSysregGpioIoEnable:
    bltz    $a0, 1f
    slti    $a1, $a0, 32
    beqz    $a1, 1f
    li      $a1, 1
    sllv    $a0, $a1, $a0
    j       sysregGpioIoControl
    li      $a1, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregGpioIoEnable

/* Subroutine sceSysregGpioIoDisable - Address 0x00000D5C */
/*
 * s32 sceSysregGpioIoDisable(s32 no)
 * {
 *     if (no < 0 || no >= 32)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregGpioIoControl(0x1 << no, 0);
 * }
 */
    .ent sceSysregGpioIoDisable
sceSysregGpioIoDisable:
    bltz    $a0, 1f
    slti    $a1, $a0, 32
    beqz    $a1, 1f
    li      $a1, 1
    sllv    $a0, $a1, $a0
    j       sysregGpioIoControl
    li      $a1, 0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregGpioIoDisable

/* Subroutine sysregGpioIoControl - Address 0x00000D88 */
/*
 * static s32 sysregGpioIoControl(u32 mask, s32 set)
 * {
 *     s32 oldIntr = sceKernelCpuSuspendIntr();
 *     u32 val = HW(0xBC10007C);
 *     s32 wasSet = (val & mask) != 0;
 *
 *     if (set)
 *         val |= mask;
 *     else
 *         val &= ~mask;
 *     HW(0xBC10007C) = val;
 *     sceKernelCpuResumeIntr(oldIntr);
 *     return wasSet;
 * }
 */
    .ent sysregGpioIoControl
sysregGpioIoControl:
    addiu   $sp, $sp, -16
    sw      $ra, 0($sp)
    sw      $a0, 4($sp)
    jal     sceKernelCpuSuspendIntr
    sw      $a1, 8($sp)
    lw      $a0, 4($sp)
    lw      $a1, 8($sp)
    lui     $t0, 0xBC10
    lw      $t1, 0x7C($t0)
    and     $t2, $t1, $a0
    xor     $t3, $t1, $t2
    sltu    $t2, $zero, $t2
    sw      $t2, 12($sp)
    or      $t1, $t1, $a0
    movz    $t1, $t3, $a1
    move    $a0, $v0
    jal     sceKernelCpuResumeIntr
    sw      $t1, 0x7C($t0)
    lw      $ra, 0($sp)
    lw      $v0, 12($sp)
    jr      $ra
    addiu   $sp, $sp, 16
    .end sysregGpioIoControl

/* Subroutine sceSysreg_driver_33EE43F0 - Address 0x00000DE0 */
/*
 * s32 sceSysreg_driver_33EE43F0(s32 no)
 * {
 *     return sysregReg74NibbleControl(no, 0, 0x1);
 * }
 */
    .ent sceSysreg_driver_33EE43F0
sceSysreg_driver_33EE43F0:
    li      $a2, 1
    j       sysregReg74NibbleControl
    li      $a1, 0
    .end sceSysreg_driver_33EE43F0

/* Subroutine sceSysreg_driver_6DA9347D - Address 0x00000DEC */
/*
 * s32 sceSysreg_driver_6DA9347D(s32 no)
 * {
 *     return sysregReg74NibbleControl(no, 1, 0x1);
 * }
 */
    .ent sceSysreg_driver_6DA9347D
sceSysreg_driver_6DA9347D:
    li      $a2, 1
    j       sysregReg74NibbleControl
    li      $a1, 1
    .end sceSysreg_driver_6DA9347D

/* Subroutine sceSysreg_driver_9E2F8FD5 - Address 0x00000DF8 */
/*
 * s32 sceSysreg_driver_9E2F8FD5(s32 no)
 * {
 *     return sysregReg74NibbleControl(no, 0, 0x2);
 * }
 */
    .ent sceSysreg_driver_9E2F8FD5
sceSysreg_driver_9E2F8FD5:
    li      $a2, 2
    j       sysregReg74NibbleControl
    li      $a1, 0
    .end sceSysreg_driver_9E2F8FD5

/* Subroutine sceSysreg_driver_4C0BED71 - Address 0x00000E04 */
/*
 * s32 sceSysreg_driver_4C0BED71(s32 no)
 * {
 *     return sysregReg74NibbleControl(no, 1, 0x2);
 * }
 */
    .ent sceSysreg_driver_4C0BED71
sceSysreg_driver_4C0BED71:
    li      $a2, 2
    j       sysregReg74NibbleControl
    li      $a1, 1
    .end sceSysreg_driver_4C0BED71

/* Subroutine sceSysreg_driver_1561BCD2 - Address 0x00000E10 */
/*
 * s32 sceSysreg_driver_1561BCD2(void)
 * {
 *     return sysregReg74Control(0x100, 1);
 * }
 */
    .ent sceSysreg_driver_1561BCD2
sceSysreg_driver_1561BCD2:
    li      $a0, 0x100
    j       sysregReg74Control
    li      $a1, 1
    .end sceSysreg_driver_1561BCD2

/* Subroutine sceSysreg_driver_9275DD37 - Address 0x00000E1C */
/*
 * s32 sceSysreg_driver_9275DD37(void)
 * {
 *     return sysregReg74Control(0x100, 0);
 * }
 */
    .ent sceSysreg_driver_9275DD37
sceSysreg_driver_9275DD37:
    li      $a0, 0x100
    j       sysregReg74Control
    li      $a1, 0
    .end sceSysreg_driver_9275DD37

/* Subroutine sysregReg74NibbleControl - Address 0x00000E28 */
/*
 * static s32 sysregReg74NibbleControl(s32 no, s32 set, u32 mask)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregReg74Control(mask << (no * 4), set);
 * }
 */
    .ent sysregReg74NibbleControl
sysregReg74NibbleControl:
    bltz    $a0, 1f
    slti    $v0, $a0, 2
    beqz    $v0, 1f
    sll     $a0, $a0, 2
    j       sysregReg74Control
    sllv    $a0, $a2, $a0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sysregReg74NibbleControl

/* Subroutine sceSysreg_driver_84E0F197 - Address 0x00000E50 */
/*
 * s32 sceSysreg_driver_84E0F197(s32 no, s32 set)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return sysregReg74Control(0x10000 << (no * 2), set);
 * }
 */
    .ent sceSysreg_driver_84E0F197
sceSysreg_driver_84E0F197:
    bltz    $a0, 1f
    slti    $v0, $a0, 2
    beqz    $v0, 1f
    sll     $a0, $a0, 1
    lui     $v0, 0x1
    j       sysregReg74Control
    sllv    $a0, $v0, $a0
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysreg_driver_84E0F197

/* Subroutine sysregReg74Control - Address 0x00000E7C */
/*
 * static s32 sysregReg74Control(u32 mask, s32 set)
 * {
 *     s32 oldIntr = sceKernelCpuSuspendIntr();
 *     u32 val = HW(0xBC100074);
 *     s32 wasSet = (val & mask) != 0;
 *
 *     if (set)
 *         val |= mask;
 *     else
 *         val &= ~mask;
 *     HW(0xBC100074) = val;
 *     sceKernelCpuResumeIntr(oldIntr);
 *     return wasSet;
 * }
 */
    .ent sysregReg74Control
sysregReg74Control:
    addiu   $sp, $sp, -16
    sw      $ra, 0($sp)
    sw      $a0, 4($sp)
    jal     sceKernelCpuSuspendIntr
    sw      $a1, 8($sp)
    lw      $a0, 4($sp)
    lw      $a1, 8($sp)
    lui     $t0, 0xBC10
    lw      $t1, 0x74($t0)
    and     $t2, $t1, $a0
    xor     $t3, $t1, $t2
    sltu    $t2, $zero, $t2
    sw      $t2, 12($sp)
    or      $t1, $t1, $a0
    movz    $t1, $t3, $a1
    move    $a0, $v0
    jal     sceKernelCpuResumeIntr
    sw      $t1, 0x74($t0)
    lw      $ra, 0($sp)
    lw      $v0, 12($sp)
    jr      $ra
    addiu   $sp, $sp, 16
    .end sysregReg74Control

/* Subroutine sceSysregUsbGetConnectStatus - Address 0x00000ED4 */
/*
 * s32 sceSysregUsbGetConnectStatus(void)
 * {
 *     return HW(0xBC100080) & 0x1;
 * }
 */
    .ent sceSysregUsbGetConnectStatus
sceSysregUsbGetConnectStatus:
    lui     $v0, 0xBC10
    lw      $v0, 0x80($v0)
    jr      $ra
    andi    $v0, $v0, 0x1
    .end sceSysregUsbGetConnectStatus

/* Subroutine sceSysregUsbQueryIntr - Address 0x00000EE4 */
/*
 * s32 sceSysregUsbQueryIntr(void)
 * {
 *     return (HW(0xBC100080) >> 1) & 0xF;
 * }
 */
    .ent sceSysregUsbQueryIntr
sceSysregUsbQueryIntr:
    lui     $v0, 0xBC10
    lw      $v0, 0x80($v0)
    jr      $ra
    ext     $v0, $v0, 1, 4
    .end sceSysregUsbQueryIntr

/* Subroutine sceSysregUsbAcquireIntr - Address 0x00000EF4 */
/*
 * s32 sceSysregUsbAcquireIntr(s32 mask)
 * {
 *     s32 oldIntr = sceKernelCpuSuspendIntr();
 *     s32 intr = (HW(0xBC100080) >> 1) & 0xF;
 *
 *     HW(0xBC100080) = ((mask & intr) & 0xF) << 1;
 *     sceKernelCpuResumeIntrWithSync(oldIntr);
 *     return intr;
 * }
 */
    .ent sceSysregUsbAcquireIntr
sceSysregUsbAcquireIntr:
    addiu   $sp, $sp, -16
    sw      $ra, 0($sp)
    jal     sceKernelCpuSuspendIntr
    sw      $a0, 4($sp)
    lw      $a0, 4($sp)
    lui     $t0, 0xBC10
    lw      $t1, 0x80($t0)
    ext     $t1, $t1, 1, 4
    sw      $t1, 8($sp)
    and     $a0, $a0, $t1
    andi    $a0, $a0, 0xF
    sll     $a0, $a0, 1
    sw      $a0, 0x80($t0)
    jal     sceKernelCpuResumeIntrWithSync
    move    $a0, $v0
    lw      $ra, 0($sp)
    lw      $v0, 8($sp)
    jr      $ra
    addiu   $sp, $sp, 16
    .end sceSysregUsbAcquireIntr

/* Subroutine sceSysregUsbhostQueryIntr - Address 0x00000F40 */
/*
 * s32 sceSysregUsbhostQueryIntr(void)
 * {
 *     return HW(0xBC1000B0) & 0x7;
 * }
 */
    .ent sceSysregUsbhostQueryIntr
sceSysregUsbhostQueryIntr:
    lui     $v0, 0xBC10
    lw      $v0, 0xB0($v0)
    jr      $ra
    andi    $v0, $v0, 0x7
    .end sceSysregUsbhostQueryIntr

/* Subroutine sceSysregUsbhostAcquireIntr - Address 0x00000F50 */
/*
 * s32 sceSysregUsbhostAcquireIntr(s32 mask)
 * {
 *     s32 oldIntr = sceKernelCpuSuspendIntr();
 *     s32 intr = HW(0xBC1000B0) & 0x7;
 *
 *     HW(0xBC1000B0) = (mask & intr) & 0x7;
 *     sceKernelCpuResumeIntrWithSync(oldIntr);
 *     return intr;
 * }
 */
    .ent sceSysregUsbhostAcquireIntr
sceSysregUsbhostAcquireIntr:
    addiu   $sp, $sp, -16
    sw      $ra, 0($sp)
    jal     sceKernelCpuSuspendIntr
    sw      $a0, 4($sp)
    lw      $a0, 4($sp)
    lui     $t0, 0xBC10
    lw      $t1, 0xB0($t0)
    andi    $t1, $t1, 0x7
    sw      $t1, 8($sp)
    and     $a0, $a0, $t1
    andi    $a0, $a0, 0x7
    sw      $a0, 0xB0($t0)
    jal     sceKernelCpuResumeIntrWithSync
    move    $a0, $v0
    lw      $ra, 0($sp)
    lw      $v0, 8($sp)
    jr      $ra
    addiu   $sp, $sp, 16
    .end sceSysregUsbhostAcquireIntr

/* Subroutine sceSysregMsifGetConnectStatus - Address 0x00000F98 */
/*
 * s32 sceSysregMsifGetConnectStatus(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return ((u32)HW(0xBC100080) >> (no * 8) >> 8) & 0x1;
 * }
 */
    .ent sceSysregMsifGetConnectStatus
sceSysregMsifGetConnectStatus:
    bltz    $a0, 1f
    slti    $v0, $a0, 2
    beqz    $v0, 1f
    lui     $v0, 0xBC10
    lw      $v0, 0x80($v0)
    sll     $a0, $a0, 3
    srlv    $v0, $v0, $a0
    jr      $ra
    ext     $v0, $v0, 8, 1
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregMsifGetConnectStatus

/* Subroutine sceSysregMsifQueryConnectIntr - Address 0x00000FCC */
/*
 * s32 sceSysregMsifQueryConnectIntr(s32 no)
 * {
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     return ((u32)HW(0xBC100080) >> (no * 8) >> 9) & 0x7;
 * }
 */
    .ent sceSysregMsifQueryConnectIntr
sceSysregMsifQueryConnectIntr:
    bltz    $a0, 1f
    slti    $v0, $a0, 2
    beqz    $v0, 1f
    lui     $v0, 0xBC10
    lw      $v0, 0x80($v0)
    sll     $a0, $a0, 3
    srlv    $v0, $v0, $a0
    jr      $ra
    ext     $v0, $v0, 9, 3
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregMsifQueryConnectIntr

/* Subroutine sceSysregMsifAcquireConnectIntr - Address 0x00001000 */
/*
 * s32 sceSysregMsifAcquireConnectIntr(s32 no, s32 mask)
 * {
 *     s32 oldIntr;
 *     s32 intr;
 *
 *     if (no < 0 || no >= 2)
 *         return SCE_ERROR_INVALID_INDEX;
 *
 *     oldIntr = sceKernelCpuSuspendIntr();
 *     intr = ((u32)HW(0xBC100080) >> (no * 8) >> 9) & 0x7;
 *     HW(0xBC100080) = ((mask & intr) << 9) << (no * 8);
 *     sceKernelCpuResumeIntrWithSync(oldIntr);
 *     return intr;
 * }
 */
    .ent sceSysregMsifAcquireConnectIntr
sceSysregMsifAcquireConnectIntr:
    bltz    $a0, 1f
    slti    $v0, $a0, 2
    beqz    $v0, 1f
    nop
    addiu   $sp, $sp, -16
    sw      $ra, 0($sp)
    sw      $a0, 4($sp)
    jal     sceKernelCpuSuspendIntr
    sw      $a1, 8($sp)
    lw      $a0, 4($sp)
    lw      $a1, 8($sp)
    lui     $t0, 0xBC10
    lw      $t1, 0x80($t0)
    sll     $a0, $a0, 3
    srlv    $t1, $t1, $a0
    ext     $t1, $t1, 9, 3
    sw      $t1, 12($sp)
    and     $a1, $a1, $t1
    sll     $a1, $a1, 9
    sllv    $a1, $a1, $a0
    sw      $a1, 0x80($t0)
    jal     sceKernelCpuResumeIntrWithSync
    move    $a0, $v0
    lw      $ra, 0($sp)
    lw      $v0, 12($sp)
    jr      $ra
    addiu   $sp, $sp, 16
1:
    return_error SCE_ERROR_INVALID_INDEX
    .end sceSysregMsifAcquireConnectIntr

/* Subroutine sceSysregInterruptToOther - Address 0x0000107C */
/*
 * s32 sceSysregInterruptToOther(void)
 * {
 *     pspSync();
 *     HW(0xBC100044) = 1;
 *     pspSync();
 *     return 0;
 * }
 */
    .ent sceSysregInterruptToOther
sceSysregInterruptToOther:
    lui     $v0, 0xBC10
    li      $v1, 1
    sync
    sw      $v1, 0x44($v0)
    sync
    jr      $ra
    move    $v0, $zero
    .end sceSysregInterruptToOther

/* Subroutine sceSysregSemaTryLock - Address 0x00001098 */
/*
 * s32 sceSysregSemaTryLock(void)
 * {
 *     s32 id;
 *
 *     asm volatile ("mfc0 %0, $22" : "=r" (id)); // CPU ID
 *     id += 1;
 *     pspSync();
 *     HW(0xBC100048) = id;
 *     return (HW(0xBC100048) & 0x3) == id ? 0 : -1;
 * }
 */
    .ent sceSysregSemaTryLock
sceSysregSemaTryLock:
    mfc0    $v1, $22
    lui     $v0, 0xBC10
    addiu   $v1, $v1, 1
    sync
    sw      $v1, 0x48($v0)
    lw      $v0, 0x48($v0)
    andi    $v0, $v0, 0x3
    xor     $v1, $v0, $v1
    li      $v0, -1
    jr      $ra
    movz    $v0, $zero, $v1
    .end sceSysregSemaTryLock

/* Subroutine sceSysregSemaUnlock - Address 0x000010C4 */
/*
 * s32 sceSysregSemaUnlock(void)
 * {
 *     pspSync();
 *     HW(0xBC100048) = 0;
 *     pspSync();
 *     return 0;
 * }
 */
    .ent sceSysregSemaUnlock
sceSysregSemaUnlock:
    lui     $v0, 0xBC10
    li      $v1, 0
    sync
    sw      $v1, 0x48($v0)
    sync
    jr      $ra
    move    $v0, $zero
    .end sceSysregSemaUnlock

/* Subroutine sceSysreg_driver_1E62714E - Address 0x000010E0 */
/*
 * s32 sceSysreg_driver_1E62714E(u32 *addr)
 * {
 *     s32 oldIntr = sceKernelCpuSuspendIntr();
 *     u32 val;
 *
 *     while (sceSysregSemaTryLock() < 0)
 *         ;
 *     val = *addr;
 *     sceSysregSemaUnlock();
 *     sceKernelCpuResumeIntr(oldIntr);
 *     return val;
 * }
 */
    .ent sceSysreg_driver_1E62714E
sceSysreg_driver_1E62714E:
    addiu   $sp, $sp, -16
    sw      $ra, 0($sp)
    jal     sceKernelCpuSuspendIntr
    sw      $a0, 4($sp)
    move    $a0, $v0
1:
    jal     sceSysregSemaTryLock
    nop
    bltz    $v0, 1b
    nop
    lw      $t0, 4($sp)
    lw      $v0, 0($t0)
    jal     sceSysregSemaUnlock
    sw      $v0, 12($sp)
    jal     sceKernelCpuResumeIntr
    nop
    lw      $ra, 0($sp)
    lw      $v0, 12($sp)
    jr      $ra
    addiu   $sp, $sp, 16
    .end sceSysreg_driver_1E62714E

/* Subroutine sceSysreg_driver_554E97F7 - Address 0x0000112C */
/*
 * s32 sceSysreg_driver_554E97F7(u32 *addr, u32 andMask, u32 orMask)
 * {
 *     s32 oldIntr = sceKernelCpuSuspendIntr();
 *     u32 val;
 *
 *     while (sceSysregSemaTryLock() < 0)
 *         ;
 *     val = *addr;
 *     *addr = (val & andMask) | orMask;
 *     sceSysregSemaUnlock();
 *     sceKernelCpuResumeIntr(oldIntr);
 *     return val;
 * }
 */
    .ent sceSysreg_driver_554E97F7
sceSysreg_driver_554E97F7:
    addiu   $sp, $sp, -16
    sw      $ra, 0($sp)
    sw      $a0, 4($sp)
    sw      $a1, 8($sp)
    jal     sceKernelCpuSuspendIntr
    sw      $a2, 12($sp)
    move    $a0, $v0
1:
    jal     sceSysregSemaTryLock
    nop
    bltz    $v0, 1b
    nop
    lw      $t0, 4($sp)
    lw      $t1, 8($sp)
    lw      $t2, 12($sp)
    lw      $v0, 0($t0)
    and     $v1, $v0, $t1
    or      $v1, $v1, $t2
    sw      $v1, 0($t0)
    jal     sceSysregSemaUnlock
    sw      $v0, 12($sp)
    jal     sceKernelCpuResumeIntr
    nop
    lw      $ra, 0($sp)
    lw      $v0, 12($sp)
    jr      $ra
    addiu   $sp, $sp, 16
    .end sceSysreg_driver_554E97F7
