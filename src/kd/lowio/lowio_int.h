/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Functions shared between the parts of lowio that are not exported. */

#ifndef LOWIO_INT_H
#define LOWIO_INT_H

#include <common_header.h>

/* Called by module_start / module_reboot_before (lowio.c), in this order. */
s32 sysregInit(SceSize argSize, const void *argp); /* sysreg_misc.c 0x1718 */
s32 sysregEnd(SceSize argSize); /* sysreg_misc.c 0x1760 */
s32 gpioInit(SceSize argSize, const void *argp); /* gpio.c 0x31B8 */
s32 gpioEnd(SceSize argSize); /* gpio.c 0x31D8 */
s32 pwmInit(SceSize argSize, const void *argp); /* pwm.c 0x3BFC */
s32 pwmEnd(SceSize argSize); /* pwm.c 0x3C1C */
s32 i2cInit(SceSize argSize, const void *argp); /* i2c.c 0x4B50 */
s32 i2cEnd(SceSize argSize); /* i2c.c 0x4C20 */
s32 dmacplusInit(SceSize argSize, const void *argp); /* dmacplus.c 0x5234 */
s32 dmacplusEnd(SceSize argSize); /* dmacplus.c 0x52B8 */
s32 lcdcInit(SceSize argSize, const void *argp); /* lcdc.c 0x887C */
s32 lcdcEnd(SceSize argSize); /* lcdc.c 0x889C */
s32 nandInit(SceSize argSize, const void *argp); /* nand.c 0x9814 */
s32 nandEnd(SceSize argSize); /* nand.c 0x9834 */
s32 ddrInit(SceSize argSize, const void *argp); /* ddr_pll.c 0xB014 */
s32 ddrEnd(SceSize argSize); /* ddr_pll.c 0xB060 */

/* sysreg.c: register bits without an export in 6.60 (clock enable 0xBC100058, I/O enable 0xBC100078). */
s32 sysregDmacplusBusClockEnable(void);     /* 0x0280: bus clock bit 0x10 */
s32 sysregLcdcClkEnable(void);              /* 0x0768: clock bit 0x40000 */
s32 sysregLcdcClkDisable(void);             /* 0x0774 */
s32 sysregPwmClkEnable(void);               /* 0x0780: clock bit 0x80000 */
s32 sysregPwmClkDisable(void);              /* 0x078C */
s32 sysregI2cClkEnable(void);               /* 0x07B0: clock bit 0x200000 */
s32 sysregI2cClkDisable(void);              /* 0x07BC */
s32 sysregLcdcIoEnable(void);               /* 0x0A80: I/O bit 0x40 */
s32 sysregLcdcIoDisable(void);              /* 0x0A8C */
s32 sysregI2cIoEnable(void);                /* 0x0AF0: I/O bit 0x200 */
s32 sysregI2cIoDisable(void);               /* 0x0AFC */
s32 sysregPwmIoEnable(void);                /* 0x0B58: I/O bit 0x2000 */
s32 sysregPwmIoDisable(void);               /* 0x0B64 */
s32 sysregIo8000Enable(void);               /* 0x0CA8: I/O bit 0x8000 */
s32 sysregIo8000Disable(void);              /* 0x0CB4 */
s32 sysregIo80000000Enable(void);           /* 0x0CC0: I/O bit 0x80000000 */
s32 sysregIo80000000Disable(void);          /* 0x0CCC */

/* ddr.c */
s32 ddrSetup(void);         /* 0x1194 (returns 0), called by ddrInit */
s32 ddrRelease(void);       /* 0x119C (returns 0), called by ddrEnd */

#endif /* LOWIO_INT_H */
