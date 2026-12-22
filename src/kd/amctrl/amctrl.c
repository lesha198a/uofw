/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceAmctrl_driver: MAC (BBMac) and cipher (BBCipher) functions of the PGD/EDATA DRM formats, built on KIRK.
 */

#include <common_imp.h>
#include <amctrl_kernel.h>
#include <crypto/kirk.h>
#include <memlmd.h>
#include <modulemgr_init.h>
#include <sysmem_kernel.h>
#include <threadman_kernel.h>

SCE_MODULE_INFO("sceAmctrl_driver", SCE_MODULE_KIRK_SEMAPHORE_LIB | SCE_MODULE_KERNEL | SCE_MODULE_ATTR_CANT_STOP
    | SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 4);
SCE_SDK_VERSION(0x06060002); /* not SDK_VERSION: this module was built with 6.60.0002 */

/* Size of the data handled per KIRK call with the static buffer / with the FPL block. */
#define AMCTRL_CHUNK_SIZE           0x800
#define AMCTRL_BIG_CHUNK_SIZE       0x8000

/* 0x1CD4 */
static const u8 g_macKey[16] = {
    0xE3, 0x50, 0xED, 0x1D, 0x91, 0x0A, 0x1F, 0xD0, 0x29, 0xBB, 0x1C, 0x3E, 0xF3, 0x40, 0x77, 0xFB
};
/* 0x1CE4 */
static const u8 g_cipherKeyA[16] = {
    0x13, 0x5F, 0xA4, 0x7C, 0xAB, 0x39, 0x5B, 0xA4, 0x76, 0xB8, 0xCC, 0xA9, 0x8F, 0x3A, 0x04, 0x45
};
/* 0x1CF4 */
static const u8 g_cipherKeyB[16] = {
    0x67, 0x8D, 0x7F, 0xA3, 0x2A, 0x9C, 0xA0, 0xD1, 0x50, 0x8A, 0xD8, 0x38, 0x5E, 0x4B, 0x01, 0x7E
};

/* 0x1DC0: KIRK header (0x14 bytes) followed by AMCTRL_CHUNK_SIZE bytes of data */
static u8 g_kirkBuf[sizeof(KirkAESHeader) + AMCTRL_CHUNK_SIZE] __attribute__((aligned(64)));

/* Pointers into g_kirkBuf, in .data at 0x1D40-0x1D54 */
static u8 *g_pMacCheck = g_kirkBuf;                              /* 0x1D40 */
static u8 *g_pMacData = g_kirkBuf + sizeof(KirkAESHeader);       /* 0x1D44 */
static u8 *g_pCipherBuf = g_kirkBuf;                             /* 0x1D48 */
static u8 *g_pRandBuf = g_kirkBuf;                               /* 0x1D4C */
static u8 *g_pCipherData = g_kirkBuf + sizeof(KirkAESHeader);    /* 0x1D50 */

/* 0x1D80: the FPL block of AMCTRL_BIG_CHUNK_SIZE + 0x14 bytes, or NULL */
static u8 *g_pBigBuf;
/* 0x1D84 */
static SceUID g_fplId;
/* 0x25D4 */
static SceUID g_semaId;

/* Subroutine amctrlKirkEncrypt - Address 0x00000000 */
static s32 amctrlKirkEncrypt(u8 *buf, SceSize size, u32 seed)
{
    KirkAESHeader *hdr = (KirkAESHeader *)buf;

    hdr->mode = 4;
    hdr->unk4 = 0;
    hdr->unk8 = 0;
    hdr->keyIndex = seed;
    hdr->dataSize = size;

    if (sceUtilsBufferCopyWithRange(buf, size + sizeof(KirkAESHeader), buf, size + sizeof(KirkAESHeader),
                                    KIRK_CMD_ENCRYPT_AES_CBC_IV_NONE) != 0)
        return SCE_AMCTRL_ERROR_KIRK_SEED;

    return 0;
}

/* Subroutine amctrlKirkDecrypt - Address 0x00000054 */
static s32 amctrlKirkDecrypt(u8 *buf, SceSize size, u32 seed)
{
    KirkAESHeader *hdr = (KirkAESHeader *)buf;

    hdr->mode = 5;
    hdr->unk4 = 0;
    hdr->unk8 = 0;
    hdr->keyIndex = seed;
    hdr->dataSize = size;

    if (sceUtilsBufferCopyWithRange(buf, size + sizeof(KirkAESHeader), buf, size + sizeof(KirkAESHeader),
                                    KIRK_CMD_DECRYPT_AES_CBC_IV_NONE) != 0)
        return SCE_AMCTRL_ERROR_KIRK_SEED;

    return 0;
}

/* Subroutine amctrlKirkEncryptFuse - Address 0x000000A8 */
static s32 amctrlKirkEncryptFuse(u8 *buf, SceSize size)
{
    KirkAESHeader *hdr = (KirkAESHeader *)buf;

    hdr->mode = 4;
    hdr->unk4 = 0;
    hdr->unk8 = 0;
    hdr->keyIndex = 0x100;
    hdr->dataSize = size;

    if (sceUtilsBufferCopyWithRange(buf, size + sizeof(KirkAESHeader), buf, size + sizeof(KirkAESHeader),
                                    KIRK_CMD_ENCRYPT_AES_CBC_IV_FUSE) != 0)
        return SCE_AMCTRL_ERROR_KIRK_FUSE;

    return 0;
}

/* Subroutine amctrlKirkDecryptFuse - Address 0x00000100 */
static s32 amctrlKirkDecryptFuse(u8 *buf, SceSize size)
{
    KirkAESHeader *hdr = (KirkAESHeader *)buf;

    hdr->mode = 5;
    hdr->unk4 = 0;
    hdr->unk8 = 0;
    hdr->keyIndex = 0x100;
    hdr->dataSize = size;

    if (sceUtilsBufferCopyWithRange(buf, size + sizeof(KirkAESHeader), buf, size + sizeof(KirkAESHeader),
                                    KIRK_CMD_DECRYPT_AES_CBC_IV_FUSE) != 0)
        return SCE_AMCTRL_ERROR_KIRK_FUSE;

    return 0;
}

/* Subroutine amctrlEncryptCbc - Address 0x00000158 */
static s32 amctrlEncryptCbc(u8 *buf, SceSize size, u8 *iv, u32 seed)
{
    u32 i;
    s32 ret;

    for (i = 0; i < 16; i++)
        buf[sizeof(KirkAESHeader) + i] ^= iv[i];

    ret = amctrlKirkEncrypt(buf, size, seed);
    if (ret != 0)
        return ret;

    /* The last output block is the IV of the next call. */
    for (i = 0; i < 16; i++)
        iv[i] = buf[size + 4 + i];

    return 0;
}

/* Subroutine amctrlDecryptCbc - Address 0x000001F8 */
static s32 amctrlDecryptCbc(u8 *buf, SceSize size, u8 *iv, u32 seed)
{
    u8 nextIv[16];
    u32 i;
    s32 ret;

    for (i = 0; i < 16; i++)
        nextIv[i] = buf[size + 4 + i];

    ret = amctrlKirkDecrypt(buf, size, seed);
    if (ret != 0)
        return ret;

    for (i = 0; i < 16; i++)
        buf[i] ^= iv[i];
    for (i = 0; i < 16; i++)
        iv[i] = nextIv[i];

    return 0;
}

/* Subroutine amctrlEncryptCbcFuse - Address 0x000002A8 */
/* Not called by anything in the original either. */
s32 amctrlEncryptCbcFuse(u8 *buf, SceSize size, u8 *iv)
{
    u32 i;
    s32 ret;

    for (i = 0; i < 16; i++)
        buf[sizeof(KirkAESHeader) + i] ^= iv[i];

    ret = amctrlKirkEncryptFuse(buf, size);
    if (ret != 0)
        return ret;

    for (i = 0; i < 16; i++)
        iv[i] = buf[size + 4 + i];

    return 0;
}

/* Subroutine amctrlDecryptCbcFuse - Address 0x00000344 */
/* Not called by anything in the original either. */
s32 amctrlDecryptCbcFuse(u8 *buf, SceSize size, u8 *iv)
{
    u8 nextIv[16];
    u32 i;
    s32 ret;

    for (i = 0; i < 16; i++)
        nextIv[i] = buf[size + 4 + i];

    ret = amctrlKirkDecryptFuse(buf, size);
    if (ret != 0)
        return ret;

    for (i = 0; i < 16; i++)
        buf[i] ^= iv[i];
    for (i = 0; i < 16; i++)
        iv[i] = nextIv[i];

    return 0;
}

/* Subroutine amctrlGenRandom - Address 0x000003F0 */
static s32 amctrlGenRandom(u8 *out)
{
    if (sceUtilsBufferCopyWithRange(out, KIRK_PRN_LEN, NULL, 0, KIRK_CMD_PRN_GEN) != 0)
        return SCE_AMCTRL_ERROR_KIRK_PRNG;

    return 0;
}

/* Subroutine amctrlCipherChunk - Address 0x00000428 */
static s32 amctrlCipherChunk(u8 *kirkBuf, u8 *data, SceSize size, u8 *key, u32 *pSeed, u32 type)
{
    u8 iv[16];
    u8 tmp[16];
    u32 seed;
    u32 off;
    u32 i;
    s32 ret;

    for (i = 0; i < 16; i++)
        kirkBuf[sizeof(KirkAESHeader) + i] = key[i];

    /* Unscramble the key of the data. */
    if (type == 2) {
        for (i = 0; i < 16; i++)
            kirkBuf[sizeof(KirkAESHeader) + i] ^= g_cipherKeyB[i];
        ret = amctrlKirkDecryptFuse(kirkBuf, 16);
        for (i = 0; i < 16; i++)
            kirkBuf[i] ^= g_cipherKeyA[i];
    } else {
        for (i = 0; i < 16; i++)
            kirkBuf[sizeof(KirkAESHeader) + i] ^= g_cipherKeyB[i];
        ret = amctrlKirkDecrypt(kirkBuf, 16, 0x39);
        for (i = 0; i < 16; i++)
            kirkBuf[i] ^= g_cipherKeyA[i];
    }
    if (ret != 0)
        return ret;

    for (i = 0; i < 16; i++)
        tmp[i] = kirkBuf[i];

    seed = *pSeed;
    if (seed == 1) {
        for (i = 0; i < 16; i++)
            iv[i] = 0;
    } else {
        for (i = 0; i < 12; i++)
            iv[i] = tmp[i];
        iv[12] = *pSeed - 1;
        iv[13] = (seed - 1) >> 8;
        iv[14] = (seed - 1) >> 16;
        iv[15] = (seed - 1) >> 24;
    }

    /* Counter blocks: 12 bytes of the key followed by the block number. */
    for (off = sizeof(KirkAESHeader); off < size + sizeof(KirkAESHeader); off += 16) {
        for (i = 0; i < 12; i++)
            kirkBuf[off + i] = tmp[i];
        kirkBuf[off + 12] = *pSeed;
        kirkBuf[off + 13] = *pSeed >> 8;
        kirkBuf[off + 14] = *pSeed >> 16;
        kirkBuf[off + 15] = *pSeed >> 24;
        (*pSeed)++;
    }

    ret = amctrlDecryptCbc(kirkBuf, size, iv, 99);
    if (ret != 0)
        return ret;

    for (i = 0; i < size; i++)
        data[i] ^= kirkBuf[i];

    return 0;
}

/* Subroutine amctrlCipherChunkAligned - Address 0x000006DC */
static s32 amctrlCipherChunkAligned(u8 *kirkBuf, u8 *data, SceSize size, u8 *key, u32 *pSeed, u32 type)
{
    u32 iv[4];
    u32 tmp[4];
    u32 seed;
    u32 off;
    u32 i;
    s32 ret;

    for (i = 0; i < 16; i++)
        kirkBuf[sizeof(KirkAESHeader) + i] = key[i];

    if (type == 2) {
        for (i = 0; i < 16; i++)
            kirkBuf[sizeof(KirkAESHeader) + i] ^= g_cipherKeyB[i];
        ret = amctrlKirkDecryptFuse(kirkBuf, 16);
        for (i = 0; i < 16; i++)
            kirkBuf[i] ^= g_cipherKeyA[i];
    } else {
        for (i = 0; i < 16; i++)
            kirkBuf[sizeof(KirkAESHeader) + i] ^= g_cipherKeyB[i];
        ret = amctrlKirkDecrypt(kirkBuf, 16, 0x39);
        for (i = 0; i < 16; i++)
            kirkBuf[i] ^= g_cipherKeyA[i];
    }
    if (ret != 0)
        return ret;

    for (i = 0; i < 16; i++)
        ((u8 *)tmp)[i] = kirkBuf[i];

    seed = *pSeed;
    if (seed == 1) {
        for (i = 0; i < 16; i++)
            ((u8 *)iv)[i] = 0;
    } else {
        for (i = 0; i < 12; i++)
            ((u8 *)iv)[i] = ((u8 *)tmp)[i];
        iv[3] = seed - 1;
    }

    for (off = sizeof(KirkAESHeader); off < size + sizeof(KirkAESHeader); off += 16) {
        u32 *block = (u32 *)(kirkBuf + off);

        block[0] = tmp[0];
        block[1] = tmp[1];
        block[2] = tmp[2];
        block[3] = *pSeed;
        (*pSeed)++;
    }

    ret = amctrlDecryptCbc(kirkBuf, size, (u8 *)iv, 99);
    if (ret != 0)
        return ret;

    /* The data is word aligned: XOR four words per round (size is a multiple of 16). */
    for (i = 0; i < size >> 2; i += 4) {
        ((u32 *)data)[i] ^= ((u32 *)kirkBuf)[i];
        ((u32 *)data)[i + 1] ^= ((u32 *)kirkBuf)[i + 1];
        ((u32 *)data)[i + 2] ^= ((u32 *)kirkBuf)[i + 2];
        ((u32 *)data)[i + 3] ^= ((u32 *)kirkBuf)[i + 3];
    }

    return 0;
}

/* Subroutine module_start - Address 0x00000984 */
s32 module_start(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    g_semaId = sceKernelCreateSema("SceAmctrl", 0, 1, 1, NULL);
    if (g_semaId <= 0)
        return SCE_KERNEL_NO_RESIDENT;

    /* The large buffer is only used if a disc image is set up. */
    if (sceKernelInitDiscImage() == NULL)
        return SCE_KERNEL_RESIDENT;

    g_fplId = sceKernelCreateFpl("SceAmctrl", 1, 0, AMCTRL_BIG_CHUNK_SIZE + sizeof(KirkAESHeader), 1, NULL);
    if (g_fplId > 0) {
        if (sceKernelTryAllocateFpl(g_fplId, (void **)&g_pBigBuf) == 0)
            return SCE_KERNEL_RESIDENT;
        g_pBigBuf = NULL;
        sceKernelDeleteFpl(g_fplId);
    }
    sceKernelDeleteSema(g_semaId);

    return SCE_KERNEL_NO_RESIDENT;
}

/* Subroutine sceDrmBBMacInit - Address 0x00000A58 */
s32 sceDrmBBMacInit(SceBBMacKey *mkey, s32 type)
{
    u32 i;

    mkey->type = type;
    for (i = 0; i < 16; i++)
        mkey->key[i] = 0;
    for (i = 0; i < 16; i++)
        mkey->pad[i] = 0;
    mkey->padSize = 0;

    return 0;
}

/* Subroutine sceDrmBBMacUpdate - Address 0x00000A9C */
s32 sceDrmBBMacUpdate(SceBBMacKey *mkey, void *buf, SceSize size)
{
    u32 seed;
    u32 padSize;
    u32 fill;
    u32 i;
    s32 ret;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0)
        return SCE_ERROR_SEMAPHORE;

    if (mkey->padSize > 16) {
        ret = SCE_AMCTRL_ERROR_INVALID_MAC_KEY;
    } else if (mkey->padSize + size <= 16) {
        for (i = 0; i < size; i++)
            mkey->pad[mkey->padSize + i] = ((u8 *)buf)[i];
        mkey->padSize += size;
        ret = 0;
    } else {
        seed = (mkey->type == 2) ? 0x3A : 0x38;

        for (i = 0; i < mkey->padSize; i++)
            g_pMacData[i] = mkey->pad[i];
        fill = mkey->padSize;

        /* Keep the last (up to 16) bytes for later. */
        padSize = (mkey->padSize + size) & 0xF;
        if (padSize == 0)
            padSize = 16;
        mkey->padSize = padSize;
        size -= padSize;
        for (i = 0; i < padSize; i++)
            mkey->pad[i] = ((u8 *)buf)[size + i];

        for (i = 0; i < size; i++) {
            if (fill == AMCTRL_CHUNK_SIZE) {
                ret = amctrlEncryptCbc(g_kirkBuf, AMCTRL_CHUNK_SIZE, mkey->key, seed);
                if (ret != 0)
                    goto end;
                fill = 0;
            }
            g_pMacData[fill++] = ((u8 *)buf)[i];
        }
        if (fill != 0) {
            ret = amctrlEncryptCbc(g_kirkBuf, fill, mkey->key, seed);
            if (ret != 0)
                goto end;
        }
        ret = 0;
    }

end:
    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = SCE_ERROR_SEMAPHORE;

    return ret;
}

/* Subroutine sceDrmBBMacFinal - Address 0x00000CD4 */
s32 sceDrmBBMacFinal(SceBBMacKey *mkey, u8 *mac, u8 *versionKey)
{
    u8 subKey[16];
    u8 state[16];
    u8 xorVal;
    u32 padSize;
    u32 seed;
    u32 i;
    s32 ret;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0)
        return SCE_ERROR_SEMAPHORE;

    if (mkey->padSize > 16) {
        ret = SCE_AMCTRL_ERROR_INVALID_MAC_KEY;
        goto end;
    }
    seed = (mkey->type == 2) ? 0x3A : 0x38;

    /* CMAC subkey generation: L = E(0). */
    for (i = 0; i < 16; i++)
        g_pMacData[i] = 0;
    ret = amctrlKirkEncrypt(g_kirkBuf, 16, seed);
    if (ret != 0)
        goto end;
    for (i = 0; i < 16; i++)
        subKey[i] = g_pMacData[i];

    /* K1 = L * x in GF(2^128) */
    xorVal = ((s8)subKey[0] < 0) ? 0x87 : 0;
    for (i = 0; i < 15; i++)
        subKey[i] = (subKey[i] << 1) | (subKey[i + 1] >> 7);
    subKey[15] = (subKey[15] << 1) ^ xorVal;

    padSize = mkey->padSize;
    if (padSize != 16) {
        /* K2 = K1 * x, and pad the incomplete last block. */
        xorVal = ((s8)subKey[0] < 0) ? 0x87 : 0;
        for (i = 0; i < 15; i++)
            subKey[i] = (subKey[i] << 1) | (subKey[i + 1] >> 7);
        subKey[15] = (subKey[15] << 1) ^ xorVal;

        mkey->pad[padSize] = 0x80;
        for (i = padSize + 1; i < 16; i++)
            mkey->pad[i] = 0;
    }

    for (i = 0; i < 16; i++)
        mkey->pad[i] ^= subKey[i];
    for (i = 0; i < 16; i++)
        g_pMacData[i] = mkey->pad[i];
    for (i = 0; i < 16; i++)
        state[i] = mkey->key[i];

    ret = amctrlEncryptCbc(g_kirkBuf, 16, state, seed);
    if (ret != 0)
        goto end;

    for (i = 0; i < 16; i++)
        state[i] ^= g_macKey[i];

    if (mkey->type == 2) {
        /* Bind the MAC to this console. */
        for (i = 0; i < 16; i++)
            g_pMacData[i] = state[i];
        ret = amctrlKirkEncryptFuse(g_kirkBuf, 16);
        if (ret != 0)
            goto end;
        ret = amctrlKirkEncrypt(g_kirkBuf, 16, seed);
        if (ret != 0)
            goto end;
        for (i = 0; i < 16; i++)
            state[i] = g_pMacData[i];
    }

    if (versionKey != NULL) {
        for (i = 0; i < 16; i++)
            state[i] ^= versionKey[i];
        for (i = 0; i < 16; i++)
            g_pMacData[i] = state[i];
        ret = amctrlKirkEncrypt(g_kirkBuf, 16, seed);
        if (ret != 0)
            goto end;
        for (i = 0; i < 16; i++)
            state[i] = g_pMacData[i];
    }

    for (i = 0; i < 16; i++)
        mac[i] = state[i];
    for (i = 0; i < 16; i++)
        mkey->key[i] = 0;
    for (i = 0; i < 16; i++)
        mkey->pad[i] = 0;
    mkey->padSize = 0;
    mkey->type = 0;
    ret = 0;

end:
    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = SCE_ERROR_SEMAPHORE;

    return ret;
}

/* Subroutine sceDrmBBMacFinal2 - Address 0x00001128 */
s32 sceDrmBBMacFinal2(SceBBMacKey *mkey, u8 *mac, u8 *versionKey)
{
    u8 calcMac[16];
    u32 type;
    u32 i;
    s32 j;
    s32 ret;

    type = mkey->type;
    ret = sceDrmBBMacFinal(mkey, calcMac, versionKey);
    if (ret != 0)
        return ret;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0)
        return SCE_ERROR_SEMAPHORE;

    if (type == 3) {
        /* The expected MAC is stored encrypted. */
        for (i = 0; i < 16; i++)
            g_pMacData[i] = mac[i];
        ret = amctrlKirkDecrypt(g_kirkBuf, 16, 99);
        if (ret != 0)
            goto end;
    } else {
        for (i = 0; i < 16; i++)
            g_pMacCheck[i] = mac[i];
    }

    ret = 0;
    for (j = 0; j < 16; j++) {
        s8 c1 = calcMac[j];
        s8 c2 = g_pMacCheck[j];

        if (c1 != c2) {
            ret = c1 - c2;
            break;
        }
    }
    ret = (ret != 0) ? SCE_AMCTRL_ERROR_MAC_MISMATCH : 0;

end:
    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = SCE_ERROR_SEMAPHORE;

    return ret;
}

/* Subroutine sceAmctrl_driver_9227EA79 - Address 0x00001278 */
s32 sceAmctrl_driver_9227EA79(SceBBMacKey *mkey, void *buf, SceSize size)
{
    u8 *kirkBuf;
    u8 *data;
    u32 chunk;
    u32 seed;
    u32 padSize;
    u32 oldPadSize;
    u32 total;
    u32 off;
    u32 i;
    s32 ret;

    chunk = AMCTRL_CHUNK_SIZE;
    data = g_pMacData;
    kirkBuf = g_kirkBuf;
    if (g_pBigBuf != NULL) {
        chunk = AMCTRL_BIG_CHUNK_SIZE;
        data = g_pBigBuf + sizeof(KirkAESHeader);
        kirkBuf = g_pBigBuf;
    }

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0)
        return SCE_ERROR_SEMAPHORE;

    if (mkey->padSize > 16) {
        ret = SCE_AMCTRL_ERROR_INVALID_MAC_KEY;
    } else if (mkey->padSize + size <= 16) {
        for (i = 0; i < size; i++)
            mkey->pad[mkey->padSize + i] = ((u8 *)buf)[i];
        mkey->padSize += size;
        ret = 0;
    } else {
        seed = (mkey->type == 2) ? 0x3A : 0x38;

        for (i = 0; i < mkey->padSize; i++)
            data[i] = mkey->pad[i];
        oldPadSize = mkey->padSize;

        /* Keep the last (up to 16) bytes for later. */
        padSize = (mkey->padSize + size) & 0xF;
        if (padSize == 0)
            padSize = 16;
        mkey->padSize = padSize;
        size -= padSize;
        for (i = 0; i < padSize; i++)
            mkey->pad[i] = ((u8 *)buf)[size + i];

        total = size + oldPadSize;
        off = 0;
        if (total > chunk) {
            off = chunk - oldPadSize;
            sceKernelMemmove(data + oldPadSize, buf, off);
            ret = amctrlEncryptCbc(kirkBuf, chunk, mkey->key, seed);
            if (ret != 0)
                goto end;
            while (off + chunk < size) {
                sceKernelMemmove(data, (u8 *)buf + off, chunk);
                ret = amctrlEncryptCbc(kirkBuf, chunk, mkey->key, seed);
                off += chunk;
                if (ret != 0)
                    goto end;
            }
            oldPadSize = 0;
            total = size;
        }
        sceKernelMemmove(data + oldPadSize, (u8 *)buf + off, size - off);
        ret = amctrlEncryptCbc(kirkBuf, total - off, mkey->key, seed);
    }

end:
    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = SCE_ERROR_SEMAPHORE;

    return ret;
}

/* Subroutine sceDrmBBCipherInit - Address 0x00001510 */
s32 sceDrmBBCipherInit(SceBBCipherKey *ckey, s32 type, s32 mode, u8 *headerKey, u8 *versionKey, u32 seed)
{
    u32 i;
    s32 j;
    s32 ret;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0)
        return SCE_ERROR_SEMAPHORE;

    ckey->type = type;
    if (mode == 2) {
        /* Decryption: the key of the data comes from its header. */
        ckey->seed = seed + 1;
        for (i = 0; i < 16; i++)
            ckey->key[i] = headerKey[i];
        if (versionKey != NULL) {
            for (j = 0; j < 16; j++)
                ckey->key[j] ^= versionKey[j];
        }
        ret = 0;
    } else if (mode == 1) {
        /* Encryption: generate a new key and return it for the header. */
        ckey->seed = 1;
        ret = amctrlGenRandom(g_pRandBuf);
        if (ret != 0)
            goto end;
        /* Move the random bytes behind the KIRK header. */
        for (j = 15; j >= 0; j--)
            g_pRandBuf[j + sizeof(KirkAESHeader)] = g_pRandBuf[j];
        for (i = 0; i < 4; i++)
            g_pRandBuf[0x20 + i] = 0;

        if (ckey->type == 2) {
            for (j = 0; j < 16; j++)
                g_pCipherData[j] ^= g_cipherKeyA[j];
            ret = amctrlKirkEncryptFuse(g_pCipherBuf, 16);
            for (j = 0; j < 16; j++)
                g_pCipherData[j] ^= g_cipherKeyB[j];
        } else {
            for (j = 0; j < 16; j++)
                g_pCipherData[j] ^= g_cipherKeyA[j];
            ret = amctrlKirkEncrypt(g_pCipherBuf, 16, 0x39);
            for (j = 0; j < 16; j++)
                g_pCipherData[j] ^= g_cipherKeyB[j];
        }
        if (ret != 0)
            goto end;

        for (i = 0; i < 16; i++)
            ckey->key[i] = g_pCipherData[i];
        for (i = 0; i < 16; i++)
            headerKey[i] = g_pCipherData[i];
        if (versionKey != NULL) {
            for (j = 0; j < 16; j++)
                ckey->key[j] ^= versionKey[j];
        }
        ret = 0;
    } else {
        ret = 0;
    }

end:
    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = SCE_ERROR_SEMAPHORE;

    return ret;
}

/* Subroutine sceDrmBBCipherUpdate - Address 0x00001810 */
s32 sceDrmBBCipherUpdate(SceBBCipherKey *ckey, void *buf, SceSize size)
{
    u32 off;
    s32 ret;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0)
        return SCE_ERROR_SEMAPHORE;

    if (size == 0) {
        ret = 0;
    } else if ((size & 0xF) != 0) {
        ret = SCE_AMCTRL_ERROR_INVALID_SIZE;
    } else {
        for (off = 0; size >= AMCTRL_CHUNK_SIZE; off += AMCTRL_CHUNK_SIZE) {
            ret = amctrlCipherChunk(g_pCipherBuf, (u8 *)buf + off, AMCTRL_CHUNK_SIZE, ckey->key, &ckey->seed,
                                    ckey->type);
            size -= AMCTRL_CHUNK_SIZE;
            if (ret != 0)
                goto end;
        }
        if (size != 0) {
            ret = amctrlCipherChunk(g_pCipherBuf, (u8 *)buf + off, size, ckey->key, &ckey->seed, ckey->type);
            if (ret != 0)
                goto end;
        }
        ret = 0;
    }

end:
    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = SCE_ERROR_SEMAPHORE;

    return ret;
}

/* Subroutine sceDrmBBCipherFinal - Address 0x00001958 */
s32 sceDrmBBCipherFinal(SceBBCipherKey *ckey)
{
    u32 i;

    for (i = 0; i < 16; i++)
        ckey->key[i] = 0;
    ckey->seed = 0;
    ckey->type = 0;

    return 0;
}

/* Subroutine sceAmctrl_driver_E04ADD4C - Address 0x00001980 */
s32 sceAmctrl_driver_E04ADD4C(SceBBCipherKey *ckey, void *buf, SceSize size)
{
    u8 *kirkBuf;
    u32 chunk;
    u32 off;
    s32 ret;

    chunk = AMCTRL_CHUNK_SIZE;
    kirkBuf = g_pCipherBuf;
    if (g_pBigBuf != NULL) {
        chunk = AMCTRL_BIG_CHUNK_SIZE;
        kirkBuf = g_pBigBuf;
    }

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0)
        return SCE_ERROR_SEMAPHORE;

    if (size == 0) {
        ret = 0;
    } else if ((size & 0xF) != 0) {
        ret = SCE_AMCTRL_ERROR_INVALID_SIZE;
    } else {
        for (off = 0; size >= chunk; off += chunk) {
            ret = amctrlCipherChunkAligned(kirkBuf, (u8 *)buf + off, chunk, ckey->key, &ckey->seed, ckey->type);
            size -= chunk;
            if (ret != 0)
                goto end;
        }
        if (size != 0) {
            ret = amctrlCipherChunkAligned(kirkBuf, (u8 *)buf + off, size, ckey->key, &ckey->seed, ckey->type);
            if (ret != 0)
                goto end;
        }
        ret = 0;
    }

end:
    if (sceKernelSignalSema(g_semaId, 1) != 0)
        ret = SCE_ERROR_SEMAPHORE;

    return ret;
}
