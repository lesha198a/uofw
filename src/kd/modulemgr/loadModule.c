/* Copyright (C) 2011 - 2015 The uOFW team
   See the file COPYING for copying permission.
*/

#include <common_imp.h>
#include <iofilemgr_kernel.h>
#include <modulemgr_init.h>
#include <modulemgr_kernel.h>
#include <modulemgr_options.h>
#include <sysmem_kdebug.h>

#include "loadModuleChecks_inline.h"
#include "modulemgr_int.h"
#include "override.h"

#ifndef INSTALLER
#define LOADMODULE_IOCTL(fd, cmd)   sceIoIoctl(fd, cmd, NULL, 0, NULL, 0)
#else
#define LOADMODULE_IOCTL(fd, cmd)   SCE_ERROR_OK
#endif

static inline void _initLoadModuleParams(SceModuleMgrParam *pModParams, s32 apiType, SceUID fd)
{
    __builtin_memset(pModParams, 0, sizeof *pModParams);

    pModParams->apiType = apiType;
    pModParams->modeStart = CMD_LOAD_MODULE;
    pModParams->modeFinish = CMD_RELOCATE_MODULE;
    pModParams->fileBase = NULL;
    pModParams->fd = fd;
    pModParams->unk124 = 0;

    if (sceIoIoctl(fd, 0x208081, NULL, 0, NULL, 0) >= SCE_ERROR_OK)
        pModParams->unk100 = 0x10;
}

static inline void _initLoadModuleParamsSecure(SceModuleMgrParam *pModParams, s32 apiType, SceUID fd,
    const char *secureInstallId)
{
    _initLoadModuleParams(pModParams, apiType, fd);
    memcpy(pModParams->secureInstallId, secureInstallId, sizeof pModParams->secureInstallId);
}

static inline SceUID _openWithSecureInstallId(const char *path, const char *secureInstallId)
{
    SceUID fd;
    s32 status;

    fd = sceIoOpen(path, SCE_O_FGAMEDATA | SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO);
    if (fd < 0)
        return fd;

    status = sceIoIoctl(fd, SCE_GAMEDATA_SET_SECURE_INSTALL_ID, (void *)secureInstallId, SCE_SECURE_INSTALL_ID_LEN,
                        NULL, 0);
    if (status < SCE_ERROR_OK) {
        sceIoClose(fd);
        return status;
    }

    return fd;
}

static inline s32 _getMemoryBlock(SceUID blockId, u32 *pAddr, SceSize *pSize)
{
    s32 status;
    SceSysmemMemoryBlockInfo blkInfo;

    blkInfo.size = sizeof blkInfo;
    status = sceKernelQueryMemoryBlockInfo(blockId, &blkInfo);
    if (status < 0)
        return status;

    *pAddr = blkInfo.addr;
    *pSize = blkInfo.memSize;
    return 0;
}

static inline s32 _checkMemoryBlock(SceUID blockId, SceOff offset)
{
    s32 status;
    u32 addr;
    SceSize size;

    status = _getMemoryBlock(blockId, &addr, &size);
    if (status < 0)
        return status;
    if (!pspK1DynBufOk((void *)addr, size))
        return SCE_ERROR_KERNEL_ILLEGAL_ADDR;
    if (offset > (SceOff)size)
        return SCE_ERROR_KERNEL_INVALID_ARGUMENT;
    if (offset & 0x3F)
        return SCE_ERROR_KERNEL_INVALID_ARGUMENT;
    return 0;
}

static s32 _checkLMOption(const SceKernelLMOption *pOption);
static SceUID _loadModuleByBufferID(SceModuleMgrParam *pModParams, const SceKernelLMOption *pOption);
static void _setupForLoadModuleBuffer(SceModuleMgrParam *pModParams, u32 apiType, void *base, 
    SceSize modSize, u32 unk124);

/**
* Load a module by path specifying the api type
*
* @param apiType The api type of the module
* @param path A pointer to a '\0' terminated string containing the path to the module
* @param flag Unused, pass 0
* @param pOption A pointer to a SceKernelLMOption structure, which holds various options about the way to load the module.
*             Pass NULL if you don't want to specify any option.
*
* @return SCE_ERROR_OK on success, < 0 on error.
* @return SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT if function was called in an interruption.
* @return SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL if function was called from a user context
* @return SCE_ERROR_KERNEL_ILLEGAL_ADDR if the provided pointers are NULL or can't be accessed from the current context.
* @return SCE_ERROR_KERNEL_UNKNOWN_MODULE_FILE if the path contains a '%' (protection against formatted strings attack)
* @return SCE_ERROR_KERNEL_ILLEGAL_SIZE if SdkVersion >= 2.80 and opt->size != sizeof(SceKernelLMOption)
* @return One of the errors of sceIoOpen() if failed
* @return One of the errors of sceIoIoctl() if failed
*/
// Subroutine ModuleMgrForKernel_2B7FC10D - Address 0x000004A8            
SceUID sceKernelLoadModuleForLoadExecForUser(s32 apiType, const char *file, s32 flag,
    const SceKernelLMOption *pOption)
{
    s32 oldK1;
    s32 status;
    s32 ioctlCmd;
    SceUID fd;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); //0x000004B4

    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    //0x000004EC - 0x000006A8
    status = _checkCallConditionKernel();
    if (status < 0)
        goto error;
    status = _checkPathLMOption(file, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(file, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); //0x00000528
    if (fd < 0) {
        status = fd;
        goto error;
    }

    switch (apiType) { //0x00000568
    case SCE_EXEC_FILE_APITYPE_GAME_EBOOT:
    case SCE_EXEC_FILE_APITYPE_EMU_EBOOT_MS:
    case SCE_EXEC_FILE_APITYPE_EMU_EBOOT_EF:
        ioctlCmd = 0x208010; // 0x00000568 & 0x0000056C
        break;
    case SCE_EXEC_FILE_APITYPE_GAME_BOOT:
    case SCE_EXEC_FILE_APITYPE_EMU_BOOT_MS:
    case SCE_EXEC_FILE_APITYPE_EMU_BOOT_EF:
    default:
        ioctlCmd = 0x208011; //0x00000630 & 0x00000638
        break;
    }
    if (sceIoIoctl(fd, ioctlCmd, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParams(&modParams, apiType, fd);

    status = _loadModuleByBufferID(&modParams, pOption); //0x000005F4
close:
    sceIoClose(fd); //0x00000600
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

/**
* Load a module by path
*
* @param path A pointer to a '\0' terminated string containing the path to the module
* @param flag Unused, pass 0
* @param pOption A pointer to a SceKernelLMOption structure, which holds various options about the way to load the module. Pass NULL if you don't want to specify any option.
*
* @return SCE_ERROR_OK on success, < 0 on error.
* @return SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT if function was called in an interruption.
* @return SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL if function was not called from a user context
* @return SCE_ERROR_KERNEL_ILLEGAL_ADDR if the provided pointers are NULL or can't be accessed from the current context.
* @return SCE_ERROR_KERNEL_UNKNOWN_MODULE_FILE if the path contains a '%' (protection against formatted strings attack)
* @return SCE_ERROR_KERNEL_ILLEGAL_SIZE if SdkVersion >= 2.71 and opt->size != sizeof(SceKernelLMOption)
* @return One of the errors of sceIoOpen() if failed
* @return One of the errors of sceIoIoctl() if failed
*/
// Subroutine ModuleMgrForUser_977DE386 - Address 0x000006B8 
SceUID sceKernelLoadModule(const char *path, s32 flag, const SceKernelLMOption *pOption)
{
    s32 oldK1;
    s32 status;
    SceUID fd;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x000006C4

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    //0x000006F8 - 0x0000087C
    status = _checkCallConditionUser();
    if (status < 0)
        goto error;
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x00000734
    if (fd < 0) {
        status = fd;
        goto error;
    }
    if (LOADMODULE_IOCTL(fd, 0x208001) < 0) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParams(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_USER, fd);
#ifdef INSTALLER
    modParams.unk100 = 0x10;
#endif

    status = _loadModuleByBufferID(&modParams, pOption); // 0x000007D4
close:
    sceIoClose(fd); // 0x000007E0
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

/**
* Load a module by file descriptor
*
* @param inputId The file descriptor that was obtained when opening the module with sceIoOpen()
* @param flag Unused, pass 0
* @param pOption A pointer to a SceKernelLMOption structure, which holds various options about the way to load the module. Pass NULL if you don't want to specify any option.
*
* @return SCE_ERROR_OK on success, < 0 on error.
* @return SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT if function was called in an interruption.
* @return SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL if function was not called from a user context
* @return SCE_ERROR_KERNEL_ILLEGAL_ADDR if the pointer to SceKernelLMOption can't be accessed from the current context.
* @return SCE_ERROR_KERNEL_ILLEGAL_SIZE if SdkVersion >= 2.80 and opt->size != sizeof(SceKernelLMOption)
* @return One of the errors of sceIoValidateFd() if failed
* @return SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE if sceIoIoctl() failed
*/
// Subroutine ModuleMgrForUser_B7F46618 - Address 0x0000088C
SceUID sceKernelLoadModuleByID(SceUID inputId, s32 flag, const SceKernelLMOption *pOption)
{
    s32 oldK1;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); //0x00000898

    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    //0x000008CC - 0x00000944
    status = _checkCallConditionUser();
    if (status < 0)
        goto error;
    status = _checkLMOptionConditions(pOption);
    if (status < 0)
        goto error;

    status = sceIoValidateFd(inputId, 4); //0x00000950
    if (status < SCE_ERROR_OK)
        goto error;

    if (sceIoIoctl(inputId, 0x208001, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto error;
    }

    _initLoadModuleParams(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_USER, inputId);

    status = _loadModuleByBufferID(&modParams, pOption); //0x000009EC

error:
    pspSetK1(oldK1);
    return status;
}

/**
* Load a module by path specifying a block and an offset
*
* @param path The file descriptor that was obtained when opening the module with sceIoOpen()
* @param block Memory block where the module will be loaded
* @param Aligned-to-64-offset (from the memory block) where the module will be loaded
*
* @return SCE_ERROR_OK on success, < 0 on error.
* @return SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT if function was called in an interruption.
* @return SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL if function was not called from a user context
* @return SCE_ERROR_KERNEL_ILLEGAL_ADDR if the path pointer is NULL or can't be accessed from the current context, or if the address corresponding to the block can't be accessed from the current context.
* @return SCE_ERROR_KERNEL_UNKNOWN_MODULE_FILE if the path contains a '%' (protection against formatted strings attack)
* @return SCE_ERROR_KERNEL_INVALID_ARGUMENT if the offset is incorrect or not aligned to 64
* @return One of the errors of sceIoOpen() if failed
* @return One of the errors of sceIoValidateFd() if failed
* @return SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE if sceIoIoctl() failed
*/
// Subroutine ModuleMgrForUser_E4C4211C - Address 0x000009FC
SceUID sceKernelLoadModuleWithBlockOffset(const char *path, SceUID blockId, SceOff offset)
{
    s32 oldK1;
    s32 status;
    SceUID fd;
    SceModuleMgrParam modParams;

    oldK1 = pspShiftK1(); //0x00000898

    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    //0x00000A50 - 0x00000AB8
    status = _checkCallConditionUser();
    if (status < 0)
        goto error;
    status = _checkPathConditions(path);
    if (status < 0)
        goto error;

    status = _checkMemoryBlock(blockId, offset);
    if (status < SCE_ERROR_OK)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); //0x00000B5C
    if (fd < 0) {
        status = fd;
        goto error;
    }
    if (sceIoIoctl(fd, 0x208001, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParams(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_USER, fd);

    // 0x00000BFC
    modParams.externMemBlockIdUser = blockId;
    modParams.memBlockOffset = offset;

    status = _loadModuleByBufferID(&modParams, NULL); //0x00000C08
close:
    sceIoClose(fd); //0x00000C14
error:
    pspSetK1(oldK1);
    return status;
}

/**
* Load a module by file descriptor specifying a block and an offset
*
* @param inputId The file descriptor that was obtained when opening the module with sceIoOpen()
* @param block Memory block where the module will be loaded
* @param Aligned-to-64-offset (from the memory block) where the module will be loaded

* @return SCE_ERROR_OK on success, < 0 on error.
* @return SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT if function was called in an interruption.
* @return SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL if function was not called from a user context
* @return SCE_ERROR_KERNEL_ILLEGAL_ADDR if the address corresponding to the block can't be accessed from the current context.
* @return SCE_ERROR_KERNEL_INVALID_ARGUMENT if the offset is incorrect or not aligned to 64
* @return One of the errors of sceIoValidateFd() if failed
* @return SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE if sceIoIoctl() failed
*/
// Subroutine ModuleMgrForUser_FBE27467 - Address 0x00000C34
SceUID sceKernelLoadModuleByIDWithBlockOffset(SceUID inputId, SceUID blockId, SceOff offset)
{
    s32 oldK1;
    s32 status;
    SceModuleMgrParam modParams;

    oldK1 = pspShiftK1(); // 0x00000C40

    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
    } else {
        status = _checkCallConditionUser(); // 0x00000C84
        if (status < 0)
            goto error;

        status = _checkMemoryBlock(blockId, offset);
        if (status < SCE_ERROR_OK)
            goto error;

        status = sceIoValidateFd(inputId, 4); //0x00000D50
        if (status < SCE_ERROR_OK)
            goto error;

        if (sceIoIoctl(inputId, 0x208001, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
            status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
            goto error;
        }

        _initLoadModuleParams(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_USER, inputId);

        // 0x00000DEC
        modParams.externMemBlockIdUser = blockId;
        modParams.memBlockOffset = offset;

        status = _loadModuleByBufferID(&modParams, NULL); //0x00000DF8
    }

error:
    pspSetK1(oldK1);
    return status;
}

/**
* Load a DNAS module by path and secureInstallId
*
* @param path The file descriptor that was obtained when opening the module with sceIoOpen()
* @param secureInstallId A pointer to a secure installation identifier string, which is an encryption key used to decrypt the module, example: "123456789abcdef123456789abcdef12". It is often used in games that encrypt their modules (and other files) to prevent unauthorized access. This makes reverse engineering slightly harder because one needs to find the keys first.
* @param flag Unused, pass 0
* @param opt A pointer to a SceKernelLMOption structure, which holds various options about the way to load the module. Pass NULL if you don't want to specify any option.

* @return SCE_ERROR_OK on success, < 0 on error.
* @return SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT if function was called in an interruption.
* @return SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL if function was not called from a user context
* @return SCE_ERROR_KERNEL_ILLEGAL_ADDR if the path or secureInstallId or pOption is NULL or can't be accessed from the current context.
* @return SCE_ERROR_KERNEL_UNKNOWN_MODULE_FILE if the path contains a '%' (protection against formatted strings attack)
* @return SCE_ERROR_KERNEL_INVALID_ARGUMENT if the offset is incorrect or not aligned to 64
* @return SCE_ERROR_KERNEL_ILLEGAL_SIZE if SdkVersion >= 2.80 and opt->size != sizeof(SceKernelLMOption)
* @return One of the errors of sceIoOpen() if failed
* @return One of the errors of sceIoIoctl() if failed
* @return SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE if sceIoIoctl() failed
*/
// Subroutine ModuleMgrForUser_FEF27DC1 - Address 0x00000E18
SceUID sceKernelLoadModuleDNAS(const char *path, const char *secureInstallId, s32 flag,
    const SceKernelLMOption *pOption)
{
    s32 oldK1;
    s32 status;
    SceUID fd;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x00000E24

    // Cannot be called in an interrupt
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    //0x00000E60 - 0x00001050
    status = _checkCallConditionUser();
    if (status < 0)
        goto error;
    if (secureInstallId == NULL) {
        status = SCE_ERROR_KERNEL_ILLEGAL_ADDR;
        goto error;
    }
    if (!pspK1StaBufOk(secureInstallId, SCE_SECURE_INSTALL_ID_LEN)) {
        status = SCE_ERROR_KERNEL_ILLEGAL_ADDR;
        goto error;
    }
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = _openWithSecureInstallId(path, secureInstallId); // 0x00000EB8
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (sceIoIoctl(fd, 0x208002, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParamsSecure(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_DNAS, fd, secureInstallId);

    status = _loadModuleByBufferID(&modParams, pOption); // 0x00000F9C
close:
    sceIoClose(fd); // 0x00000FA8
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

/**
* Load an NPDRM SPRX module, sceNpDrmSetLicenseeKey() needs to be called first in order to set the key
*
* @param path A pointer to a '\0' terminated string containing the path to the module
* @param flag Unused, pass 0
* @param pOption A pointer to a SceKernelLMOption structure, which holds various options about the way to load the module. Pass NULL if you don't want to specify any option.

* @return SCE_ERROR_OK on success, < 0 on error.
* @return SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT if function was called in an interruption.
* @return SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL if function was not called from a user context
* @return SCE_ERROR_KERNEL_ILLEGAL_ADDR if the path is NULL, or path/pOption can't be accessed from the current context.
* @return SCE_ERROR_KERNEL_UNKNOWN_MODULE_FILE if the path contains a '%' (protection against formatted strings attack)
* @return SCE_ERROR_KERNEL_ILLEGAL_SIZE if SdkVersion >= 2.80 and opt->size != sizeof(SceKernelLMOption)
* @return One of the errors of sceIoOpen() if failed
* @return SCE_ERROR_KERNEL_ERROR If the callback npDrmGetModuleKeyFunction in the g_ModuleManager structure is NULL
* @return One of the errors of sceIoIoctl() if failed
* @return SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE if sceIoIoctl() failed
*
* @see sceNpDrmSetLicenseeKey()
*/
// Subroutine ModuleMgrForUser_F2D8D1B4 - Address 0x00001060 
SceUID sceKernelLoadModuleNpDrm(const char *path, s32 flag, const SceKernelLMOption *pOption)
{
    s32 oldK1;
    SceUID fd;
    s32 status;
    SceNpDrm npDrmData;
    SceModuleMgrParam modParams;
    char secureInstallId[SCE_NPDRM_LICENSEE_KEY_LEN];

    (void)flag;

    oldK1 = pspShiftK1(); // 0x0000106C

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    //0x000010A0 - 0x0000122C
    status = _checkCallConditionUser();
    if (status < 0)
        goto error;
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x000010DC
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (g_ModuleManager.npDrmGetModuleKeyFunction == NULL) {
        status = SCE_ERROR_KERNEL_ERROR;
        goto close;
    }
    status = g_ModuleManager.npDrmGetModuleKeyFunction(fd, &secureInstallId, &npDrmData); // 0x00001110
    if (status < 0)
        goto close;

    sceIoLseek(fd, npDrmData.fileOffset, SCE_SEEK_SET); // 0x0000112C

    if (sceIoIoctl(fd, 0x208002, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParams(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_NPDRM, fd);

    memcpy(modParams.secureInstallId, secureInstallId, SCE_SECURE_INSTALL_ID_LEN); //0x000011C8

    status = _loadModuleByBufferID(&modParams, pOption); // 0x000011D4
close:
    sceIoClose(fd);
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

/**
* Load a module using the MS API.
*
* @param path Path of the module to load.
* @param flag Unused.
* @param pOption A pointer to a SceKernelLMOption structure, which holds various options about the way to load the module.
*              Pass NULL if you don't want to specify any option. When specifying the SceKernelLMOption structure for
*              the pOpt argument, set the size of the structure in SceKernelLMOption.size.

* @return SCE_ERROR_OK on success, < 0 on error.
*/
// Subroutine ModuleMgrForUser_710F61B5 - Address 0x0000128C
SceUID sceKernelLoadModuleMs(const char *path, s32 flag, const SceKernelLMOption *pOption)
{
    s32 oldK1;
    SceUID fd;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x00001298

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    /* Verify if user can use the MS API. */
    if (!pspK1IsUserMode()) {
illegal_call:
        status = SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL;
        goto error;
    }
    if (sceKernelGetUserLevel() != SCE_USER_LEVEL_MS)
        goto illegal_call;

    //0x0000130C - 0x00001468
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x0000133C
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (sceIoIoctl(fd, 0x208002, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParams(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_MS, fd);

    status = _loadModuleByBufferID(&modParams, pOption); // 0x000013E0
close:
    sceIoClose(fd);
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

/**
* Load a module from a buffer, used for external bootable binaries which were sent then booted using the gamesharing API (allow them to load modules that were sent with the executable)
*
* @param bufSize The size of the buffer containing the module
* @param pBuffer The start address of the buffer containing the module
* @param flag Unused, pass 0
* @param pOption A pointer to a SceKernelLMOption structure, which holds various options about the way to load the module. Pass NULL if you don't want to specify any option.

* @return The ID of the module on success, < 0 on error.
* @return SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT if function was called in an interruption.
* @return SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL if function was not called from a user context.
* @return SCE_ERROR_KERNEL_ILLEGAL_ADDR if pBuffer/pOption can't be accessed from the current context.
* @return SCE_ERROR_KERNEL_ILLEGAL_SIZE if SdkVersion >= 2.80 and opt->size != sizeof(SceKernelLMOption).
* @return One of the errors of sceIoOpen() if failed
* @return SCE_ERROR_KERNEL_ERROR If the callback npDrmGetModuleKeyFunction in the g_ModuleManager structure is NULL
* @return One of the errors of sceIoIoctl() if failed
* @return SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE if sceIoIoctl() failed
*
* @see sceNpDrmSetLicenseeKey()
*/
// Subroutine ModuleMgrForUser_F9275D98 - Address 0x00001478 
SceUID sceKernelLoadModuleBufferUsbWlan(SceSize size, void *base, s32 flag, const SceKernelLMOption *pOption)
{
    s32 oldK1;
    s32 status;
    SceUID fd;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x00001484

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    if (!pspK1IsUserMode()) {
illegal_call:
        status = SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL;
        goto error;
    }
    if (sceKernelGetUserLevel() != SCE_USER_LEVEL_MS && sceKernelGetUserLevel() != SCE_USER_LEVEL_USBWLAN)
        goto illegal_call;

    if (!pspK1DynBufOk(base, size)) {
        status = SCE_ERROR_KERNEL_ILLEGAL_ADDR;
        goto error;
    }

    status = _checkLMOptionConditions(pOption); //0x00001530 - 0x00001678
    if (status < SCE_ERROR_OK)
        goto error;

    // sub_00008568
    if (_CheckOverride(SCE_EXEC_FILE_APITYPE_MODULE_BUFFER_USBWLAN, base, &fd) == SCE_FALSE) {
        // 0x00001608 - 0x00001640
        _setupForLoadModuleBuffer(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_BUFFER_USBWLAN, base, size, 0);

        // sub_000075B4
        status = _loadModuleByBufferID(&modParams, pOption); // 0x0000163C
        goto error;
    }

    if (fd < 0) {
        // Congrats Sony, that sure is the best way to deal with errors!
        while (1) {
        }
    }

    _initLoadModuleParams(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_BUFFER_USBWLAN, fd);

    /* The module comes from the flash: do not look for a replacement again. */
    modParams.unk124 = 1; // 0x000015E8

    // sub_000075B4
    status = _loadModuleByBufferID(&modParams, pOption); // 0x000015E4

    sceIoClose(fd); // 0x000015F0
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_CE0A74A5 - Address 0x00001688
SceUID sceKernelLoadModuleForLoadExecVSHDisc(const char *path, s32 flag, const SceKernelLMOption *pOption)
{
    s32 oldK1;
    SceUID fd;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x00001694

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    if ((status = _checkCallConditionKernel()) < 0)
        goto error;

    //0x000016D0, 0x000017F8 - 0x00001850
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x00001700
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (sceIoIoctl(fd, 0x208011, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParams(&modParams, SCE_EXEC_FILE_APITYPE_DISC, fd);

    status = _loadModuleByBufferID(&modParams, pOption); // 0x000017A4
close:
    sceIoClose(fd);
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_CAE8E169 - Address 0x00001858
SceUID sceKernelLoadModuleForLoadExecVSHDiscUpdater(const char *path, s32 flag, const SceKernelLMOption *pOption)
{
    s32 oldK1;
    SceUID fd;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x00001864

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    if ((status = _checkCallConditionKernel()) < 0)
        goto error;

    //0x000018A0 - 0x000019AC, 0x000019C8 - 0x00001A20
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x000018D0
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (sceIoIoctl(fd, 0x208011, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParams(&modParams, SCE_EXEC_FILE_APITYPE_DISC_UPDATER, fd);

    status = _loadModuleByBufferID(&modParams, pOption); // 0x00001980
close:
    sceIoClose(fd);
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_2C4F270D - Address 0x00001A28
SceUID sceKernelLoadModuleForLoadExecVSHDiscDebug(const char *path, s32 flag, const SceKernelLMOption *pOption)
{
    s32 oldK1;
    SceUID fd;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x00001A34

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    if ((status = _checkCallConditionKernel()) < 0)
        goto error;

    //0x00001A70 - 0x00001B94, 0x00001B98 - 0x00001BF0
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x00001AA0
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (sceIoIoctl(fd, 0x208011, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParams(&modParams, SCE_EXEC_FILE_APITYPE_DISC_DEBUG, fd);

    status = _loadModuleByBufferID(&modParams, pOption); // 0x00001B44
close:
    sceIoClose(fd);
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_853A6C16 - Address 0x00001BF8
SceUID sceKernelLoadModuleForLoadExecVSHDiscEmu(s32 apiType, const char *path, s32 flag, 
    const SceKernelLMOption *pOption)
{
    s32 oldK1;
    SceUID fd;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x00001C04

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    if ((status = _checkCallConditionKernel()) < 0)
        goto error;

    //0x00001C48 - 0x00001D6C, 0x00001D70 - 0x00001DC8
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x00001C78
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (sceIoIoctl(fd, 0x208010, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParams(&modParams, apiType, fd);

    status = _loadModuleByBufferID(&modParams, pOption); // 0x00001D18
close:
    sceIoClose(fd);
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_C2A5E6CA - Address 0x00001DD0
SceUID ModuleMgrForKernel_C2A5E6CA(s32 apiType, const char *path, s32 flag, 
    const SceKernelLMOption *pOption)
{
    s32 oldK1;
    SceUID fd;
    s32 status;
    SceModuleMgrParam modParams;
    char installId[SCE_SECURE_INSTALL_ID_LEN];

    (void)flag;

    oldK1 = pspShiftK1(); // 0x00001DDC

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    if ((status = _checkCallConditionKernel()) < 0)
        goto error;

    //0x00001E24 - 0x00001F74, 0x00001F78 - 0x00001FD4
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x00001E54
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (sceIoIoctl(fd, 0x208013, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    memset(installId, 0, sizeof installId); //0x00001EA0
    _initLoadModuleParamsSecure(&modParams, apiType, fd, installId);

    status = _loadModuleByBufferID(&modParams, pOption); // 0x00001F1C
close:
    sceIoClose(fd);
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_FE61F16D - Address 0x00001FD8
SceUID sceKernelLoadModuleForLoadExecVSHMs1(s32 apiType, const char *path, s32 flag, 
    const SceKernelLMOption *pOption)
{
    s32 oldK1;
    SceUID fd;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x00001FE4

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    if ((status = _checkCallConditionKernel()) < 0)
        goto error;

    //0x00002028 - 0x0000214C, 0x00002150 - 0x000021AC
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x00002058
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (sceIoIoctl(fd, 0x208013, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParams(&modParams, apiType, fd);

    status = _loadModuleByBufferID(&modParams, pOption); // 0x000020F8
close:
    sceIoClose(fd);
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_7BD53193 - Address 0x000021B0
SceUID sceKernelLoadModuleForLoadExecVSHMs2(s32 apiType, const char *path, s32 flag, 
    const SceKernelLMOption *pOption)
{
    s32 oldK1;
    SceUID fd;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x000021BC

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    if ((status = _checkCallConditionKernel()) < 0)
        goto error;

    //0x00002200 - 0x00002324, 0x00002328 - 0x00002384
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x00002230
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (sceIoIoctl(fd, 0x208013, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParams(&modParams, apiType, fd);

    status = _loadModuleByBufferID(&modParams, pOption); // 0x000022D0
close:
    sceIoClose(fd);
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_D60AB6CC - Address 0x00002388
SceUID sceKernelLoadModuleForLoadExecVSHMs3(s32 apiType, const char *path, s32 flag, 
    const SceKernelLMOption *pOption)
{
    s32 oldK1;
    SceUID fd;
    s32 status;
    SceModuleMgrParam modParams;
    char installId[SCE_SECURE_INSTALL_ID_LEN];

    (void)flag;

    oldK1 = pspShiftK1(); // 0x00002394

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    if ((status = _checkCallConditionKernel()) < 0)
        goto error;

    //0x000023DC - 0x0000252C, 0x00002530 - 0x0000258C
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x0000240C
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (sceIoIoctl(fd, 0x208013, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    memset(installId, 0, sizeof installId); //0x00002458
    _initLoadModuleParamsSecure(&modParams, apiType, fd, installId);

    status = _loadModuleByBufferID(&modParams, pOption); // 0x000024D4
close:
    sceIoClose(fd);
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_76F0E956 - Address 0x00002590
SceUID sceKernelLoadModuleForLoadExecVSHMs4(s32 apiType, const char *path, s32 flag, 
    const SceKernelLMOption *pOption)
{
    s32 oldK1;
    SceUID fd;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x0000259C

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    if ((status = _checkCallConditionKernel()) < 0)
        goto error;

    //0x000025E0 - 0x00002704, 0x00002708 - 0x00002764
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x00002610
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (sceIoIoctl(fd, 0x208013, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParams(&modParams, apiType, fd);

    status = _loadModuleByBufferID(&modParams, pOption); // 0x000026B0
close:
    sceIoClose(fd);
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_4E8A2C9D - Address 0x00002768
SceUID sceKernelLoadModuleForLoadExecVSHMs5(s32 apiType, const char *path, s32 flag, 
    const SceKernelLMOption *pOption)
{
    s32 oldK1;
    SceUID fd;
    s32 status;
    SceModuleMgrParam modParams;
    char installId[SCE_SECURE_INSTALL_ID_LEN];

    (void)flag;

    oldK1 = pspShiftK1(); // 0x00002774

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    if ((status = _checkCallConditionKernel()) < 0)
        goto error;

    //0x000027C0 - 0x00002914, 0x00002918 - 0x00002974
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x000027F0
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (sceIoIoctl(fd, 0x208013, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    status = sceKernelGetId(path, installId); //0x00002838
    if (status < SCE_ERROR_OK)
        goto close;

    _initLoadModuleParamsSecure(&modParams, apiType, fd, installId);

    status = _loadModuleByBufferID(&modParams, pOption); // 0x000028B8
close:
    sceIoClose(fd);
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_E8422026 - Address 0x00002978
SceUID sceKernelLoadModuleForLoadExecVSHMs6(s32 apiType, const char *path, s32 flag, 
    const SceKernelLMOption *pOption)
{
    s32 oldK1;
    SceUID fd;
    s32 status;
    SceModuleMgrParam modParams;
    char installId[SCE_SECURE_INSTALL_ID_LEN];

    (void)flag;

    oldK1 = pspShiftK1(); // 0x00002984

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    if ((status = _checkCallConditionKernel()) < 0)
        goto error;

    //0x000029D0 - 0x00002B24, 0x00002B28 - 0x00002B84
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x00002A00
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (sceIoIoctl(fd, 0x208013, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    status = sceKernelGetId(path, installId); //0x00002A48
    if (status < SCE_ERROR_OK)
        goto close;

    _initLoadModuleParamsSecure(&modParams, apiType, fd, installId);

    status = _loadModuleByBufferID(&modParams, pOption); // 0x00002AC8
close:
    sceIoClose(fd);
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_8DD336D4 - Address 0x00002B88
SceUID ModuleMgrForKernel_8DD336D4(s32 apiType, const char *path, s32 flag, 
    const SceKernelLMOption *pOption)
{
    s32 oldK1;
    SceUID fd;
    s32 status;
    SceModuleMgrParam modParams;
    char installId[SCE_SECURE_INSTALL_ID_LEN];

    (void)flag;

    oldK1 = pspShiftK1(); // 0x00002B94

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    if ((status = _checkCallConditionKernel()) < 0)
        goto error;

    //0x00002BDC - 0x00002D2C, 0x00002D30 - 0x00002D8C
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x00002C0C
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (sceIoIoctl(fd, 0x208013, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    memset(installId, 0, sizeof installId); //0x00002C58
    _initLoadModuleParamsSecure(&modParams, apiType, fd, installId);

    status = _loadModuleByBufferID(&modParams, pOption); // 0x00002CD4
close:
    sceIoClose(fd);
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_30727524 - Address 0x00002D90
SceUID sceKernelLoadModuleForLoadExecNpDrm(s32 apiType, const char *path, SceOff fileOffset, 
    const char *secureInstallId, s32 flag, const SceKernelLMOption *pOption)
{
    s32 oldK1;
    SceUID fd;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x00002D9C

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    if ((status = _checkCallConditionKernel()) < 0)
        goto error;

    //0x00002DF8 - 0x00002F64, 0x00002F68 - 0x00002FC4
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    if (!pspK1StaBufOk(secureInstallId, SCE_SECURE_INSTALL_ID_LEN)) {
        status = SCE_ERROR_KERNEL_ILLEGAL_ADDR;
        goto error;
    }

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x00002E40
    if (fd < 0) {
        status = fd;
        goto error;
    }

    sceIoLseek(fd, fileOffset, SCE_SEEK_SET); //0x00002E64

    if (sceIoIoctl(fd, 0x208013, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParamsSecure(&modParams, apiType, fd, secureInstallId);

    status = _loadModuleByBufferID(&modParams, pOption); // 0x00002F04
close:
    sceIoClose(fd);
error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_D5DDAB1F - Address 0x00002FC8
SceUID sceKernelLoadModuleVSH(const char *path, s32 flag, const SceKernelLMOption *pOption)
{
    s32 oldK1;
    SceUID fd;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x00002FD4

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    if (!pspK1IsUserMode()) {
illegal_call:
        status = SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL;
        goto error;
    }
    if (sceKernelGetUserLevel() != SCE_USER_LEVEL_VSH)
        goto illegal_call;

    //0x00003048, 0x00003180; 0x00003184 - 0x000031D8
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x00003078
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (LOADMODULE_IOCTL(fd, 0x208003) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParams(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_VSH, fd);
#ifdef INSTALLER
    modParams.unk100 = 0x10;
#endif

#ifndef INSTALLER
    if (sceIoIoctl(fd, 0x208082, NULL, 0, NULL, 0) < SCE_ERROR_OK)
#endif
    { // 0x00003138
        modParams.unk124 = 1; //0x00003164
    }

    status = _loadModuleByBufferID(&modParams, pOption); // 0x00003144
close:
    sceIoClose(fd);
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_CBA02988 - Address 0x000031E4
SceUID sceKernelLoadModuleVSHByID(SceUID inputId, s32 flag, const SceKernelLMOption *pOption)
{
    s32 oldK1;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x000031F0

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    if (!pspK1IsUserMode()) {
illegal_call:
        status = SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL;
        goto error;
    }
    if (sceKernelGetUserLevel() != SCE_USER_LEVEL_VSH)
        goto illegal_call;

    //0x00003260 - 0x000032AC
    if ((status = _checkLMOptionConditions(pOption)) < 0)
        goto error;

    status = sceIoValidateFd(inputId, 4); //0x000032B4
    if (status < SCE_ERROR_OK)
        goto error;

    if (LOADMODULE_IOCTL(inputId, 0x208003) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto error;
    }

    _initLoadModuleParams(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_VSH, inputId);
#ifdef INSTALLER
    modParams.unk100 = 0x10;
#endif

#ifndef INSTALLER
    if (sceIoIoctl(inputId, 0x208082, NULL, 0, NULL, 0) < SCE_ERROR_OK)
#endif
    { // 0x00003390
        modParams.unk124 = 1; //0x00003164
    }

    status = _loadModuleByBufferID(&modParams, pOption); // 0x0000337C

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_939E4270 - Address 0x00003394
SceUID sceKernelLoadModuleForKernel(const char *path, s32 flag, const SceKernelLMOption *pOption)
{
    s32 oldK1;
    SceUID fd;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x000033A0

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    //0x000033D0 - 0x000033F0, 0x00003514 - 0x0000358C
    status = _checkCallConditionKernel();
    if (status < 0)
        goto error;
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x0000340C
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (sceIoIoctl(fd, 0x208006, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParams(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_KERNEL, fd);

    if (sceIoIoctl(fd, 0x208082, NULL, 0, NULL, 0) < SCE_ERROR_OK) { // 0x000034C8
        modParams.unk124 = 1; //0x00003510
    }

    status = _loadModuleByBufferID(&modParams, pOption); // 0x000034D4
close:
    sceIoClose(fd); // 0x000034E0
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_EEC2A745 - Address 0x00003590
SceUID sceKernelLoadModuleByIDForKernel(SceUID inputId, s32 flag, const SceKernelLMOption *pOption)
{
    s32 oldK1;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); //0x0000359C

    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    //0x000035CC, 0x000035D4 - 0x000035E8, 0x00003614 - 0x00003644
    status = _checkCallConditionKernel();
    if (status < 0)
        goto error;
    status = _checkLMOptionConditions(pOption);
    if (status < 0)
        goto error;

    status = sceIoValidateFd(inputId, 4); //0x0000364C
    if (status >= SCE_ERROR_OK) {
        if (sceIoIoctl(inputId, 0x208006, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
            status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
            goto error;
        }

        _initLoadModuleParams(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_KERNEL, inputId);

        if (sceIoIoctl(inputId, 0x208082, NULL, 0, NULL, 0) < SCE_ERROR_OK) { // 0x00003704
            modParams.unk124 = 1; //0x00003724
        }

        status = _loadModuleByBufferID(&modParams, pOption); //0x00003710
    }

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_D4EE2D26 - Address 0x00003728
SceUID sceKernelLoadModuleToBlock(const char *path, SceUID blockId, SceUID *pNewBlockId, s32 flag, 
    const SceKernelLMOption *pOption)
{
    s32 oldK1;
    s32 status;
    SceUID fd;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); //0x0000375C
    __builtin_memset(&modParams, 0, sizeof modParams); // 0x00003768, cleared again in _initLoadModuleParams()

    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    //0x0000378C, 0x00003798 - 0x000037AC
    status = _checkCallConditionKernel();
    if (status < 0)
        goto error;
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    // 0x000037BC
    if (pNewBlockId == NULL) {
        status = SCE_ERROR_KERNEL_INVALID_ARGUMENT;
        goto error;
    }

    // 0x000037C4
    if (pOption != NULL && pOption->position != SCE_KERNEL_LM_POS_LOW
            && pOption->position != SCE_KERNEL_LM_POS_HIGH) {
        // UOFW: Missing pspSetK1(oldk1) here
        return SCE_ERROR_KERNEL_INVALID_ARGUMENT;
    }

    // 0x000037E8
    if (!pspK1StaBufOk(pNewBlockId, sizeof *pNewBlockId)) {
        status = SCE_ERROR_KERNEL_ILLEGAL_ADDR;
        goto error;
    }

    // 0x000037F8
    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO);
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (sceIoIoctl(fd, 0x208007, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParams(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_KERNEL_BLOCK, fd);

    SceUID nBlockId;
    modParams.externMemBlockIdKernel = blockId; // 0x0000389C
    modParams.pNewBlockId = &nBlockId; //0x000038C0

    if (sceIoIoctl(fd, 0x208082, NULL, 0, NULL, 0) < SCE_ERROR_OK) { // 0x000038C4
        modParams.unk124 = 1; //0x00003924
    }

    status = _loadModuleByBufferID(&modParams, pOption); //0x000038D0
    if (status >= SCE_ERROR_OK)
        *pNewBlockId = nBlockId; // 0x000038E4
close:
    sceIoClose(fd);
    pspSetK1(oldK1);
    return status;

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_F7C7FEBC - Address 0x000039C0
SceUID sceKernelLoadModuleBootInitConfig(const char *path, s32 flag, const SceKernelLMOption *pOption)
{
    s32 oldK1;
    s32 status;
    SceUID fd;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); //0x000039CC

    if (!sceKernelIsDevelopmentToolMode()) {
        status = SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL;
        goto error;
    }

    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
    error:
        pspSetK1(oldK1);
        return status;
    }

    //0x00003A24 - 0x00003A5C
    status = _checkCallConditionKernel();
    if (status < 0)
        goto error;
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x00003A70
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (sceIoIoctl(fd, 0x208009, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParams(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_BOOT_INIT_CONFIG, fd);

    status = _loadModuleByBufferID(&modParams, pOption); //0x00003B14
close:
    sceIoClose(fd);
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_4493E013 - Address 0x00003BAC
SceUID sceKernelLoadModuleDeci(const char *path, s32 flag, const SceKernelLMOption *pOption)
{
    s32 oldK1;
    s32 status;
    SceUID fd;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); //0x00003BB8

    if (!sceKernelIsDevelopmentToolMode()) {
        status = SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL;
        goto error;
    }

    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
    error:
        pspSetK1(oldK1);
        return status;
    }

    //0x00003C10 - 0x00003C48
    status = _checkCallConditionKernel();
    if (status < 0)
        goto error;
    status = _checkPathLMOption(path, pOption);
    if (status < 0)
        goto error;

    fd = sceIoOpen(path, SCE_O_ENCRYPTED | SCE_O_RDONLY, SCE_STM_RWXUGO); // 0x00003C5C
    if (fd < 0) {
        status = fd;
        goto error;
    }

    if (sceIoIoctl(fd, 0x20800C, NULL, 0, NULL, 0) < SCE_ERROR_OK) {
        status = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    _initLoadModuleParams(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_DECI, fd);

    status = _loadModuleByBufferID(&modParams, pOption); //0x00003D00
close:
    sceIoClose(fd);
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_61E3EC69 - Address 0x000050FC
SceUID sceKernelLoadModuleBufferForExitGame(void *base, s32 flag, const SceKernelLMOption *pOption, s32 opt)
{
    s32 oldK1;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;
    (void)opt;

    oldK1 = pspShiftK1(); // 0x00005108

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    // 0x00005138
    if ((status = _checkCallConditionKernel()) < 0)
        goto error;
    //0x00005134 - 0x0000514C
    if (!pspK1PtrOk(base)) {
        status = SCE_ERROR_KERNEL_ILLEGAL_ADDR;
    } else {
        status = _checkLMOption(pOption); //0x00005170
        if (status < 0)
            goto error;

        _setupForLoadModuleBuffer(&modParams, SCE_EXEC_FILE_APITYPE_VSH_1, base, 0, 1); // 0x00005190
        status = _loadModuleByBufferID(&modParams, pOption); //0x0000519C
    }

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForUser_1196472E - Address 0x000051AC
SceUID sceKernelLoadModuleBufferMs(SceSize size, void *base, s32 flag, const SceKernelLMOption *pOption)
{
    s32 oldK1;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x000051B8

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    /* Check for MS API */
    if (!pspK1IsUserMode()) {
illegal_call:
        status = SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL;
        goto error;
    }
    if (sceKernelGetUserLevel() != SCE_USER_LEVEL_MS && sceKernelGetUserLevel() != SCE_USER_LEVEL_APP)
        goto illegal_call;

    if (!pspK1DynBufOk(base, size)) {
        status = SCE_ERROR_KERNEL_ILLEGAL_ADDR;
        goto error;
    }

    status = _checkLMOption(pOption); //0x00005260
    if (status < 0)
        goto error;

    _setupForLoadModuleBuffer(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_BUFFER_MS, base, size, 0); // 0x00005280
    status = _loadModuleByBufferID(&modParams, pOption); // 0x00005368

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForUser_24EC0641 - Address 0x0000529C
SceUID sceKernelLoadModuleBufferApp(SceSize size, void *base, s32 flag, const SceKernelLMOption *pOption)
{
    s32 oldK1;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x000052A8

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    /* Check for APP API */
    if (!pspK1IsUserMode()) {
illegal_call:
        status = SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL;
        goto error;
    }
    if (sceKernelGetUserLevel() != SCE_USER_LEVEL_APP)
        goto illegal_call;

    if (!pspK1DynBufOk(base, size)) {
        status = SCE_ERROR_KERNEL_ILLEGAL_ADDR;
        goto error;
    }

    status = _checkLMOption(pOption); // 0x0000533C
    if (status < 0)
        goto error;

    _setupForLoadModuleBuffer(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_BUFFER_APP, base, size, 0); // 0x0000535C
    status = _loadModuleByBufferID(&modParams, pOption); //0x00005368

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_2F3F9B6A - Address 0x00005378
SceUID sceKernelLoadModuleBufferForLoadExecBufferVSHUsbWlan(s32 apiType, void *base, s32 flag, 
    const SceKernelLMOption *pOption)
{
    s32 oldK1;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x00005384

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    // 0x000053BC
    if ((status = _checkCallConditionKernel()) < 0)
        goto error;
    // 0x000053CC
    if (!pspK1PtrOk(base)) {
        status = SCE_ERROR_KERNEL_ILLEGAL_ADDR;
    } else {
        status = _checkLMOption(pOption); // 0x000053F8
        if (status < 0)
            goto error;

        _setupForLoadModuleBuffer(&modParams, apiType, base, 0, 0); // 0x00005418
        status = _loadModuleByBufferID(&modParams, pOption); // 0x00005424
    }

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_C13E2DE5 - Address 0x00005434
SceUID sceKernelLoadModuleBufferForLoadExecBufferVSHUsbWlanDebug(s32 apiType, void *base, s32 flag, 
    const SceKernelLMOption *pOption)
{
    s32 oldK1;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x00005440

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    // 0x00005478
    if ((status = _checkCallConditionKernel()) < 0)
        goto error;
    // 0x00005488
    if (!pspK1PtrOk(base)) {
        status = SCE_ERROR_KERNEL_ILLEGAL_ADDR;
    } else {
        status = _checkLMOption(pOption); // 0x000054B4
        if (status < 0)
            goto error;

        _setupForLoadModuleBuffer(&modParams, apiType, base, 0, 0); // 0x000054D4
        status = _loadModuleByBufferID(&modParams, pOption); // 0x000054E0
    }

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_C6DE0B9C - Address 0x000054F0
SceUID sceKernelLoadModuleBufferVSH(SceSize size, void *base, s32 flag, 
    const SceKernelLMOption *pOption)
{
    s32 oldK1;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x000054FC

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    /* Check for VSH API */
    if (!pspK1IsUserMode()) {
illegal_call:
        status = SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL;
        goto error;
    }
    if (sceKernelGetUserLevel() != SCE_USER_LEVEL_VSH)
        goto illegal_call;

    if (!pspK1DynBufOk(base, size)) {
        status = SCE_ERROR_KERNEL_ILLEGAL_ADDR;
        goto error;
    }

    status = _checkLMOption(pOption); // 0x00005590
    if (status < 0)
        goto error;

    _setupForLoadModuleBuffer(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_BUFFER_VSH, base, size, 0); // 0x000055B0
    status = _loadModuleByBufferID(&modParams, pOption); // 0x000055BC

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_9236B422 - Address 0x000055CC
SceUID sceKernelLoadModuleBufferForExitVSHVSH(void *base, s32 flag, const SceKernelLMOption *pOption, s32 opt)
{
    s32 oldK1;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;
    (void)opt;

    oldK1 = pspShiftK1(); // 0x000055D8

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    // 0x00005608
    if ((status = _checkCallConditionKernel()) < 0)
        goto error;

    // 0x00005618
    if (!pspK1PtrOk(base)) {
        status = SCE_ERROR_KERNEL_ILLEGAL_ADDR;
    } else {
        status = _checkLMOption(pOption); // 0x00005640
        if (status < 0)
            goto error;

        _setupForLoadModuleBuffer(&modParams, SCE_EXEC_FILE_APITYPE_VSH_2, base, 0, 1); // 0x00005660
        status = _loadModuleByBufferID(&modParams, pOption); //0x0000566C
    }

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_4E62C48A - Address 0x0000567C
SceUID sceKernelLoadModuleBufferForKernel(SceSize size, void *base, s32 flag, 
    const SceKernelLMOption *pOption)
{
    s32 oldK1;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;

    oldK1 = pspShiftK1(); // 0x00005688

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    if ((status = _checkCallConditionKernel()) < 0)
        goto error;

    if (!pspK1DynBufOk(base, size)) {
        status = SCE_ERROR_KERNEL_ILLEGAL_ADDR;
    } else {
        status = _checkLMOption(pOption); // 0x00005708
        if (status < 0)
            goto error;

        _setupForLoadModuleBuffer(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_BUFFER_KERNEL, base, size, 0); // 0x00005728
        status = _loadModuleByBufferID(&modParams, pOption); // 0x00005734
    }

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_253AA17C - Address 0x00005744
SceUID sceKernelLoadModuleBufferForExitVSHKernel(void *base, s32 flag, const SceKernelLMOption *pOption, s32 opt)
{
    s32 oldK1;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;
    (void)opt;

    oldK1 = pspShiftK1(); // 0x00005750

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    // 0x00005780
    if ((status = _checkCallConditionKernel()) < 0)
        goto error;

    // 0x00005790
    if (!pspK1PtrOk(base)) {
        status = SCE_ERROR_KERNEL_ILLEGAL_ADDR;
    } else {
        status = _checkLMOption(pOption); // 0x000057B8
        if (status < 0)
            goto error;

        _setupForLoadModuleBuffer(&modParams, SCE_EXEC_FILE_APITYPE_KERNEL_1, base, 0, 1); // 0x000057D8
        status = _loadModuleByBufferID(&modParams, pOption); //0x000057E4
    }

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_4E38EA1D - Address 0x000057F4
SceUID sceKernelLoadModuleBufferForRebootKernel(void *base, s32 flag, 
    const SceKernelLMOption *pOption, s32 opt)
{
    s32 oldK1;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;
    (void)opt;

    oldK1 = pspShiftK1(); // 0x00005800

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    // 0x00005830
    if ((status = _checkCallConditionKernel()) < 0)
        goto error;

    // 0x00005840
    if (!pspK1PtrOk(base)) {
        status = SCE_ERROR_KERNEL_ILLEGAL_ADDR;
    } else {
        status = _checkLMOption(pOption); // 0x00005868
        if (status < 0)
            goto error;

        _setupForLoadModuleBuffer(&modParams, SCE_EXEC_FILE_APITYPE_KERNEL_REBOOT, base, 0, 1); // 0x00005888
        status = _loadModuleByBufferID(&modParams, pOption); //0x00005894
    }

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_955D6CB2 - Address 0x000058A4
// TODO: Check back function name
s32 sceKernelLoadModuleBootInitBtcnf(void *base, s32 flag, const SceKernelLMOption *pOption)
{
    (void)base;
    (void)flag;
    (void)pOption;

    return SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL;
}

// Subroutine ModuleMgrForKernel_1CF0B794 - Address 0x000058B0
SceUID sceKernelLoadModuleBufferBootInitBtcnf(SceSize size, void *base, s32 flag, 
    const SceKernelLMOption *pOption, s32 opt)
{
    s32 oldK1;
    s32 status;
    SceModuleMgrParam modParams;

    (void)flag;
    (void)opt;

    oldK1 = pspShiftK1(); // 0x000058BC

    // Cannot be called in an interruption
    if (sceKernelIsIntrContext()) {
        status = SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
        goto error;
    }

    if ((status = _checkCallConditionKernel()) < 0)
        goto error;

    if (!pspK1DynBufOk(base, size)) {
        status = SCE_ERROR_KERNEL_ILLEGAL_ADDR;
    } else {
        status = _checkLMOption(pOption); // 0x0000593C
        if (status < 0)
            goto error;

        _setupForLoadModuleBuffer(&modParams, SCE_EXEC_FILE_APITYPE_MODULE_BUFFER_BOOT_INIT_BTCNF, base, size, 1); // 0x0000595C

        status = _loadModuleByBufferID(&modParams, pOption); // 0x00005968
    }

error:
    pspSetK1(oldK1);
    return status;
}

// Subroutine ModuleMgrForKernel_5FC32087 - Address 0x00005978
s32 sceKernelLoadModuleByIDBootInitConfig(void)
{
    return SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL;
}

// Subroutine ModuleMgrForKernel_E8B9D19D - Address 0x00005984
s32 sceKernelLoadModuleBufferBootInitConfig(void)
{
    return SCE_ERROR_KERNEL_ILLEGAL_PERMISSION_CALL;
}

// Subroutine sub_000075B4 - Address 0x000075B4 
static SceUID _loadModuleByBufferID(SceModuleMgrParam *pModParams, const SceKernelLMOption *pOption)
{
    if (pOption != NULL) {
        pModParams->mpIdText = pOption->mpIdText;
        pModParams->mpIdData = pOption->mpIdData;
        pModParams->position = pOption->position;
        pModParams->access = pOption->access;
    } else { // 0x000075BC
        pModParams->access = SCE_KERNEL_LM_ACCESS_NOSEEK;
        pModParams->mpIdText = SCE_KERNEL_UNKNOWN_PARTITION;
        pModParams->mpIdData = SCE_KERNEL_UNKNOWN_PARTITION;
        pModParams->position = SCE_KERNEL_LM_POS_LOW;
    }

    // 0x000075E4
    pModParams->unk76 = 0;
    pModParams->unk80 = 0;
    pModParams->unk96 = 0;
    pModParams->pExecInfo = NULL;

    return _start_exe_thread(pModParams); // 0x000075F4
}

// Subroutine sub_00007620 - Address 0x00007620
static s32 _checkLMOption(const SceKernelLMOption *pOption)
{
    return _checkLMOptionConditions(pOption);
}

// Subroutine sub_00007698 - Address 0x00007698
static void _setupForLoadModuleBuffer(SceModuleMgrParam *pModParams, u32 apiType, void *base, SceSize modSize, u32 unk124)
{
    __builtin_memset(pModParams, 0, sizeof *pModParams); // 0x000076A0

    pModParams->unk124 = unk124; // 0x000076AC
    pModParams->apiType = apiType; // 0x000076B0
    pModParams->modeStart = CMD_RELOCATE_MODULE; // 0x000076C0
    pModParams->modeFinish = CMD_RELOCATE_MODULE; // 0x000076B4
    pModParams->modSize = modSize; // 0x000076B8
    pModParams->fd = (SceUID)base; // 0x000076BC
    pModParams->fileBase = base; // 0x000076C8
}
