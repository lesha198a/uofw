/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceMemab: mutual authentication (ECDSA/ECDH through the KIRK engine, with the certificate of the ID storage),
 * encryption and MAC of the data exchanged afterwards, and a simple 16 byte block cipher.
 */

#include <common_imp.h>
#include <crypto/kirk.h>
#include <idstorage.h>
#include <memab_kernel.h>
#include <memlmd.h>
#include <threadman_kernel.h>

SCE_MODULE_INFO("sceMemab", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 3);
SCE_SDK_VERSION(0x06060002); /* 0x2DCC */

/* .bss, in address order. */
static s32 g_isInit;                                        /* 0x2E40 */
static u64 g_sessionCount;                                  /* 0x2E48 */
static u8 g_sessionKey[0x20] __attribute__((aligned(64)));  /* 0x2E80 */
static SceUID g_sessionSema;                                /* 0x2EA0 */
static u8 g_keyPair[0x3C] __attribute__((aligned(64)));     /* 0x2EC0: private key (0x14), public key (0x28) */
static u8 g_cert[KIRK_CERT_LEN] __attribute__((aligned(64)));   /* 0x2F00 */
static u8 g_sha1Buf[0x78] __attribute__((aligned(64)));     /* 0x2FC0: length (4), up to 0x74 bytes of data */
static u8 g_multiplyBuf[0x3C] __attribute__((aligned(64))); /* 0x3040 */
static u8 g_verifyBuf[0x64] __attribute__((aligned(64)));   /* 0x3080 */
static u8 g_signBuf[0x34] __attribute__((aligned(64)));     /* 0x3100 */
static u8 g_workBuf[0x938] __attribute__((aligned(64)));    /* 0x3140 */
static SceUID g_blockSema;                                  /* 0x3A78 */
static u8 g_cryptBuf[0x414] __attribute__((aligned(64)));   /* 0x3A80 */

/* .data: not static, so the pointers are loaded at run time as in the original (0x2E0C is never used). */
u8 *g_pSha1Buf = g_sha1Buf;                                 /* 0x2E00 */
u8 *g_pWorkBuf = g_workBuf;                                 /* 0x2E04 */
u8 *g_pCryptBuf = g_cryptBuf;                               /* 0x2E08 */
u8 *g_pCryptData0 = g_cryptBuf + 0x14;                      /* 0x2E0C */
u8 *g_pCryptData = g_cryptBuf + 0x14;                       /* 0x2E10 */

/* 8 bytes copied as two words */
typedef struct {
    u32 word[2];
} MemabBlock64;

/* Macros: with inline functions, which copy their arguments first, the code differs from the original. */
#define memabMemcpy(dst, src, n) \
    do { \
        u32 _i; \
        for (_i = 0; _i < (n); _i++) \
            (dst)[_i] = (src)[_i]; \
    } while (0)

#define memabMemclr(dst, n) \
    do { \
        u32 _i; \
        for (_i = 0; _i < (n); _i++) \
            (dst)[_i] = 0; \
    } while (0)

#define MEMAB_MAX(a, b) ((a) > (b) ? (a) : (b))

static inline s32 memabMemcmp(const void *a, const void *b, s32 n)
{
    const s8 *p1 = a;
    const s8 *p2 = b;
    s32 diff = 0;
    s32 i;

    for (i = 0; i < n; i++) {
        s8 c1 = *p1++;
        s8 c2 = *p2++;
        if (c1 != c2) {
            diff = c1 - c2;
            break;
        }
    }
    return diff;
}

/* Counters are stored little endian and may be unaligned. */
static inline u64 memabGetCount(const u8 *p)
{
    return ((u64)p[7] << 56) | ((u64)p[6] << 48) | ((u64)p[5] << 40) | ((u64)p[4] << 32) | ((u64)p[3] << 24)
        | ((u64)p[2] << 16) | ((u64)p[1] << 8) | (u64)p[0];
}

static inline void memabSetCount(u8 *p, u64 count)
{
    p[0] = count;
    p[1] = count >> 8;
    p[2] = count >> 16;
    p[3] = count >> 24;
    p[4] = count >> 32;
    p[5] = count >> 40;
    p[6] = count >> 48;
    p[7] = count >> 56;
}

/* Subroutine memabBuildContext - Address 0x00000000 */
static void memabBuildContext(u8 *pDst, const u8 *src1, u32 len1, const u8 *src2, u32 len2, const u8 *src3, u32 len3,
                              const u8 *src4, u32 len4)
{
    u8 *p = pDst;

    memabMemcpy(p, src1, len1);
    p += len1;
    memabMemcpy(p, src2, len2);
    p += len2;
    memabMemcpy(p, src3, len3);
    p += len3;
    memabMemcpy(p, src4, len4);
    p += len4;
    memabMemclr(p, SCE_MEMAB_CONTEXT_SIZE - (len1 + len2 + len3 + len4));
}

/* Subroutine memabSha1 - Address 0x000000E4 */
static s32 memabSha1(u8 *pBuf, const u8 *src1, u32 len1, const u8 *src2, u32 len2, const u8 *src3, u32 len3)
{
    u8 *p;

    *(u32 *)pBuf = len1 + len2 + len3;
    p = pBuf + 4;
    memabMemcpy(p, src1, len1);
    p += len1;
    memabMemcpy(p, src2, len2);
    p += len2;
    memabMemcpy(p, src3, len3);
    if (sceUtilsBufferCopyWithRange(pBuf, MEMAB_MAX(len1 + len2 + len3 + 4, KIRK_SHA1_DIGEST_LEN), pBuf,
            MEMAB_MAX(len1 + len2 + len3 + 4, KIRK_SHA1_DIGEST_LEN), KIRK_CMD_HASH_GEN_SHA1) != 0)
        return SCE_MEMAB_ERROR_KIRK_SHA1;
    return 0;
}

/* Subroutine memabEcdsaVerify - Address 0x000001B8 */
static s32 memabEcdsaVerify(u8 *pBuf, const u8 *pPubKey, const u8 *pHash, const u8 *pSig)
{
    u8 *p = pBuf;

    memabMemcpy(p, pPubKey, KIRK_ECDSA_PUBLIC_KEY_LEN);
    p += KIRK_ECDSA_PUBLIC_KEY_LEN;
    memabMemcpy(p, pHash, KIRK_ECDSA_SRC_DATA_LEN);
    p += KIRK_ECDSA_SRC_DATA_LEN;
    memabMemcpy(p, pSig, KIRK_ECDSA_SIG_LEN);
    if (sceUtilsBufferCopyWithRange(NULL, 0, pBuf, 0x64, KIRK_CMD_SIG_VER_ECDSA) != 0)
        return SCE_MEMAB_ERROR_KIRK_SIG_VERIFY;
    return 0;
}

/* Subroutine memabReadCert - Address 0x0000025C */
static s32 memabReadCert(u8 *pCert)
{
    if (sceIdStorageLookup(0x100, 0xF0, pCert, KIRK_CERT_LEN) < 0
        && sceIdStorageLookup(0x120, 0xF0, pCert, KIRK_CERT_LEN) < 0)
        return SCE_MEMAB_ERROR_NO_CERT;
    if (sceUtilsBufferCopyWithRange(NULL, 0, pCert, KIRK_CERT_LEN, KIRK_CMD_CERT_VER) != 0)
        return SCE_MEMAB_ERROR_CERT_VERIFY;
    return 0;
}

/* Subroutine memabEncryptMessage - Address 0x000002E0 */
static s32 memabEncryptMessage(u8 *pBuf, u32 seed, const u8 *src1, u32 len1, const u8 *src2, u32 len2,
                               const u8 *src3, u32 len3, const u8 *src4, u32 len4, const u8 *src5, u32 len5,
                               const u8 *src6, u32 len6)
{
    KirkAESHeader *hdr = (KirkAESHeader *)pBuf;
    u32 size = (len1 + len2 + len3 + len4 + len5 + len6 + 0x1F) & ~0xF;
    u8 *p;
    u32 i;

    if (sceUtilsBufferCopyWithRange(pBuf, KIRK_PRN_LEN, NULL, 0, KIRK_CMD_PRN_GEN) != 0)
        return SCE_MEMAB_ERROR_KIRK_RANDOM;
    p = pBuf + sizeof(KirkAESHeader);
    /* The low byte of each of 8 words. Only the first 5 are random: the buffer has 0x14 random bytes, words 5 and 6
       read back bytes 0 and 4 written by this loop, word 7 is old buffer content. The original does the same. */
    for (i = 0; i < 8; i++)
        p[i] = ((u32 *)pBuf)[i];
    p += 8;
    memabMemclr(p, 8);
    p += 8;
    hdr->mode = KIRK_CMD_ENCRYPT_AES_CBC_IV_NONE;
    hdr->keyIndex = seed;
    hdr->unk4 = 0;
    hdr->unk8 = 0;
    hdr->dataSize = size;
    memabMemcpy(p, src1, len1);
    p += len1;
    memabMemcpy(p, src2, len2);
    p += len2;
    memabMemcpy(p, src3, len3);
    p += len3;
    memabMemcpy(p, src4, len4);
    p += len4;
    memabMemcpy(p, src5, len5);
    p += len5;
    memabMemcpy(p, src6, len6);
    if (sceUtilsBufferCopyWithRange(pBuf, size + sizeof(KirkAESHeader), pBuf, size + sizeof(KirkAESHeader),
                                    KIRK_CMD_ENCRYPT_AES_CBC_IV_NONE) != 0)
        return SCE_MEMAB_ERROR_KIRK_AES;
    return 0;
}

/* Subroutine memabAesEncrypt - Address 0x00000534 */
static s32 memabAesEncrypt(u8 *pBuf, u32 size, u32 seed)
{
    KirkAESHeader *hdr = (KirkAESHeader *)pBuf;
    s32 ret = 0;

    hdr->mode = KIRK_CMD_ENCRYPT_AES_CBC_IV_NONE;
    hdr->keyIndex = seed;
    hdr->unk4 = 0;
    hdr->unk8 = 0;
    hdr->dataSize = size;
    if (sceUtilsBufferCopyWithRange(pBuf, size + sizeof(KirkAESHeader), pBuf, size + sizeof(KirkAESHeader),
                                    KIRK_CMD_ENCRYPT_AES_CBC_IV_NONE) != 0)
        ret = SCE_MEMAB_ERROR_KIRK_AES;
    return ret;
}

/* Subroutine memabAesDecrypt - Address 0x00000580 */
static s32 memabAesDecrypt(u8 *pBuf, u32 size, u32 seed)
{
    KirkAESHeader *hdr = (KirkAESHeader *)pBuf;

    hdr->mode = 5; /* decrypt */
    hdr->keyIndex = seed;
    hdr->unk4 = 0;
    hdr->unk8 = 0;
    hdr->dataSize = size;
    if (sceUtilsBufferCopyWithRange(pBuf, size + sizeof(KirkAESHeader), pBuf, size + sizeof(KirkAESHeader),
                                    KIRK_CMD_DECRYPT_AES_CBC_IV_NONE) != 0)
        return SCE_MEMAB_ERROR_KIRK_AES;
    return 0;
}

/* Subroutine memabDecryptMessage - Address 0x000005D0 */
static s32 memabDecryptMessage(u8 *pBuf, u32 seed, const u8 *pSrc, u32 size)
{
    memabMemcpy(pBuf + sizeof(KirkAESHeader), pSrc, size);
    return memabAesDecrypt(pBuf, size, seed);
}

/* Subroutine memabCryptKeyStream - Address 0x00000620 */
static s32 memabCryptKeyStream(u8 *pBuf, u32 size, u64 *pCount, const u32 *pNonce)
{
    const MemabBlock64 *pOddNonce = (const MemabBlock64 *)&pNonce[2];
    MemabBlock64 *block;
    u32 off;

    for (off = sizeof(KirkAESHeader); off < size + sizeof(KirkAESHeader); off += KIRK_AES_BLOCK_LEN) {
        block = (MemabBlock64 *)(pBuf + off);
        *block = *(MemabBlock64 *)pCount;
        if (*pCount % 2 == 0) {
            block++;
            *block = *(const MemabBlock64 *)&pNonce[0];
        } else {
            block++;
            *block = *pOddNonce;
        }
        (*pCount)++;
    }
    return memabAesDecrypt(pBuf, size, 0x44);
}

/* Subroutine memabSealData - Address 0x000006E0 */
static s32 memabSealData(u8 *pBuf, u8 *pData, u32 size, u64 *pCount, const u8 *pKey, u8 *pTrailer, s32 doCrypt)
{
    s32 ret;
    u32 i;

    pTrailer[0] = *pCount;
    pTrailer[1] = *pCount >> 8;
    pTrailer[2] = *pCount >> 16;
    pTrailer[3] = *pCount >> 24;
    pTrailer[4] = *pCount >> 32;
    pTrailer[5] = *pCount >> 40;
    pTrailer[6] = *pCount >> 48;
    pTrailer[7] = *pCount >> 56;
    memabMemclr(pTrailer + 8, 8);
    if (doCrypt != 0) {
        if (size == 0)
            return SCE_MEMAB_ERROR_INVALID_SIZE;
        ret = memabCryptKeyStream(pBuf, size, pCount, (const u32 *)pKey);
        if (ret != 0)
            return ret;
        for (i = 0; i < size >> 2; i++)
            ((u32 *)pData)[i] ^= ((u32 *)pBuf)[i];
    }
    ret = memabSha1(pBuf, pKey, 0x14, pTrailer, 0x10, pData, size);
    if (ret != 0)
        return ret;
    memabMemcpy(pTrailer + 0x10, pBuf, 0x10);
    return 0;
}

/* Subroutine memabOpenData - Address 0x0000089C */
static s32 memabOpenData(u8 *pBuf, u8 *pData, u32 size, u64 *pCount, u64 *pLastCount, const u8 *pKey, u8 *pTrailer,
                         s32 doCrypt, s32 checkCount)
{
    s32 ret;
    u32 i;

    ret = memabSha1(pBuf, pKey, 0x14, pTrailer, 0x10, pData, size);
    if (ret != 0)
        return ret;
    if (memabMemcmp(pBuf, pTrailer + 0x10, 0x10) != 0)
        return SCE_MEMAB_ERROR_INVALID_MAC;
    if (checkCount != 0 && *pCount < *pLastCount)
        return SCE_MEMAB_ERROR_OLD_COUNT;
    if (doCrypt != 0) {
        if (size == 0)
            return SCE_MEMAB_ERROR_INVALID_SIZE;
        ret = memabCryptKeyStream(pBuf, size, pCount, (const u32 *)pKey);
        if (ret != 0)
            return ret;
        for (i = 0; i < size >> 2; i++)
            ((u32 *)pData)[i] ^= ((u32 *)pBuf)[i];
    }
    return 0;
}

/* Subroutine module_start - Address 0x00000A1C */
s32 module_start(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    g_sessionSema = sceKernelCreateSema("SceMemab1", 0, 1, 1, NULL);
    if (g_sessionSema <= 0)
        return SCE_KERNEL_NO_RESIDENT;
    g_blockSema = sceKernelCreateSema("SceMemab2", 0, 1, 1, NULL);
    if (g_blockSema <= 0) {
        sceKernelDeleteSema(g_sessionSema);
        return SCE_KERNEL_NO_RESIDENT;
    }
    return SCE_KERNEL_RESIDENT;
}

/* Subroutine module_stop - Address 0x00000AA8 */
s32 module_stop(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    SceUInt timeout = 5000000;

    if (sceKernelWaitSema(g_sessionSema, 1, &timeout) != 0)
        return SCE_KERNEL_STOP_FAIL;
    if (sceKernelWaitSema(g_blockSema, 1, &timeout) != 0)
        return SCE_KERNEL_STOP_FAIL;
    sceKernelDeleteSema(g_sessionSema);
    sceKernelDeleteSema(g_blockSema);
    return SCE_KERNEL_STOP_SUCCESS;
}

/* Subroutine sceMemab_driver_6DD7339A - Address 0x00000B2C */
s32 sceMemab_driver_6DD7339A(void)
{
    s32 ret;

    if (sceKernelWaitSema(g_sessionSema, 1, NULL) != 0)
        return SCE_MEMAB_ERROR_SEMAPHORE;
    ret = 0;
    if (!g_isInit) {
        g_sessionCount = 0;
        if (sceUtilsBufferCopyWithRange(g_sessionKey, KIRK_PRN_LEN, NULL, 0, KIRK_CMD_PRN_GEN) != 0)
            ret = SCE_MEMAB_ERROR_KIRK_RANDOM;
        else
            g_isInit = 1;
    }
    if (sceKernelSignalSema(g_sessionSema, 1) != 0)
        ret = SCE_MEMAB_ERROR_SEMAPHORE;
    return ret;
}

/* Subroutine sceMemab_driver_D57856A7 - Address 0x00000BE4 */
s32 sceMemab_driver_D57856A7(void)
{
    s32 ret;

    if (sceKernelWaitSema(g_sessionSema, 1, NULL) != 0)
        return SCE_MEMAB_ERROR_SEMAPHORE;
    ret = 0;
    if (g_isInit) {
        memabMemclr(g_sessionKey, sizeof(g_sessionKey));
        g_isInit = 0;
        g_sessionCount = 0;
    }
    if (sceKernelSignalSema(g_sessionSema, 1) != 0)
        ret = SCE_MEMAB_ERROR_SEMAPHORE;
    return ret;
}

/* Subroutine sceMemab_driver_4B54EAAD - Address 0x00000C8C */
s32 sceMemab_driver_4B54EAAD(u8 *pCtx, u8 *pMsg1Out)
{
    s32 ret;
    u32 i;

    if (sceKernelWaitSema(g_sessionSema, 1, NULL) != 0)
        return SCE_MEMAB_ERROR_SEMAPHORE;
    if (!g_isInit) {
        ret = SCE_MEMAB_ERROR_NOT_INITIALIZED;
    } else {
        ret = memabReadCert(g_cert);
        if (ret == 0) {
            if (sceUtilsBufferCopyWithRange(g_keyPair, sizeof(g_keyPair), NULL, 0, KIRK_CMD_KEY_GEN_ECDSA) != 0) {
                ret = SCE_MEMAB_ERROR_KIRK_RANDOM;
            } else {
                memabBuildContext(pCtx, g_keyPair, sizeof(g_keyPair), g_cert, 0x10, NULL, 0, NULL, 0);
                ret = memabEncryptMessage(g_workBuf, 2, g_keyPair + KIRK_ECDSA_PRIVATE_KEY_LEN,
                                          KIRK_ECDSA_PUBLIC_KEY_LEN, g_cert, 0x60, NULL, 0, NULL, 0, NULL, 0, NULL, 0);
                if (ret == 0) {
                    for (i = 0; i < 0xA0; i++)
                        pMsg1Out[i] = g_pWorkBuf[sizeof(KirkAESHeader) + i];
                }
            }
        }
    }
    if (sceKernelSignalSema(g_sessionSema, 1) != 0)
        ret = SCE_MEMAB_ERROR_SEMAPHORE;
    return ret;
}

/* Subroutine sceMemab_driver_9BF0C95D - Address 0x00000DF8 */
s32 sceMemab_driver_9BF0C95D(u8 *pCtx, u8 *pMsg1, u8 *pMsg2Out)
{
    u8 buf[0x60]; /* own public key (0x28) | peer public key (0x28) | peer certificate id (0x10) */
    s32 ret;
    u32 i;

    if (sceKernelWaitSema(g_sessionSema, 1, NULL) != 0)
        return SCE_MEMAB_ERROR_SEMAPHORE;
    if (!g_isInit) {
        ret = SCE_MEMAB_ERROR_NOT_INITIALIZED;
        goto end;
    }
    ret = memabDecryptMessage(g_workBuf, 2, pMsg1, 0xA0);
    if (ret != 0)
        goto end;
    ret = memabSha1(g_sha1Buf, g_pWorkBuf + 0x38, 0x38, NULL, 0, NULL, 0);
    if (ret != 0)
        goto end;
    ret = memabReadCert(g_cert);
    if (ret != 0)
        goto end;
    if (memabEcdsaVerify(g_verifyBuf, g_cert + 0x60, g_pSha1Buf, g_pWorkBuf + 0x70) != 0) {
        ret = SCE_MEMAB_ERROR_AUTH_301;
        goto end;
    }
    if (sceUtilsBufferCopyWithRange(g_keyPair, sizeof(g_keyPair), NULL, 0, KIRK_CMD_KEY_GEN_ECDSA) != 0) {
        ret = SCE_MEMAB_ERROR_KIRK_RANDOM;
        goto end;
    }
    memabMemcpy(g_multiplyBuf, g_keyPair, KIRK_ECDSA_PRIVATE_KEY_LEN);
    memabMemcpy(g_multiplyBuf + KIRK_ECDSA_PRIVATE_KEY_LEN, g_pWorkBuf + 0x10, KIRK_ECDSA_POINT_LEN);
    if (sceUtilsBufferCopyWithRange(g_multiplyBuf, sizeof(g_multiplyBuf), g_multiplyBuf, sizeof(g_multiplyBuf),
                                    KIRK_CMD_POINT_MULTIPLICATION_ECDSA) != 0) {
        ret = SCE_MEMAB_ERROR_KIRK_MULTIPLY;
        goto end;
    }
    memabMemcpy(buf, g_keyPair + KIRK_ECDSA_PRIVATE_KEY_LEN, KIRK_ECDSA_PUBLIC_KEY_LEN);
    memabMemcpy(buf + 0x28, g_pWorkBuf + 0x10, KIRK_ECDSA_PUBLIC_KEY_LEN);
    memabMemcpy(buf + 0x50, g_pWorkBuf + 0x38, 0x10);
    ret = memabSha1(g_sha1Buf, buf, sizeof(buf), NULL, 0, NULL, 0);
    if (ret != 0)
        goto end;
    ret = memabReadCert(g_cert);
    if (ret != 0)
        goto end;
    memabMemcpy(g_signBuf, g_cert + 0x88, 0x20);
    memabMemcpy(g_signBuf + 0x20, g_pSha1Buf, KIRK_SHA1_DIGEST_LEN);
    if (sceUtilsBufferCopyWithRange(g_signBuf, sizeof(g_signBuf), g_signBuf, sizeof(g_signBuf),
                                    KIRK_CMD_SIG_GEN_ECDSA) != 0) {
        ret = SCE_MEMAB_ERROR_KIRK_SIGN;
        goto end;
    }
    ret = memabSha1(g_sha1Buf, g_multiplyBuf, 0x14, buf, sizeof(buf), NULL, 0);
    if (ret != 0)
        goto end;
    memabBuildContext(pCtx, g_pWorkBuf + 0x48, KIRK_ECDSA_PUBLIC_KEY_LEN, buf, 0x50, g_cert, 0x10,
                      g_multiplyBuf, 0x14);
    ret = memabEncryptMessage(g_workBuf, 2, buf, sizeof(buf), g_signBuf, KIRK_ECDSA_SIG_LEN, g_pSha1Buf,
                              KIRK_SHA1_DIGEST_LEN, g_cert, 0x60, NULL, 0, NULL, 0);
    if (ret != 0)
        goto end;
    for (i = 0; i < 0x110; i++)
        pMsg2Out[i] = g_pWorkBuf[sizeof(KirkAESHeader) + i];
end:
    memabMemclr(buf, sizeof(buf));
    if (sceKernelSignalSema(g_sessionSema, 1) != 0)
        ret = SCE_MEMAB_ERROR_SEMAPHORE;
    return ret;
}

/* Subroutine sceMemab_driver_C3981EE1 - Address 0x00001224 */
s32 sceMemab_driver_C3981EE1(u8 *pCtx, u8 *pMsg2, u8 *pMsg3Out)
{
    u8 buf[0x60]; /* own public key (0x28) | peer public key (0x28) | peer certificate id (0x10) */
    u8 countBytes[8];
    u8 trailer[0x20];
    u8 keyBuf[0x20];
    u64 count = 0;
    s32 ret;
    u32 i;

    if (sceKernelWaitSema(g_sessionSema, 1, NULL) != 0)
        return SCE_MEMAB_ERROR_SEMAPHORE;
    if (!g_isInit) {
        ret = SCE_MEMAB_ERROR_NOT_INITIALIZED;
        goto end;
    }
    ret = memabDecryptMessage(g_workBuf, 2, pMsg2, 0x110);
    if (ret != 0)
        goto end;
    ret = memabSha1(g_sha1Buf, g_pWorkBuf + 0xAC, 0x38, NULL, 0, NULL, 0);
    if (ret != 0)
        goto end;
    ret = memabReadCert(g_cert);
    if (ret != 0)
        goto end;
    if (memabEcdsaVerify(g_verifyBuf, g_cert + 0x60, g_pSha1Buf, g_pWorkBuf + 0xE4) != 0) {
        ret = SCE_MEMAB_ERROR_AUTH_301;
        goto end;
    }
    ret = memabSha1(g_sha1Buf, g_pWorkBuf + 0x10, 0x60, NULL, 0, NULL, 0);
    if (ret != 0)
        goto end;
    if (memabEcdsaVerify(g_verifyBuf, g_pWorkBuf + 0xBC, g_pSha1Buf, g_pWorkBuf + 0x70) != 0) {
        ret = SCE_MEMAB_ERROR_AUTH_303;
        goto end;
    }
    if (memabMemcmp(pCtx + 0x14, g_pWorkBuf + 0x38, KIRK_ECDSA_PUBLIC_KEY_LEN) != 0) {
        ret = SCE_MEMAB_ERROR_AUTH_308;
        goto end;
    }
    if (memabMemcmp(pCtx + 0x3C, g_pWorkBuf + 0x60, 0x10) != 0) {
        ret = SCE_MEMAB_ERROR_AUTH_304;
        goto end;
    }
    memabMemcpy(g_multiplyBuf, pCtx, KIRK_ECDSA_PRIVATE_KEY_LEN);
    memabMemcpy(g_multiplyBuf + KIRK_ECDSA_PRIVATE_KEY_LEN, g_pWorkBuf + 0x10, KIRK_ECDSA_POINT_LEN);
    if (sceUtilsBufferCopyWithRange(g_multiplyBuf, sizeof(g_multiplyBuf), g_multiplyBuf, sizeof(g_multiplyBuf),
                                    KIRK_CMD_POINT_MULTIPLICATION_ECDSA) != 0) {
        ret = SCE_MEMAB_ERROR_KIRK_MULTIPLY_2;
        goto end;
    }
    ret = memabSha1(g_sha1Buf, g_multiplyBuf, 0x14, g_pWorkBuf + 0x10, 0x60, NULL, 0);
    if (ret != 0)
        goto end;
    if (memabMemcmp(g_pWorkBuf + 0x98, g_pSha1Buf, KIRK_SHA1_DIGEST_LEN) != 0) {
        ret = SCE_MEMAB_ERROR_AUTH_305;
        goto end;
    }
    memabMemcpy(buf, g_pWorkBuf + 0x38, KIRK_ECDSA_PUBLIC_KEY_LEN);
    memabMemcpy(buf + 0x28, g_pWorkBuf + 0x10, KIRK_ECDSA_PUBLIC_KEY_LEN);
    memabMemcpy(buf + 0x50, g_pWorkBuf + 0xAC, 0x10);
    ret = memabSha1(g_sha1Buf, buf, sizeof(buf), NULL, 0, NULL, 0);
    if (ret != 0)
        goto end;
    ret = memabReadCert(g_cert);
    if (ret != 0)
        goto end;
    memabMemcpy(g_signBuf, g_cert + 0x88, 0x20);
    memabMemcpy(g_signBuf + 0x20, g_pSha1Buf, KIRK_SHA1_DIGEST_LEN);
    if (sceUtilsBufferCopyWithRange(g_signBuf, sizeof(g_signBuf), g_signBuf, sizeof(g_signBuf),
                                    KIRK_CMD_SIG_GEN_ECDSA) != 0) {
        ret = SCE_MEMAB_ERROR_KIRK_SIGN;
        goto end;
    }
    ret = memabSha1(g_sha1Buf, g_multiplyBuf, 0x14, buf, sizeof(buf), NULL, 0);
    if (ret != 0)
        goto end;
    memabBuildContext(pCtx, g_multiplyBuf, 0x14, NULL, 0, NULL, 0, NULL, 0);
    memabMemcpy(keyBuf, g_sessionKey, sizeof(keyBuf));
    ret = memabSealData(g_pWorkBuf, keyBuf, sizeof(keyBuf), &count, pCtx, trailer, 1);
    if (ret != 0)
        goto end;
    memabSetCount(countBytes, g_sessionCount);
    ret = memabEncryptMessage(g_workBuf, 2, buf, sizeof(buf), g_signBuf, KIRK_ECDSA_SIG_LEN, g_pSha1Buf,
                              KIRK_SHA1_DIGEST_LEN, keyBuf, sizeof(keyBuf), countBytes, sizeof(countBytes),
                              trailer, sizeof(trailer));
    if (ret != 0)
        goto end;
    for (i = 0; i < 0x100; i++)
        pMsg3Out[i] = g_pWorkBuf[sizeof(KirkAESHeader) + i];
end:
    memabMemclr(buf, sizeof(buf));
    memabMemclr(countBytes, sizeof(countBytes));
    memabMemclr(trailer, sizeof(trailer));
    memabMemclr(keyBuf, sizeof(keyBuf));
    if (sceKernelSignalSema(g_sessionSema, 1) != 0)
        ret = SCE_MEMAB_ERROR_SEMAPHORE;
    return ret;
}

/* Subroutine sceMemab_driver_23E4659B - Address 0x000018B4 */
s32 sceMemab_driver_23E4659B(u8 *pCtx, u8 *pMsg3, u8 *pMsg4Out)
{
    u8 countBytes[8];
    u8 trailer[0x20];
    u8 keyBuf[0x20];
    u64 count = 0;
    u64 lastCount = 0;
    s32 ret;
    u32 i;

    if (sceKernelWaitSema(g_sessionSema, 1, NULL) != 0)
        return SCE_MEMAB_ERROR_SEMAPHORE;
    if (!g_isInit) {
        ret = SCE_MEMAB_ERROR_NOT_INITIALIZED;
        goto end;
    }
    ret = memabDecryptMessage(g_workBuf, 2, pMsg3, 0x100);
    if (ret != 0)
        goto end;
    ret = memabSha1(g_sha1Buf, g_pWorkBuf + 0x10, 0x60, NULL, 0, NULL, 0);
    if (ret != 0)
        goto end;
    if (memabEcdsaVerify(g_verifyBuf, pCtx, g_pSha1Buf, g_pWorkBuf + 0x70) != 0) {
        ret = SCE_MEMAB_ERROR_AUTH_307;
        goto end;
    }
    if (memabMemcmp(pCtx + 0x28, g_pWorkBuf + 0x38, KIRK_ECDSA_PUBLIC_KEY_LEN) != 0) {
        ret = SCE_MEMAB_ERROR_AUTH_30D;
        goto end;
    }
    if (memabMemcmp(pCtx + 0x50, g_pWorkBuf + 0x10, KIRK_ECDSA_PUBLIC_KEY_LEN) != 0) {
        ret = SCE_MEMAB_ERROR_AUTH_308;
        goto end;
    }
    if (memabMemcmp(pCtx + 0x78, g_pWorkBuf + 0x60, 0x10) != 0) {
        ret = SCE_MEMAB_ERROR_AUTH_30E;
        goto end;
    }
    ret = memabSha1(g_sha1Buf, pCtx + 0x88, 0x14, g_pWorkBuf + 0x10, 0x60, NULL, 0);
    if (ret != 0)
        goto end;
    if (memabMemcmp(g_pSha1Buf, g_pWorkBuf + 0x98, KIRK_SHA1_DIGEST_LEN) != 0) {
        ret = SCE_MEMAB_ERROR_AUTH_309;
        goto end;
    }
    memabBuildContext(pCtx, pCtx + 0x88, 0x14, g_pWorkBuf + 0xAC, 0x20, g_pWorkBuf + 0xCC, 8, NULL, 0);
    ret = memabOpenData(g_pWorkBuf, pCtx + 0x14, 0x20, &count, &lastCount, pCtx, g_pWorkBuf + 0xD4, 1, 0);
    if (ret != 0)
        goto end;
    count = 0;
    memabMemcpy(keyBuf, g_sessionKey, sizeof(keyBuf));
    ret = memabSealData(g_pWorkBuf, keyBuf, sizeof(keyBuf), &count, pCtx, trailer, 1);
    if (ret != 0)
        goto end;
    memabSetCount(countBytes, g_sessionCount);
    ret = memabEncryptMessage(g_workBuf, 2, keyBuf, sizeof(keyBuf), countBytes, sizeof(countBytes), trailer,
                              sizeof(trailer), NULL, 0, NULL, 0, NULL, 0);
    if (ret != 0)
        goto end;
    for (i = 0; i < 0x60; i++)
        pMsg4Out[i] = g_pWorkBuf[sizeof(KirkAESHeader) + i];
end:
    memabMemclr(countBytes, sizeof(countBytes));
    memabMemclr(trailer, sizeof(trailer));
    memabMemclr(keyBuf, sizeof(keyBuf));
    if (sceKernelSignalSema(g_sessionSema, 1) != 0)
        ret = SCE_MEMAB_ERROR_SEMAPHORE;
    return ret;
}

/* Subroutine sceMemab_driver_8ABE3445 - Address 0x00001D6C */
s32 sceMemab_driver_8ABE3445(u8 *pCtx, u8 *pMsg4)
{
    u8 buf[0x60];
    u64 count = 0;
    u64 lastCount = 0;
    s32 ret;

    if (sceKernelWaitSema(g_sessionSema, 1, NULL) != 0)
        return SCE_MEMAB_ERROR_SEMAPHORE;
    if (!g_isInit) {
        ret = SCE_MEMAB_ERROR_NOT_INITIALIZED;
        goto end;
    }
    memabMemcpy(buf, pMsg4, sizeof(buf));
    ret = memabDecryptMessage(g_workBuf, 2, buf, sizeof(buf));
    if (ret != 0)
        goto end;
    memabMemcpy(buf, g_pWorkBuf + 0x10, sizeof(buf));
    memabBuildContext(pCtx, pCtx, 0x14, buf, 0x20, buf + 0x20, 8, NULL, 0);
    ret = memabOpenData(g_pWorkBuf, pCtx + 0x14, 0x20, &count, &lastCount, pCtx, buf + 0x28, 1, 0);
end:
    memabMemclr(buf, sizeof(buf));
    if (sceKernelSignalSema(g_sessionSema, 1) != 0)
        ret = SCE_MEMAB_ERROR_SEMAPHORE;
    return ret;
}

/* Subroutine sceMemab_driver_3C15BC8C - Address 0x00001EE4 */
s32 sceMemab_driver_3C15BC8C(SceMemabContext *pCtx, u8 *pData, u32 size, u8 *pTrailer, s32 doCrypt)
{
    u64 count;
    s32 ret;

    if (sceKernelWaitSema(g_sessionSema, 1, NULL) != 0)
        return SCE_MEMAB_ERROR_SEMAPHORE;
    if (!g_isInit) {
        ret = SCE_MEMAB_ERROR_NOT_INITIALIZED;
    } else if (size & 0xF) {
        ret = SCE_MEMAB_ERROR_INVALID_SIZE;
    } else if (size >= 0x911) {
        ret = SCE_MEMAB_ERROR_SIZE_TOO_LARGE;
    } else {
        count = memabGetCount(pCtx->sendCount);
        ret = memabSealData(g_pWorkBuf, pData, size, &count, pCtx->key, pTrailer, doCrypt);
        if (ret == 0)
            memabSetCount(pCtx->sendCount, count);
    }
    if (sceKernelSignalSema(g_sessionSema, 1) != 0)
        ret = SCE_MEMAB_ERROR_SEMAPHORE;
    return ret;
}

/* Subroutine sceMemab_driver_D47A50B1 - Address 0x00002100 */
s32 sceMemab_driver_D47A50B1(SceMemabContext *pCtx, u8 *pData, u32 size, u8 *pTrailer, s32 doCrypt, s32 checkCount)
{
    u64 count;
    u64 lastCount;
    s32 ret;

    if (sceKernelWaitSema(g_sessionSema, 1, NULL) != 0)
        return SCE_MEMAB_ERROR_SEMAPHORE;
    if (!g_isInit) {
        ret = SCE_MEMAB_ERROR_NOT_INITIALIZED;
    } else if (size & 0xF) {
        ret = SCE_MEMAB_ERROR_INVALID_SIZE;
    } else if (size >= 0x911) {
        ret = SCE_MEMAB_ERROR_SIZE_TOO_LARGE;
    } else {
        count = memabGetCount(pTrailer);
        lastCount = memabGetCount(pCtx->recvCount);
        ret = memabOpenData(g_pWorkBuf, pData, size, &count, &lastCount, pCtx->key, pTrailer, doCrypt, checkCount);
        if (ret == 0 && checkCount != 0)
            memabSetCount(pCtx->recvCount, count);
    }
    if (sceKernelSignalSema(g_sessionSema, 1) != 0)
        ret = SCE_MEMAB_ERROR_SEMAPHORE;
    return ret;
}

/* Subroutine sceMemab_driver_F742F283 - Address 0x000023E4 */
s32 sceMemab_driver_F742F283(u8 *pData, u32 size, u8 *pTrailer, s32 doCrypt)
{
    u64 count;
    s32 ret;

    if (sceKernelWaitSema(g_sessionSema, 1, NULL) != 0)
        return SCE_MEMAB_ERROR_SEMAPHORE;
    if (!g_isInit) {
        ret = SCE_MEMAB_ERROR_NOT_INITIALIZED;
    } else if (size & 0xF) {
        ret = SCE_MEMAB_ERROR_INVALID_SIZE;
    } else if (size >= 0x911) {
        ret = SCE_MEMAB_ERROR_SIZE_TOO_LARGE;
    } else {
        count = g_sessionCount;
        ret = memabSealData(g_pWorkBuf, pData, size, &count, g_sessionKey, pTrailer, doCrypt);
        if (ret == 0)
            g_sessionCount = count;
    }
    if (sceKernelSignalSema(g_sessionSema, 1) != 0)
        ret = SCE_MEMAB_ERROR_SEMAPHORE;
    return ret;
}

/* Subroutine sceMemab_driver_CB5D3916 - Address 0x000024F4 */
s32 sceMemab_driver_CB5D3916(SceMemabContext *pCtx, u8 *pData, u32 size, u8 *pTrailer, s32 doCrypt, s32 checkCount)
{
    u64 count;
    u64 lastCount;
    s32 ret;

    if (sceKernelWaitSema(g_sessionSema, 1, NULL) != 0)
        return SCE_MEMAB_ERROR_SEMAPHORE;
    if (!g_isInit) {
        ret = SCE_MEMAB_ERROR_NOT_INITIALIZED;
    } else if (size & 0xF) {
        ret = SCE_MEMAB_ERROR_INVALID_SIZE;
    } else if (size >= 0x911) {
        ret = SCE_MEMAB_ERROR_SIZE_TOO_LARGE;
    } else {
        count = memabGetCount(pTrailer);
        lastCount = memabGetCount(pCtx->recvCount2);
        ret = memabOpenData(g_pWorkBuf, pData, size, &count, &lastCount, pCtx->key2, pTrailer, doCrypt, checkCount);
        if (ret == 0 && checkCount != 0)
            memabSetCount(pCtx->recvCount2, count);
    }
    if (sceKernelSignalSema(g_sessionSema, 1) != 0)
        ret = SCE_MEMAB_ERROR_SEMAPHORE;
    return ret;
}

/* Subroutine sceMemab_driver_9DE8C8CD - Address 0x000027D8 */
s32 sceMemab_driver_9DE8C8CD(u32 *pKey, u8 *pData, u32 size)
{
    u32 numBlocks = size >> 4;
    s32 ret;
    u32 i;

    if (sceKernelWaitSema(g_blockSema, 1, NULL) != 0)
        return SCE_MEMAB_ERROR_SEMAPHORE;
    if ((size & 0xF) || size == 0) {
        ret = SCE_MEMAB_ERROR_INVALID_SIZE;
    } else if (size >= 0x401) {
        ret = SCE_MEMAB_ERROR_SIZE_TOO_LARGE;
    } else {
        u32 *crypt = (u32 *)g_pCryptData;

        for (i = 0; i < numBlocks; i++) {
            u32 *src = (u32 *)(pData + i * 16);
            u32 *dst = &crypt[i * 4];

            dst[0] = src[0] ^ pKey[0];
            dst[1] = src[1] ^ pKey[1];
            dst[2] = src[2] ^ pKey[2];
            dst[3] = src[3] ^ pKey[3];
            dst[0] ^= i;
        }
        ret = memabAesEncrypt(g_cryptBuf, size, 7);
        if (ret == 0) {
            crypt = (u32 *)g_pCryptData;
            for (i = 0; i < numBlocks; i++) {
                u32 *src = &crypt[i * 4];
                u32 *dst = (u32 *)(pData + i * 16);

                dst[0] = src[0] ^ pKey[0];
                dst[1] = src[1] ^ pKey[1];
                dst[2] = src[2] ^ pKey[2];
                dst[3] = src[3] ^ pKey[3] ^ i;
            }
        }
    }
    if (sceKernelSignalSema(g_blockSema, 1) != 0)
        ret = SCE_MEMAB_ERROR_SEMAPHORE;
    return ret;
}

/* Subroutine sceMemab_driver_9BF1A0A4 - Address 0x00002984 */
s32 sceMemab_driver_9BF1A0A4(u32 *pKey, u8 *pData, u32 size)
{
    u32 numBlocks = size >> 4;
    s32 ret;
    u32 i;

    if (sceKernelWaitSema(g_blockSema, 1, NULL) != 0)
        return SCE_MEMAB_ERROR_SEMAPHORE;
    if ((size & 0xF) || size == 0) {
        ret = SCE_MEMAB_ERROR_INVALID_SIZE;
    } else if (size >= 0x401) {
        ret = SCE_MEMAB_ERROR_SIZE_TOO_LARGE;
    } else {
        u32 *crypt = (u32 *)g_pCryptData;

        for (i = 0; i < numBlocks; i++) {
            u32 *src = (u32 *)(pData + i * 16);
            u32 *dst = &crypt[i * 4];

            dst[0] = src[0] ^ pKey[0];
            dst[1] = src[1] ^ pKey[1];
            dst[2] = src[2] ^ pKey[2];
            dst[3] = src[3] ^ pKey[3] ^ i;
        }
        ret = memabAesDecrypt(g_cryptBuf, size, 7);
        if (ret == 0) {
            for (i = 0; i < numBlocks; i++) {
                u32 *src = &((u32 *)g_cryptBuf)[i * 4];
                u32 *dst = (u32 *)(pData + i * 16);

                dst[0] = src[0] ^ pKey[0];
                dst[1] = src[1] ^ pKey[1];
                dst[2] = src[2] ^ pKey[2];
                dst[3] = src[3] ^ pKey[3];
                dst[0] ^= i;
            }
        }
    }
    if (sceKernelSignalSema(g_blockSema, 1) != 0)
        ret = SCE_MEMAB_ERROR_SEMAPHORE;
    return ret;
}

/* Subroutine sceMemab_driver_16594684 - Address 0x00002B38 */
s32 sceMemab_driver_16594684(u32 *pKeyOut)
{
    s32 ret;
    u32 i;

    if (sceKernelWaitSema(g_blockSema, 1, NULL) != 0) {
        ret = SCE_MEMAB_ERROR_SEMAPHORE;
        goto end;
    }
    if (sceUtilsBufferCopyWithRange(g_pCryptBuf, KIRK_PRN_LEN, NULL, 0, KIRK_CMD_PRN_GEN) != 0) {
        ret = SCE_MEMAB_ERROR_KIRK_RANDOM;
    } else {
        for (i = 0; i < 4; i++)
            pKeyOut[i] = ((u32 *)g_cryptBuf)[i];
        ret = 0;
    }
    if (sceKernelSignalSema(g_blockSema, 1) != 0)
        ret = SCE_MEMAB_ERROR_SEMAPHORE;
end:
    return ret;
}
