/* Copyright (C) 2011, 2012, 2013, 2014, 2015 The uOFW team
 See the file COPYING for copying permission.
 */

#include <common_imp.h>
#include <chkreg.h>
#include <iofilemgr_kernel.h>
#include <modulemgr_kernel.h>
#include <sysmem_kernel.h>
#include <sysmem_sysclib.h>

SCE_MODULE_INFO("sceHttpStorage_Service", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_START | SCE_MODULE_ATTR_EXCLUSIVE_LOAD,
    1, 3);
SCE_MODULE_STOP("sceHttpStorage_driver_C59AC98A");
SCE_SDK_VERSION(SDK_VERSION);

#define HTTP_STORAGE_AUTH       0 /* flash1:/net/http/auth.dat */
#define HTTP_STORAGE_COOKIE     1 /* flash1:/net/http/cookie.dat */
#define HTTP_STORAGE_NUM_FILES  2

s32 sceHttpStorageOpen(s32 index, s32 flags, SceMode mode);
s32 sceHttpStorageClose(s32 index);
s32 sceHttpStorageRead(s32 index, void *buf, SceSize size);
s32 sceHttpStorageWrite(s32 index, const void *buf, SceSize size);
s32 sceHttpStorageLseek(s32 index);
s32 sceHttpStorageGetstat(s32 index, SceIoStat *stat);
s32 sceHttpStorageEnd(SceSize args, const void *argp);

s32 sceHttpStorage_driver_24AA94F4(s32 index, const void *buf, SceSize size)
    __attribute__((alias("sceHttpStorageWrite")));
s32 sceHttpStorage_driver_2D8DAE58(s32 index, SceIoStat *stat) __attribute__((alias("sceHttpStorageGetstat")));
s32 sceHttpStorage_driver_700AAD44(s32 index, s32 flags, SceMode mode) __attribute__((alias("sceHttpStorageOpen")));
s32 sceHttpStorage_driver_B33389CE(s32 index) __attribute__((alias("sceHttpStorageLseek")));
s32 sceHttpStorage_driver_CDA3D8F6(s32 index) __attribute__((alias("sceHttpStorageClose")));
s32 sceHttpStorage_driver_CDDF1103(s32 index, void *buf, SceSize size) __attribute__((alias("sceHttpStorageRead")));
s32 sceHttpStorage_driver_C59AC98A(SceSize args, const void *argp) __attribute__((alias("sceHttpStorageEnd")));

// .data - 0x9C0
/* The open file of each storage file, -1 when it is closed. */
SceUID g_fd[HTTP_STORAGE_NUM_FILES] = { -1, -1 };

/*
Subroutine sceHttpStorageOpen - Address 0x00000000
Exported in sceHttpStorage_driver
Exported in sceHttpStorage
*/
s32 sceHttpStorageOpen(s32 index, s32 flags, SceMode mode)
{
    SceUID fd;
    s32 oldK1 = pspShiftK1();

    //0x24
    if (index >= HTTP_STORAGE_NUM_FILES) {
        //0x50
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_ID;
    }

    //0x48
    /* TODO: the decompilation checks g_fd[0] for both files, not g_fd[index]: check the original. */
    if (g_fd[0] != -1) {
        pspSetK1(oldK1);
        return SCE_ERROR_ALREADY;
    }

    mode &= 0x1A4;
    //0x88
    if (index == HTTP_STORAGE_AUTH)
        fd = sceIoOpen("flash1:/net/http/auth.dat", (flags & 0x02000603) | 0x04000000, mode & 0x1A4);
    else if (index == HTTP_STORAGE_COOKIE) //0x94
        fd = sceIoOpen("flash1:/net/http/cookie.dat", (flags & 0x02000603) | 0x04000000, mode & 0x1A4);
    else
        fd = 0x8000010; /* TODO: probably 0x80000100 (SCE_ERROR_INVALID_ID): check the original. */

    //0xA0
    if (fd > 0) {
        g_fd[index] = fd;
        pspSetK1(oldK1);
        return SCE_ERROR_OK;
    }
    pspSetK1(oldK1);
    return fd;
}

/*
Subroutine sceHttpStorageClose - Address 0x000000E0
Exported in sceHttpStorage_driver
Exported in sceHttpStorage
*/
s32 sceHttpStorageClose(s32 index)
{
    s32 ret = SCE_ERROR_OK;
    s32 oldK1 = pspShiftK1();

    //0x110
    if (index >= HTTP_STORAGE_NUM_FILES) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_ID;
    }

    //0x11C
    if (g_fd[index] >= 0) {
        ret = sceIoClose(g_fd[index]);
        g_fd[index] = -1;
    }
    pspSetK1(oldK1);
    return ret;
}

/*
Subroutine sceHttpStorageRead - Address 0x00000160
Exported in sceHttpStorage_driver
Exported in sceHttpStorage
*/
s32 sceHttpStorageRead(s32 index, void *buf, SceSize size)
{
    s32 bytesRead;
    s32 oldK1 = pspShiftK1();

    //0x190
    if (!pspK1DynBufOk(buf, size)) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_ARGUMENT;
    }

    //0x1AC
    if (index >= HTTP_STORAGE_NUM_FILES) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_ID;
    }

    //0x1C4
    if (g_fd[index] == -1) {
        pspSetK1(oldK1);
        return SCE_ERROR_NOT_INITIALIZED;
    }

    bytesRead = sceIoRead(g_fd[index], buf, size);
    pspSetK1(oldK1);
    return bytesRead;
}

/*
Subroutine sceHttpStorageWrite - Address 0x000001F0
Exported in sceHttpStorage_driver
Exported in sceHttpStorage
*/
s32 sceHttpStorageWrite(s32 index, const void *buf, SceSize size)
{
    s32 bytesWritten;
    s32 oldK1 = pspShiftK1();

    //0x220
    if (!pspK1DynBufOk(buf, size)) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_ARGUMENT;
    }

    //0x23C
    if (index >= HTTP_STORAGE_NUM_FILES) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_ID;
    }

    //0x254
    if (g_fd[index] == -1) {
        pspSetK1(oldK1);
        return SCE_ERROR_NOT_INITIALIZED;
    }

    bytesWritten = sceIoWrite(g_fd[index], buf, size);
    pspSetK1(oldK1);
    return bytesWritten;
}

/*
Subroutine sceHttpStorageLseek - Address 0x00000280
Exported in sceHttpStorage_driver
Exported in sceHttpStorage
*/
s32 sceHttpStorageLseek(s32 index)
{
    SceOff pos;
    s32 oldK1 = pspShiftK1();

    //0x2AC
    if (index >= HTTP_STORAGE_NUM_FILES) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_ID;
    }

    //0x2C4
    /* TODO: the other functions compare the file with -1 here: check the original. */
    if (g_fd[index] == 0) {
        pspSetK1(oldK1);
        return SCE_ERROR_NOT_INITIALIZED;
    }

    pos = sceIoLseek(g_fd[index], 0, SCE_SEEK_END);
    pspSetK1(oldK1);
    return pos;
}

/*
Subroutine sceHttpStorageGetstat - Address 0x000002F0
Exported in sceHttpStorage_driver
Exported in sceHttpStorage
*/
s32 sceHttpStorageGetstat(s32 index, SceIoStat *stat)
{
    s32 ret;
    s32 oldK1 = pspShiftK1();

    //0x310
    if (!pspK1PtrOk(stat)) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_ARGUMENT;
    }

    //0x318
    if (index == HTTP_STORAGE_AUTH)
        ret = sceIoGetstat("flash1:/net/http/auth.dat", stat);
    else if (index == HTTP_STORAGE_COOKIE) //0x320
        ret = sceIoGetstat("flash1:/net/http/cookie.dat", stat);
    else
        ret = SCE_ERROR_INVALID_ID;

    pspSetK1(oldK1);
    return ret;
}

/*
Subroutine module_stop - Address 0x00000368 - Aliases: sceHttpStorageEnd
Exported in syslib
Exported in sceHttpStorage_driver
*/
s32 sceHttpStorageEnd(SceSize args __attribute__((unused)), const void *argp __attribute__((unused)))
{
    s32 i;

    for (i = 0; i < HTTP_STORAGE_NUM_FILES; i++) {
        //0x394
        if (g_fd[i] != -1) {
            sceIoClose(g_fd[i]);
            g_fd[i] = -1;
        }
    }
    return SCE_ERROR_OK;
}

/*
Subroutine module_reboot_before - Address 0x000003D0
Exported in syslib
This does the exactly the same as module_stop
*/
s32 module_reboot_before(void)
{
    s32 i;

    for (i = 0; i < HTTP_STORAGE_NUM_FILES; i++) {
        //0x3FC
        if (g_fd[i] != -1) {
            sceIoClose(g_fd[i]);
            g_fd[i] = -1;
        }
    }
    return SCE_ERROR_OK;
}

/*
Subroutine sceHttpStorage_bridge_04EF00F8 - Address 0x00000438
Exported in sceHttpStorage_bridge

Get the PS code, loading chkreg if it is not loaded yet.

TODO: this follows the decompilation, which looks wrong: the result of sceKernelLoadModuleForKernel is
compared with 0 rather than >= 0, and the PS code result is used as a module ID. Check the original.
*/
s32 sceHttpStorage_bridge_04EF00F8(ScePsCode *psCode)
{
    s32 modResult;
    s32 res = SCE_ERROR_PRIV_REQUIRED;
    s32 oldK1 = pspShiftK1();

    //0x47C
    if (!pspK1StaBufOk(psCode, sizeof(ScePsCode))) {
        pspSetK1(oldK1);
        return res;
    }

    res = sceKernelSearchModuleByName("sceChkreg");
    //0x4A4
    if ((u32)res != SCE_ERROR_KERNEL_UNKNOWN_MODULE) {
        //0x4AC
        if (res < 0) {
            pspSetK1(oldK1);
            return res;
        }
        res = sceChkregGetPsCode(psCode);
    } else {
        res = sceKernelLoadModuleForKernel("flash0:/kd/chkreg.prx", 0, NULL);
        //0x52C
        if (res != 0) {
            pspSetK1(oldK1);
            return res;
        }
        res = sceKernelStartModule(res, 0, NULL, &modResult, NULL);
        //0x540
        if (res >= 0)
            res = sceChkregGetPsCode(psCode);
    }

    //0x4D0
    if (res >= 0) {
        sceKernelStopModule(res, 0, NULL, NULL, NULL);
        res = sceKernelUnloadModule(res);
        pspSetK1(oldK1);
        return (res < 0) ? res : sceKernelUnloadModule(res);
    }
    pspSetK1(oldK1);
    return res;
}

/*
Subroutine sceHttpStorage_bridge_EFE06A20 - Address 0x00000550
Exported in sceHttpStorage_bridge

Copy a string from the game information: its product or game data ID (type 1), its application version (type 2)
or the VSH version (type 3).
*/
s32 sceHttpStorage_bridge_EFE06A20(s32 type, char *buf, SceSize size)
{
    SceGameInfo *info;
    s32 oldK1 = pspShiftK1();

    //0x57C
    if (buf == NULL) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_POINTER;
    }

    //0x594
    if (!pspK1DynBufOk(buf, size)) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_POINTER;
    }

    info = sceKernelGetGameInfo();
    //0x5D0
    if (type == 2) {
        //0x664
        if (size < 7) {
            pspSetK1(oldK1);
            return SCE_ERROR_INVALID_SIZE;
        }
        strncpy(buf, info->param_app_ver, 7);
        pspSetK1(oldK1);
        return SCE_ERROR_OK;
    }

    //0x5D8
    if (type >= 3) {
        //0x644
        if (type != 3) {
            pspSetK1(oldK1);
            return SCE_ERROR_INVALID_ARGUMENT;
        }
        //0x650
        if (size < 7) {
            pspSetK1(oldK1);
            return SCE_ERROR_INVALID_SIZE;
        }
        strncpy(buf, info->vsh_version, 7);
        pspSetK1(oldK1);
        return SCE_ERROR_OK;
    }

    //0x5E4
    if (type != 1) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_ARGUMENT;
    }

    //0x5FC
    /*
     * TODO: the decompilation tests type == 0 here, which can never be true, so type 1 always fails. It is probably
     * a size check (size >= 13?). Check the original.
     */
    if (type == 0) {
        //0x60C
        if (*(s32 *)info->param_gamedata_id == 0)
            strncpy(buf, (char *)info->param_product_string, 13);
        else
            strncpy(buf, info->param_gamedata_id, 10);
        pspSetK1(oldK1);
        return SCE_ERROR_OK;
    }
    pspSetK1(oldK1);
    return SCE_ERROR_INVALID_SIZE;
}
