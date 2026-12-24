/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Access to the package file and to the installed files. */

#include <iofilemgr_kernel.h>
#include <sysmem_kdebug.h>
#include <sysmem_sysclib.h>
#include <usersystemlib_kernel.h>

#include "psheet_int.h"

/* 0x2988 */
static const u8 g_pgdMagic[4] = { '\0', 'P', 'G', 'D' };

/* Subroutine open_and_mac_check - Address 0x000014A8 */
s32 open_and_mac_check(const char *path)
{
    SceUID fd;
    s32 ret;

    if (strncmp(path, "ms0:/", 5) != 0)
        return SCE_PSHEET_ERROR_INVALID_ARGUMENT;

    fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    ret = fd;
    if (fd >= 0) {
        ret = sceIoLseek32(fd, 0, SCE_SEEK_END);
        if (ret >= 56) {
            ret = drmbb_mac_check(fd, 0, ret - 16, g_ctrl.macKey[0], NULL);
            if (ret >= 0) {
                ret = sceIoLseek32(fd, 0, SCE_SEEK_SET);
                if (ret >= 0)
                    return fd;
            }
        }
    }

    if (fd >= 0)
        sceIoClose(fd);

    if (ret >= 0 || ret == (s32)SCE_PSHEET_ERROR_INVALID_MAC)
        ret = SCE_PSHEET_ERROR_INVALID_DATA;

    Kprintf("%s: %s(): error 0x%08X\n", "bbox_access.c", "open_and_mac_check", ret);
    return ret;
}

/* Subroutine get_core_header - Address 0x000015D8 */
s32 get_core_header(SceUID fd, u8 *key)
{
    u32 offset;
    u32 end;
    u32 mask;
    s32 ret;

    ret = sceIoLseek32(fd, 0, SCE_SEEK_SET);
    if (ret < 0)
        goto error;

    ret = sceIoRead(fd, g_work.buf, 0x28);
    if (ret < 0x28)
        goto error;

    offset = *(u32 *)(g_work.buf + 0x20);
    end = *(u32 *)(g_work.buf + 0x24);
    if (end < offset + sizeof(ScePsheetPkgHeader)) {
        ret = SCE_PSHEET_ERROR_INVALID_DATA;
        goto error;
    }
    g_work.dataSize = end - offset;
    g_work.dataOffset = offset;

    ret = drmbb_mac_check(fd, offset, 0x50, key, NULL);
    if (ret < 0) {
        ret = SCE_PSHEET_ERROR_HEADER_MAC;
        goto error;
    }

    ret = sceIoLseek32(fd, offset, SCE_SEEK_SET);
    if (ret < (s32)offset)
        goto error;

    ret = sceIoRead(fd, &g_work.header, sizeof(ScePsheetPkgHeader));
    if (ret < (s32)sizeof(ScePsheetPkgHeader))
        goto error;

    ret = drmbb_decrypt(g_work.header.paramsKey, 0x40, 0, g_ctrl.macKey[0], g_work.header.headerKey);
    if (ret < 0)
        goto error;

    if (g_work.header.version != 1) {
        ret = SCE_PSHEET_ERROR_UNSUPPORTED;
        goto error;
    }
    if (g_work.header.contentType != 1) {
        ret = SCE_PSHEET_ERROR_UNSUPPORTED;
        goto error;
    }

    if (g_work.header.targetArch != 0) {
        ret = sceKernelIsToolMode();
        if (ret < 0)
            goto error;

        mask = (ret == 0) ? 1 : 2;
        ret = g_work.header.targetArch & mask;
        if (ret == 0) {
            Kprintf("target arch: 0x%08x\n", g_work.header.targetArch);
            ret = SCE_PSHEET_ERROR_UNSUPPORTED;
            goto error;
        }
        if (g_work.header.targetArch == 2)
            Kprintf("Package for PSP Development TOOL\n");
    }
    return 0;

error:
    Kprintf("%s: %s(): error 0x%08X\n", "bbox_access.c", "get_core_header", ret);
    return ret < 0 ? ret : (s32)SCE_PSHEET_ERROR_INVALID_DATA;
}

/* Subroutine get_archive_header - Address 0x000017C0 */
s32 get_archive_header(SceUID fd, u8 *key, u32 index, char *name, u32 maxLen)
{
    u32 offset;
    u32 size;
    s32 ret;

    offset = g_work.dataOffset + g_work.header.entriesOffset + index * sizeof(ScePsheetEntry);
    ret = sceIoLseek32(fd, offset, SCE_SEEK_SET);
    if (ret < (s32)offset)
        goto error;

    ret = sceIoRead(fd, &g_work.entry, sizeof(ScePsheetEntry));
    if (ret < (s32)sizeof(ScePsheetEntry))
        goto error;

    ret = drmbb_decrypt(&g_work.entry, sizeof(ScePsheetEntry), index, key, g_work.header.dataKey);
    if (ret < 0)
        goto error;

    sceIoLseek32(fd, g_work.dataOffset + g_work.header.entriesOffset + g_work.entry.nameOffset, SCE_SEEK_SET);
    if ((u32)(g_work.entry.nameLen + 1) < maxLen)
        maxLen = g_work.entry.nameLen + 1;
    size = (maxLen + 15) & ~15;
    if (size > 0x400)
        maxLen = 0x400;

    ret = sceIoRead(fd, g_work.buf, size);
    if (ret < (s32)size)
        goto error;

    ret = drmbb_decrypt(g_work.buf, size, g_work.entry.nameOffset >> 4, key, g_work.header.dataKey);
    if (ret < 0)
        goto error;

    strncpy(name, (char *)g_work.buf, maxLen);
    name[maxLen - 1] = '\0';
    return 0;

error:
    Kprintf("%s: %s(): error 0x%08X\n", "bbox_access.c", "get_archive_header", ret);
    return ret < 0 ? ret : (s32)SCE_PSHEET_ERROR_INVALID_DATA;
}

/* Subroutine get_params - Address 0x00001998 */
s32 get_params(SceUID fd, u8 *key, ScePsheetParam *params, u32 count)
{
    ScePsheetParam *table;
    u32 found;
    u32 numParams;
    u32 size;
    u32 i;
    u32 j;
    u32 idx;
    s32 ret;

    found = 0;
    sceIoLseek32(fd, g_work.dataOffset + g_work.header.paramsOffset, SCE_SEEK_SET);
    numParams = g_work.header.numParams;

    for (i = 0; i < numParams; i++) {
        idx = i & 0x7F;
        if (idx == 0) {
            size = (numParams - i) * sizeof(ScePsheetParam);
            if (size > 0x400)
                size = 0x400;
            else
                size = (size + 15) & ~15;

            ret = sceIoRead(fd, g_work.buf, size);
            if (ret < (s32)size) {
                Kprintf("%s: %s(): error 0x%08X\n", "bbox_access.c", "get_params", ret);
                return ret < 0 ? ret : (s32)SCE_PSHEET_ERROR_INVALID_DATA;
            }
            drmbb_decrypt(g_work.buf, size, i >> 1, key, g_work.header.paramsKey);
        }

        table = (ScePsheetParam *)g_work.buf;
        for (j = 0; j < count; j++) {
            if (params[j].id == table[idx].id) {
                found++;
                params[j].value = table[idx].value;
                break;
            }
        }
        if (found == count)
            break;
    }
    return found;
}

/* Subroutine get_string - Address 0x00001B3C */
s32 get_string(SceUID fd, u8 *key, u32 ref, char *out, s32 maxLen)
{
    char *dst;
    u8 *src;
    u32 skip;
    u32 pos;
    u32 offset;
    u32 total;
    u32 chunk;
    u32 size;
    u32 i;
    s32 ret;

    skip = ref & 0xF;
    pos = (ref & 0xFFFF) - skip;
    offset = g_work.dataOffset + g_work.header.paramsOffset + pos;
    if (ref == 0) {
        *out = '\0';
        return 0;
    }

    ret = sceIoLseek32(fd, offset, SCE_SEEK_SET);
    if (ret < (s32)offset)
        goto error;

    dst = out;
    total = skip + (ref >> 16);
    for (i = 0; i < total; i += 0x400) {
        chunk = total - i;
        size = (chunk + 15) & ~15;
        if (chunk > 0x400) {
            chunk = 0x400;
            size = 0x400;
        }

        ret = sceIoRead(fd, g_work.buf, size);
        if (ret < (s32)size)
            goto error;

        drmbb_decrypt(g_work.buf, size, pos >> 4, key, g_work.header.paramsKey);
        pos += size;
        for (src = g_work.buf + skip; src < g_work.buf + chunk; src++) {
            if (dst == out + maxLen)
                break;
            *dst++ = *src;
        }
        skip = 0;
    }
    return 0;

error:
    Kprintf("%s: %s(): error 0x%08X\n", "bbox_access.c", "get_string", ret);
    return ret < 0 ? ret : (s32)SCE_PSHEET_ERROR_INVALID_DATA;
}

/* Subroutine rename_in_dir - Address 0x00001CEC */
s32 rename_in_dir(char *path, const char *name)
{
    char newPath[256];
    u32 i;
    s32 slash;
    s32 len;
    s32 ret;

    slash = 0;
    if (strncmp(path, "ms0:/", 5) != 0)
        return SCE_PSHEET_ERROR_INVALID_ARGUMENT;

    for (i = 0; path[i] != '\0'; i++) {
        if (i >= 255)
            return SCE_PSHEET_ERROR_INVALID_ARGUMENT;
        if (path[i] == '/')
            slash = i;
    }
    if (slash == 0)
        return SCE_PSHEET_ERROR_INVALID_ARGUMENT;

    len = slash + 1;
    strncpy(newPath, path, len);
    strncpy(newPath + len, name, 255 - len);
    newPath[255] = '\0';
    sceIoRemove(newPath);
    ret = sceIoRename(path, newPath);
    if (ret < 0) {
        Kprintf("%s: %s(): error 0x%08X\n", "bbox_access.c", "rename_in_dir", ret);
        return ret;
    }
    strcpy(path, newPath);
    return len;
}

/* Subroutine recursive_mkdir - Address 0x00001E14 */
s32 recursive_mkdir(char *path, s32 start)
{
    char *p;
    s32 ret;

    for (p = path + start; *p != '\0'; p = path + start) {
        start++;
        if (*p == '/') {
            *p = '\0';
            ret = sceIoMkdir(path, 0777);
            if (ret == (s32)SCE_ERROR_ERRNO_FILE_ALREADY_EXISTS)
                ret = 0;
            *p = '/';
            if (ret < 0) {
                Kprintf("%s: %s(): error 0x%08X\n", "bbox_access.c", "recursive_mkdir", ret);
                return ret;
            }
        }
    }
    return 0;
}

/* Subroutine init_pgd_header - Address 0x00001EF0 */
s32 init_pgd_header(ScePsheetPgdHeader *header)
{
    sceKernelMemset(header, 0, sizeof(ScePsheetPgdHeader));
    sceKernelMemcpy(header->magic, g_pgdMagic, sizeof(g_pgdMagic));
    header->dataOffset = sizeof(ScePsheetPgdHeader);
    header->keyIndex = 1;
    header->blockSize = 0x400;
    return 0;
}
