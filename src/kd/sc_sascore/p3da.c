/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* The P3DA bridge of sc_sascore.prx: hands positional 3D audio work to the Media Engine. */

#include <common_imp.h>
#include <sysmem_utils_kernel.h>

#include "sascore_int.h"

/* Subroutine sceP3daBridgeCore - Address 0x000027E0 */
s32 sceP3daBridgeCore(u32 *info, u32 channels, u32 samples, u32 *inBufs, void *out)
{
    s32 oldK1;
    s32 ret;
    u32 i;

    if (!SAS_IS_RAM_ADDR(info) || !SAS_IS_RAM_ADDR(inBufs) || !SAS_IS_RAM_ADDR(out)
        || !SAS_IS_RAM_ADDR(info[0]) || !SAS_IS_RAM_ADDR(info[1]))
        return SCE_P3DA_ERROR_ADDRESS;

    i = channels;
    while (i != 0) {
        i--;
        if (!SAS_IS_RAM_ADDR(inBufs[i]))
            return SCE_P3DA_ERROR_ADDRESS;
    }

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(info, 8)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    sceKernelDcacheWritebackInvalidateRange(info, 8);
    sceKernelDcacheWritebackInvalidateRange((void *)info[0], 8);
    sceKernelDcacheWritebackInvalidateRange((void *)info[1], channels * 0x28);

    if (!pspK1DynBufOk(inBufs, channels * 4)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    i = channels;
    while (i != 0) {
        i--;
        if (inBufs[i] != 0) {
            if (!pspK1DynBufOk((void *)inBufs[i], samples * 2)) {
                pspSetK1(oldK1);
                return SCE_ERROR_PRIV_REQUIRED;
            }
            sceKernelDcacheWritebackInvalidateRange((void *)inBufs[i], samples * 2);
        }
    }

    if (!pspK1DynBufOk(out, samples * 4)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    sceKernelDcacheInvalidateRange(out, samples * 4);

    ret = sceMeCore_driver_FA398D71(P3DA_ME_CMD_CORE, info, inBufs, UUNCACHED(out));
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceP3daBridgeInit - Address 0x00002A0C */
s32 sceP3daBridgeInit(u32 arg0, u32 arg1)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = sceMeCore_driver_635397BB(P3DA_ME_CMD_INIT, arg0, arg1);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceP3daBridgeExit - Address 0x00002A44 */
s32 sceP3daBridgeExit(void)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = sceMeCore_driver_635397BB(P3DA_ME_CMD_EXIT);
    pspSetK1(oldK1);
    return ret;
}
