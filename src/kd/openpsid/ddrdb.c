/* Copyright (C) 2011 - 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* sceDdrdb: KIRK services (AES, SHA-1, ECDSA, PRNG) for DNAS and NpDrm. */

#include <common_imp.h>
#include <crypto/kirk.h>
#include <dnas_error.h>
#include <memlmd.h>
#include <openpsid_ddrdb.h>
#include <threadman_kernel.h>

#include "openpsid_int.h"

/* Work area for the KIRK input/output data. 0x00003D00 */
u8 g_workData1[SCE_DNAS_USER_DATA_MAX_LEN + 0x40] __attribute__((aligned(64))) = { 0 };

/*
 * Semaphore protecting the work areas of the whole module. It lies right behind g_workData1: the original clears it
 * too when sceDdrdbHash(), sceDdrdbEncrypt() or sceDdrdbDecrypt() reject an oversized buffer. 0x00004540
 */
SceUID g_semaId;

/* The public key of sceNpDrmPackageSigvry. 0x0000394C */
const u8 g_pubKeySigForUser[KIRK_ECDSA_PUBLIC_KEY_LEN] = {
    0xE6, 0x79, 0x2E, 0x44, 0x6C, 0xEB, 0xA2, 0x7B, 0xCA, 0xDF, 0x37, 0x4B, 0x99, 0x50, 0x4F, 0xD8,
    0xE8, 0x0A, 0xDF, 0xEB, 0x3E, 0x66, 0xDE, 0x73, 0xFF, 0xE5, 0x8D, 0x32, 0x91, 0x22, 0x1C, 0x65,
    0x01, 0x8C, 0x03, 0x8D, 0x38, 0x22, 0xC3, 0xC9
};

/* 0x00003A80 */
u8 *g_pWorkData = g_workData1;

/* Subroutine sceDdrdbSigvry - Address 0x00002358 */
s32 sceDdrdbSigvry(u8 *pPubKey, u8 *pData, u8 *pSig)
{
    s32 status;
    u8 *pBuf;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0) {
        status = SCE_ERROR_SEMAPHORE;
        goto end;
    }

    pBuf = g_pWorkData;
    OPENPSID_COPY(pBuf, pPubKey, KIRK_ECDSA_PUBLIC_KEY_LEN);
    pBuf += KIRK_ECDSA_PUBLIC_KEY_LEN;
    OPENPSID_COPY(pBuf, pData, KIRK_ECDSA_SRC_DATA_LEN);
    pBuf += KIRK_ECDSA_SRC_DATA_LEN;
    OPENPSID_COPY(pBuf, pSig, KIRK_ECDSA_SIG_LEN);

    if (sceUtilsBufferCopyWithRange(NULL, 0, g_pWorkData,
        KIRK_ECDSA_PUBLIC_KEY_LEN + KIRK_ECDSA_SRC_DATA_LEN + KIRK_ECDSA_SIG_LEN, KIRK_CMD_SIG_VER_ECDSA) != 0) {
        status = SCE_DNAS_ERROR_OPERATION_FAILED;
    } else {
        status = SCE_ERROR_OK;
    }

    OPENPSID_CLEAR(g_pWorkData, KIRK_ECDSA_PUBLIC_KEY_LEN + KIRK_ECDSA_SRC_DATA_LEN + KIRK_ECDSA_SIG_LEN);

    if (sceKernelSignalSema(g_semaId, 1) != 0)
        status = SCE_ERROR_SEMAPHORE;

end:
    return status;
}

/* Subroutine sceDdrdbCertvry - Address 0x00002494 */
s32 sceDdrdbCertvry(u8 *pCert)
{
    s32 status;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0) {
        status = SCE_ERROR_SEMAPHORE;
        goto end;
    }

    OPENPSID_COPY(g_pWorkData, pCert, KIRK_CERT_LEN);

    if (sceUtilsBufferCopyWithRange(NULL, 0, g_pWorkData, KIRK_CERT_LEN, KIRK_CMD_CERT_VER) != 0) {
        status = SCE_DNAS_ERROR_OPERATION_FAILED;
    } else {
        status = SCE_ERROR_OK;
    }

    OPENPSID_CLEAR(g_pWorkData, KIRK_CERT_LEN);

    if (sceKernelSignalSema(g_semaId, 1) != 0)
        status = SCE_ERROR_SEMAPHORE;

end:
    return status;
}

/* Subroutine sceDdrdbMul1 - Address 0x00002570 */
s32 sceDdrdbMul1(u8 *pKeyData)
{
    s32 status;

    status = SCE_DNAS_ERROR_OPERATION_FAILED;
    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0) {
        status = SCE_ERROR_SEMAPHORE;
    } else {
        if (sceUtilsBufferCopyWithRange(g_pWorkData, KIRK_ECDSA_PRIVATE_KEY_LEN + KIRK_ECDSA_PUBLIC_KEY_LEN, NULL, 0,
            KIRK_CMD_KEY_GEN_ECDSA) == 0) {
            OPENPSID_COPY(pKeyData, g_pWorkData, KIRK_ECDSA_PRIVATE_KEY_LEN + KIRK_ECDSA_PUBLIC_KEY_LEN);
            status = SCE_ERROR_OK;
        }

        OPENPSID_CLEAR(g_pWorkData, KIRK_ECDSA_PRIVATE_KEY_LEN + KIRK_ECDSA_PUBLIC_KEY_LEN);

        if (sceKernelSignalSema(g_semaId, 1) != 0)
            status = SCE_ERROR_SEMAPHORE;
    }

    return status;
}

/* Subroutine sceDdrdbMul2 - Address 0x00002658 */
s32 sceDdrdbMul2(u8 *pPrivKey, u8 *pBasePoint, u8 *pNewPoint)
{
    s32 status;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0) {
        status = SCE_ERROR_SEMAPHORE;
        goto end;
    }

    OPENPSID_COPY(g_pWorkData, pPrivKey, KIRK_ECDSA_PRIVATE_KEY_LEN);
    OPENPSID_COPY(g_pWorkData + KIRK_ECDSA_PRIVATE_KEY_LEN, pBasePoint, KIRK_ECDSA_POINT_LEN);

    if (sceUtilsBufferCopyWithRange(g_pWorkData, KIRK_ECDSA_POINT_LEN, g_pWorkData,
        KIRK_ECDSA_PRIVATE_KEY_LEN + KIRK_ECDSA_POINT_LEN, KIRK_CMD_POINT_MULTIPLICATION_ECDSA) != 0) {
        status = SCE_DNAS_ERROR_OPERATION_FAILED;
    } else {
        OPENPSID_COPY(pNewPoint, g_pWorkData, KIRK_ECDSA_POINT_LEN);
        status = SCE_ERROR_OK;
    }

    OPENPSID_CLEAR(g_pWorkData, KIRK_ECDSA_PRIVATE_KEY_LEN + KIRK_ECDSA_POINT_LEN);

    if (sceKernelSignalSema(g_semaId, 1) != 0)
        status = SCE_ERROR_SEMAPHORE;

end:
    return status;
}

/* Subroutine sceDdrdbSiggen - Address 0x00002798 */
s32 sceDdrdbSiggen(u8 *pPrivKey, u8 *pSrcData, u8 *pSig)
{
    s32 status;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0) {
        status = SCE_ERROR_SEMAPHORE;
        goto end;
    }

    /* The private key is passed encrypted, hence 0x20 bytes. */
    OPENPSID_COPY(g_pWorkData, pPrivKey, 0x20);
    OPENPSID_COPY(g_pWorkData + 0x20, pSrcData, KIRK_ECDSA_SRC_DATA_LEN);

    if (sceUtilsBufferCopyWithRange(g_pWorkData, 0x20 + KIRK_ECDSA_SRC_DATA_LEN, g_pWorkData,
        0x20 + KIRK_ECDSA_SRC_DATA_LEN, KIRK_CMD_SIG_GEN_ECDSA) != 0) {
        status = SCE_DNAS_ERROR_OPERATION_FAILED;
    } else {
        OPENPSID_COPY(pSig, g_pWorkData, KIRK_ECDSA_SIG_LEN);
        status = SCE_ERROR_OK;
    }

    OPENPSID_CLEAR(g_pWorkData, 0x20 + KIRK_ECDSA_SRC_DATA_LEN);

    if (sceKernelSignalSema(g_semaId, 1) != 0)
        status = SCE_ERROR_SEMAPHORE;

end:
    return status;
}

/* Subroutine sceDdrdbPrngen - Address 0x000028D8 */
s32 sceDdrdbPrngen(u8 *pDstData)
{
    s32 status;

    status = SCE_DNAS_ERROR_OPERATION_FAILED;
    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0) {
        status = SCE_ERROR_SEMAPHORE;
    } else {
        if (sceUtilsBufferCopyWithRange(g_pWorkData, KIRK_PRN_LEN, NULL, 0, KIRK_CMD_PRN_GEN) == 0) {
            OPENPSID_COPY(pDstData, g_pWorkData, KIRK_PRN_LEN);
            status = SCE_ERROR_OK;
        }

        OPENPSID_CLEAR(g_pWorkData, KIRK_PRN_LEN);

        if (sceKernelSignalSema(g_semaId, 1) != 0)
            status = SCE_ERROR_SEMAPHORE;
    }

    return status;
}

/* Subroutine sceDdrdbHash - Address 0x000029C0 */
s32 sceDdrdbHash(u8 *pSrcData, SceSize size, u8 *pDigest)
{
    s32 status;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0) {
        status = SCE_ERROR_SEMAPHORE;
        goto end;
    }

    if (size > SCE_DNAS_USER_DATA_MAX_LEN) {
        status = SCE_DNAS_ERROR_INVALID_ARGUMENTS;
        goto clear;
    }

    ((KirkSHA1Hdr *)g_workData1)->dataSize = size;
    OPENPSID_COPY(g_pWorkData + sizeof(KirkSHA1Hdr), pSrcData, size);

    if (sceUtilsBufferCopyWithRange(g_pWorkData, KIRK_SHA1_DIGEST_LEN, g_pWorkData, size + sizeof(KirkSHA1Hdr),
        KIRK_CMD_HASH_GEN_SHA1) != 0) {
        status = SCE_DNAS_ERROR_OPERATION_FAILED;
        goto clear;
    }
    OPENPSID_COPY(pDigest, g_pWorkData, KIRK_SHA1_DIGEST_LEN);
    status = SCE_ERROR_OK;

clear:
    /* Clear the larger of the input and the output. */
    if (size + sizeof(KirkSHA1Hdr) < KIRK_SHA1_DIGEST_LEN)
        OPENPSID_CLEAR(g_pWorkData, KIRK_SHA1_DIGEST_LEN);
    else
        OPENPSID_CLEAR(g_pWorkData, size + sizeof(KirkSHA1Hdr));

    if (sceKernelSignalSema(g_semaId, 1) != 0)
        status = SCE_ERROR_SEMAPHORE;

end:
    return status;
}

/* Subroutine sceDdrdbEncrypt - Address 0x00002B3C */
s32 sceDdrdbEncrypt(u8 *pSrcData, SceSize size)
{
    s32 status;
    KirkAESHeader *pHdr;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0) {
        status = SCE_ERROR_SEMAPHORE;
        goto end;
    }

    if (size > SCE_DNAS_USER_DATA_MAX_LEN || (size % KIRK_AES_BLOCK_LEN) != 0) {
        status = SCE_DNAS_ERROR_INVALID_ARGUMENTS;
        goto clear;
    }

    pHdr = (KirkAESHeader *)g_workData1;
    pHdr->mode = 4; /* CBC encryption */
    pHdr->unk4 = 0;
    pHdr->unk8 = 0;
    pHdr->keyIndex = 0xB;
    pHdr->dataSize = size;
    OPENPSID_COPY(g_pWorkData + sizeof(KirkAESHeader), pSrcData, size);

    status = sceUtilsBufferCopyWithRange(g_pWorkData, size + sizeof(KirkAESHeader), g_pWorkData,
        size + sizeof(KirkAESHeader), KIRK_CMD_ENCRYPT_AES_CBC_IV_NONE);
    if (status != 0) {
        status = SCE_DNAS_ERROR_OPERATION_FAILED;
        goto clear;
    }
    /* The output is read after a header's length. */
    OPENPSID_COPY(pSrcData, g_pWorkData + sizeof(KirkAESHeader), size);
    status = SCE_ERROR_OK;

clear:
    OPENPSID_CLEAR(g_pWorkData, size + sizeof(KirkAESHeader));

    if (sceKernelSignalSema(g_semaId, 1) != 0)
        status = SCE_ERROR_SEMAPHORE;

end:
    return status;
}

/* Subroutine sceDdrdbDecrypt - Address 0x00002CB0 */
s32 sceDdrdbDecrypt(u8 *pSrcData, SceSize size)
{
    s32 status;
    KirkAESHeader *pHdr;

    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0) {
        status = SCE_ERROR_SEMAPHORE;
        goto end;
    }

    if (size > SCE_DNAS_USER_DATA_MAX_LEN || (size % KIRK_AES_BLOCK_LEN) != 0) {
        status = SCE_DNAS_ERROR_INVALID_ARGUMENTS;
        goto clear;
    }

    pHdr = (KirkAESHeader *)g_workData1;
    pHdr->mode = 5; /* CBC decryption */
    pHdr->unk4 = 0;
    pHdr->unk8 = 0;
    pHdr->keyIndex = 0xB;
    pHdr->dataSize = size;
    OPENPSID_COPY(g_pWorkData + sizeof(KirkAESHeader), pSrcData, size);

    if (sceUtilsBufferCopyWithRange(g_pWorkData, size + sizeof(KirkAESHeader), g_pWorkData,
        size + sizeof(KirkAESHeader), KIRK_CMD_DECRYPT_AES_CBC_IV_NONE) != 0) {
        status = SCE_DNAS_ERROR_OPERATION_FAILED;
    } else {
        OPENPSID_COPY(pSrcData, g_pWorkData, size);
        status = SCE_ERROR_OK;
    }

clear:
    OPENPSID_CLEAR(g_pWorkData, size + sizeof(KirkAESHeader));

    if (sceKernelSignalSema(g_semaId, 1) != 0)
        status = SCE_ERROR_SEMAPHORE;

end:
    return status;
}

/* Subroutine sceNpDrmPackageSigvry - Address 0x00002E2C */
s32 sceNpDrmPackageSigvry(u8 *pData, u8 *pSig)
{
    s32 oldK1;
    s32 status;
    u8 *pBuf;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(pData, KIRK_ECDSA_SRC_DATA_LEN) || !pspK1StaBufOk(pSig, KIRK_ECDSA_SIG_LEN)) {
        status = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    status = SCE_ERROR_SEMAPHORE;
    if (sceKernelWaitSema(g_semaId, 1, NULL) != 0)
        goto end;

    pBuf = g_pWorkData;
    OPENPSID_COPY(pBuf, g_pubKeySigForUser, KIRK_ECDSA_PUBLIC_KEY_LEN);
    pBuf += KIRK_ECDSA_PUBLIC_KEY_LEN;
    OPENPSID_COPY(pBuf, pData, KIRK_ECDSA_SRC_DATA_LEN);
    pBuf += KIRK_ECDSA_SRC_DATA_LEN;
    OPENPSID_COPY(pBuf, pSig, KIRK_ECDSA_SIG_LEN);

    if (sceUtilsBufferCopyWithRange(NULL, 0, g_pWorkData,
        KIRK_ECDSA_PUBLIC_KEY_LEN + KIRK_ECDSA_SRC_DATA_LEN + KIRK_ECDSA_SIG_LEN, KIRK_CMD_SIG_VER_ECDSA) != 0) {
        status = SCE_ERROR_INVALID_VALUE;
    } else {
        status = SCE_ERROR_OK;
    }

    OPENPSID_CLEAR(g_pWorkData, KIRK_ECDSA_PUBLIC_KEY_LEN + KIRK_ECDSA_SRC_DATA_LEN + KIRK_ECDSA_SIG_LEN);

    if (sceKernelSignalSema(g_semaId, 1) != 0)
        status = SCE_ERROR_SEMAPHORE;

end:
    pspSetK1(oldK1);
    return status;
}

/* 0x00002FA8 is __udivdi3 from libgcc (-lgcc). */
