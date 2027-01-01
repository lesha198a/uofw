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
SCE_MODULE_STOP("sceHttpStorageEnd");
SCE_SDK_VERSION(SDK_VERSION);

#define HTTP_STORAGE_AUTH       0 /* flash1:/net/http/auth.dat */
#define HTTP_STORAGE_COOKIE     1 /* flash1:/net/http/cookie.dat */
#define HTTP_STORAGE_NUM_FILES  2

s32 sceHttpStorageOpen(s32 index, s32 flags, SceMode mode);
s32 sceHttpStorageClose(s32 index);
s32 sceHttpStorageRead(s32 index, void *buf, SceSize size);
s32 sceHttpStorageWrite(s32 index, const void *buf, SceSize size);
s32 sceHttpStorageLseek(s32 index, SceOff offset, s32 whence);
s32 sceHttpStorageGetstat(s32 index, SceIoStat *stat);
s32 sceHttpStorageEnd(SceSize args, const void *argp);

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

    if ((u32)index >= HTTP_STORAGE_NUM_FILES) {
        fd = SCE_ERROR_INVALID_ID;
        goto failed;
    }
    if (g_fd[index] != -1) {
        fd = SCE_ERROR_ALREADY;
        goto failed;
    }

    flags &= 0x02000603;
    mode &= 0x1A4;
    flags |= 0x04000000;
    switch (index) {
    case HTTP_STORAGE_AUTH:
        fd = sceIoOpen("flash1:/net/http/auth.dat", flags, mode);
        break;
    case HTTP_STORAGE_COOKIE:
        fd = sceIoOpen("flash1:/net/http/cookie.dat", flags, mode);
        break;
    default:
        fd = SCE_ERROR_INVALID_ID;
        break;
    }
    if (fd < 0)
        goto failed;
    g_fd[index] = fd;
    pspSetK1(oldK1);
    return SCE_ERROR_OK;

failed:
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

    if ((u32)index >= HTTP_STORAGE_NUM_FILES) {
        ret = SCE_ERROR_INVALID_ID;
        goto end;
    }
    if (g_fd[index] >= 0) {
        sceIoClose(g_fd[index]);
        g_fd[index] = -1;
    }
end:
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
        bytesRead = SCE_ERROR_INVALID_ARGUMENT;
        goto end;
    }

    //0x1AC
    if ((u32)index >= HTTP_STORAGE_NUM_FILES) {
        bytesRead = SCE_ERROR_INVALID_ID;
        goto end;
    }

    //0x1C4
    if (g_fd[index] == -1) {
        bytesRead = SCE_ERROR_NOT_INITIALIZED;
        goto end;
    }

    bytesRead = sceIoRead(g_fd[index], buf, size);
end:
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
        bytesWritten = SCE_ERROR_INVALID_ARGUMENT;
        goto end;
    }

    //0x23C
    if ((u32)index >= HTTP_STORAGE_NUM_FILES) {
        bytesWritten = SCE_ERROR_INVALID_ID;
        goto end;
    }

    //0x254
    if (g_fd[index] == -1) {
        bytesWritten = SCE_ERROR_NOT_INITIALIZED;
        goto end;
    }

    bytesWritten = sceIoWrite(g_fd[index], buf, size);
end:
    pspSetK1(oldK1);
    return bytesWritten;
}

/*
Subroutine sceHttpStorageLseek - Address 0x00000280
Exported in sceHttpStorage_driver
Exported in sceHttpStorage
*/
s32 sceHttpStorageLseek(s32 index, SceOff offset, s32 whence)
{
    SceOff pos;
    s32 oldK1 = pspShiftK1();

    //0x2AC
    if ((u32)index >= HTTP_STORAGE_NUM_FILES) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_ID;
    }

    //0x2C4
    if (g_fd[index] == -1) {
        pspSetK1(oldK1);
        return SCE_ERROR_NOT_INITIALIZED;
    }

    pos = sceIoLseek(g_fd[index], offset, whence);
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

    if (!pspK1PtrOk(stat)) {
        ret = SCE_ERROR_INVALID_ARGUMENT;
        goto end;
    }
    switch (index) {
    case HTTP_STORAGE_AUTH:
        ret = sceIoGetstat("flash1:/net/http/auth.dat", stat);
        break;
    case HTTP_STORAGE_COOKIE:
        ret = sceIoGetstat("flash1:/net/http/cookie.dat", stat);
        break;
    default:
        ret = SCE_ERROR_INVALID_ID;
        break;
    }
end:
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
    u32 i;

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
    u32 i;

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

Get the PS code. chkreg is loaded for it, and unloaded again, if it is not there yet.
*/
s32 sceHttpStorage_bridge_04EF00F8(ScePsCode *psCode)
{
    SceUID modId = -1;
    s32 modResult;
    s32 status;
    s32 ret;
    s32 oldK1 = pspShiftK1();

    if (!pspK1StaBufOk(psCode, sizeof(ScePsCode))) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }

    ret = sceKernelSearchModuleByName("sceChkreg");
    if (ret == (s32)SCE_ERROR_KERNEL_UNKNOWN_MODULE) {
        ret = sceKernelLoadModuleForKernel("flash0:/kd/chkreg.prx", 0, NULL);
        if (ret < 0)
            goto end;
        modId = ret;
        ret = sceKernelStartModule(modId, 0, NULL, &modResult, NULL);
        if (ret < 0)
            goto unload;
    }
    if (ret < 0)
        goto end;
    ret = sceChkregGetPsCode(psCode);
unload:
    if (modId >= 0) {
        sceKernelStopModule(modId, 0, NULL, NULL, NULL);
        status = sceKernelUnloadModule(modId);
        if (status < 0)
            ret = status;
    }
end:
    pspSetK1(oldK1);
    return ret;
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

    if (buf == NULL || !pspK1DynBufOk(buf, size)) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_POINTER;
    }

    info = sceKernelGetGameInfo();
    switch (type) {
    case 1:
        if (size < 13) {
            pspSetK1(oldK1);
            return SCE_ERROR_INVALID_SIZE;
        }
        if ((u8)info->param_gamedata_id[0] != '\0')
            strncpy(buf, info->param_gamedata_id, 10);
        else
            strncpy(buf, (char *)info->param_product_string, 13);
        pspSetK1(oldK1);
        return SCE_ERROR_OK;
    case 2:
        if (size < 7) {
            pspSetK1(oldK1);
            return SCE_ERROR_INVALID_SIZE;
        }
        strncpy(buf, info->param_app_ver, 7);
        pspSetK1(oldK1);
        return SCE_ERROR_OK;
    case 3:
        if (size < 7) {
            pspSetK1(oldK1);
            return SCE_ERROR_INVALID_SIZE;
        }
        strncpy(buf, info->vsh_version, 7);
        pspSetK1(oldK1);
        return SCE_ERROR_OK;
    default:
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_ARGUMENT;
    }
}
