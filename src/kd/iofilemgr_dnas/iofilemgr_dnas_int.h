/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#include <common_imp.h>
#include <iofilemgr_kernel.h>

/* Error codes of this module (facility 0x51). The names are ours. */
#define SCE_DNAS_PGD_ERROR_INVALID_ARGUMENT     0x80510201
#define SCE_DNAS_PGD_ERROR_TOO_MANY_FILES       0x80510202
#define SCE_DNAS_PGD_ERROR_NO_KEY               0x80510203
#define SCE_DNAS_PGD_ERROR_INVALID_HEADER       0x80510204
#define SCE_DNAS_PGD_ERROR_INVALID_DATA         0x80510205
#define SCE_DNAS_PGD_ERROR_NOT_OPEN             0x80510206
#define SCE_DNAS_PGD_ERROR_INVALID_BLOCK        0x80510207

/* errno ESPIPE, not in common/errors.h */
#define SCE_DNAS_ERROR_ERRNO_ILLEGAL_SEEK       0x8001001D

/* ioctl commands handled by the hook. */
#define DNAS_IOCTL_SET_KEY                      0x04100001
#define DNAS_IOCTL_SET_BASE_OFFSET              0x04100002
#define DNAS_IOCTL_SET_NO_VERIFY                0x04100003
#define DNAS_IOCTL_CLEAR_NO_VERIFY              0x04100004
#define DNAS_IOCTL_READ_RAW                     0x04100005
#define DNAS_IOCTL_CHECK_KEY                    0x04100006
#define DNAS_IOCTL_GET_DATA_SIZE                0x04100010

#define DNAS_MAX_FILES                          8

/* DnasFile.openFlags */
#define DNAS_OPEN_FIXED_KEY2                    0x01
#define DNAS_OPEN_FIXED_KEY1                    0x02
#define DNAS_OPEN_DRM_TYPE1                     0x04
#define DNAS_OPEN_KEY_INDEX_HIGH                0x08
/* DnasFile.flags: the above, plus */
#define DNAS_FILE_KEY_SET                       0x10

/* amctrl (BBMac / BBCipher) */
typedef struct {
    u32 type;       // 0
    u32 seed;       // 4
    u8 key[16];     // 8
} SceBBCipherKey;   // 0x18

typedef struct {
    u32 type;       // 0
    u8 key[16];     // 4
    u8 pad[16];     // 20
    u32 padSize;    // 36
} SceBBMacKey;      // 0x28

/* lib/libsceAmctrl_driver.a only has the NID names. */
#define sceDrmBBCipherUpdate    sceAmctrl_driver_0785C974
#define sceDrmBBCipherInit      sceAmctrl_driver_1CCB66D2
#define sceDrmBBMacInit         sceAmctrl_driver_525B8218
#define sceDrmBBCipherFinal     sceAmctrl_driver_9951C50F
#define sceDrmBBMacFinal        sceAmctrl_driver_EF95A213
#define sceDrmBBMacFinal2       sceAmctrl_driver_F5186D8E

s32 sceDrmBBMacInit(SceBBMacKey *mkey, s32 type);
/* MacUpdate-like (NID 0x9227EA79) */
s32 sceAmctrl_driver_9227EA79(SceBBMacKey *mkey, void *buf, SceSize size);
s32 sceDrmBBMacFinal(SceBBMacKey *mkey, u8 *out, u8 *versionKey);
s32 sceDrmBBMacFinal2(SceBBMacKey *mkey, u8 *mac, u8 *versionKey);
s32 sceDrmBBCipherInit(SceBBCipherKey *ckey, s32 type, s32 mode, u8 *headerKey, u8 *versionKey, u32 seed);
s32 sceDrmBBCipherUpdate(SceBBCipherKey *ckey, void *buf, SceSize size);
/* CipherUpdate variant used for 4-byte aligned buffers (NID 0xE04ADD4C) */
s32 sceAmctrl_driver_E04ADD4C(SceBBCipherKey *ckey, void *buf, SceSize size);
s32 sceDrmBBCipherFinal(SceBBCipherKey *ckey);

/* State of one opened encrypted file. The first 0x30 bytes are the decrypted part of the PGD header. */
typedef struct {
    u8 dataKey[16];     // 0x00
    u32 unk10;          // 0x10
    u32 dataSize;       // 0x14
    u32 blockSize;      // 0x18
    u32 dataOffset;     // 0x1C
    u8 unk20[16];       // 0x20
    u32 keyIndex;       // 0x30
    u8 versionKey[16];  // 0x34
    u32 openFlags;      // 0x44
    u32 flags;          // 0x48
    u32 baseOffset;     // 0x4C
    u32 pos;            // 0x50
    u32 dataStart;      // 0x54
    u32 tableStart;     // 0x58
    u32 noVerify;       // 0x5C
} DnasFile;             // 0x60

/* What SceIoHook really is for us: iofilemgr's SceIoIob has 4 more bytes after the hook (unk132). */
typedef struct {
    SceIoHook hook;     // 0x0
    DnasFile *file;     // 0xC
} DnasHook;

/* The 0x90-byte header at the start of an encrypted file. */
typedef struct {
    u8 magic[4];        // 0x00 "\0PGD"
    u32 keyIndex;       // 0x04
    u32 drmType;        // 0x08
    u32 unkC;           // 0x0C
    u8 headerKey[16];   // 0x10
    u8 unk20[16];       // 0x20
    u8 dataKey[16];     // 0x30 0x30..0x60 is encrypted
    u32 unk40;          // 0x40
    u32 dataSize;       // 0x44
    u32 blockSize;      // 0x48
    u32 dataOffset;     // 0x4C
    u8 unk50[16];       // 0x50
    u8 tableMac[16];    // 0x60
    u8 versionMac[16];  // 0x70
    u8 fixedMac[16];    // 0x80
} DnasPgdHeader;        // 0x90

/* .data, 0x1980 */
typedef struct {
    DnasFile files[DNAS_MAX_FILES];     // 0x000
    SceUID sema;                        // 0x300
    u32 openCount;                      // 0x304
    u8 unk308[8];                       // 0x308
    u8 fixedKey1[16];                   // 0x310
    u8 fixedKey2[16];                   // 0x320
} DnasState;                            // 0x330

/* .bss, 0x1CC0 */
typedef struct {
    u8 buf[0x400];          // 0x000 header / bounce buffer / table MAC buffer
    u8 table[0x200];        // 0x400 per-block MACs
    SceBBCipherKey ckey;    // 0x600
    SceBBMacKey mkey;       // 0x618
} DnasWork;                 // 0x640
