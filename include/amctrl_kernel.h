/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * amctrl_kernel.h
 *
 * BB (PGD/EDATA DRM) MAC and cipher functions of sceAmctrl_driver.
 */

#ifndef AMCTRL_KERNEL_H
#define AMCTRL_KERNEL_H

#include "common_header.h"

/* Error codes of this module (facility 0x51). The names are ours. */
#define SCE_AMCTRL_ERROR_MAC_MISMATCH       0x80510300
#define SCE_AMCTRL_ERROR_INVALID_SIZE       0x80510301
#define SCE_AMCTRL_ERROR_INVALID_MAC_KEY    0x80510302
/* KIRK command 4/7 (key seed) failed */
#define SCE_AMCTRL_ERROR_KIRK_SEED          0x80510311
/* KIRK command 5/8 (fuse key) failed */
#define SCE_AMCTRL_ERROR_KIRK_FUSE          0x80510312
/* KIRK command 0xE (random number generator) failed */
#define SCE_AMCTRL_ERROR_KIRK_PRNG          0x80510315

typedef struct {
    u32 type;       // 0
    u32 seed;       // 4 block counter of the cipher
    u8 key[16];     // 8
} SceBBCipherKey;   // 0x18

typedef struct {
    u32 type;       // 0
    u8 key[16];     // 4 CBC-MAC state
    u8 pad[16];     // 20 pending (not yet hashed) data
    u32 padSize;    // 36
} SceBBMacKey;      // 0x28

s32 sceDrmBBMacInit(SceBBMacKey *mkey, s32 type);
s32 sceDrmBBMacUpdate(SceBBMacKey *mkey, void *buf, SceSize size);
/* MacUpdate which uses the large buffer of the module, if it has one. */
s32 sceAmctrl_driver_9227EA79(SceBBMacKey *mkey, void *buf, SceSize size);
s32 sceDrmBBMacFinal(SceBBMacKey *mkey, u8 *mac, u8 *versionKey);
s32 sceDrmBBMacFinal2(SceBBMacKey *mkey, u8 *mac, u8 *versionKey);
s32 sceDrmBBCipherInit(SceBBCipherKey *ckey, s32 type, s32 mode, u8 *headerKey, u8 *versionKey, u32 seed);
s32 sceDrmBBCipherUpdate(SceBBCipherKey *ckey, void *buf, SceSize size);
/* CipherUpdate for 4-byte aligned buffers, uses the large buffer of the module, if it has one. */
s32 sceAmctrl_driver_E04ADD4C(SceBBCipherKey *ckey, void *buf, SceSize size);
s32 sceDrmBBCipherFinal(SceBBCipherKey *ckey);

#endif /* AMCTRL_KERNEL_H */
