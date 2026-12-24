/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * uOFW/include/memab_kernel.h
 *
 * sceMemab_driver: mutual authentication (ECDSA/ECDH through KIRK) and encryption of the data exchanged
 * after it. All names of the exports are still unknown (NID only).
 */

#ifndef MEMAB_KERNEL_H
#define MEMAB_KERNEL_H

#include "common_header.h"

#define SCE_MEMAB_ERROR_KIRK_RANDOM         (-0x100)    /* KIRK random number / key pair generation failed */
#define SCE_MEMAB_ERROR_KIRK_SHA1           (-0x102)
#define SCE_MEMAB_ERROR_KIRK_MULTIPLY       (-0x103)    /* KIRK point multiplication failed (9BF0C95D) */
#define SCE_MEMAB_ERROR_KIRK_SIGN           (-0x104)
#define SCE_MEMAB_ERROR_KIRK_MULTIPLY_2     (-0x105)    /* KIRK point multiplication failed (C3981EE1) */
#define SCE_MEMAB_ERROR_CERT_VERIFY         (-0x106)
#define SCE_MEMAB_ERROR_SEMAPHORE           (-0x109)
#define SCE_MEMAB_ERROR_KIRK_AES            (-0x10A)
#define SCE_MEMAB_ERROR_KIRK_SIG_VERIFY     (-0x10C)
#define SCE_MEMAB_ERROR_NO_CERT             (-0x10D)    /* certificate not found in ID storage */
#define SCE_MEMAB_ERROR_NOT_INITIALIZED     (-0x200)
#define SCE_MEMAB_ERROR_AUTH_301            (-0x301)    /* handshake verification failures */
#define SCE_MEMAB_ERROR_AUTH_303            (-0x303)
#define SCE_MEMAB_ERROR_AUTH_304            (-0x304)
#define SCE_MEMAB_ERROR_AUTH_305            (-0x305)
#define SCE_MEMAB_ERROR_AUTH_307            (-0x307)
#define SCE_MEMAB_ERROR_AUTH_308            (-0x308)
#define SCE_MEMAB_ERROR_AUTH_309            (-0x309)
#define SCE_MEMAB_ERROR_AUTH_30D            (-0x30D)
#define SCE_MEMAB_ERROR_AUTH_30E            (-0x30E)
#define SCE_MEMAB_ERROR_INVALID_SIZE        (-0x400)
#define SCE_MEMAB_ERROR_SIZE_TOO_LARGE      (-0x401)
#define SCE_MEMAB_ERROR_INVALID_MAC         (-0x500)
#define SCE_MEMAB_ERROR_OLD_COUNT           (-0x600)    /* message counter went backwards */

/* Size of the context filled by the authentication functions. */
#define SCE_MEMAB_CONTEXT_SIZE              (0xC0)

/* Layout of the context once the authentication is complete. The counters are little endian. */
typedef struct {
    u8 key[0x14];       /* 0x00 */
    u8 key2[0x20];      /* 0x14, only the first 0x14 bytes are used as a key */
    u8 recvCount2[8];   /* 0x34 */
    u8 sendCount[8];    /* 0x3C */
    u8 recvCount[8];    /* 0x44 */
    u8 unk4C[0x74];     /* 0x4C */
} SceMemabContext;

/* Initialize the module's session key and counter. */
s32 sceMemab_driver_6DD7339A(void);
/* Clear them. */
s32 sceMemab_driver_D57856A7(void);

/* Authentication, in call order; pCtx has SCE_MEMAB_CONTEXT_SIZE bytes. */
s32 sceMemab_driver_4B54EAAD(u8 *pCtx, u8 *pMsg1Out);
s32 sceMemab_driver_9BF0C95D(u8 *pCtx, u8 *pMsg1, u8 *pMsg2Out);
s32 sceMemab_driver_C3981EE1(u8 *pCtx, u8 *pMsg2, u8 *pMsg3Out);
s32 sceMemab_driver_23E4659B(u8 *pCtx, u8 *pMsg3, u8 *pMsg4Out);
s32 sceMemab_driver_8ABE3445(u8 *pCtx, u8 *pMsg4);

/* Encrypt / authenticate data; pTrailer is 0x20 bytes (counter, padding, MAC). */
s32 sceMemab_driver_3C15BC8C(SceMemabContext *pCtx, u8 *pData, u32 size, u8 *pTrailer, s32 doCrypt);
s32 sceMemab_driver_D47A50B1(SceMemabContext *pCtx, u8 *pData, u32 size, u8 *pTrailer, s32 doCrypt, s32 checkCount);
s32 sceMemab_driver_CB5D3916(SceMemabContext *pCtx, u8 *pData, u32 size, u8 *pTrailer, s32 doCrypt, s32 checkCount);
s32 sceMemab_driver_F742F283(u8 *pData, u32 size, u8 *pTrailer, s32 doCrypt);

/* 16 byte block encryption with a caller supplied 16 byte key. */
s32 sceMemab_driver_9DE8C8CD(u32 *pKey, u8 *pData, u32 size);
s32 sceMemab_driver_9BF1A0A4(u32 *pKey, u8 *pData, u32 size);
/* Generate a random 16 byte key. */
s32 sceMemab_driver_16594684(u32 *pKeyOut);

#endif  /* MEMAB_KERNEL_H */
