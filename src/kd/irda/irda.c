/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceIrDA_Driver (irda.prx): registers the "irda" device of irda_driver.c.
 */

#include <common_imp.h>

#include "irda_driver.h"

SCE_MODULE_INFO("sceIrDA_Driver", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_START
    | SCE_MODULE_ATTR_EXCLUSIVE_LOAD, 1, 4);
SCE_SDK_VERSION(SDK_VERSION);

/* Subroutine module_start - Address 0x00001390 */
s32 module_start(SceSize argSize __attribute__((unused)), const void *argBlock __attribute__((unused)))
{
    if (irdaAddDrv() < 0)
        return SCE_KERNEL_NO_RESIDENT;
    return SCE_KERNEL_RESIDENT;
}

/* Subroutine module_stop - Address 0x000013B0 */
s32 module_stop(SceSize argSize __attribute__((unused)), const void *argBlock __attribute__((unused)))
{
    irdaDelDrv();
    return SCE_KERNEL_STOP_SUCCESS;
}

/* Subroutine module_reboot_before - Address 0x000013D0 */
s32 module_reboot_before(SceSize argSize __attribute__((unused)), const void *argBlock __attribute__((unused)))
{
    irdaDelDrv();
    return SCE_KERNEL_STOP_SUCCESS;
}
