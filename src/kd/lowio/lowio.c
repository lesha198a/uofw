/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceLowIO_Driver: the low-level I/O drivers of the PSP in one module: system registers and clocks (sysreg, clkc),
 * DDR, GPIO, PWM, I2C, DMAC / DMACplus, LCDC and NAND.
 */

#include <common_imp.h>

#include "lowio_int.h"

SCE_MODULE_INFO("sceLowIO_Driver", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_CANT_STOP | SCE_MODULE_ATTR_EXCLUSIVE_LOAD
    | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 2);
SCE_SDK_VERSION(SDK_VERSION);

/* Subroutine module_start - Address 0x00001630 */
s32 module_start(SceSize argSize, const void *argp)
{
    sysregInit(argSize, argp);
    gpioInit(argSize, argp);
    pwmInit(argSize, argp);
    i2cInit(argSize, argp);
    dmacplusInit(argSize, argp);
    lcdcInit(argSize, argp);
    nandInit(argSize, argp);
    ddrInit(argSize, argp);
    return SCE_KERNEL_RESIDENT;
}

/* Subroutine module_reboot_before - Address 0x000016B8 */
s32 module_reboot_before(SceSize argSize, const void *argp __attribute__((unused)))
{
    ddrEnd(argSize);
    nandEnd(argSize);
    lcdcEnd(argSize);
    dmacplusEnd(argSize);
    i2cEnd(argSize);
    pwmEnd(argSize);
    gpioEnd(argSize);
    sysregEnd(argSize);
    return SCE_KERNEL_STOP_SUCCESS;
}
