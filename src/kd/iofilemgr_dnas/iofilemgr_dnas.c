/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * DNAS file I/O hook: transparently decrypts and verifies PGD ("\0PGD") files opened through sceIoOpen
 * with SCE_FGAMEDATA.
 */

#include <common_imp.h>
#include <iofilemgr_kernel.h>
#include <modulemgr_init.h>
#include <sysmem_sysclib.h>
#include <threadman_kernel.h>
#include <usersystemlib_kernel.h>

#include "iofilemgr_dnas_int.h"

SCE_MODULE_INFO("sceIoFilemgrDNAS", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_CANT_STOP | SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 9);
SCE_SDK_VERSION(0x06060002); /* not SDK_VERSION: this module was built with 6.60.0002 */

static s32 dnasUnlock(void);
static s32 dnasHookAdd(SceIoHookType **hook);
static s32 dnasHookUnk4(void);
static int dnasHookPreobe(SceIoHook *hook, char *file, int flags, SceMode mode);
static s32 dnasLock(void);
static int dnasOpen(SceIoHook *hook, char *file, int flags, SceMode mode);
static int dnasClose(SceIoHook *hook);
static SceOff dnasLseek(SceIoHook *hook, SceOff ofs, int whence);
static int dnasRead(SceIoHook *hook, void *data, SceSize size);
static int dnasIoctl(SceIoHook *hook, unsigned int cmd, void *indata, int inlen, void *outdata, int outlen);
static s32 dnasSetKey(SceIoHook *hook, u8 *key);
static s32 dnasSetBaseOffset(SceIoHook *hook, u32 offset);
static s32 dnasSetNoVerify(SceIoHook *hook, u32 noVerify);
static s32 dnasReadRaw(SceIoHook *hook, void *data, u32 offset, int size);
static s32 dnasCheckKey(SceIoHook *hook);
static s32 dnasGetDataSize(SceIoHook *hook);
static s32 dnasDecrypt(void *buf, SceSize size, u32 seed, u8 *versionKey, u8 *headerKey, s32 cipherType);
static s32 dnasVerifyMacSeed(void *buf, SceSize size, u8 *versionKey, u8 *mac, s32 macType, u32 seed);
static s32 dnasVerifyMac(void *buf, SceSize size, u8 *versionKey, u8 *mac, s32 macType);

/* 0x1894 */
static const SceIoHookFuncs g_dnasHookFuncs = {
    .Add = (void *)dnasHookAdd,
    .unused4 = (int)dnasHookUnk4,
    .Preobe = dnasHookPreobe,
    .Open = dnasOpen,
    .Close = dnasClose,
    .Read = dnasRead,
    .Write = NULL,
    .Lseek = dnasLseek,
    .Ioctl = dnasIoctl
};

/* 0x18D4 */
static const SceIoHookType g_dnasHook = {
    "gamedata", 0, 0, "filemgr_dnas", (SceIoHookFuncs *)&g_dnasHookFuncs
};

/* 0x18FC: fixed key, 16 bytes used for key index 2, 32 for key index 3 */
static const u8 g_dnasFixedKey[32] = {
    0x2A, 0x05, 0x54, 0x40, 0x62, 0xD9, 0x1F, 0xE3, 0xF2, 0xD0, 0x2B, 0xC6, 0x21, 0xFF, 0x20, 0x0E,
    0xB1, 0x44, 0x28, 0xDF, 0x0A, 0xCD, 0x14, 0x5B, 0xC8, 0x19, 0x36, 0x90, 0xD1, 0x42, 0x99, 0x2F
};

/* 0x195C */
static const u8 g_pgdMagic[4] = { 0x00, 'P', 'G', 'D' };

/* 0x1980 */
DnasState g_dnas = {
    .fixedKey1 = {
        0xED, 0xE2, 0x5D, 0x2D, 0xBB, 0xF8, 0x12, 0xE5, 0x3C, 0x5C, 0x59, 0x32, 0xFA, 0xE3, 0xE2, 0x43
    },
    .fixedKey2 = {
        0x27, 0x74, 0xFB, 0xEB, 0xA4, 0xA0, 0x01, 0xD7, 0x02, 0x56, 0x9E, 0x33, 0x8C, 0x19, 0x57, 0x83
    }
};

/* 0x1CB0 */
s32 g_dnasRebooting;

/* 0x1CC0 */
DnasWork g_dnasWork __attribute__((aligned(64)));

/* Subroutine module_reboot_phase - Address 0x00000000 */
s32 module_reboot_phase(s32 phase)
{
    s32 ret = 0;

    if (g_dnas.sema > 0) {
        switch (phase) {
        case 1:
            ret = dnasUnlock();
            break;
        case 2:
            ret = sceKernelWaitSema(g_dnas.sema, 1, NULL);
            break;
        case 3:
            g_dnasRebooting = 1;
            break;
        }
    }
    return ret;
}

/* Subroutine dnasUnlock - Address 0x0000008C */
static s32 dnasUnlock(void)
{
    return sceKernelSignalSema(g_dnas.sema, 1);
}

/* Subroutine module_start - Address 0x000000B0 */
s32 module_start(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    g_dnasRebooting = 0;
    g_dnas.sema = sceKernelCreateSema("SceIoFilemgrDNAS1", 0, 1, 1, NULL);
    if (g_dnas.sema >= 0) {
        sceIoAddHook((SceIoHookType *)&g_dnasHook);
        return 0;
    }
    sceKernelMemset(&g_dnas, 0, sizeof(g_dnas));
    sceKernelMemset(&g_dnasWork, 0, sizeof(g_dnasWork));
    return 1;
}

/* Subroutine module_stop - Address 0x00000140 */
s32 module_stop(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    if (g_dnas.sema > 0)
        sceKernelDeleteSema(g_dnas.sema);
    sceKernelMemset(&g_dnas, 0, sizeof(g_dnas));
    sceKernelMemset(&g_dnasWork, 0, sizeof(g_dnasWork));
    return 0;
}

/* Subroutine dnasHookAdd - Address 0x000001A0 */
static s32 dnasHookAdd(SceIoHookType **hook __attribute__((unused)))
{
    return 0;
}

/* Subroutine dnasHookUnk4 - Address 0x000001A8 */
static s32 dnasHookUnk4(void)
{
    return 0;
}

/* Subroutine dnasHookPreobe - Address 0x000001B0 */
static int dnasHookPreobe(SceIoHook *hook __attribute__((unused)), char *file __attribute__((unused)), int flags,
                          SceMode mode __attribute__((unused)))
{
    return (flags & SCE_FGAMEDATA) != 0;
}

/* Subroutine dnasLock - Address 0x000001B8 */
static s32 dnasLock(void)
{
    if (g_dnasRebooting)
        return SCE_ERROR_SEMAPHORE;
    return sceKernelWaitSema(g_dnas.sema, 1, NULL);
}

/* Subroutine dnasOpen - Address 0x000001F4 */
static int dnasOpen(SceIoHook *hook, char *file, int flags, SceMode mode)
{
    s32 slot = -1;
    u32 openFlags = DNAS_OPEN_FIXED_KEY1;
    s32 fd;
    s32 ret;
    u32 i;

    if (flags & SCE_O_WRONLY)
        return SCE_DNAS_PGD_ERROR_INVALID_ARGUMENT;
    if (flags & SCE_O_ENCRYPTED)
        openFlags = DNAS_OPEN_FIXED_KEY2;

    ret = dnasLock();
    if (ret < 0)
        return ret;

    if (g_dnas.openCount >= DNAS_MAX_FILES) {
        ret = SCE_DNAS_PGD_ERROR_TOO_MANY_FILES;
        goto unlock;
    }
    ret = hook->funcs->df_open(hook->iob, file, flags, mode);
    if (ret < 0)
        goto unlock;
    fd = ret;
    g_dnas.openCount++;

    if (hook->funcs->df_ioctl(hook->iob, 0x208002, NULL, 0, NULL, 0) < 0
     && hook->funcs->df_ioctl(hook->iob, 0x208011, NULL, 0, NULL, 0) < 0
     && hook->funcs->df_ioctl(hook->iob, 0x20800C, NULL, 0, NULL, 0) < 0) {
        ret = SCE_ERROR_KERNEL_PROHIBIT_LOADMODULE_DEVICE;
        goto close;
    }

    for (i = 0; i < DNAS_MAX_FILES; i++) {
        if (g_dnas.files[i].openFlags == 0) {
            sceKernelMemset(&g_dnas.files[i], 0, sizeof(DnasFile));
            slot = i;
            g_dnas.files[i].openFlags = openFlags;
            break;
        }
    }
    if (slot < 0) {
        ret = SCE_DNAS_PGD_ERROR_TOO_MANY_FILES;
        goto close;
    }

    ((DnasHook *)hook)->file = &g_dnas.files[slot];
    g_dnas.files[slot].flags = 0;
    ret = dnasUnlock();
    if (ret < 0)
        return ret;
    return fd;

close:
    if (fd >= 0) {
        hook->funcs->df_close(hook->iob);
        g_dnas.openCount--;
        if (slot >= 0)
            sceKernelMemset(&g_dnas.files[slot], 0, sizeof(DnasFile));
    }

unlock:
    dnasUnlock();
    return ret < 0 ? ret : (s32)SCE_DNAS_PGD_ERROR_INVALID_HEADER;
}

/* Subroutine dnasClose - Address 0x00000468 */
static int dnasClose(SceIoHook *hook)
{
    DnasFile *file = ((DnasHook *)hook)->file;
    s32 ret;

    hook->funcs->df_close(hook->iob);
    ret = dnasLock();
    if (ret >= 0) {
        sceKernelMemset(file, 0, sizeof(DnasFile));
        if (g_dnas.openCount != 0)
            g_dnas.openCount--;
        dnasUnlock();
    }
    return ret;
}

/* Subroutine dnasLseek - Address 0x000004EC */
static SceOff dnasLseek(SceIoHook *hook, SceOff ofs, int whence)
{
    DnasFile *file = ((DnasHook *)hook)->file;
    SceOff pos;
    s32 ret;

    if (!(file->flags & DNAS_FILE_KEY_SET))
        return (s32)SCE_DNAS_PGD_ERROR_NOT_OPEN;

    ret = dnasLock();
    if (ret < 0)
        return ret;

    switch (whence) {
    case SCE_SEEK_SET:
        pos = ofs;
        break;
    case SCE_SEEK_CUR:
        pos = ofs + file->pos;
        break;
    case SCE_SEEK_END:
        pos = ofs + file->dataSize;
        break;
    default:
        pos = (s32)SCE_DNAS_PGD_ERROR_INVALID_ARGUMENT;
        goto unlock;
    }

    if (pos > 0xFFFFFFFFLL)
        pos = 0xFFFFFFFF;
    if ((u32)pos > file->dataSize)
        pos = file->dataSize;
    file->pos = pos;

unlock:
    ret = dnasUnlock();
    if (pos >= 0 && ret < 0)
        pos = ret;
    return pos;
}

/* Subroutine dnasRead - Address 0x00000618 */
static int dnasRead(SceIoHook *hook, void *data, SceSize size)
{
    DnasFile *file = ((DnasHook *)hook)->file;
    u8 *dst = data;
    u8 *readBuf;
    s32 total = 0;
    s32 ret;
    u32 dataSize;
    u32 filePos;
    u32 pos;
    u32 end;
    u32 verify;
    u32 blockSize;
    s32 macType;
    s32 cipherType;

    ret = dnasLock();
    if (ret < 0)
        return ret;

    if (!(file->flags & DNAS_FILE_KEY_SET)) {
        ret = SCE_DNAS_PGD_ERROR_NOT_OPEN;
        goto error;
    }

    if (size == 0 || file->pos >= (dataSize = file->dataSize))
        return dnasUnlock();

    macType = 2;
    cipherType = 2;
    if (file->flags & DNAS_OPEN_DRM_TYPE1) {
        macType = (file->flags & DNAS_OPEN_KEY_INDEX_HIGH) ? 3 : 1;
        cipherType = 1;
    }

    filePos = file->pos;
    end = filePos + size;
    if (dataSize < end)
        end = dataSize;
    verify = !file->noVerify;
    blockSize = file->blockSize;

    ret = dnasUnlock();
    if (ret < 0)
        return ret;

    pos = filePos;
    while (pos < end) {
        u32 blockOff;
        u32 blockPos;
        u32 chunk;
        u32 readLen;
        u32 decOff;
        u32 n;
        SceOff off;

        ret = dnasLock();
        if (ret < 0)
            return ret;

        if (!(file->flags & DNAS_FILE_KEY_SET)) {
            ret = SCE_DNAS_PGD_ERROR_NO_KEY;
            goto error;
        }

        blockOff = pos & (blockSize - 1);
        blockPos = pos - blockOff;
        chunk = end - blockPos;

        if (blockOff != 0 || chunk < blockSize) {
            /* Go through the bounce buffer. */
            readBuf = g_dnasWork.buf;
            readLen = blockSize;
            if (dataSize < blockPos + blockSize)
                readLen = (dataSize - blockPos + 15) & ~0xF;
            if (!(end < blockPos + blockSize))
                chunk = blockSize;
        } else {
            chunk &= ~(blockSize - 1);
            readLen = chunk;
            readBuf = dst;
        }

        off = hook->funcs->df_lseek(hook->iob, file->dataStart + blockPos, SCE_SEEK_SET);
        if (off < 0) {
            ret = off;
            goto error;
        }
        ret = hook->funcs->df_read(hook->iob, readBuf, readLen);
        if (ret < (s32)readLen)
            goto error;

        if (verify) {
            u32 i;
            u32 bufOff;

            off = hook->funcs->df_lseek(hook->iob, file->tableStart + blockPos / blockSize * 16, SCE_SEEK_SET);
            if (off < 0) {
                ret = off;
                goto error;
            }

            for (i = 0, bufOff = 0; bufOff < readLen; bufOff += blockSize, i++) {
                u32 len = readLen - bufOff;

                if (blockSize < len)
                    len = blockSize;

                if ((i & 0x1F) == 0) {
                    u32 count = readLen / blockSize - i;

                    if (count == 0)
                        count = 1;
                    else if (count > 32)
                        count = 32;
                    sceKernelMemset(g_dnasWork.table, 0, sizeof(g_dnasWork.table));
                    ret = hook->funcs->df_read(hook->iob, g_dnasWork.table, count * 16);
                    if (ret < (s32)(count * 16))
                        goto error;
                }

                if (file->keyIndex < 3)
                    ret = dnasVerifyMac(readBuf + bufOff, len, file->versionKey, &g_dnasWork.table[(i & 0x1F) * 16],
                                        macType);
                else
                    ret = dnasVerifyMacSeed(readBuf + bufOff, len, file->versionKey,
                                            &g_dnasWork.table[(i & 0x1F) * 16], macType, blockPos);
                if (ret < 0)
                    goto error;
            }
        }

        decOff = blockOff & ~0xF;
        ret = dnasDecrypt(readBuf + decOff, readLen - decOff, (blockPos + blockOff) >> 4, file->versionKey,
                          file->dataKey, cipherType);
        if (ret < 0)
            goto error;

        n = chunk - blockOff;
        if (readBuf != dst)
            sceKernelMemcpy(dst, readBuf + blockOff, n);

        filePos += n;
        file->pos = filePos;
        dst += n;
        pos = blockPos + chunk;
        dnasUnlock();
        total += n;
    }
    return total;

error:
    sceKernelMemset(g_dnasWork.buf, 0, sizeof(g_dnasWork.buf));
    dnasUnlock();
    return ret < 0 ? ret : (s32)SCE_DNAS_PGD_ERROR_INVALID_BLOCK;
}

/* Subroutine dnasIoctl - Address 0x00000AA8 */
static int dnasIoctl(SceIoHook *hook, unsigned int cmd, void *indata, int inlen, void *outdata, int outlen)
{
    u32 *args;
    u32 len;

    switch (cmd) {
    case DNAS_IOCTL_SET_KEY:
        if (indata == NULL || (u32)inlen < 16)
            return SCE_DNAS_PGD_ERROR_INVALID_ARGUMENT;
        return dnasSetKey(hook, indata);
    case DNAS_IOCTL_SET_BASE_OFFSET:
        if (indata == NULL || (u32)inlen < 4)
            return SCE_DNAS_PGD_ERROR_INVALID_ARGUMENT;
        return dnasSetBaseOffset(hook, *(u32 *)indata);
    case DNAS_IOCTL_SET_NO_VERIFY:
        if (sceKernelApplicationType() != SCE_INIT_APPLICATION_POPS)
            return SCE_DNAS_PGD_ERROR_INVALID_ARGUMENT;
        return dnasSetNoVerify(hook, 1);
    case DNAS_IOCTL_CLEAR_NO_VERIFY:
        return dnasSetNoVerify(hook, 0);
    case DNAS_IOCTL_READ_RAW:
        /* indata: { offset, size } */
        args = indata;
        if (indata == NULL || (u32)inlen < 8 || outdata == NULL)
            return SCE_DNAS_PGD_ERROR_INVALID_ARGUMENT;
        len = args[1];
        if ((u32)outlen < len || !pspK1DynBufOk(outdata, len))
            return SCE_DNAS_PGD_ERROR_INVALID_ARGUMENT;
        return dnasReadRaw(hook, outdata, args[0], len);
    case DNAS_IOCTL_CHECK_KEY:
        return dnasCheckKey(hook);
    default:
        return hook->funcs->df_ioctl(hook->iob, cmd, indata, inlen, outdata, outlen);
    case DNAS_IOCTL_GET_DATA_SIZE:
        return dnasGetDataSize(hook);
    }
}

/* Subroutine dnasSetKey - Address 0x00000C34 */
static s32 dnasSetKey(SceIoHook *hook, u8 *key)
{
    DnasFile *file = ((DnasHook *)hook)->file;
    u32 flags = file->openFlags;
    DnasPgdHeader *header = (DnasPgdHeader *)g_dnasWork.buf;
    u8 tableMac[16];
    u8 *fixedKey;
    s32 macType;
    s32 cipherType;
    u32 keyIndex;
    u32 tableSize;
    u32 dataSizeAligned;
    u32 pos;
    SceOff off;
    s32 ret;

    if (key == NULL)
        return SCE_DNAS_PGD_ERROR_INVALID_ARGUMENT;

    ret = sceKernelWaitSema(g_dnas.sema, 1, NULL);
    if (ret < 0)
        return ret;

    file->flags = 0;
    off = hook->funcs->df_lseek(hook->iob, file->baseOffset, SCE_SEEK_SET);
    if (off != file->baseOffset) {
        ret = off;
        goto error;
    }

    ret = hook->funcs->df_read(hook->iob, g_dnasWork.buf, sizeof(DnasPgdHeader));
    if (ret < (s32)sizeof(DnasPgdHeader))
        goto error;

    if (memcmp(g_dnasWork.buf, g_pgdMagic, sizeof(g_pgdMagic)) != 0) {
        ret = SCE_DNAS_PGD_ERROR_INVALID_HEADER;
        goto error;
    }
    keyIndex = header->keyIndex;
    if (keyIndex >= 4) {
        ret = SCE_DNAS_PGD_ERROR_INVALID_DATA;
        goto error;
    }
    file->keyIndex = keyIndex;

    if (header->keyIndex == 1) {
        sceKernelMemcpy(file->versionKey, key, 16);
    } else {
        ret = sceDrmBBMacInit(&g_dnasWork.mkey, 1);
        if (ret < 0)
            goto error;
        ret = sceAmctrl_driver_9227EA79(&g_dnasWork.mkey, (void *)g_dnasFixedKey, keyIndex * 16 - 16);
        if (ret < 0)
            goto error;
        ret = sceDrmBBMacFinal(&g_dnasWork.mkey, file->versionKey, key);
        if (ret < 0)
            goto error;
    }

    if (header->drmType == 1) {
        flags |= DNAS_OPEN_DRM_TYPE1;
        macType = 1;
        cipherType = 1;
        if (header->keyIndex >= 2) {
            flags |= DNAS_OPEN_KEY_INDEX_HIGH;
            macType = 3;
        }
    } else {
        macType = 2;
        cipherType = 2;
        if (header->drmType != 0 || (flags & DNAS_OPEN_DRM_TYPE1)) {
            ret = SCE_DNAS_PGD_ERROR_INVALID_HEADER;
            goto error;
        }
    }

    fixedKey = NULL;
    if (flags & DNAS_OPEN_FIXED_KEY1)
        fixedKey = g_dnas.fixedKey1;
    if (flags & DNAS_OPEN_FIXED_KEY2)
        fixedKey = g_dnas.fixedKey2;
    if (fixedKey == NULL) {
        ret = SCE_DNAS_PGD_ERROR_INVALID_ARGUMENT;
        goto error;
    }

    ret = dnasVerifyMac(g_dnasWork.buf, 0x80, fixedKey, header->fixedMac, macType);
    if (ret < 0) {
        ret = SCE_DNAS_PGD_ERROR_INVALID_HEADER;
        goto error;
    }
    ret = dnasVerifyMac(g_dnasWork.buf, 0x70, file->versionKey, header->versionMac, macType);
    if (ret < 0) {
        ret = SCE_DNAS_PGD_ERROR_NOT_OPEN;
        goto error;
    }
    ret = dnasDecrypt(header->dataKey, 0x30, 0, file->versionKey, header->headerKey, cipherType);
    if (ret < 0)
        goto error;

    if (header->unk40 != 0) {
        ret = SCE_DNAS_PGD_ERROR_INVALID_DATA;
        goto error;
    }
    if (header->blockSize != 0x400) {
        ret = SCE_DNAS_PGD_ERROR_INVALID_HEADER;
        goto error;
    }

    file->flags = flags | DNAS_FILE_KEY_SET;
    sceKernelMemcpy(file, header->dataKey, 0x30);

    dataSizeAligned = (file->dataSize + 15) & ~0xF;
    tableSize = ((dataSizeAligned + file->blockSize - 1) & -file->blockSize) / (file->blockSize >> 4);
    file->dataStart = file->dataOffset + file->baseOffset;
    file->tableStart = dataSizeAligned + sizeof(DnasPgdHeader) + file->baseOffset;

    if (header->keyIndex >= 3 || tableSize < 0x80000) {
        sceKernelMemcpy(tableMac, header->tableMac, 16);
        ret = sceDrmBBMacInit(&g_dnasWork.mkey, macType);
        if (ret < 0)
            goto error;

        off = hook->funcs->df_lseek(hook->iob, file->tableStart, SCE_SEEK_SET);
        if (off < 0) {
            ret = off;
            goto error;
        }

        for (pos = 0; pos < tableSize; pos += sizeof(g_dnasWork.buf)) {
            u32 len = tableSize - pos;

            if (len > sizeof(g_dnasWork.buf))
                len = sizeof(g_dnasWork.buf);
            ret = hook->funcs->df_read(hook->iob, g_dnasWork.buf, len);
            if (ret < (s32)len)
                goto error;
            ret = sceAmctrl_driver_9227EA79(&g_dnasWork.mkey, g_dnasWork.buf, len);
            if (ret < 0)
                goto error;
        }

        ret = sceDrmBBMacFinal2(&g_dnasWork.mkey, tableMac, file->versionKey);
        if (ret < 0)
            goto error;
    }

    if (hook->funcs->df_ioctl(hook->iob, 0x208011, NULL, 0, NULL, 0) == 0 && sceKernelInitDiscImage() == NULL)
        file->noVerify = 1;

    return sceKernelSignalSema(g_dnas.sema, 1);

error:
    sceKernelSignalSema(g_dnas.sema, 1);
    return ret < 0 ? ret : (s32)SCE_DNAS_PGD_ERROR_INVALID_HEADER;
}

/* Subroutine dnasSetBaseOffset - Address 0x00001108 */
static s32 dnasSetBaseOffset(SceIoHook *hook, u32 offset)
{
    DnasFile *file = ((DnasHook *)hook)->file;
    s32 ret = 0;

    if (file->baseOffset != offset) {
        ret = sceKernelWaitSema(g_dnas.sema, 1, NULL);
        if (ret >= 0) {
            file->baseOffset = offset;
            file->flags = 0;
            ret = sceKernelSignalSema(g_dnas.sema, 1);
        }
    }
    return ret;
}

/* Subroutine dnasSetNoVerify - Address 0x00001184 */
static s32 dnasSetNoVerify(SceIoHook *hook, u32 noVerify)
{
    DnasFile *file = ((DnasHook *)hook)->file;
    s32 ret;

    ret = sceKernelWaitSema(g_dnas.sema, 1, NULL);
    if (ret < 0)
        return ret;
    file->noVerify = noVerify;
    ret = sceKernelSignalSema(g_dnas.sema, 1);
    return ret;
}

/* Subroutine dnasReadRaw - Address 0x000011F4 */
static s32 dnasReadRaw(SceIoHook *hook, void *data, u32 offset, int size)
{
    SceOff off;
    s32 ret;
    s32 res;

    res = sceKernelWaitSema(g_dnas.sema, 1, NULL);
    if (res < 0)
        return res;

    off = hook->funcs->df_lseek(hook->iob, offset, SCE_SEEK_SET);
    if (off == offset) {
        res = hook->funcs->df_read(hook->iob, data, size);
        if (res < size && res != (s32)SCE_ERROR_KERNEL_DRIVER_DELETED)
            res = SCE_ERROR_ERRNO_IO_ERROR;
    } else {
        res = off;
        if (res != (s32)SCE_ERROR_KERNEL_DRIVER_DELETED)
            res = SCE_DNAS_ERROR_ERRNO_ILLEGAL_SEEK;
    }

    ret = sceKernelSignalSema(g_dnas.sema, 1);
    if (res >= 0)
        res = ret;
    return res;
}

/* Subroutine dnasCheckKey - Address 0x00001314 */
static s32 dnasCheckKey(SceIoHook *hook)
{
    DnasFile *file = ((DnasHook *)hook)->file;
    s32 ret;

    ret = sceKernelWaitSema(g_dnas.sema, 1, NULL);
    if (ret < 0)
        return ret;

    if (!(file->flags & DNAS_FILE_KEY_SET)) {
        sceKernelSignalSema(g_dnas.sema, 1);
        return SCE_DNAS_PGD_ERROR_NOT_OPEN;
    }

    ret = sceKernelSignalSema(g_dnas.sema, 1);
    if (ret > 0)
        ret = 0;
    return ret;
}

/* Subroutine dnasGetDataSize - Address 0x00001398 */
static s32 dnasGetDataSize(SceIoHook *hook)
{
    DnasFile *file = ((DnasHook *)hook)->file;
    u32 dataSize;
    s32 ret;

    ret = sceKernelWaitSema(g_dnas.sema, 1, NULL);
    if (ret < 0)
        return ret;

    if (!(file->flags & DNAS_FILE_KEY_SET)) {
        sceKernelSignalSema(g_dnas.sema, 1);
        return SCE_DNAS_PGD_ERROR_NOT_OPEN;
    }

    dataSize = file->dataSize;
    ret = sceKernelSignalSema(g_dnas.sema, 1);
    if (ret >= 0)
        ret = dataSize;
    return ret;
}

/* Subroutine dnasDecrypt - Address 0x00001428 */
static s32 dnasDecrypt(void *buf, SceSize size, u32 seed, u8 *versionKey, u8 *headerKey, s32 cipherType)
{
    s32 ret;

    ret = sceDrmBBCipherInit(&g_dnasWork.ckey, cipherType, 2, headerKey, versionKey, seed);
    if (ret >= 0) {
        if (((u32)buf & 3) == 0)
            ret = sceAmctrl_driver_E04ADD4C(&g_dnasWork.ckey, buf, size);
        else
            ret = sceDrmBBCipherUpdate(&g_dnasWork.ckey, buf, size);
        if (ret >= 0) {
            ret = sceDrmBBCipherFinal(&g_dnasWork.ckey);
            if (ret >= 0)
                return 0;
        }
    }
    sceKernelMemset(&g_dnasWork.ckey, 0, sizeof(g_dnasWork.ckey));
    return ret;
}

/* Subroutine dnasVerifyMacSeed - Address 0x000014FC */
static s32 dnasVerifyMacSeed(void *buf, SceSize size, u8 *versionKey, u8 *mac, s32 macType, u32 seed)
{
    u32 key[4];
    s32 ret;

    if (mac == NULL)
        return SCE_DNAS_PGD_ERROR_INVALID_ARGUMENT;

    ret = sceDrmBBMacInit(&g_dnasWork.mkey, macType);
    if (ret >= 0) {
        ret = sceAmctrl_driver_9227EA79(&g_dnasWork.mkey, buf, size);
        if (ret >= 0) {
            sceKernelMemcpy(key, versionKey, sizeof(key));
            if (seed != 0)
                key[0] ^= seed;
            ret = sceDrmBBMacFinal2(&g_dnasWork.mkey, mac, (u8 *)key) < 0 ? (s32)SCE_DNAS_PGD_ERROR_INVALID_BLOCK : 0;
        }
    }
    sceKernelMemset(&g_dnasWork.mkey, 0, sizeof(g_dnasWork.mkey));
    sceKernelMemset(key, 0, sizeof(key));
    return ret;
}

/* Subroutine dnasVerifyMac - Address 0x00001614 */
static s32 dnasVerifyMac(void *buf, SceSize size, u8 *versionKey, u8 *mac, s32 macType)
{
    return dnasVerifyMacSeed(buf, size, versionKey, mac, macType, 0);
}
