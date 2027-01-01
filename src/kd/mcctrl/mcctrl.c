/* Copyright (C) 2011, 2012, 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/src/kd/mcctrl/mcctrl.c
 *
 * sceMcctrl: the key exchange used by the memory card applications (MS app / VSH) to authenticate the console.
 *
 * The console's certificate is read from the ID storage (key 0x100), checked by the openpsid module (sceDdrdb), and
 * a fresh ECDSA key pair is created. The exchanged blobs are encrypted by sceDdrdbEncrypt and carry a 16-byte keyed
 * SHA-1 trailer (see mcctrlMac()).
 *
 * Original author: _Felix_
 */

#include <common_imp.h>

#include <idstorage.h>
#include <openpsid_ddrdb.h>

SCE_MODULE_INFO("sceMcctrl", SCE_MODULE_KERNEL | SCE_MODULE_KIRK_SEMAPHORE_LIB | SCE_MODULE_ATTR_EXCLUSIVE_LOAD
                | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 1);
SCE_SDK_VERSION(0x06060002); /* not SDK_VERSION: this module was built with 6.60.0002 */

/* The error codes of this module, all in the 0x8053xxxx facility. */
#define MCCTRL_ERROR_NOT_INITIALIZED    0x80530001
#define MCCTRL_ERROR_INVALID_SIZE       0x80530002
#define MCCTRL_ERROR_ENCRYPT            0x80530003
#define MCCTRL_ERROR_DECRYPT            0x80530004
#define MCCTRL_ERROR_MAC                0x80530006
#define MCCTRL_ERROR_KEYGEN             0x80530010
#define MCCTRL_ERROR_MUL                0x80530011
#define MCCTRL_ERROR_ID_STORAGE         0x80530012
#define MCCTRL_ERROR_CERTIFICATE        0x80530013
#define MCCTRL_ERROR_SIGGEN             0x80530018
#define MCCTRL_ERROR_SIGVRY_1           0x80530019
#define MCCTRL_ERROR_SIGVRY_2           0x8053001A
#define MCCTRL_ERROR_HASH               0x80530020
#define MCCTRL_ERROR_HASH_MISMATCH      0x80530021
#define MCCTRL_ERROR_ID_MISMATCH        0x80530028
#define MCCTRL_ERROR_KEY_MISMATCH       0x80530029

/* Errors of this module returned by the exports get 0x300 or'ed in. */
#define MCCTRL_ERROR_FACILITY_MASK      0xFFFF0000
#define MCCTRL_ERROR_FACILITY           0x80530000
#define MCCTRL_ERROR_EXPORT_FLAG        0x80530300

static s32 mcctrlEncryptMac(u8 *src, u8 *dst, u32 size);
static s32 mcctrlDecryptMac(u8 *src, u8 *dst, u32 size);
static s32 mcctrlMac(u8 *data, u32 size, u8 *mac);
static s32 mcctrlGetCertificate(u8 *cert, u32 size);
static void mcctrlInit(s32 unk1, s32 unk2);
static s32 mcctrlRandom(u8 *buf, u32 size);
static s32 mcctrlGenKeyPair(u8 *keyPair);
static s32 mcctrlMul(u8 *newPoint, u8 *basePoint, u8 *privKey);
static s32 mcctrlHash(u8 *data, u32 size, u8 *digest);
static s32 mcctrlVerifyCertificate(u8 *cert);
static s32 mcctrlVerifySignature(u8 *sig, u8 *pubKey, u8 *data, u32 size);
static s32 mcctrlSign(u8 *sig, u8 *privKey, u8 *data, u32 size);
static s32 mcctrlEncrypt(u8 *src, u8 *dst, u32 size);
static s32 mcctrlDecrypt(u8 *src, u8 *dst, u32 size);

static s32 g_isInit; /* 0x000012C0 */
static u8 g_mcctrlKey[288]; /* 0x000012C4 */
static u8 g_mcctrlBuf[632]; /* 0x000013E4 */
static u8 g_mcctrlHashBuf[208]; /* 0x0000165C */
static u8 g_mcctrlMacBuf[84]; /* 0x0000172C */

static inline void mcctrlZero(u8 *dst, u32 size)
{
    u32 i;

    for (i = 0; i < size; i++)
        dst[i] = 0;
}

static inline void mcctrlCopy(u8 *dst, const u8 *src, s32 size)
{
    s32 i;

    for (i = 0; i < size; i++)
        dst[i] = src[i];
}

static inline s32 mcctrlCompare(const s8 *a, const s8 *b, s32 size)
{
    s32 i;
    s32 diff;

    diff = 0;
    for (i = 0; i < size; i++) {
        s8 c1 = *a++;
        s8 c2 = *b++;

        if (c1 != c2) {
            diff = c1 - c2;
            break;
        }
    }
    return diff;
}

/*
 * Subroutine module_start - Address 0x00000000
 * Exported in syslib
 */
s32 module_start(SceSize argSize __attribute__((unused)), void *argp __attribute__((unused)))
{
    return SCE_ERROR_OK;
}

/*
 * Subroutine module_stop - Address 0x00000008
 * Exported in syslib
 */
s32 module_stop(SceSize argSize __attribute__((unused)), void *argp __attribute__((unused)))
{
    return SCE_ERROR_OK;
}

/*
 * Subroutine sceMcctrl_3EF531DB - Address 0x00000010
 * Exported in sceMcctrl
 */
s32 sceMcctrl_3EF531DB(void)
{
    if (g_isInit == 0) {
        mcctrlInit(0, 0);
        g_isInit = 1;
    }
    return SCE_ERROR_OK;
}

/*
 * Subroutine sceMcctrl_877CD3A5 - Address 0x00000058
 * Exported in sceMcctrl
 */
s32 sceMcctrl_877CD3A5(void)
{
    g_isInit = 0;
    return SCE_ERROR_OK;
}

/*
 * Subroutine sceMcctrl_1EDFD6BB - Address 0x00000068
 * Exported in sceMcctrl
 *
 * Starts the exchange: reads and verifies the console certificate, creates a new key pair and returns the
 * encrypted private part (288 bytes, in privOut) and the encrypted public key + certificate (176 bytes, in pubOut).
 */
s32 sceMcctrl_1EDFD6BB(u8 *privOut, u8 *pubOut)
{
    u32 status;

    status = MCCTRL_ERROR_NOT_INITIALIZED;
    if (g_isInit != 0) {
        mcctrlZero(g_mcctrlBuf, 176);
        mcctrlZero(g_mcctrlKey, 288);

        status = MCCTRL_ERROR_ID_STORAGE;
        if (mcctrlGetCertificate(&g_mcctrlKey[76], 184) == 0) {
            status = MCCTRL_ERROR_CERTIFICATE;
            if (mcctrlVerifyCertificate(&g_mcctrlKey[76]) == 0) {
                status = MCCTRL_ERROR_KEYGEN;
                if (mcctrlGenKeyPair(&g_mcctrlKey[16]) == 0) {
                    /* public key */
                    mcctrlCopy(&g_mcctrlBuf[16], &g_mcctrlKey[36], 40);
                    /* certificate */
                    mcctrlCopy(&g_mcctrlBuf[56], &g_mcctrlKey[76], 96);

                    mcctrlRandom(g_mcctrlBuf, 16);
                    status = mcctrlEncryptMac(g_mcctrlBuf, pubOut, 176);
                    if (status == 0) {
                        mcctrlRandom(g_mcctrlKey, 16);
                        status = mcctrlEncryptMac(g_mcctrlKey, privOut, 288);
                    }
                }
            }
        }
    }
    mcctrlRandom(g_mcctrlKey, 288);
    mcctrlRandom(g_mcctrlBuf, 632);

    if ((status & MCCTRL_ERROR_FACILITY_MASK) == MCCTRL_ERROR_FACILITY)
        status |= MCCTRL_ERROR_EXPORT_FLAG;
    return status;
}

/*
 * Subroutine sceMcctrl_7CAC25B2 - Address 0x00000230
 * Exported in sceMcctrl
 *
 * Checks the peer's answer (288 bytes, in peer) against the state returned by sceMcctrl_1EDFD6BB (priv), derives the
 * shared key, signs the 32 + 64 + 16 bytes of data given and returns the new encrypted state (in priv) and the signed
 * answer (304 bytes, in out).
 */
s32 sceMcctrl_7CAC25B2(u8 *priv, u8 *peer, u8 *data1, u8 *data2, u8 *data3, u8 *out)
{
    u32 status;

    status = MCCTRL_ERROR_NOT_INITIALIZED;
    if (g_isInit != 0) {
        mcctrlZero(&g_mcctrlBuf[328], 304);

        status = mcctrlDecryptMac(peer, &g_mcctrlBuf[40], 288);
        if (status != 0)
            goto end;

        status = mcctrlDecryptMac(priv, g_mcctrlKey, 288);
        if (status != 0)
            goto end;

        status = MCCTRL_ERROR_CERTIFICATE;
        if (mcctrlVerifyCertificate(&g_mcctrlKey[76]) != 0)
            goto end;

        mcctrlCopy(g_mcctrlHashBuf, &g_mcctrlBuf[212], 56);
        status = MCCTRL_ERROR_SIGVRY_1;
        if (mcctrlVerifySignature(&g_mcctrlBuf[268], &g_mcctrlKey[172], g_mcctrlHashBuf, 56) != 0)
            goto end;

        mcctrlCopy(g_mcctrlHashBuf, &g_mcctrlBuf[56], 96);
        status = MCCTRL_ERROR_SIGVRY_2;
        if (mcctrlVerifySignature(&g_mcctrlBuf[152], &g_mcctrlBuf[228], g_mcctrlHashBuf, 96) != 0)
            goto end;

        status = MCCTRL_ERROR_KEY_MISMATCH;
        if (mcctrlCompare((s8 *)&g_mcctrlBuf[96], (s8 *)&g_mcctrlKey[36], 40) != 0)
            goto end;

        status = MCCTRL_ERROR_ID_MISMATCH;
        if (mcctrlCompare((s8 *)&g_mcctrlBuf[136], (s8 *)&g_mcctrlKey[76], 16) != 0)
            goto end;

        status = MCCTRL_ERROR_MUL;
        if (mcctrlMul(g_mcctrlBuf, &g_mcctrlBuf[56], &g_mcctrlKey[16]) != 0)
            goto end;

        mcctrlCopy(g_mcctrlHashBuf, g_mcctrlBuf, 20);
        mcctrlCopy(&g_mcctrlHashBuf[20], &g_mcctrlBuf[56], 96);
        if (mcctrlHash(g_mcctrlHashBuf, 116, g_mcctrlHashBuf) != 0)
            goto hash_error;

        status = MCCTRL_ERROR_HASH_MISMATCH;
        if (mcctrlCompare((s8 *)&g_mcctrlBuf[192], (s8 *)g_mcctrlHashBuf, 20) != 0)
            goto end;

        mcctrlCopy(&g_mcctrlBuf[344], &g_mcctrlKey[36], 40);
        mcctrlCopy(&g_mcctrlBuf[384], &g_mcctrlBuf[56], 40);
        mcctrlCopy(&g_mcctrlBuf[424], &g_mcctrlBuf[212], 16);
        mcctrlCopy(&g_mcctrlBuf[500], data1, 32);
        mcctrlCopy(&g_mcctrlBuf[532], data2, 64);
        mcctrlCopy(&g_mcctrlBuf[596], data3, 16);

        mcctrlCopy(g_mcctrlHashBuf, &g_mcctrlBuf[344], 96);
        mcctrlCopy(&g_mcctrlHashBuf[96], &g_mcctrlBuf[500], 32);
        mcctrlCopy(&g_mcctrlHashBuf[128], &g_mcctrlBuf[532], 64);
        mcctrlCopy(&g_mcctrlHashBuf[192], &g_mcctrlBuf[596], 16);
        status = MCCTRL_ERROR_SIGGEN;
        if (mcctrlSign(&g_mcctrlBuf[440], &g_mcctrlKey[212], g_mcctrlHashBuf, 208) != 0)
            goto end;

        mcctrlCopy(g_mcctrlHashBuf, g_mcctrlBuf, 20);
        mcctrlCopy(&g_mcctrlHashBuf[20], &g_mcctrlBuf[344], 96);
        if (mcctrlHash(g_mcctrlHashBuf, 116, g_mcctrlHashBuf) != 0)
            goto hash_error;

        mcctrlCopy(&g_mcctrlBuf[480], g_mcctrlHashBuf, 20);

        /* the new state only keeps the shared key */
        mcctrlZero(g_mcctrlKey, 288);
        mcctrlCopy(&g_mcctrlKey[16], g_mcctrlBuf, 20);

        mcctrlRandom(&g_mcctrlBuf[328], 16);
        status = mcctrlEncryptMac(&g_mcctrlBuf[328], out, 304);
        if (status == 0) {
            mcctrlRandom(g_mcctrlKey, 16);
            status = mcctrlEncryptMac(g_mcctrlKey, priv, 288);
        }
    }
    goto end;

hash_error:
    status = MCCTRL_ERROR_HASH;

end:
    mcctrlRandom(g_mcctrlKey, 288);
    mcctrlRandom(g_mcctrlBuf, 632);
    mcctrlRandom(g_mcctrlHashBuf, 208);

    if ((status & MCCTRL_ERROR_FACILITY_MASK) == MCCTRL_ERROR_FACILITY)
        status |= MCCTRL_ERROR_EXPORT_FLAG;
    return status;
}

/*
 * Subroutine sceMcctrl_9618EE57 - Address 0x000008A0
 * Exported in sceMcctrl
 *
 * Returns the size (rounded up to 16) of the data whose encrypted big-endian length is in the first 4 bytes of
 * header, if it fits in bufSize.
 */
s32 sceMcctrl_9618EE57(u8 *state, u8 *header, u32 bufSize)
{
    u32 status;
    u32 i;
    u32 len;

    status = MCCTRL_ERROR_NOT_INITIALIZED;
    if (g_isInit != 0 && (status = mcctrlDecryptMac(state, g_mcctrlKey, 288)) == 0) {
        for (i = 0; i < 4; i++)
            g_mcctrlBuf[i] = header[i] ^ g_mcctrlKey[32 + i];

        len = (g_mcctrlBuf[0] << 24) | (g_mcctrlBuf[1] << 16) | (g_mcctrlBuf[2] << 8) | g_mcctrlBuf[3];
        status = MCCTRL_ERROR_DECRYPT;
        if (len <= bufSize)
            status = (len + 15) & ~0xF;
    }
    mcctrlRandom(g_mcctrlKey, 288);
    mcctrlRandom(g_mcctrlBuf, 632);

    if ((status & MCCTRL_ERROR_FACILITY_MASK) == MCCTRL_ERROR_FACILITY)
        status |= MCCTRL_ERROR_EXPORT_FLAG;
    return status;
}

/*
 * Subroutine sceMcctrl_61550814 - Address 0x000009D0
 * Exported in sceMcctrl
 *
 * Decrypts data (size bytes: the 4-byte length header, then the encrypted payload) into out (outSize bytes) and
 * returns the payload length.
 */
s32 sceMcctrl_61550814(u8 *state, u8 *data, u32 size, u8 *out, u32 outSize)
{
    u32 status;
    u32 i;
    s32 j;
    s32 k;
    u32 len;

    status = MCCTRL_ERROR_NOT_INITIALIZED;
    if (g_isInit != 0 && (status = mcctrlDecryptMac(state, g_mcctrlKey, 288)) == 0) {
        for (i = 0; i < 4; i++)
            g_mcctrlBuf[i] = data[i] ^ g_mcctrlKey[32 + i];

        len = (g_mcctrlBuf[0] << 24) | (g_mcctrlBuf[1] << 16) | (g_mcctrlBuf[2] << 8) | g_mcctrlBuf[3];
        status = MCCTRL_ERROR_INVALID_SIZE;
        if (((len + 15) & ~0xF) <= outSize) {
            status = mcctrlDecryptMac(data + 4, out, size - 4);
            if (status == 0) {
                /* the key stream is the shared key, encrypted again every 16 bytes */
                for (j = 0; (u32)j < len; j++) {
                    k = j % 16;
                    out[j] ^= g_mcctrlKey[16 + k];
                    if (k == 15) {
                        if (mcctrlEncrypt(&g_mcctrlKey[16], &g_mcctrlKey[16], 16) < 0) {
                            status = MCCTRL_ERROR_DECRYPT;
                            goto end;
                        }
                    }
                }
                status = len;
            }
        }
    }

end:
    mcctrlRandom(g_mcctrlKey, 288);
    mcctrlRandom(g_mcctrlBuf, 632);

    if ((status & MCCTRL_ERROR_FACILITY_MASK) == MCCTRL_ERROR_FACILITY)
        status |= MCCTRL_ERROR_EXPORT_FLAG;
    return status;
}

/*
 * Subroutine sub_00000BC0 - Address 0x00000BC0
 *
 * Encrypts the first size - 16 bytes of src into dst and appends their MAC.
 */
static s32 mcctrlEncryptMac(u8 *src, u8 *dst, u32 size)
{
    if (size & 0xF)
        return MCCTRL_ERROR_INVALID_SIZE;

    if (mcctrlEncrypt(src, dst, size - 16) < 0)
        return MCCTRL_ERROR_ENCRYPT;

    return mcctrlMac(dst, size - 16, dst + size - 16);
}

/*
 * Subroutine sub_00000C40 - Address 0x00000C40
 *
 * Checks the MAC at the end of src and decrypts the size - 16 bytes before it into dst.
 */
static s32 mcctrlDecryptMac(u8 *src, u8 *dst, u32 size)
{
    s32 status;
    u8 mac[16];

    if (size & 0xF)
        return MCCTRL_ERROR_INVALID_SIZE;

    status = mcctrlMac(src, size - 16, mac);
    if (status >= 0) {
        status = MCCTRL_ERROR_MAC;
        if (mcctrlCompare((s8 *)(src + size - 16), (s8 *)mac, 16) == 0) {
            status = mcctrlDecrypt(src, dst, size - 16);
            if (status < 0)
                status = MCCTRL_ERROR_DECRYPT;
        }
    }
    mcctrlRandom(mac, 16);
    return status;
}

/*
 * The 64-byte MAC key. The original keeps it in the middle of mcctrlMac()'s code, behind a branch and a dead
 * "jr $ra", which this reproduces.
 */
static inline const u8 *mcctrlGetMacKey(void)
{
    const u8 *key;

    asm(".set push\n"
        ".set noreorder\n"
        "lui %0, %%hi(1f)\n"
        "addiu %0, %0, %%lo(1f)\n"
        "b 2f\n"
        "nop\n"
        "jr $ra\n"
        "nop\n"
        "1:\n"
        ".word 0x2021CDAA, 0xB64FDA4E, 0x8891FEDA, 0x3BC6A8CD\n"
        ".word 0x9EB34F8D, 0x12F769F8, 0x4F108508, 0x5CFB72DF\n"
        ".word 0x0C4460EC, 0x3F222AD6, 0x52E27FF3, 0x75D00F40\n"
        ".word 0x3B9C492B, 0x30826A0A, 0xCE4D6B44, 0x20D12AC2\n"
        "nop\n"
        "2:\n"
        ".set pop\n"
        : "=r" (key));
    return key;
}

/*
 * Subroutine sub_00000D34 - Address 0x00000D34
 *
 * mac = the first 16 bytes of SHA-1(key || SHA-1(data)).
 */
static s32 mcctrlMac(u8 *data, u32 size, u8 *mac)
{
    s32 status;

    status = MCCTRL_ERROR_MAC;
    if (mcctrlHash(data, size, &g_mcctrlMacBuf[64]) >= 0) {
        mcctrlCopy(g_mcctrlMacBuf, mcctrlGetMacKey(), 64);

        status = mcctrlHash(g_mcctrlMacBuf, 84, g_mcctrlMacBuf);
        if (status < 0)
            status = MCCTRL_ERROR_MAC;
        else
            mcctrlCopy(mac, g_mcctrlMacBuf, 16);
    }
    mcctrlRandom(g_mcctrlMacBuf, 84);
    return status;
}

/*
 * Subroutine sub_00000E70 - Address 0x00000E70
 *
 * Reads the console certificate (at most 184 bytes) from the ID storage, key 0x100 offset 0x38.
 */
static s32 mcctrlGetCertificate(u8 *cert, u32 size)
{
    s32 status;

    if (size >= 184)
        size = 184;

    status = sceIdStorageLookup(0x100, 0x38, cert, size);
    if (status > 0)
        status = 0;
    return status;
}

/* Subroutine sub_00000EAC - Address 0x00000EAC */
static void mcctrlInit(s32 unk1 __attribute__((unused)), s32 unk2 __attribute__((unused)))
{
}

/*
 * Subroutine sub_00000EB4 - Address 0x00000EB4
 *
 * Fills buf with random bytes (used to wipe the buffers).
 */
static s32 mcctrlRandom(u8 *buf, u32 size)
{
    s32 status;
    u32 i;
    u8 rnd[20];

    status = SCE_ERROR_OK;
    for (i = 0; i < size; i++) {
        if (i % 20 == 0) {
            status = sceDdrdbPrngen(rnd);
            if (status < 0)
                return status;
        }
        buf[i] = rnd[i % 20];
    }
    return status;
}

/* Subroutine sub_00000F68 - Address 0x00000F68 */
static s32 mcctrlGenKeyPair(u8 *keyPair)
{
    return sceDdrdbMul1(keyPair);
}

/* Subroutine sub_00000F84 - Address 0x00000F84 */
static s32 mcctrlMul(u8 *newPoint, u8 *basePoint, u8 *privKey)
{
    return sceDdrdbMul2(privKey, basePoint, newPoint);
}

/* Subroutine sub_00000FA8 - Address 0x00000FA8 */
static s32 mcctrlHash(u8 *data, u32 size, u8 *digest)
{
    return sceDdrdbHash(data, size, digest);
}

/* Subroutine sub_00000FC4 - Address 0x00000FC4 */
static s32 mcctrlVerifyCertificate(u8 *cert)
{
    return sceDdrdbCertvry(cert);
}

/* Subroutine sub_00000FE0 - Address 0x00000FE0 */
static s32 mcctrlVerifySignature(u8 *sig, u8 *pubKey, u8 *data, u32 size)
{
    s32 status;
    u8 digest[20];

    status = sceDdrdbHash(data, size, digest);
    if (status < 0)
        return status;
    status = sceDdrdbSigvry(pubKey, digest, sig);
    return status;
}

/* Subroutine sub_00001040 - Address 0x00001040 */
static s32 mcctrlSign(u8 *sig, u8 *privKey, u8 *data, u32 size)
{
    s32 status;
    u8 digest[20];

    status = sceDdrdbHash(data, size, digest);
    if (status < 0)
        return status;
    status = sceDdrdbSiggen(privKey, digest, sig);
    return status;
}

/* Subroutine sub_000010A0 - Address 0x000010A0 */
static s32 mcctrlEncrypt(u8 *src, u8 *dst, u32 size)
{
    u32 i;

    for (i = 0; i < size; i++)
        dst[i] = src[i];
    return sceDdrdbEncrypt(dst, size);
}

/* Subroutine sub_000010E8 - Address 0x000010E8 */
static s32 mcctrlDecrypt(u8 *src, u8 *dst, u32 size)
{
    u32 i;

    for (i = 0; i < size; i++)
        dst[i] = src[i];
    return sceDdrdbDecrypt(dst, size);
}
