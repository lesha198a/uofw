/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Package information, installation and progress/abort state. */

#include <iofilemgr_kernel.h>
#include <mesgled.h>
#include <sysmem_kdebug.h>
#include <sysmem_sysclib.h>
#include <threadman_kernel.h>
#include <usersystemlib_kernel.h>

#include "psheet_int.h"

/* Subroutine get_package_info - Address 0x0000072C */
s32 get_package_info(SceUID fd, u8 *key, SceDrmInstallPkgInfo *info)
{
    ScePsheetParam params[2];
    s32 ret;

    sceKernelMemset(&g_work, 0, sizeof(g_work));
    sceKernelMemset(info, 0, sizeof(*info));
    ret = get_core_header(fd, key);
    if (ret >= 0) {
        sceKernelMemset(params, 0, sizeof(params));
        params[0].id = PSHEET_PARAM_NUM_FILES;
        params[1].id = PSHEET_PARAM_TITLE;
        get_params(fd, key, params, 2);
        info->contentType = g_work.header.contentType;
        info->numFiles = params[0].value;
        get_string(fd, key, params[1].value, info->title, 7);
        return 0;
    }
    if (g_work.dataSize == 0)
        ret = SCE_PSHEET_ERROR_NOT_PACKAGE;
    Kprintf("%s: %s(): error 0x%08X\n", "bbox_api_raw.c", "get_package_info", ret);
    return ret < 0 ? ret : (s32)SCE_PSHEET_ERROR_INVALID_DATA;
}

/* Subroutine get_file_info - Address 0x00000864 */
s32 get_file_info(SceUID fd, u8 *key, u32 index, SceDrmInstallFileInfo *info)
{
    ScePsheetParam params[1];
    s32 ret;
    u32 size;

    sceKernelMemset(&g_work, 0, sizeof(g_work));
    sceKernelMemset(info, 0, sizeof(*info));
    ret = get_core_header(fd, key);
    if (ret >= 0) {
        sceKernelMemset(params, 0, sizeof(params));
        params[0].id = PSHEET_PARAM_NUM_FILES;
        get_params(fd, key, params, 1);
        ret = SCE_PSHEET_ERROR_INVALID_ARGUMENT;
        if (index < params[0].value) {
            ret = get_archive_header(fd, key, index, info->name, 255);
            if (ret >= 0) {
                info->attr = g_work.entry.attr;
                if (strcmp(info->name, "EBOOT.PBP") == 0) {
                    info->size = g_work.entry.dataSize;
                } else {
                    size = UPALIGN16(g_work.entry.dataSize);
                    info->size = size + (((size + 0x3FF) & 0xFFFFFC00) >> 6) + 0x90;
                }
                return 0;
            }
        }
    }
    Kprintf("%s: %s(): error 0x%08X\n", "bbox_api_raw.c", "get_file_info", ret);
    return ret < 0 ? ret : (s32)SCE_PSHEET_ERROR_INVALID_DATA;
}

/* Subroutine install - Address 0x000009EC */
s32 install(SceUID fd, char *path, u8 *key, u8 *key2 __attribute__((unused)))
{
    SceBBMacKey mac;
    ScePsheetParam params[1];
    ScePsheetPgdHeader header;
    s32 len;
    u32 maxLen;
    char *name;
    u32 bufSize;
    SceUID outFd;
    s32 ret;
    u32 i;
    u32 numFiles;
    u32 type;
    u8 *consoleKey;
    u32 dataSize;
    u32 off;
    u32 pos;
    u32 readSize;
    u32 writeSize;
    u32 chunk;
    u32 macSize;
    u32 size;
    u32 seed;
    u32 blockSize = 0x400;

    len = strlen(path);
    maxLen = 255 - len;
    bufSize = g_ctrl.bufSize;
    sceKernelMemset(&g_work, 0, sizeof(g_work));
    set_progress(0, 1);
    ret = get_core_header(fd, key);
    outFd = 0;
    name = path + len;
    if (ret < 0)
        goto error;
    sceKernelMemset(params, 0, sizeof(params));
    params[0].id = PSHEET_PARAM_NUM_FILES;
    get_params(fd, key, params, 1);
    numFiles = params[0].value;
    for (i = 0; i < numFiles; i++) {
        sceKernelMemset(name, 0, maxLen);
        ret = get_archive_header(fd, key, i, name, maxLen);
        if (ret < 0)
            goto error;
        if (i == 0)
            set_progress(0, g_work.header.entriesSize - g_work.entry.dataOffset + 0x10);
        ret = sceIoLseek32(fd, g_work.dataOffset + g_work.header.entriesOffset + g_work.entry.dataOffset,
                           SCE_SEEK_SET);
        if (ret < 0)
            goto error;
        type = 1;
        consoleKey = g_ctrl.macKey[0];
        if (strcmp(name, "EBOOT.PBP") == 0) {
            Kprintf("%s is system file.\n", name);
            __builtin_memcpy(name, "_TEMP.PBP", sizeof("_TEMP.PBP"));
            type = 0;
        } else if (strcmp(name + strlen(name) - 4, ".PRX") == 0) {
            Kprintf("%s is program.\n", name);
            type = 2;
            consoleKey = g_ctrl.macKey[1];
        } else {
            Kprintf("%s is normal file.\n", name);
        }
        ret = recursive_mkdir(path, len);
        if (ret < 0)
            goto error;
        outFd = sceIoOpen(path, SCE_O_RDWR | SCE_O_CREAT | SCE_O_TRUNC, 0777);
        ret = outFd;
        if (outFd < 0)
            goto error;
        if (type != 0) {
            /* Reserve the room of the header, written at the end. */
            sceKernelMemset(&header, 0, sizeof(header));
            sceIoWrite(outFd, &header, sizeof(header));
            init_pgd_header(&header);
            header.dataSize = g_work.entry.dataSize;
            header.blockSize = 0x400;
            header.unk40 = 0;
            create_mac(path, strlen(path), key, header.pathMac);
            ret = sceDrmBBCipherInit(&g_work.encKey, 2, 1, header.dataKey, key, 0);
            if (ret < 0)
                goto error;
        }
        dataSize = g_work.entry.dataSize;
        for (off = 0; off < dataSize; off += bufSize) {
            writeSize = dataSize - off;
            readSize = UPALIGN16(writeSize);
            if (type != 0)
                writeSize = readSize;
            if (readSize > bufSize) {
                readSize = bufSize;
                writeSize = bufSize;
            }
            ret = sceIoRead(fd, g_ctrl.buf, readSize);
            if (ret < (s32)readSize)
                goto error;
            for (pos = 0; pos < readSize; pos += 0x400) {
                seed = (g_work.entry.dataOffset + off + pos) >> 4;
                sceKernelMemcpy(g_work.buf, g_ctrl.buf + pos, 0x400);
                ret = drmbb_decrypt(g_work.buf, 0x400, seed, key, g_work.header.dataKey);
                if (ret < 0)
                    goto error;
                if (type == 2 && off + pos == 0 && readSize >= 0x400) {
                    ret = sceUtilsPrepareGetLoadModuleRLength(g_work.buf, 0x400, (const char *)key);
                    if (ret < 0) {
                        if (sceKernelIsToolMode() != 0) {
                            Kprintf("Smode\n");
                            ret = sceUtilsPrepareGetLoadModuleSLength(g_work.buf, 0x400, (const char *)key);
                        }
                        if (ret < 0) {
                            Kprintf("low level error = %d\n", ret);
                            ret = SCE_PSHEET_ERROR_CRYPTO;
                            goto error;
                        }
                    }
                }
                if (type != 0) {
                    ret = sceDrmBBCipherUpdate(&g_work.encKey, g_work.buf, 0x400);
                    if (ret < 0)
                        goto error;
                }
                sceKernelMemcpy(g_ctrl.buf + pos, g_work.buf, 0x400);
            }
            ret = sceIoWrite(outFd, g_ctrl.buf, writeSize);
            if (ret < (s32)writeSize)
                goto error;
            add_progress(readSize);
            ret = get_state();
            if (ret == 1)
                ret = SCE_PSHEET_ERROR_ABORTED;
            if (ret < 0)
                goto error;
        }
        if (type != 0) {
            ret = sceDrmBBCipherFinal(&g_work.encKey);
            if (ret < 0)
                goto error;
            ret = sceDrmBBMacInit(&mac, 2);
            if (ret < 0)
                goto error;
            chunk = (bufSize < 0x10000) ? bufSize : 0x10000;
            /* MAC every block of the written data, appending the MAC table to the file. */
            dataSize = g_work.entry.dataSize;
            for (off = 0; off < dataSize; off += chunk) {
                readSize = UPALIGN16(dataSize - off);
                if (readSize > chunk)
                    readSize = chunk;
                macSize = (readSize + blockSize - 1) / blockSize * 16;
                ret = sceIoLseek32(outFd, off + sizeof(header), SCE_SEEK_SET);
                if (ret < 0)
                    goto error;
                ret = sceIoRead(outFd, g_ctrl.buf, readSize);
                if (ret < (s32)readSize)
                    goto error;
                for (pos = 0; pos < readSize; pos += 0x400) {
                    size = readSize - pos;
                    if (size > blockSize)
                        size = blockSize;
                    ret = create_mac(g_ctrl.buf + pos, size, key, &g_work.buf[pos / blockSize * 16]);
                    if (ret < 0)
                        goto error;
                }
                ret = sceDrmBBMacUpdate(&mac, g_work.buf, macSize);
                if (ret < 0)
                    return ret;
                ret = sceIoLseek32(outFd, 0, SCE_SEEK_END);
                if (ret < 0)
                    goto error;
                ret = sceIoWrite(outFd, g_work.buf, macSize);
                if (ret < (s32)macSize)
                    goto error;
            }
            ret = sceDrmBBMacFinal(&mac, header.tableMac, key);
            if (ret < 0)
                return ret;
            ret = data_encrypt(header.dataKey, 0x30, key, header.headerKey);
            if (ret < 0)
                goto error;
            ret = create_mac(&header, 0x70, key, header.headerMac);
            if (ret < 0)
                goto error;
            ret = create_mac(&header, 0x80, consoleKey, header.consoleMac);
            if (ret < 0)
                goto error;
            ret = sceIoLseek32(outFd, 0, SCE_SEEK_SET);
            if (ret < 0)
                goto error;
            ret = sceIoWrite(outFd, &header, sizeof(header));
            if (ret < (s32)sizeof(header))
                goto error;
        }
        ret = sceIoClose(outFd);
        outFd = 0;
        if (ret < 0)
            goto error;
    }
    sceKernelMemset(&mac, 0, sizeof(mac));
    add_progress(0x10);
    return 0;

error:
    sceKernelMemset(&mac, 0, sizeof(mac));
    if (outFd > 0) {
        sceIoClose(outFd);
        sceIoRemove(path);
    }
    Kprintf("%s: %s(): error 0x%08X\n", "bbox_api_raw.c", "install", ret);
    return ret < 0 ? ret : (s32)SCE_PSHEET_ERROR_INVALID_DATA;
}

/* Subroutine get_progress - Address 0x0000122C */
s32 get_progress(SceDrmInstallProgress *progress)
{
    s32 ret;

    ret = sceKernelWaitSema(g_ctrl.semaId, 1, NULL);
    if (ret >= 0) {
        progress->done = g_ctrl.done;
        progress->total = g_ctrl.total;
        ret = sceKernelSignalSema(g_ctrl.semaId, 1);
        if (ret >= 0)
            return 0;
    }
    return ret;
}

/* Subroutine add_progress - Address 0x000012A0 */
s32 add_progress(u32 size)
{
    s32 ret;

    ret = sceKernelWaitSema(g_ctrl.semaId, 1, NULL);
    if (ret >= 0) {
        g_ctrl.done += size;
        ret = sceKernelSignalSema(g_ctrl.semaId, 1);
        if (ret >= 0)
            return 0;
    }
    return ret;
}

/* Subroutine set_progress - Address 0x00001310 */
s32 set_progress(u32 done, u32 total)
{
    s32 ret;

    ret = sceKernelWaitSema(g_ctrl.semaId, 1, NULL);
    if (ret >= 0) {
        g_ctrl.done = done;
        g_ctrl.total = total;
        ret = sceKernelSignalSema(g_ctrl.semaId, 1);
        if (ret >= 0)
            return 0;
    }
    return ret;
}

/* Subroutine get_state - Address 0x00001388 */
s32 get_state(void)
{
    s32 ret;
    s32 state;

    ret = sceKernelWaitSema(g_ctrl.semaId, 1, NULL);
    if (ret >= 0) {
        state = g_ctrl.abort;
        ret = sceKernelSignalSema(g_ctrl.semaId, 1);
        if (ret >= 0)
            return state;
    }
    Kprintf("%s: %s(): error 0x%08X\n", "bbox_api_raw.c", "get_state", ret);
    return ret;
}

/* Subroutine set_state - Address 0x00001410 */
s32 set_state(s32 state)
{
    s32 ret;
    s32 oldState;

    ret = sceKernelWaitSema(g_ctrl.semaId, 1, NULL);
    if (ret >= 0) {
        oldState = g_ctrl.abort;
        g_ctrl.abort = state;
        ret = sceKernelSignalSema(g_ctrl.semaId, 1);
        if (ret >= 0)
            return oldState;
    }
    Kprintf("%s: %s(): error 0x%08X\n", "bbox_api_raw.c", "set_state", ret);
    return ret;
}
