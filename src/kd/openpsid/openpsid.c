/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceOpenPSID_Service: per-console identifiers (ConsoleId/OpenPSID certificates from IdStorage)
 * and the KIRK based authentication services built on them (M1, PCACT, MLNPSNL).
 */

#include <common_imp.h>
#include <crypto/kirk.h>
#include <idstorage.h>
#include <interruptman.h>
#include <loadexec_kernel.h>
#include <memlmd.h>
#include <openpsid_kernel.h>
#include <sysmem_kernel.h>
#include <threadman_kernel.h>

#include "openpsid_int.h"

SCE_MODULE_INFO("sceOpenPSID_Service", SCE_MODULE_KIRK_SEMAPHORE_LIB | SCE_MODULE_KERNEL | SCE_MODULE_ATTR_CANT_STOP
    | SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 16);
SCE_SDK_VERSION(SDK_VERSION);

/* sceRtcGetCurrentSecureTick, imported under its second sceRtc_driver NID */
s32 sceRtc_driver_CEEF238F(u64 *tick);

/* Constant tables (values: fwdata openpsid 0x38BC 0x394C). */
/* 0x000038BC */
const u8 g_pcactAuth1Key[16] = {
    0x38, 0x0A, 0x18, 0x0E, 0x36, 0x58, 0xBC, 0xC1, 0x70, 0x64, 0x69, 0xE3, 0x29, 0x60, 0x81, 0xF9
};
/* 0x000038CC */
const u8 g_pcactAuth2Key[16] = {
    0x80, 0x5E, 0x67, 0x47, 0x7E, 0x76, 0x48, 0xDC, 0xC3, 0x72, 0x76, 0xD1, 0x6C, 0xC8, 0xD5, 0x2D
};
/* 0x000038DC */
const u8 g_pcactAuth1Data[16] = {
    0xCA, 0x0E, 0x20, 0x6E, 0xCE, 0xE6, 0xFB, 0x66, 0x68, 0x28, 0x65, 0x42, 0xEF, 0x4F, 0xF8, 0x8F
};
/* 0x000038EC */
const u8 g_m1Key[16] = {
    0x67, 0x1E, 0xA0, 0xAF, 0xD7, 0x23, 0x04, 0x88, 0x2A, 0xFC, 0x06, 0x6A, 0xDE, 0x86, 0x8D, 0x2E
};
/* 0x000038FC, not referenced */
const u8 g_m1Unused[16] = {
    0x6B, 0xB5, 0x85, 0xF7, 0x18, 0x15, 0x9D, 0xBA, 0x72, 0xB7, 0x21, 0x8D, 0xA5, 0xA7, 0xC0, 0x14
};
/* 0x0000390C */
const u8 g_m1Magic[4] = { 0x4D, 0x31, 0x6D, 0x01 };

/* Buffer of the last KIRK request. Written, never read. 0x00003AC0 */
void *g_pKirkBuf;
/* Set when sceOpenPSIDGetM1WithDiscID() got a disc ID. 0x00003AC4 */
s32 g_hasDiscId;
/* 0x00003B00 */
u8 g_workBuf[0xB8] __attribute__((aligned(64)));
/* 0x00003BC0 */
u8 g_workBuf2[0x100] __attribute__((aligned(64)));
/* The disc ID, one byte per word. 0x00003CC0 */
u32 g_discId[9];

/* XOR the data behind the KIRK header with a 16 bytes key. */
#define OPENPSID_XOR_KEY(buf, offset, key, size) \
    for (i = 0; i < (size); i++) \
        (buf)[(offset) + i] ^= (key)[i & 0xF]

/* memcmp() of 16 bytes, the result goes to ret. */
#define OPENPSID_COMPARE(buf1, buf2) \
    do { \
        const s8 *p1_ = (const s8 *)(buf1); \
        const s8 *p2_ = (const s8 *)(buf2); \
        s32 n_; \
        ret = 0; \
        for (n_ = 0; n_ < 0x10; n_++, p1_++, p2_++) { \
            if (*p1_ != *p2_) { \
                ret = *p1_ - *p2_; \
                break; \
            } \
        } \
    } while (0)

/* Subroutine openpsidKirkDecrypt - Address 0x00000000 */
static s32 openpsidKirkDecrypt(u8 *buf, SceSize size, s32 keyIndex)
{
    KirkAESHeader *hdr = (KirkAESHeader *)buf;

    g_pKirkBuf = buf;
    hdr->mode = 5; /* CBC decryption */
    hdr->unk4 = 0;
    hdr->unk8 = 0;
    hdr->keyIndex = keyIndex;
    hdr->dataSize = size;
    return sceUtilsBufferCopyWithRange(buf, size + sizeof(KirkAESHeader), buf, size + sizeof(KirkAESHeader),
        KIRK_CMD_DECRYPT_AES_CBC_IV_NONE);
}

/* Subroutine openpsidKirkEncrypt - Address 0x0000004C */
static s32 openpsidKirkEncrypt(u8 *buf, SceSize size, s32 keyIndex)
{
    KirkAESHeader *hdr = (KirkAESHeader *)buf;

    g_pKirkBuf = buf;
    hdr->mode = 4; /* CBC encryption */
    hdr->unk4 = 0;
    hdr->unk8 = 0;
    hdr->keyIndex = keyIndex;
    hdr->dataSize = size;
    return sceUtilsBufferCopyWithRange(buf, size + sizeof(KirkAESHeader), buf, size + sizeof(KirkAESHeader),
        KIRK_CMD_ENCRYPT_AES_CBC_IV_NONE);
}

/* Subroutine openpsidKirkEncryptFuse - Address 0x00000098 */
static s32 openpsidKirkEncryptFuse(u8 *buf, SceSize size)
{
    KirkAESHeader *hdr = (KirkAESHeader *)buf;

    g_pKirkBuf = buf;
    hdr->mode = 4; /* CBC encryption */
    hdr->unk4 = 0;
    hdr->unk8 = 0;
    hdr->keyIndex = 0x100;
    hdr->dataSize = size;
    return sceUtilsBufferCopyWithRange(buf, size + sizeof(KirkAESHeader), buf, size + sizeof(KirkAESHeader),
        KIRK_CMD_ENCRYPT_AES_CBC_IV_FUSE);
}

/* Subroutine openpsidReadOpenPSIDCert - Address 0x000000E8 */
static s32 openpsidReadOpenPSIDCert(u8 *buf)
{
    if (sceIdStorageLookup(0x101, 0x1D0, buf, 0x30) < 0 && sceIdStorageLookup(0x121, 0x1D0, buf, 0x30) < 0)
        return OPENPSID_ERROR_CERT_NOT_FOUND;

    if (sceIdStorageLookup(0x102, 0, buf + 0x30, 0x88) < 0 && sceIdStorageLookup(0x122, 0, buf + 0x30, 0x88) < 0)
        return OPENPSID_ERROR_CERT_NOT_FOUND;

    if (sceUtilsBufferCopyWithRange(NULL, 0, buf, KIRK_CERT_LEN, KIRK_CMD_CERT_VER) != 0)
        return OPENPSID_ERROR_CERT_INVALID;

    return 0;
}

/* Subroutine openpsidReadConsoleIdCert - Address 0x000001C4 */
static s32 openpsidReadConsoleIdCert(u8 *buf)
{
    if (sceIdStorageLookup(0x100, 0x38, buf, KIRK_CERT_LEN) < 0
        && sceIdStorageLookup(0x120, 0x38, buf, KIRK_CERT_LEN) < 0)
        return OPENPSID_ERROR_CERT_NOT_FOUND;

    if (sceUtilsBufferCopyWithRange(NULL, 0, buf, KIRK_CERT_LEN, KIRK_CMD_CERT_VER) != 0)
        return OPENPSID_ERROR_CERT_INVALID;

    return 0;
}

/* Subroutine module_start - Address 0x00000250 */
s32 module_start(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    u32 i;

    for (i = 0; i < sizeof(g_workBuf); i++)
        g_workBuf[i] = 0;

    g_semaId = sceKernelCreateSema("SceOpenPSID", 0, 1, 1, NULL);
    return g_semaId <= 0;
}

/* Subroutine sceOpenPSIDGetOpenPSID - Address 0x000002B0 */
s32 sceOpenPSIDGetOpenPSID(u8 *openPsid)
{
    s32 oldK1 = pspShiftK1();
    s32 ret;

    if (!pspK1StaBufOk(openPsid, 0x10)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0) {
        ret = SCE_ERROR_SEMAPHORE;
        goto end;
    }

    ret = openpsidReadOpenPSIDCert(g_workBuf);
    if (ret == 0) {
        OPENPSID_COPY(openPsid, g_workBuf, 0x10);
        ret = 0;
    }
    OPENPSID_CLEAR(g_workBuf, sizeof(g_workBuf));
    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = SCE_ERROR_SEMAPHORE;

end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceOpenPSIDGetPSID - Address 0x000003B4 */
s32 sceOpenPSIDGetPSID(SceConsoleId *consoleId, s32 mode)
{
    s32 ret;

    if (mode != 1) {
        ret = SCE_ERROR_NOT_SUPPORTED;
        goto end;
    }
    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0) {
        ret = SCE_ERROR_SEMAPHORE;
        goto end;
    }

    ret = openpsidReadConsoleIdCert(g_workBuf);
    if (ret == 0) {
        OPENPSID_COPY((u8 *)consoleId, g_workBuf, sizeof(SceConsoleId));
        ret = 0;
    }
    OPENPSID_CLEAR(g_workBuf, sizeof(g_workBuf));
    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = SCE_ERROR_SEMAPHORE;

end:
    return ret;
}

/* Subroutine sceOpenPSID_driver_E8316C16 - Address 0x00000498 */
s32 sceOpenPSID_driver_E8316C16(u8 *psFlags, s32 mode)
{
    s32 ret;

    if (mode != 0) {
        ret = SCE_ERROR_INVALID_INDEX;
        goto end;
    }
    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0) {
        ret = SCE_ERROR_SEMAPHORE;
        goto end;
    }

    ret = openpsidReadConsoleIdCert(g_workBuf);
    if (ret == 0) {
        /* Bytes 8 and 9 of the ConsoleId: psFlagsMajor/factoryCode, serialNoMajor/psFlagsMinor. */
        if ((g_workBuf[8] >> 2) == SCE_PSP_FACTORY_CODE_DIAG)
            *psFlags = (g_workBuf[8] << 6) | (g_workBuf[9] >> 2);
        else
            ret = SCE_ERROR_INVALID_VALUE;
    }
    OPENPSID_CLEAR(g_workBuf, sizeof(g_workBuf));
    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = SCE_ERROR_SEMAPHORE;

end:
    return ret;
}

/* Subroutine sceOpenPSIDGetProductCode - Address 0x00000580 */
s32 sceOpenPSIDGetProductCode(u8 *productCode)
{
    s32 oldK1 = pspShiftK1();
    s32 ret;

    if (!pspK1StaBufOk(productCode, 2)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0) {
        ret = SCE_ERROR_SEMAPHORE;
        goto end;
    }

    ret = openpsidReadConsoleIdCert(g_workBuf);
    if (ret != 0)
        goto clear;
    productCode[0] = g_workBuf[5];
    productCode[1] = g_workBuf[4];

clear:
    OPENPSID_CLEAR(g_workBuf, sizeof(g_workBuf));
    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = SCE_ERROR_SEMAPHORE;

end:
    pspSetK1(oldK1);
    return ret;
}

/* time: 8 bytes, UNIX time in milliseconds. session: kept for scePcactAuth2BB(). */
/* Subroutine scePcactAuth1BB - Address 0x00000668 */
s32 scePcactAuth1BB(u8 type, u8 *consoleId, u8 *request, u8 *time, u8 *challenge, u8 *session)
{
    s32 ret;
    s32 i;
    u8 *buf = g_workBuf;
    u8 *p;
    u32 fuse90;
    u32 fuse94;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0) {
        ret = OPENPSID_ERROR_AUTH_SEMAPHORE;
        goto out;
    }

    if (consoleId == NULL || request == NULL || time == NULL || challenge == NULL || session == NULL) {
        ret = OPENPSID_ERROR_AUTH_INVALID_ARGUMENT;
        goto end;
    }

    if (request[0] != 0x10 || request[1] != 0) {
        ret = OPENPSID_ERROR_AUTH_INVALID_DATA;
        goto end;
    }
    for (i = 0; i < 14; i++) {
        if (request[2 + i] != 0) {
            ret = OPENPSID_ERROR_AUTH_INVALID_DATA;
            goto end;
        }
    }

    OPENPSID_CLEAR(challenge, 0x80);
    OPENPSID_CLEAR(session, 0x40);

    ret = sceUtilsBufferCopyWithRange(buf, KIRK_PRN_LEN, NULL, 0, KIRK_CMD_PRN_GEN);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_PRNG;
        goto end;
    }
    OPENPSID_COPY(session, buf, 0x10);

    OPENPSID_COPY(buf + 0x14, session, 0x10);
    ret = openpsidKirkDecrypt(buf, 0x10, 0x68);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_DECRYPT;
        goto end;
    }
    OPENPSID_COPY(session + 0x10, buf, 0x10);
    session[0x20] = type;

    p = g_workBuf2;
    OPENPSID_COPY(p, buf, 0x10);
    p += 0x10;
    OPENPSID_COPY(p, g_pcactAuth1Data, 0x10);
    p += 0x10;

    OPENPSID_COPY(buf + 0x14, consoleId, 0x10);
    ret = openpsidKirkDecrypt(buf, 0x10, 0x68);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_DECRYPT;
        goto end;
    }
    OPENPSID_COPY(p, buf, 0x10);
    p += 0x10;
    OPENPSID_COPY(p, time, 8);
    p += 8;
    OPENPSID_COPY(p, request + 0x10, 0x20);
    p += 0x20;

    /* Fuse ID, big endian. */
    fuse90 = *(vu32 *)0xBC100090;
    fuse94 = *(vu32 *)0xBC100094;
    p[0] = fuse94 >> 24;
    p[1] = fuse94 >> 16;
    p[2] = fuse94 >> 8;
    p[3] = fuse94;
    p[4] = fuse90 >> 24;
    p[5] = fuse90 >> 16;
    p[6] = fuse90 >> 8;
    p[7] = fuse90;

    OPENPSID_COPY(buf + 0x14, g_workBuf2, 0x60);
    OPENPSID_XOR_KEY(buf, 0x14, g_pcactAuth1Key, 0x60);
    ret = openpsidKirkEncrypt(buf, 0x60, 0x13);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_ENCRYPT;
        goto end;
    }
    OPENPSID_XOR_KEY(buf, 0x14, g_pcactAuth1Key, 0x60);

    g_workBuf2[0] = 0x11;
    g_workBuf2[1] = 1;
    g_workBuf2[2] = type;
    OPENPSID_CLEAR(g_workBuf2 + 3, 9);
    g_workBuf2[12] = 0;
    g_workBuf2[13] = 0;
    g_workBuf2[14] = 0;
    g_workBuf2[15] = 0;
    OPENPSID_COPY(g_workBuf2 + 0x10, buf + 0x14, 0x60);

    /* SHA-1 of the key followed by the message. */
    g_pKirkBuf = buf;
    ((KirkSHA1Hdr *)buf)->dataSize = 0x80;
    OPENPSID_COPY(buf + 4, g_pcactAuth1Key, 0x10);
    OPENPSID_COPY(buf + 0x14, g_workBuf2, 0x70);
    ret = sceUtilsBufferCopyWithRange(buf, 0x84, buf, 0x84, KIRK_CMD_HASH_GEN_SHA1);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_HASH;
        goto end;
    }

    OPENPSID_COPY(buf + 0x14, buf, 0x10);
    ret = openpsidKirkEncrypt(buf, 0x10, 0x13);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_ENCRYPT;
    } else {
        OPENPSID_COPY(challenge, g_workBuf2, 0x70);
        OPENPSID_COPY(challenge + 0x70, buf + 0x14, 0x10);
        ret = 0;
    }

end:
    OPENPSID_CLEAR(g_workBuf2, 0x70);
    OPENPSID_CLEAR(buf, sizeof(g_workBuf));
    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = OPENPSID_ERROR_AUTH_SEMAPHORE;

out:
    return ret;
}

/* Subroutine scePcactAuth2BB - Address 0x00000C18 */
s32 scePcactAuth2BB(u8 *in, u8 *session, u8 *out)
{
    s32 ret = OPENPSID_ERROR_AUTH_INVALID_ARGUMENT;
    u8 *buf = g_workBuf;
    s32 i;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0) {
        ret = OPENPSID_ERROR_AUTH_SEMAPHORE;
        goto exit;
    }

    if (in == NULL || session == NULL || out == NULL)
        goto end;

    if (in[0] != 0x11 || in[1] != 2) {
        ret = OPENPSID_ERROR_AUTH_INVALID_DATA;
        goto end;
    }
    if (in[2] != session[0x20]) {
        ret = OPENPSID_ERROR_AUTH_INVALID_DATA;
        goto end;
    }
    for (i = 0; i < 13; i++) {
        if (in[3 + i] != 0) {
            ret = OPENPSID_ERROR_AUTH_INVALID_DATA;
            goto end;
        }
    }

    OPENPSID_CLEAR(out, 0x10);

    /* SHA-1 of the key followed by the first 0x40 bytes of the message. */
    g_pKirkBuf = buf;
    ((KirkSHA1Hdr *)buf)->dataSize = 0x50;
    OPENPSID_COPY(buf + 4, g_pcactAuth2Key, 0x10);
    OPENPSID_COPY(buf + 0x14, in, 0x40);
    ret = sceUtilsBufferCopyWithRange(buf, 0x54, buf, 0x54, KIRK_CMD_HASH_GEN_SHA1);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_HASH;
        goto end;
    }

    OPENPSID_COPY(buf + 0x14, buf, 0x10);
    ret = openpsidKirkEncrypt(buf, 0x10, 0x13);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_ENCRYPT;
        goto end;
    }

    OPENPSID_COMPARE(buf + 0x14, in + 0x40);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_HASH_MISMATCH;
        goto end;
    }

    OPENPSID_COPY(buf + 0x14, in + 0x10, 0x30);
    OPENPSID_XOR_KEY(buf, 0x14, g_pcactAuth2Key, 0x30);
    ret = openpsidKirkDecrypt(buf, 0x30, 0x13);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_DECRYPT;
        goto end;
    }
    OPENPSID_XOR_KEY(buf, 0, g_pcactAuth2Key, 0x30);

    OPENPSID_COPY(buf + 0x10, buf + 8, 8);
    OPENPSID_COPY(buf + 0x18, buf, 8);
    OPENPSID_COMPARE(buf + 0x10, session + 0x10);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_SESSION_MISMATCH;
    } else {
        OPENPSID_COPY(out, session, 0x10);
        ret = 0;
    }

end:
    OPENPSID_CLEAR(buf, sizeof(g_workBuf));
    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = OPENPSID_ERROR_AUTH_SEMAPHORE;

exit:
    return ret;
}

/* 0x0000391C */
const u8 g_mlnpsnlAuth1Key[16] = {
    0x90, 0xAB, 0x41, 0xEE, 0xEA, 0x3E, 0xD1, 0xEC, 0xD8, 0xC4, 0x92, 0xFD, 0x66, 0x15, 0x5E, 0x6C
};
/* 0x0000392C */
const u8 g_mlnpsnlAuth2Key[16] = {
    0x53, 0xCB, 0xCC, 0xAD, 0xB7, 0x6C, 0xBA, 0x3A, 0x60, 0x9C, 0xF2, 0x9F, 0x31, 0x8D, 0x92, 0xE4
};
/* 0x0000393C */
const u8 g_mlnpsnlAuth1Data[16] = {
    0xFE, 0x09, 0x4A, 0x99, 0x06, 0x96, 0x1A, 0x57, 0xEB, 0xE0, 0x2B, 0x1D, 0xB2, 0x98, 0x2D, 0x84
};

/* Subroutine sceMlnpsnlAuth1BB - Address 0x00000FB8 */
s32 sceMlnpsnlAuth1BB(u8 *data, u8 *seed, u8 *challenge, u8 *session)
{
    u8 consoleId[16];
    s32 ret = OPENPSID_ERROR_AUTH_INVALID_ARGUMENT;
    s32 i;
    u8 *buf = g_workBuf;
    u8 *p;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0) {
        ret = OPENPSID_ERROR_AUTH_SEMAPHORE;
        goto out;
    }

    if (data == NULL || seed == NULL || challenge == NULL || session == NULL)
        goto end;

    OPENPSID_CLEAR(challenge, 0x80);
    OPENPSID_CLEAR(session, 0x40);

    ret = openpsidReadConsoleIdCert(g_workBuf);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_CONSOLE_ID;
        goto end;
    }
    OPENPSID_COPY(consoleId, g_workBuf, 0x10);

    ret = sceUtilsBufferCopyWithRange(buf, KIRK_PRN_LEN, NULL, 0, KIRK_CMD_PRN_GEN);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_PRNG;
        goto end;
    }
    OPENPSID_COPY(session, buf, 0x10);

    OPENPSID_COPY(buf + 0x14, session, 0x10);
    ret = openpsidKirkDecrypt(buf, 0x10, 0x68);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_DECRYPT;
        goto end;
    }
    OPENPSID_COPY(session + 0x10, buf, 0x10);
    session[0x20] = 0x80;

    p = g_workBuf2;
    OPENPSID_COPY(p, buf, 0x10);
    p += 0x10;
    OPENPSID_COPY(p, g_mlnpsnlAuth1Data, 0x10);
    p += 0x10;

    OPENPSID_COPY(buf + 0x14, consoleId, 0x10);
    ret = openpsidKirkDecrypt(buf, 0x10, 0x68);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_DECRYPT;
        goto end;
    }
    OPENPSID_COPY(p, buf, 0x10);
    p += 0x10;
    OPENPSID_COPY(p, seed, 8);
    p += 8;
    OPENPSID_COPY(p, data, 0x20);
    p += 0x20;

    OPENPSID_CLEAR(p, 8);

    OPENPSID_COPY(buf + 0x14, g_workBuf2, 0x60);
    OPENPSID_XOR_KEY(buf, 0x14, g_mlnpsnlAuth1Key, 0x60);
    ret = openpsidKirkEncrypt(buf, 0x60, 0x13);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_ENCRYPT;
        goto end;
    }
    OPENPSID_XOR_KEY(buf, 0x14, g_mlnpsnlAuth1Key, 0x60);

    g_workBuf2[0] = 0x20;
    g_workBuf2[1] = 1;
    g_workBuf2[2] = 0x80;
    OPENPSID_CLEAR(g_workBuf2 + 3, 9);
    g_workBuf2[12] = 0;
    g_workBuf2[13] = 0;
    g_workBuf2[14] = 0;
    g_workBuf2[15] = 0;
    OPENPSID_COPY(g_workBuf2 + 0x10, buf + 0x14, 0x60);

    /* SHA-1 of the key followed by the message. */
    g_pKirkBuf = buf;
    ((KirkSHA1Hdr *)buf)->dataSize = 0x80;
    OPENPSID_COPY(buf + 4, g_mlnpsnlAuth1Key, 0x10);
    OPENPSID_COPY(buf + 0x14, g_workBuf2, 0x70);
    ret = sceUtilsBufferCopyWithRange(buf, 0x84, buf, 0x84, KIRK_CMD_HASH_GEN_SHA1);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_HASH;
        goto end;
    }

    OPENPSID_COPY(buf + 0x14, buf, 0x10);
    ret = openpsidKirkEncrypt(buf, 0x10, 0x13);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_ENCRYPT;
    } else {
        OPENPSID_COPY(challenge, g_workBuf2, 0x70);
        OPENPSID_COPY(challenge + 0x70, buf + 0x14, 0x10);
        ret = 0;
    }

end:
    OPENPSID_CLEAR(g_workBuf2, 0x70);
    OPENPSID_CLEAR(buf, sizeof(g_workBuf));
    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = OPENPSID_ERROR_AUTH_SEMAPHORE;

out:
    return ret;
}

/* Subroutine sceMlnpsnlAuth2BB - Address 0x00001514 */
s32 sceMlnpsnlAuth2BB(u8 *in, u8 *session, u8 *out)
{
    s32 ret = OPENPSID_ERROR_AUTH_INVALID_ARGUMENT;
    u8 *buf = g_workBuf;
    s32 i;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0) {
        ret = OPENPSID_ERROR_AUTH_SEMAPHORE;
        goto exit;
    }

    if (in == NULL || session == NULL || out == NULL)
        goto end;

    if (in[0] != 0x20 || in[1] != 2) {
        ret = OPENPSID_ERROR_AUTH_INVALID_DATA;
        goto end;
    }
    if (in[2] != session[0x20]) {
        ret = OPENPSID_ERROR_AUTH_INVALID_DATA;
        goto end;
    }
    for (i = 0; i < 13; i++) {
        if (in[3 + i] != 0) {
            ret = OPENPSID_ERROR_AUTH_INVALID_DATA;
            goto end;
        }
    }

    OPENPSID_CLEAR(out, 0x10);

    /* SHA-1 of the key followed by the first 0x40 bytes of the message. */
    g_pKirkBuf = buf;
    ((KirkSHA1Hdr *)buf)->dataSize = 0x50;
    OPENPSID_COPY(buf + 4, g_mlnpsnlAuth2Key, 0x10);
    OPENPSID_COPY(buf + 0x14, in, 0x40);
    ret = sceUtilsBufferCopyWithRange(buf, 0x54, buf, 0x54, KIRK_CMD_HASH_GEN_SHA1);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_HASH;
        goto end;
    }

    OPENPSID_COPY(buf + 0x14, buf, 0x10);
    ret = openpsidKirkEncrypt(buf, 0x10, 0x13);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_ENCRYPT;
        goto end;
    }

    OPENPSID_COMPARE(buf + 0x14, in + 0x40);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_HASH_MISMATCH;
        goto end;
    }

    OPENPSID_COPY(buf + 0x14, in + 0x10, 0x30);
    OPENPSID_XOR_KEY(buf, 0x14, g_mlnpsnlAuth2Key, 0x30);
    ret = openpsidKirkDecrypt(buf, 0x30, 0x13);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_DECRYPT;
        goto end;
    }
    OPENPSID_XOR_KEY(buf, 0, g_mlnpsnlAuth2Key, 0x30);

    OPENPSID_COPY(buf + 0x10, buf + 8, 8);
    OPENPSID_COPY(buf + 0x18, buf, 8);
    OPENPSID_COMPARE(buf + 0x10, session + 0x10);
    if (ret != 0) {
        ret = OPENPSID_ERROR_AUTH_SESSION_MISMATCH;
    } else {
        OPENPSID_COPY(out, session, 0x10);
        ret = 0;
    }

end:
    OPENPSID_CLEAR(buf, sizeof(g_workBuf));
    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = OPENPSID_ERROR_AUTH_SEMAPHORE;

exit:
    return ret;
}

static s32 openpsidMakeM1(u8 *m1, s32 mode);

/* Subroutine sceOpenPSIDGetM1WithDiscID - Address 0x000018B4 */
s32 sceOpenPSIDGetM1WithDiscID(u8 *discId, u8 *m1)
{
    s32 oldK1 = pspShiftK1();
    s32 ret;

    if (!pspK1StaBufOk(discId, 9) || !pspK1StaBufOk(m1, 0x100)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0) {
        ret = OPENPSID_ERROR_M1_SEMAPHORE;
        goto end;
    }

    if (discId != NULL) {
        OPENPSID_COPY(g_discId, discId, 9);
        g_hasDiscId = 1;
    } else {
        OPENPSID_CLEAR(g_discId, 9);
        g_hasDiscId = 0;
    }

    ret = openpsidMakeM1(m1, 1);

    OPENPSID_CLEAR(g_discId, 9);
    g_hasDiscId = 0;
    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = OPENPSID_ERROR_M1_SEMAPHORE;

end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceOpenPSIDGetM1 - Address 0x00001A04 */
s32 sceOpenPSIDGetM1(u8 *m1)
{
    s32 ret = OPENPSID_ERROR_M1_SEMAPHORE;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0)
        goto end;
    ret = openpsidMakeM1(m1, 0);

    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = OPENPSID_ERROR_M1_SEMAPHORE;

end:
    return ret;
}

/* Subroutine openpsidMakeM1 - Address 0x00001A7C */
static s32 openpsidMakeM1(u8 *m1, s32 mode)
{
    u8 seed[0x20];
    u8 qtgp2[16];
    u8 qtgp3[16];
    u8 umdData[16];
    u32 qtgp = 0;
    u64 tick;
    u64 ms;
    SceGameInfo *info;
    s32 ret = OPENPSID_ERROR_M1_INVALID_ARGUMENT;
    s32 hasData = 0;
    s32 intr;
    s32 i;
    u32 fuse90;
    u32 fuse94;
    u8 *p;

    if (m1 == NULL)
        goto end;

    OPENPSID_CLEAR(m1, 0x100);

    p = g_workBuf2;
    p += 0x14;
    ret = openpsidReadConsoleIdCert(g_workBuf);
    if (ret != 0)
        goto end;

    OPENPSID_COPY(p, g_workBuf, 0x60);
    OPENPSID_COPY(seed, g_workBuf + 0x88, 0x20);
    p += 0x60;

    /* The error paths up to the resume below leave interrupts suspended (as in the original). */
    intr = sceKernelCpuSuspendIntr();
    info = sceKernelGetGameInfo();

    if (mode == 1) {
        if (g_hasDiscId == 1) {
            if (!(info->flags & 1)) {
                ret = OPENPSID_ERROR_M1_NO_UMD_DATA;
                goto end;
            }
            hasData = 1;
            OPENPSID_COPY(p, g_discId, 9);
            OPENPSID_COPY(umdData, info->umd_data_string, 16);
        } else {
            OPENPSID_CLEAR(p, 9);
        }
    } else {
        if (info->flags & 0x100) {
            hasData = 1;
            OPENPSID_COPY(p, (u8 *)info->param_product_string, 9);
        } else {
            OPENPSID_CLEAR(p, 9);
        }
    }
    p += 9;

    OPENPSID_CLEAR(p, 7);
    p += 7;

    /* Fuse ID, big endian. */
    fuse90 = *(vu32 *)0xBC100090;
    fuse94 = *(vu32 *)0xBC100094;
    p[0] = fuse94 >> 24;
    p[1] = fuse94 >> 16;
    p[2] = fuse94 >> 8;
    p[3] = fuse94;
    p[4] = fuse90 >> 24;
    p[5] = fuse90 >> 16;
    p[6] = fuse90 >> 8;
    p[7] = fuse90;
    p += 8;

    OPENPSID_CLEAR(p, 8);
    p += 8;

    if (!hasData) {
        OPENPSID_CLEAR(p, 4);
    } else {
        ret = sceKernelGetQTGP3((char *)qtgp3);
        if (ret != 0) {
            ret = OPENPSID_ERROR_M1_QTGP3;
            goto end;
        }
        /* The bytes 6-10 of QTGP3, shifted by two bits. */
        qtgp = ((qtgp3[10] << 2 | qtgp3[9] >> 6) << 24) | ((qtgp3[9] << 2 | qtgp3[8] >> 6) << 16)
            | ((qtgp3[8] << 2 | qtgp3[7] >> 6) << 8) | (qtgp3[7] << 2 | qtgp3[6] >> 6);
        OPENPSID_COPY(p, (u8 *)&qtgp, 4);
    }
    p += 4;

    if (!hasData) {
        OPENPSID_CLEAR(p, 4);
    } else {
        ret = sceKernelGetQTGP2((char *)qtgp2);
        if (ret != 0) {
            ret = OPENPSID_ERROR_M1_QTGP2;
            goto end;
        }
        OPENPSID_COPY(p, qtgp2, 4);
    }

    sceKernelCpuResumeIntr(intr);

    ret = sceRtc_driver_CEEF238F(&tick);
    p += 4;
    if (ret != 0) {
        ret = OPENPSID_ERROR_M1_RTC;
        goto end;
    }
    /* Milliseconds since 1970-01-01. */
    ms = (tick - 62135596800000000ULL) / 1000;
    OPENPSID_COPY(p, (u8 *)&ms, 8);

    if (mode == 1) {
        /* umdData is not set without a disc ID (as in the original). */
        OPENPSID_COPY(g_workBuf2 + 0x7D, umdData, 5);
        OPENPSID_COPY(g_workBuf2 + 0x8C, umdData + 5, 5);
    }

    ret = openpsidKirkDecrypt(g_workBuf2, 0x90, 0x68);
    if (ret != 0) {
        ret = OPENPSID_ERROR_M1_KIRK_DECRYPT;
        goto end;
    }
    ret = sceUtilsBufferCopyWithRange(g_workBuf + 0x14, KIRK_PRN_LEN, NULL, 0, KIRK_CMD_PRN_GEN);
    if (ret != 0) {
        ret = OPENPSID_ERROR_M1_PRNG;
        goto end;
    }
    OPENPSID_COPY(g_workBuf + 0x24, g_workBuf2, 0x90);

    OPENPSID_XOR_KEY(g_workBuf, 0x14, g_m1Key, 0xA0);
    ret = openpsidKirkEncrypt(g_workBuf, 0xA0, 0x13);
    if (ret != 0) {
        ret = OPENPSID_ERROR_M1_KIRK_ENCRYPT;
        goto end;
    }
    OPENPSID_XOR_KEY(g_workBuf, 0x14, g_m1Key, 0xA0);

    /* SHA-1 of the key, the magic and the encrypted data. */
    g_pKirkBuf = g_workBuf2;
    p = g_workBuf2;
    ((KirkSHA1Hdr *)p)->dataSize = 0xB8;
    p += sizeof(KirkSHA1Hdr);
    OPENPSID_COPY(p, g_m1Key, 0x10);
    p += 0x10;
    OPENPSID_COPY(p, g_m1Magic, 4);
    p += 4;
    OPENPSID_CLEAR(p, 4);
    p += 4;
    OPENPSID_COPY(p, g_workBuf + 0x14, 0xA0);
    OPENPSID_COPY(m1, g_workBuf2 + 0x14, 0xA8);
    ret = sceUtilsBufferCopyWithRange(g_workBuf2, 0xBC, g_workBuf2, 0xBC, KIRK_CMD_HASH_GEN_SHA1);
    if (ret != 0) {
        ret = OPENPSID_ERROR_M1_KIRK_HASH;
        goto end;
    }

    OPENPSID_COPY(g_workBuf + 0x14, g_workBuf2, 0x10);
    ret = openpsidKirkEncrypt(g_workBuf, 0x10, 0x13);
    if (ret != 0) {
        ret = OPENPSID_ERROR_M1_KIRK_ENCRYPT;
        goto end;
    }
    OPENPSID_COPY(m1 + 0xA8, g_workBuf + 0x14, 0x10);

    OPENPSID_COPY(g_workBuf + 0x14, g_workBuf2, 0x10);
    ret = openpsidKirkEncrypt(g_workBuf, 0x10, 0x14);
    if (ret != 0) {
        ret = OPENPSID_ERROR_M1_KIRK_ENCRYPT;
        goto end;
    }
    OPENPSID_COPY(m1 + 0xB8, g_workBuf + 0x14, 0x10);

    OPENPSID_COPY(g_workBuf + 0x14, g_workBuf2, 0x10);
    ret = openpsidKirkEncryptFuse(g_workBuf, 0x10);
    if (ret != 0) {
        ret = OPENPSID_ERROR_M1_KIRK_ENCRYPT_FUSE;
        goto end;
    }
    OPENPSID_COPY(m1 + 0xC8, g_workBuf + 0x14, 0x10);

    OPENPSID_COPY(g_workBuf, seed, 0x20);
    OPENPSID_COPY(g_workBuf + 0x20, g_workBuf2, KIRK_SHA1_DIGEST_LEN);
    if (sceUtilsBufferCopyWithRange(g_workBuf, 0x34, g_workBuf, 0x34, KIRK_CMD_SIG_GEN_ECDSA) != 0) {
        ret = OPENPSID_ERROR_M1_KIRK_SIGN;
        goto end;
    }
    OPENPSID_COPY(m1 + 0xD8, g_workBuf, KIRK_ECDSA_SIG_LEN);

    ret = !hasData ? 2 : 1;

end:
    OPENPSID_CLEAR(g_workBuf2, sizeof(g_workBuf2));
    OPENPSID_CLEAR(g_workBuf, sizeof(g_workBuf));
    return ret;
}

/* Nothing refers to the two functions below, not even the export table. */
/* Subroutine openpsidUnused1 - Address 0x00002348 */
s32 openpsidUnused1(void)
{
    return 0;
}

/* Subroutine openpsidUnused2 - Address 0x00002350 */
s32 openpsidUnused2(void)
{
    return 0;
}
