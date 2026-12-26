/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* DRM package installer: the exported API and the module entry points. */

#include <iofilemgr_kernel.h>
#include <sysmem_sysclib.h>
#include <threadman_kernel.h>
#include <usersystemlib_kernel.h>

#include "psheet_int.h"

SCE_MODULE_INFO("scePsheet", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START,
    1, 5);
SCE_SDK_VERSION(0x06060002);

/* 0x2A40 */
ScePsheetCtrl g_ctrl = {
    .macKey = {
        { 0xED, 0xE2, 0x5D, 0x2D, 0xBB, 0xF8, 0x12, 0xE5, 0x3C, 0x5C, 0x59, 0x32, 0xFA, 0xE3, 0xE2, 0x43 },
        { 0x27, 0x74, 0xFB, 0xEB, 0xA4, 0xA0, 0x01, 0xD7, 0x02, 0x56, 0x9E, 0x33, 0x8C, 0x19, 0x57, 0x83 }
    }
};

/* 0x2A80 */
ScePsheetWork g_work;

/* Subroutine sceDRMInstallInit - Address 0x00000000 */
s32 sceDRMInstallInit(void *buf, SceSize size)
{
    s32 oldK1 = pspShiftK1();

    sceKernelMemset(&g_work, 0, sizeof(g_work));
    if (!pspK1DynBufOk(buf, size)) {
        pspSetK1(oldK1);
        return SCE_PSHEET_ERROR_INVALID_ARGUMENT;
    }
    set_progress(0, 1);
    set_state(0);
    g_ctrl.buf = buf;
    g_ctrl.bufSize = size;
    if (buf == NULL || size < 0x20000) {
        g_ctrl.bufSize = 0;
        g_ctrl.buf = NULL;
        pspSetK1(oldK1);
        return SCE_PSHEET_ERROR_INVALID_ARGUMENT;
    }
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceDRMInstallGetPkgInfo - Address 0x000000CC */
s32 sceDRMInstallGetPkgInfo(const char *file, u8 *key, SceDrmInstallPkgInfo *info)
{
    s32 oldK1;
    s32 ret;
    SceUID fd;

    if (g_ctrl.buf == NULL)
        return SCE_PSHEET_ERROR_NOT_INITIALIZED;
    if (file == NULL || key == NULL || info == NULL)
        return SCE_PSHEET_ERROR_INVALID_ARGUMENT;
    oldK1 = pspShiftK1();
    if (!pspK1PtrOk(file) || !pspK1StaBufOk(key, 16) || !pspK1StaBufOk(info, sizeof(*info))) {
        ret = SCE_PSHEET_ERROR_INVALID_ARGUMENT;
    } else {
        set_state(0);
        fd = open_and_mac_check(file);
        ret = fd;
        if (fd >= 0) {
            ret = get_package_info(fd, key, info);
            sceIoClose(fd);
        }
    }
    sceKernelMemset(&g_work, 0, sizeof(g_work));
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDRMInstallGetFileInfo - Address 0x000001EC */
s32 sceDRMInstallGetFileInfo(const char *file, u8 *key, u32 index, SceDrmInstallFileInfo *info)
{
    s32 oldK1;
    s32 k1;
    s32 ret;
    SceUID fd;

    if (g_ctrl.buf == NULL)
        return SCE_PSHEET_ERROR_NOT_INITIALIZED;
    if (file == NULL || key == NULL || info == NULL)
        return SCE_PSHEET_ERROR_INVALID_ARGUMENT;
    oldK1 = pspShiftK1();
    if (!pspK1PtrOk(file) || !pspK1StaBufOk(key, 16) || !pspK1StaBufOk(info, sizeof(*info))) {
        ret = SCE_PSHEET_ERROR_INVALID_ARGUMENT;
    } else {
        /* The file is opened with the caller's K1. */
        k1 = pspGetK1();
        pspSetK1((u32)k1 >> 11);
        fd = sceIoOpen(file, SCE_O_RDONLY, 0);
        pspSetK1(k1);
        ret = fd;
        if (fd >= 0) {
            set_state(0);
            ret = get_file_info(fd, key, index, info);
            sceIoClose(fd);
        }
    }
    sceKernelMemset(&g_work, 0, sizeof(g_work));
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDRMInstallInstall - Address 0x00000324 */
s32 sceDRMInstallInstall(const char *file, u8 *key, u8 *key2)
{
    char path[256];
    s32 oldK1;
    s32 ret;
    s32 len;
    SceUID fd = -1;

    if (g_ctrl.buf == NULL)
        return SCE_PSHEET_ERROR_NOT_INITIALIZED;
    if (file == NULL || key == NULL)
        return SCE_PSHEET_ERROR_INVALID_ARGUMENT;
    oldK1 = pspShiftK1();
    if (!pspK1PtrOk(file) || !pspK1StaBufOk(key, 16) || !pspK1StaBufOk(key2, 16)) {
        ret = SCE_PSHEET_ERROR_INVALID_ARGUMENT;
        goto exit;
    }
    set_state(0);
    sceKernelMemset(path, 0, sizeof(path));
    strncpy(path, file, sizeof(path) - 2);
    len = rename_in_dir(path, "_EBOOT.PBP");
    ret = len;
    if (len < 0)
        goto exit;
    if ((s32)sizeof(path) - len < 13) {
        ret = SCE_PSHEET_ERROR_INVALID_ARGUMENT;
        goto exit;
    }
    fd = open_and_mac_check(path);
    ret = fd;
    if (fd < 0)
        goto exit;
    path[len] = '\0';
    ret = install(fd, path, key, key2);
    if (ret < 0)
        goto exit;
    ret = sceIoClose(fd);
    fd = -1;
    if (ret < 0)
        goto exit;
    __builtin_memcpy(path + len, "_EBOOT.PBP", sizeof("_EBOOT.PBP"));
    ret = sceIoRemove(path);
    if (ret < 0)
        goto exit;
    __builtin_memcpy(path + len, "_TEMP.PBP", sizeof("_TEMP.PBP"));
    ret = pspMin(rename_in_dir(path, "EBOOT.PBP"), 0);
exit:
    sceKernelMemset(&g_work, 0, sizeof(g_work));
    if (fd >= 0)
        sceIoClose(fd);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine module_start - Address 0x00000564 */
s32 module_start(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    SceUID semaId;

    semaId = sceKernelCreateSema("ScePsheet1", 0, 1, 1, NULL);
    g_ctrl.semaId = semaId;
    if (semaId < 0) {
        if (g_ctrl.semaId2 > 0)
            sceKernelDeleteSema(g_ctrl.semaId2);
        sceKernelMemset(&g_ctrl, 0, sizeof(g_ctrl));
        sceKernelMemset(&g_work, 0, sizeof(g_work));
        return pspMin(semaId, -1);
    }
    sceDRMInstallInit(NULL, 0);
    return 0;
}

/* Subroutine module_stop - Address 0x00000610 */
s32 module_stop(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    if (g_ctrl.semaId > 0)
        sceKernelDeleteSema(g_ctrl.semaId);
    if (g_ctrl.semaId2 > 0)
        sceKernelDeleteSema(g_ctrl.semaId2);
    sceKernelMemset(&g_ctrl, 0, sizeof(g_ctrl));
    sceKernelMemset(&g_work, 0, sizeof(g_work));
    return 0;
}

s32 module_reboot_before(SceSize args, void *argp) __attribute__((alias("module_stop")));

/* Subroutine sceDRMInstallEnd - Address 0x00000684 */
s32 sceDRMInstallEnd(void)
{
    sceDRMInstallInit(NULL, 0);
    return 0;
}

/* Subroutine sceDRMInstallGetProgress - Address 0x000006A8 */
s32 sceDRMInstallGetProgress(SceDrmInstallProgress *progress)
{
    s32 oldK1 = pspShiftK1();
    s32 ret;

    if (!pspK1StaBufOk(progress, sizeof(*progress))) {
        pspSetK1(oldK1);
        return SCE_PSHEET_ERROR_INVALID_ARGUMENT;
    }
    ret = get_progress(progress);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDRMInstallAbort - Address 0x000006FC */
s32 sceDRMInstallAbort(void)
{
    s32 oldK1 = pspShiftK1();
    s32 ret;

    ret = set_state(1);
    pspSetK1(oldK1);
    return ret;
}
