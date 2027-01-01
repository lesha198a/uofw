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
    s32 ret = SCE_ERROR_PRIV_REQUIRED;
    u32 i;

    if (pspK1StaBufOk(openPsid, 0x10)) {
        ret = SCE_ERROR_SEMAPHORE;
        if (sceKernelWaitSema(g_semaId, 1, NULL) == 0) {
            ret = openpsidReadOpenPSIDCert(g_workBuf);
            if (ret == 0) {
                for (i = 0; i < 0x10; i++)
                    openPsid[i] = g_workBuf[i];
                ret = 0;
            }

            for (i = 0; i < sizeof(g_workBuf); i++)
                g_workBuf[i] = 0;

            if (sceKernelSignalSema(g_semaId, 1) != 0)
                ret = SCE_ERROR_SEMAPHORE;
        }
    }

    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceOpenPSIDGetPSID - Address 0x000003B4 */
s32 sceOpenPSIDGetPSID(SceConsoleId *consoleId, s32 mode)
{
    s32 ret = SCE_ERROR_NOT_SUPPORTED;
    u32 i;

    if (mode == 1) {
        ret = SCE_ERROR_SEMAPHORE;
        if (sceKernelWaitSema(g_semaId, 1, NULL) == 0) {
            ret = openpsidReadConsoleIdCert(g_workBuf);
            if (ret == 0) {
                for (i = 0; i < sizeof(SceConsoleId); i++)
                    ((u8 *)consoleId)[i] = g_workBuf[i];
                ret = 0;
            }

            for (i = 0; i < sizeof(g_workBuf); i++)
                g_workBuf[i] = 0;

            if (sceKernelSignalSema(g_semaId, 1) != 0)
                ret = SCE_ERROR_SEMAPHORE;
        }
    }

    return ret;
}

/* Subroutine sceOpenPSID_driver_E8316C16 - Address 0x00000498 */
s32 sceOpenPSID_driver_E8316C16(u8 *psFlags, s32 mode)
{
    s32 ret = SCE_ERROR_INVALID_INDEX;
    u32 i;

    if (mode == 0) {
        ret = SCE_ERROR_SEMAPHORE;
        if (sceKernelWaitSema(g_semaId, 1, NULL) == 0) {
            ret = openpsidReadConsoleIdCert(g_workBuf);
            if (ret == 0) {
                /* Bytes 8 and 9 of the ConsoleId: psFlagsMajor/factoryCode, serialNoMajor/psFlagsMinor. */
                if ((g_workBuf[8] >> 2) == SCE_PSP_FACTORY_CODE_DIAG)
                    *psFlags = (g_workBuf[8] << 6) | (g_workBuf[9] >> 2);
                else
                    ret = SCE_ERROR_INVALID_VALUE;
            }

            for (i = 0; i < sizeof(g_workBuf); i++)
                g_workBuf[i] = 0;

            if (sceKernelSignalSema(g_semaId, 1) != 0)
                ret = SCE_ERROR_SEMAPHORE;
        }
    }

    return ret;
}

/* Subroutine sceOpenPSIDGetProductCode - Address 0x00000580 */
s32 sceOpenPSIDGetProductCode(u8 *productCode)
{
    s32 oldK1 = pspShiftK1();
    s32 ret = SCE_ERROR_PRIV_REQUIRED;
    u32 i;

    if (pspK1StaBufOk(productCode, 2)) {
        ret = SCE_ERROR_SEMAPHORE;
        if (sceKernelWaitSema(g_semaId, 1, NULL) == 0) {
            ret = openpsidReadConsoleIdCert(g_workBuf);
            if (ret == 0) {
                productCode[0] = g_workBuf[5];
                productCode[1] = g_workBuf[4];
            }

            for (i = 0; i < sizeof(g_workBuf); i++)
                g_workBuf[i] = 0;

            if (sceKernelSignalSema(g_semaId, 1) != 0)
                ret = SCE_ERROR_SEMAPHORE;
        }
    }

    pspSetK1(oldK1);
    return ret;
}

/* time: 8 bytes, UNIX time in milliseconds. session: kept for scePcactAuth2BB(). */
/* Subroutine scePcactAuth1BB - Address 0x00000668 */
s32 scePcactAuth1BB(u8 type, u8 *consoleId, u8 *request, u8 *time, u8 *challenge, u8 *session)
{
    u32 fuse90;
    u32 fuse94;
    s32 ret;
    s32 i;
    s32 j;
    s32 k;
    u32 n;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0)
        return OPENPSID_ERROR_AUTH_SEMAPHORE;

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

    for (n = 0; n < 0x80; n++)
        challenge[n] = 0;
    for (n = 0; n < 0x40; n++)
        session[n] = 0;

    if (sceUtilsBufferCopyWithRange(g_workBuf, KIRK_PRN_LEN, NULL, 0, KIRK_CMD_PRN_GEN) != 0) {
        ret = OPENPSID_ERROR_AUTH_PRNG;
        goto end;
    }
    for (n = 0; n < 0x10; n++)
        session[n] = g_workBuf[n];

    for (n = 0; n < 0x10; n++)
        g_workBuf[0x14 + n] = session[n];
    if (openpsidKirkDecrypt(g_workBuf, 0x10, 0x68) != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_DECRYPT;
        goto end;
    }
    for (n = 0; n < 0x10; n++)
        session[0x10 + n] = g_workBuf[n];
    session[0x20] = type;

    for (n = 0; n < 0x10; n++)
        g_workBuf2[n] = g_workBuf[n];
    for (n = 0; n < 0x10; n++)
        g_workBuf2[0x10 + n] = g_pcactAuth1Data[n];

    for (n = 0; n < 0x10; n++)
        g_workBuf[0x14 + n] = consoleId[n];
    if (openpsidKirkDecrypt(g_workBuf, 0x10, 0x68) != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_DECRYPT;
        goto end;
    }
    for (n = 0; n < 0x10; n++)
        g_workBuf2[0x20 + n] = g_workBuf[n];
    for (n = 0; n < 8; n++)
        g_workBuf2[0x30 + n] = time[n];
    for (n = 0; n < 0x20; n++)
        g_workBuf2[0x38 + n] = request[0x10 + n];

    /* Fuse ID, big endian. */
    fuse90 = *(vu32 *)0xBC100090;
    fuse94 = *(vu32 *)0xBC100094;
    g_workBuf2[0x58] = fuse94 >> 24;
    g_workBuf2[0x59] = fuse94 >> 16;
    g_workBuf2[0x5A] = fuse94 >> 8;
    g_workBuf2[0x5B] = fuse94;
    g_workBuf2[0x5C] = fuse90 >> 24;
    g_workBuf2[0x5D] = fuse90 >> 16;
    g_workBuf2[0x5E] = fuse90 >> 8;
    g_workBuf2[0x5F] = fuse90;

    for (n = 0; n < 0x60; n++)
        g_workBuf[0x14 + n] = g_workBuf2[n];
    for (j = 0; j < 0x60; j++)
        g_workBuf[0x14 + j] ^= g_pcactAuth1Key[j & 0xF];
    if (openpsidKirkEncrypt(g_workBuf, 0x60, 0x13) != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_ENCRYPT;
        goto end;
    }
    for (k = 0; k < 0x60; k++)
        g_workBuf[0x14 + k] ^= g_pcactAuth1Key[k & 0xF];

    g_workBuf2[0] = 0x11;
    g_workBuf2[1] = 1;
    g_workBuf2[2] = type;
    for (n = 0; n < 9; n++)
        g_workBuf2[3 + n] = 0;
    g_workBuf2[12] = 0;
    g_workBuf2[13] = 0;
    g_workBuf2[14] = 0;
    g_workBuf2[15] = 0;
    for (n = 0; n < 0x60; n++)
        g_workBuf2[0x10 + n] = g_workBuf[0x14 + n];

    /* SHA-1 of the key followed by the message. */
    g_pKirkBuf = g_workBuf;
    ((KirkSHA1Hdr *)g_workBuf)->dataSize = 0x80;
    for (n = 0; n < 0x10; n++)
        g_workBuf[4 + n] = g_pcactAuth1Key[n];
    for (n = 0; n < 0x70; n++)
        g_workBuf[0x14 + n] = g_workBuf2[n];
    if (sceUtilsBufferCopyWithRange(g_workBuf, 0x84, g_workBuf, 0x84, KIRK_CMD_HASH_GEN_SHA1) != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_HASH;
        goto end;
    }

    for (n = 0; n < 0x10; n++)
        g_workBuf[0x14 + n] = g_workBuf[n];
    if (openpsidKirkEncrypt(g_workBuf, 0x10, 0x13) != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_ENCRYPT;
        goto end;
    }
    for (n = 0; n < 0x70; n++)
        challenge[n] = g_workBuf2[n];
    for (n = 0; n < 0x10; n++)
        challenge[0x70 + n] = g_workBuf[0x14 + n];
    ret = 0;

end:
    for (n = 0; n < 0x70; n++)
        g_workBuf2[n] = 0;
    for (n = 0; n < sizeof(g_workBuf); n++)
        g_workBuf[n] = 0;

    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = OPENPSID_ERROR_AUTH_SEMAPHORE;

    return ret;
}

/* Subroutine scePcactAuth2BB - Address 0x00000C18 */
s32 scePcactAuth2BB(u8 *in, u8 *session, u8 *out)
{
    s32 ret = OPENPSID_ERROR_AUTH_INVALID_ARGUMENT;
    s32 diff;
    s32 i;
    s32 j;
    s32 k;
    u32 n;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0)
        return OPENPSID_ERROR_AUTH_SEMAPHORE;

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

    for (n = 0; n < 0x10; n++)
        out[n] = 0;

    /* SHA-1 of the key followed by the first 0x40 bytes of the message. */
    g_pKirkBuf = g_workBuf;
    ((KirkSHA1Hdr *)g_workBuf)->dataSize = 0x50;
    for (n = 0; n < 0x10; n++)
        g_workBuf[4 + n] = g_pcactAuth2Key[n];
    for (n = 0; n < 0x40; n++)
        g_workBuf[0x14 + n] = in[n];
    if (sceUtilsBufferCopyWithRange(g_workBuf, 0x54, g_workBuf, 0x54, KIRK_CMD_HASH_GEN_SHA1) != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_HASH;
        goto end;
    }

    for (n = 0; n < 0x10; n++)
        g_workBuf[0x14 + n] = g_workBuf[n];
    if (openpsidKirkEncrypt(g_workBuf, 0x10, 0x13) != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_ENCRYPT;
        goto end;
    }
    diff = 0;
    for (i = 0; i < 0x10; i++) {
        s8 c1 = g_workBuf[0x14 + i];
        s8 c2 = in[0x40 + i];

        if (c1 != c2) {
            diff = c1 - c2;
            break;
        }
    }
    if (diff != 0) {
        ret = OPENPSID_ERROR_AUTH_HASH_MISMATCH;
        goto end;
    }

    for (n = 0; n < 0x30; n++)
        g_workBuf[0x14 + n] = in[0x10 + n];
    for (j = 0; j < 0x30; j++)
        g_workBuf[0x14 + j] ^= g_pcactAuth2Key[j & 0xF];
    if (openpsidKirkDecrypt(g_workBuf, 0x30, 0x13) != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_DECRYPT;
        goto end;
    }
    for (k = 0; k < 0x30; k++)
        g_workBuf[k] ^= g_pcactAuth2Key[k & 0xF];

    for (n = 0; n < 8; n++)
        g_workBuf[0x10 + n] = g_workBuf[8 + n];
    for (n = 0; n < 8; n++)
        g_workBuf[0x18 + n] = g_workBuf[n];

    diff = 0;
    for (i = 0; i < 0x10; i++) {
        s8 c1 = g_workBuf[0x10 + i];
        s8 c2 = session[0x10 + i];

        if (c1 != c2) {
            diff = c1 - c2;
            break;
        }
    }
    if (diff != 0) {
        ret = OPENPSID_ERROR_AUTH_SESSION_MISMATCH;
        goto end;
    }

    for (n = 0; n < 0x10; n++)
        out[n] = session[n];
    ret = 0;

end:
    for (n = 0; n < sizeof(g_workBuf); n++)
        g_workBuf[n] = 0;

    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = OPENPSID_ERROR_AUTH_SEMAPHORE;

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
    s32 j;
    s32 k;
    u32 n;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0)
        return OPENPSID_ERROR_AUTH_SEMAPHORE;

    if (data == NULL || seed == NULL || challenge == NULL || session == NULL)
        goto end;

    for (n = 0; n < 0x80; n++)
        challenge[n] = 0;
    for (n = 0; n < 0x40; n++)
        session[n] = 0;

    if (openpsidReadConsoleIdCert(g_workBuf) != 0) {
        ret = OPENPSID_ERROR_AUTH_CONSOLE_ID;
        goto end;
    }
    for (n = 0; n < 0x10; n++)
        consoleId[n] = g_workBuf[n];

    if (sceUtilsBufferCopyWithRange(g_workBuf, KIRK_PRN_LEN, NULL, 0, KIRK_CMD_PRN_GEN) != 0) {
        ret = OPENPSID_ERROR_AUTH_PRNG;
        goto end;
    }
    for (n = 0; n < 0x10; n++)
        session[n] = g_workBuf[n];

    for (n = 0; n < 0x10; n++)
        g_workBuf[0x14 + n] = session[n];
    if (openpsidKirkDecrypt(g_workBuf, 0x10, 0x68) != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_DECRYPT;
        goto end;
    }
    for (n = 0; n < 0x10; n++)
        session[0x10 + n] = g_workBuf[n];
    session[0x20] = 0x80;

    for (n = 0; n < 0x10; n++)
        g_workBuf2[n] = g_workBuf[n];
    for (n = 0; n < 0x10; n++)
        g_workBuf2[0x10 + n] = g_mlnpsnlAuth1Data[n];

    for (n = 0; n < 0x10; n++)
        g_workBuf[0x14 + n] = consoleId[n];
    if (openpsidKirkDecrypt(g_workBuf, 0x10, 0x68) != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_DECRYPT;
        goto end;
    }
    for (n = 0; n < 0x10; n++)
        g_workBuf2[0x20 + n] = g_workBuf[n];
    for (n = 0; n < 8; n++)
        g_workBuf2[0x30 + n] = seed[n];
    for (n = 0; n < 0x20; n++)
        g_workBuf2[0x38 + n] = data[n];
    for (n = 0; n < 8; n++)
        g_workBuf2[0x58 + n] = 0;

    for (n = 0; n < 0x60; n++)
        g_workBuf[0x14 + n] = g_workBuf2[n];
    for (j = 0; j < 0x60; j++)
        g_workBuf[0x14 + j] ^= g_mlnpsnlAuth1Key[j & 0xF];
    if (openpsidKirkEncrypt(g_workBuf, 0x60, 0x13) != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_ENCRYPT;
        goto end;
    }
    for (k = 0; k < 0x60; k++)
        g_workBuf[0x14 + k] ^= g_mlnpsnlAuth1Key[k & 0xF];

    g_workBuf2[0] = 0x20;
    g_workBuf2[1] = 1;
    g_workBuf2[2] = 0x80;
    for (n = 0; n < 9; n++)
        g_workBuf2[3 + n] = 0;
    g_workBuf2[12] = 0;
    g_workBuf2[13] = 0;
    g_workBuf2[14] = 0;
    g_workBuf2[15] = 0;
    for (n = 0; n < 0x60; n++)
        g_workBuf2[0x10 + n] = g_workBuf[0x14 + n];

    /* SHA-1 of the key followed by the message. */
    g_pKirkBuf = g_workBuf;
    ((KirkSHA1Hdr *)g_workBuf)->dataSize = 0x80;
    for (n = 0; n < 0x10; n++)
        g_workBuf[4 + n] = g_mlnpsnlAuth1Key[n];
    for (n = 0; n < 0x70; n++)
        g_workBuf[0x14 + n] = g_workBuf2[n];
    if (sceUtilsBufferCopyWithRange(g_workBuf, 0x84, g_workBuf, 0x84, KIRK_CMD_HASH_GEN_SHA1) != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_HASH;
        goto end;
    }

    for (n = 0; n < 0x10; n++)
        g_workBuf[0x14 + n] = g_workBuf[n];
    if (openpsidKirkEncrypt(g_workBuf, 0x10, 0x13) != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_ENCRYPT;
        goto end;
    }
    for (n = 0; n < 0x70; n++)
        challenge[n] = g_workBuf2[n];
    for (n = 0; n < 0x10; n++)
        challenge[0x70 + n] = g_workBuf[0x14 + n];
    ret = 0;

end:
    for (n = 0; n < 0x70; n++)
        g_workBuf2[n] = 0;
    for (n = 0; n < sizeof(g_workBuf); n++)
        g_workBuf[n] = 0;

    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = OPENPSID_ERROR_AUTH_SEMAPHORE;

    return ret;
}

/* Subroutine sceMlnpsnlAuth2BB - Address 0x00001514 */
s32 sceMlnpsnlAuth2BB(u8 *in, u8 *session, u8 *out)
{
    s32 ret = OPENPSID_ERROR_AUTH_INVALID_ARGUMENT;
    s32 diff;
    s32 i;
    s32 j;
    s32 k;
    u32 n;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0)
        return OPENPSID_ERROR_AUTH_SEMAPHORE;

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

    for (n = 0; n < 0x10; n++)
        out[n] = 0;

    /* SHA-1 of the key followed by the first 0x40 bytes of the message. */
    g_pKirkBuf = g_workBuf;
    ((KirkSHA1Hdr *)g_workBuf)->dataSize = 0x50;
    for (n = 0; n < 0x10; n++)
        g_workBuf[4 + n] = g_mlnpsnlAuth2Key[n];
    for (n = 0; n < 0x40; n++)
        g_workBuf[0x14 + n] = in[n];
    if (sceUtilsBufferCopyWithRange(g_workBuf, 0x54, g_workBuf, 0x54, KIRK_CMD_HASH_GEN_SHA1) != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_HASH;
        goto end;
    }

    for (n = 0; n < 0x10; n++)
        g_workBuf[0x14 + n] = g_workBuf[n];
    if (openpsidKirkEncrypt(g_workBuf, 0x10, 0x13) != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_ENCRYPT;
        goto end;
    }
    diff = 0;
    for (i = 0; i < 0x10; i++) {
        s8 c1 = g_workBuf[0x14 + i];
        s8 c2 = in[0x40 + i];

        if (c1 != c2) {
            diff = c1 - c2;
            break;
        }
    }
    if (diff != 0) {
        ret = OPENPSID_ERROR_AUTH_HASH_MISMATCH;
        goto end;
    }

    for (n = 0; n < 0x30; n++)
        g_workBuf[0x14 + n] = in[0x10 + n];
    for (j = 0; j < 0x30; j++)
        g_workBuf[0x14 + j] ^= g_mlnpsnlAuth2Key[j & 0xF];
    if (openpsidKirkDecrypt(g_workBuf, 0x30, 0x13) != 0) {
        ret = OPENPSID_ERROR_AUTH_KIRK_DECRYPT;
        goto end;
    }
    for (k = 0; k < 0x30; k++)
        g_workBuf[k] ^= g_mlnpsnlAuth2Key[k & 0xF];

    for (n = 0; n < 8; n++)
        g_workBuf[0x10 + n] = g_workBuf[8 + n];
    for (n = 0; n < 8; n++)
        g_workBuf[0x18 + n] = g_workBuf[n];

    diff = 0;
    for (i = 0; i < 0x10; i++) {
        s8 c1 = g_workBuf[0x10 + i];
        s8 c2 = session[0x10 + i];

        if (c1 != c2) {
            diff = c1 - c2;
            break;
        }
    }
    if (diff != 0) {
        ret = OPENPSID_ERROR_AUTH_SESSION_MISMATCH;
        goto end;
    }

    for (n = 0; n < 0x10; n++)
        out[n] = session[n];
    ret = 0;

end:
    for (n = 0; n < sizeof(g_workBuf); n++)
        g_workBuf[n] = 0;

    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = OPENPSID_ERROR_AUTH_SEMAPHORE;

    return ret;
}

static s32 openpsidMakeM1(u8 *m1, s32 mode);

/* Subroutine sceOpenPSIDGetM1WithDiscID - Address 0x000018B4 */
s32 sceOpenPSIDGetM1WithDiscID(u8 *discId, u8 *m1)
{
    s32 oldK1 = pspShiftK1();
    s32 ret = SCE_ERROR_PRIV_REQUIRED;
    u32 n;

    if (pspK1StaBufOk(discId, 9) && pspK1StaBufOk(m1, 0x100)) {
        ret = OPENPSID_ERROR_M1_SEMAPHORE;
        if (sceKernelWaitSema(g_semaId, 1, NULL) == 0) {
            if (discId != NULL) {
                for (n = 0; n < 9; n++)
                    g_discId[n] = discId[n];
                g_hasDiscId = 1;
            } else {
                for (n = 0; n < 9; n++)
                    g_discId[n] = 0;
                g_hasDiscId = 0;
            }

            ret = openpsidMakeM1(m1, 1);

            for (n = 0; n < 9; n++)
                g_discId[n] = 0;
            g_hasDiscId = 0;

            if (sceKernelSignalSema(g_semaId, 1) != 0)
                ret = OPENPSID_ERROR_M1_SEMAPHORE;
        }
    }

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
    u32 fuse90;
    u32 fuse94;
    s32 j;
    s32 k;
    u32 n;

    if (m1 == NULL)
        goto end;

    for (n = 0; n < 0x100; n++)
        m1[n] = 0;

    ret = openpsidReadConsoleIdCert(g_workBuf);
    if (ret != 0)
        goto end;

    for (n = 0; n < 0x60; n++)
        g_workBuf2[0x14 + n] = g_workBuf[n];
    for (n = 0; n < 0x20; n++)
        seed[n] = g_workBuf[0x88 + n];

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
            for (n = 0; n < 9; n++)
                g_workBuf2[0x74 + n] = g_discId[n];
            for (n = 0; n < 16; n++)
                umdData[n] = info->umd_data_string[n];
        } else {
            for (n = 0; n < 9; n++)
                g_workBuf2[0x74 + n] = 0;
        }
    } else {
        if (info->flags & 0x100) {
            hasData = 1;
            for (n = 0; n < 9; n++)
                g_workBuf2[0x74 + n] = info->param_product_string[n];
        } else {
            for (n = 0; n < 9; n++)
                g_workBuf2[0x74 + n] = 0;
        }
    }

    for (n = 0; n < 7; n++)
        g_workBuf2[0x7D + n] = 0;

    /* Fuse ID, big endian. */
    fuse90 = *(vu32 *)0xBC100090;
    fuse94 = *(vu32 *)0xBC100094;
    g_workBuf2[0x84] = fuse94 >> 24;
    g_workBuf2[0x85] = fuse94 >> 16;
    g_workBuf2[0x86] = fuse94 >> 8;
    g_workBuf2[0x87] = fuse94;
    g_workBuf2[0x88] = fuse90 >> 24;
    g_workBuf2[0x89] = fuse90 >> 16;
    g_workBuf2[0x8A] = fuse90 >> 8;
    g_workBuf2[0x8B] = fuse90;

    for (n = 0; n < 8; n++)
        g_workBuf2[0x8C + n] = 0;

    if (hasData) {
        if (sceKernelGetQTGP3((char *)qtgp3) != 0) {
            ret = OPENPSID_ERROR_M1_QTGP3;
            goto end;
        }
        /* The bytes 6-10 of QTGP3, shifted by two bits. */
        qtgp = ((qtgp3[10] << 2 | qtgp3[9] >> 6) << 24) | ((qtgp3[9] << 2 | qtgp3[8] >> 6) << 16)
            | ((qtgp3[8] << 2 | qtgp3[7] >> 6) << 8) | (qtgp3[7] << 2 | qtgp3[6] >> 6);
        for (n = 0; n < 4; n++)
            g_workBuf2[0x94 + n] = ((u8 *)&qtgp)[n];
    } else {
        for (n = 0; n < 4; n++)
            g_workBuf2[0x94 + n] = 0;
    }

    if (hasData) {
        if (sceKernelGetQTGP2((char *)qtgp2) != 0) {
            ret = OPENPSID_ERROR_M1_QTGP2;
            goto end;
        }
        for (n = 0; n < 4; n++)
            g_workBuf2[0x98 + n] = qtgp2[n];
    } else {
        for (n = 0; n < 4; n++)
            g_workBuf2[0x98 + n] = 0;
    }

    sceKernelCpuResumeIntr(intr);

    if (sceRtc_driver_CEEF238F(&tick) != 0) {
        ret = OPENPSID_ERROR_M1_RTC;
        goto end;
    }
    /* Milliseconds since 1970-01-01. */
    ms = (tick - 62135596800000000ULL) / 1000;
    for (n = 0; n < 8; n++)
        g_workBuf2[0x9C + n] = ((u8 *)&ms)[n];

    if (mode == 1) {
        /* umdData is not set without a disc ID (as in the original). */
        for (n = 0; n < 5; n++)
            g_workBuf2[0x7D + n] = umdData[n];
        for (n = 0; n < 5; n++)
            g_workBuf2[0x8C + n] = umdData[5 + n];
    }

    if (openpsidKirkDecrypt(g_workBuf2, 0x90, 0x68) != 0) {
        ret = OPENPSID_ERROR_M1_KIRK_DECRYPT;
        goto end;
    }
    if (sceUtilsBufferCopyWithRange(g_workBuf + 0x14, KIRK_PRN_LEN, NULL, 0, KIRK_CMD_PRN_GEN) != 0) {
        ret = OPENPSID_ERROR_M1_PRNG;
        goto end;
    }
    for (n = 0; n < 0x90; n++)
        g_workBuf[0x24 + n] = g_workBuf2[n];

    for (j = 0; j < 0xA0; j++)
        g_workBuf[0x14 + j] ^= g_m1Key[j & 0xF];
    if (openpsidKirkEncrypt(g_workBuf, 0xA0, 0x13) != 0) {
        ret = OPENPSID_ERROR_M1_KIRK_ENCRYPT;
        goto end;
    }
    for (k = 0; k < 0xA0; k++)
        g_workBuf[0x14 + k] ^= g_m1Key[k & 0xF];

    /* SHA-1 over key, magic, 4 zero bytes and the encrypted data. */
    g_pKirkBuf = g_workBuf2;
    ((KirkSHA1Hdr *)g_workBuf2)->dataSize = 0xB8;
    for (n = 0; n < 0x10; n++)
        g_workBuf2[4 + n] = g_m1Key[n];
    for (n = 0; n < 4; n++)
        g_workBuf2[0x14 + n] = g_m1Magic[n];
    for (n = 0; n < 4; n++)
        g_workBuf2[0x18 + n] = 0;
    for (n = 0; n < 0xA0; n++)
        g_workBuf2[0x1C + n] = g_workBuf[0x14 + n];
    for (n = 0; n < 0xA8; n++)
        m1[n] = g_workBuf2[0x14 + n];
    if (sceUtilsBufferCopyWithRange(g_workBuf2, 0xBC, g_workBuf2, 0xBC, KIRK_CMD_HASH_GEN_SHA1) != 0) {
        ret = OPENPSID_ERROR_M1_KIRK_HASH;
        goto end;
    }

    for (n = 0; n < 0x10; n++)
        g_workBuf[0x14 + n] = g_workBuf2[n];
    if (openpsidKirkEncrypt(g_workBuf, 0x10, 0x13) != 0) {
        ret = OPENPSID_ERROR_M1_KIRK_ENCRYPT;
        goto end;
    }
    for (n = 0; n < 0x10; n++)
        m1[0xA8 + n] = g_workBuf[0x14 + n];

    for (n = 0; n < 0x10; n++)
        g_workBuf[0x14 + n] = g_workBuf2[n];
    if (openpsidKirkEncrypt(g_workBuf, 0x10, 0x14) != 0) {
        ret = OPENPSID_ERROR_M1_KIRK_ENCRYPT;
        goto end;
    }
    for (n = 0; n < 0x10; n++)
        m1[0xB8 + n] = g_workBuf[0x14 + n];

    for (n = 0; n < 0x10; n++)
        g_workBuf[0x14 + n] = g_workBuf2[n];
    if (openpsidKirkEncryptFuse(g_workBuf, 0x10) != 0) {
        ret = OPENPSID_ERROR_M1_KIRK_ENCRYPT_FUSE;
        goto end;
    }
    for (n = 0; n < 0x10; n++)
        m1[0xC8 + n] = g_workBuf[0x14 + n];

    /* ECDSA signature: private key (from the certificate) followed by the hash. */
    for (n = 0; n < 0x20; n++)
        g_workBuf[n] = seed[n];
    for (n = 0; n < KIRK_SHA1_DIGEST_LEN; n++)
        g_workBuf[0x20 + n] = g_workBuf2[n];
    if (sceUtilsBufferCopyWithRange(g_workBuf, 0x34, g_workBuf, 0x34, KIRK_CMD_SIG_GEN_ECDSA) != 0) {
        ret = OPENPSID_ERROR_M1_KIRK_SIGN;
        goto end;
    }
    for (n = 0; n < KIRK_ECDSA_SIG_LEN; n++)
        m1[0xD8 + n] = g_workBuf[n];

    ret = 2;
    if (hasData)
        ret = 1;

end:
    for (n = 0; n < sizeof(g_workBuf2); n++)
        g_workBuf2[n] = 0;
    for (n = 0; n < sizeof(g_workBuf); n++)
        g_workBuf[n] = 0;

    return ret;
}
