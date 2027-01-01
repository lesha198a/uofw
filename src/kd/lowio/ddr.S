/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * lowio, DDR controller (0xBD000000): the simple functions, hand-written assembly as well.
 * The comment before each function is the same function in C (see sysreg.S).
 */

    .set noreorder
    .set noat

    /* The original's move is addu; the current assembler's is or. */
    .macro move rd, rs
    addu    \rd, \rs, $zero
    .endm

    /* A named section: .text itself would be aligned on 16 bytes, but this file starts at 0x1194. */
    .section .text.ddr, "ax", @progbits
    .p2align 2

    .globl ddrSetup
    .globl ddrRelease
    .globl ddrUnk11A4
    .globl ddrUnk11AC
    .globl sceDdrFlush
    .globl sceDdrSetPowerDownCounter
    .globl sceDdrGetPowerDownCounter

/* Subroutine ddrSetup - Address 0x00001194 */
/*
 * s32 ddrSetup(void)
 * {
 *     return 0;
 * }
 */
    .ent ddrSetup
ddrSetup:
    jr      $ra
    move    $v0, $zero
    .end ddrSetup

/* Subroutine ddrRelease - Address 0x0000119C */
/*
 * s32 ddrRelease(void)
 * {
 *     return 0;
 * }
 */
    .ent ddrRelease
ddrRelease:
    jr      $ra
    move    $v0, $zero
    .end ddrRelease

/* Subroutine ddrUnk11A4 - Address 0x000011A4 */
/*
 * s32 ddrUnk11A4(void)
 * {
 *     return 0;
 * }
 */
    .ent ddrUnk11A4
ddrUnk11A4:
    jr      $ra
    move    $v0, $zero
    .end ddrUnk11A4

/* Subroutine ddrUnk11AC - Address 0x000011AC */
/*
 * s32 ddrUnk11AC(void)
 * {
 *     return 0;
 * }
 */
    .ent ddrUnk11AC
ddrUnk11AC:
    jr      $ra
    move    $v0, $zero
    .end ddrUnk11AC

/* Subroutine sceDdrFlush - Address 0x000011B4 */
/*
 * int sceDdrFlush(int mask)
 * {
 *     pspSync();
 *     mask &= 0xF;
 *     HW(0xBD000004) = mask;
 *     while (HW(0xBD000004) & mask)
 *         ;
 *     return 0;
 * }
 */
    .ent sceDdrFlush
sceDdrFlush:
    sync
    lui     $v0, 0xBD00
    andi    $a0, $a0, 0xF
    sw      $a0, 4($v0)
1:
    lw      $v1, 4($v0)
    and     $v1, $v1, $a0
    bnez    $v1, 1b
    nop
    jr      $ra
    move    $v0, $zero
    .end sceDdrFlush

/* Subroutine sceDdrSetPowerDownCounter - Address 0x000011DC */
/*
 * int sceDdrSetPowerDownCounter(s32 counter)
 * {
 *     u32 val = counter | 0x80000000;
 *
 *     if (counter <= 0)
 *         val = 0;
 *     HW(0xBD00002C) = val;
 *     pspSync();
 *     return 0;
 * }
 */
    .ent sceDdrSetPowerDownCounter
sceDdrSetPowerDownCounter:
    lui     $t0, 0xBD00
    lui     $t1, 0x8000
    or      $t1, $t1, $a0
    slti    $t2, $a0, 1
    movn    $t1, $zero, $t2
    sw      $t1, 0x2C($t0)
    sync
    jr      $ra
    move    $v0, $zero
    .end sceDdrSetPowerDownCounter

/* Subroutine sceDdrGetPowerDownCounter - Address 0x00001200 */
/*
 * int sceDdrGetPowerDownCounter(void)
 * {
 *     s32 val = HW(0xBD00002C);
 *
 *     return val & ((u32)(val >> 31) >> 1);
 * }
 */
    .ent sceDdrGetPowerDownCounter
sceDdrGetPowerDownCounter:
    lui     $t0, 0xBD00
    lw      $v0, 0x2C($t0)
    sra     $t0, $v0, 31
    srl     $t0, $t0, 1
    jr      $ra
    and     $v0, $v0, $t0
    .end sceDdrGetPowerDownCounter
