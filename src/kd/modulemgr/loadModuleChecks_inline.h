/* Copyright (C) 2011 - 2015 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef LOADMODULECHECKS_INLINE_H
#define LOADMODULECHECKS_INLINE_H

#include <common_imp.h>

#include <interruptman.h>
#include <modulemgr_options.h>
#include <sysmem_sysclib.h>
#include <sysmem_kernel.h>

#include "modulemgr_int.h"

static inline s32 _checkCallConditionKernel(void)
{
    if (pspK1IsUserMode())
        return SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL;

    return SCE_ERROR_OK;
}

static inline s32 _checkCallConditionUser(void)
{
    if (!pspK1IsUserMode())
        return SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL;

    return SCE_ERROR_OK;
}

static inline s32 _checkPathConditions(const char *path)
{
    s32 status;

    if (path == NULL)
        status = SCE_ERROR_KERNEL_ILLEGAL_ADDR;
    else if (!pspK1PtrOk(path))
        status = SCE_ERROR_KERNEL_ILLEGAL_ADDR;
    else if (strchr(path, '%') != NULL) /* Protection against formatted string attacks, path cannot contain a '%'. */
        status = SCE_ERROR_KERNEL_UNKNOWN_MODULE_FILE;
    else
        status = SCE_ERROR_OK;

    return status;
}

// sub_00007620
static inline s32 _checkLMOptionConditions(const SceKernelLMOption *pOption)
{
    if (pOption != NULL) {
        if (!pspK1StaBufOk(pOption, sizeof(SceKernelLMOption)))
            return SCE_ERROR_KERNEL_ILLEGAL_ADDR;

        if ((sceKernelGetCompiledSdkVersion() & 0xFFFF0000) >= 0x02080000
                && pOption->size != sizeof(SceKernelLMOption))
            return SCE_ERROR_KERNEL_ILLEGAL_SIZE;
    }

    return SCE_ERROR_OK;
}

static inline s32 _checkPathLMOption(const char *path, const SceKernelLMOption *pOption)
{
    s32 status;

    status = _checkPathConditions(path);
    if (status < 0)
        return status;

    return _checkLMOptionConditions(pOption);
}

// sub_00007620
static inline s32 _checkSMOptionConditions(const SceKernelSMOption *pOption)
{
    u32 sdkVersion;

    if (pOption == NULL)
        return SCE_ERROR_OK;

    if (!pspK1StaBufOk(pOption, sizeof(SceKernelSMOption)))
        return SCE_ERROR_KERNEL_ILLEGAL_ADDR;

    sdkVersion = sceKernelGetCompiledSdkVersion() & 0xFFFF0000;
    if (sdkVersion >= 0x02080000 && pOption->size != sizeof(SceKernelSMOption))
        return SCE_ERROR_KERNEL_ILLEGAL_SIZE;

    if (pOption->attribute & ~THREAD_SM_LEGAL_ATTR)
        return SCE_ERROR_KERNEL_ERROR;

    return SCE_ERROR_OK;
}

#endif	/* LOADMODULECHECKS_INLINE_H */

