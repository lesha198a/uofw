/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* lib/libsceAmctrl_driver.a exports these under their NID names; define before amctrl_kernel.h is included. */
#define sceDrmBBCipherUpdate    sceAmctrl_driver_0785C974
#define sceDrmBBCipherInit      sceAmctrl_driver_1CCB66D2
#define sceDrmBBMacInit         sceAmctrl_driver_525B8218
#define sceDrmBBMacUpdate       sceAmctrl_driver_58163FBE
#define sceDrmBBCipherFinal     sceAmctrl_driver_9951C50F
#define sceDrmBBMacFinal        sceAmctrl_driver_EF95A213
#define sceDrmBBMacFinal2       sceAmctrl_driver_F5186D8E

#include <amctrl_kernel.h>
#include <common_imp.h>
#include <psheet_kernel.h>

/* Module state, 0x2A40 in .data. */
typedef struct {
    SceUID semaId;          // 0x00
    SceUID semaId2;         // 0x04 only deleted, never created
    u32 done;               // 0x08
    u32 total;              // 0x0C
    u8 *buf;                // 0x10 work buffer given to sceDRMInstallInit()
    SceSize bufSize;        // 0x14
    s32 abort;              // 0x18
    u32 unk1C;              // 0x1C
    u8 macKey[2][16];       // 0x20 [0]: package and normal files, [1]: program files
} ScePsheetCtrl;            // 0x40

/* A file of the package (decrypted). */
typedef struct {
    u16 nameOffset;         // 0x0 relative to the entry table
    u16 nameLen;            // 0x2
    u32 dataOffset;         // 0x4 relative to the entry table
    u32 dataSize;           // 0x8
    u32 attr;               // 0xC
} ScePsheetEntry;           // 0x10

/* The 0x60 bytes at the data offset of the package; 0x10..0x50 is encrypted. */
typedef struct {
    u8 headerKey[16];       // 0x00
    u8 paramsKey[16];       // 0x10
    u8 dataKey[16];         // 0x20
    u32 version;            // 0x30 must be 1
    u32 targetArch;         // 0x34 0: any, else bit 0: retail, bit 1: development tool
    u32 contentType;        // 0x38 must be 1
    u32 unk3C;              // 0x3C
    u32 paramsOffset;       // 0x40 relative to the data offset
    u32 numParams;          // 0x44
    u32 entriesOffset;      // 0x48 relative to the data offset
    u32 entriesSize;        // 0x4C end of the file data, relative to the entry table
    u8 mac[16];             // 0x50 MAC of the 0x50 bytes above
} ScePsheetPkgHeader;       // 0x60

/* Work area, 0x2A80 in .bss, cleared after every operation. */
typedef struct {
    u8 buf[0x400];              // 0x000
    ScePsheetEntry entry;       // 0x400
    ScePsheetPkgHeader header;  // 0x410
    SceBBCipherKey decKey;      // 0x470
    SceBBCipherKey encKey;      // 0x488
    SceBBMacKey macKey;         // 0x4A0
    u32 dataOffset;             // 0x4C8 offset of the header in the package
    u32 dataSize;               // 0x4CC
} ScePsheetWork;                // 0x4D0

/* Header of an installed (PGD) file. */
typedef struct {
    u8 magic[4];            // 0x00 "\0PGD"
    u32 keyIndex;           // 0x04
    u32 drmType;            // 0x08
    u32 unk0C;              // 0x0C
    u8 headerKey[16];       // 0x10
    u8 pathMac[16];         // 0x20
    u8 dataKey[16];         // 0x30
    u32 unk40;              // 0x40
    u32 dataSize;           // 0x44
    u32 blockSize;          // 0x48
    u32 dataOffset;         // 0x4C
    u8 unk50[16];           // 0x50
    u8 tableMac[16];        // 0x60
    u8 headerMac[16];       // 0x70
    u8 consoleMac[16];      // 0x80
} ScePsheetPgdHeader;       // 0x90

typedef struct {
    u32 id;                 // 0x0
    u32 value;              // 0x4
} ScePsheetParam;

/* Parameter ids */
#define PSHEET_PARAM_NUM_FILES  0x01010100
#define PSHEET_PARAM_TITLE      0x01050200  /* value: length << 16 | offset of the string */

extern ScePsheetCtrl g_ctrl;    // 0x2A40
extern ScePsheetWork g_work;    // 0x2A80

/* bbox_api_raw.c */
s32 get_package_info(SceUID fd, u8 *key, SceDrmInstallPkgInfo *info);
s32 get_file_info(SceUID fd, u8 *key, u32 index, SceDrmInstallFileInfo *info);
s32 install(SceUID fd, char *path, u8 *key, u8 *key2);
s32 get_progress(SceDrmInstallProgress *progress);
s32 add_progress(u32 size);
s32 set_progress(u32 done, u32 total);
s32 get_state(void);
s32 set_state(s32 state);

/* bbox_access.c */
s32 open_and_mac_check(const char *path);
s32 get_core_header(SceUID fd, u8 *key);
s32 get_archive_header(SceUID fd, u8 *key, u32 index, char *name, u32 maxLen);
s32 get_params(SceUID fd, u8 *key, ScePsheetParam *params, u32 count);
s32 get_string(SceUID fd, u8 *key, u32 ref, char *out, s32 maxLen);
s32 rename_in_dir(char *path, const char *name);
s32 recursive_mkdir(char *path, s32 start);
s32 init_pgd_header(ScePsheetPgdHeader *header);

/* encrypt_wrapper.c */
s32 data_encrypt(void *buf, SceSize size, u8 *versionKey, u8 *headerKey);
s32 create_mac(void *buf, SceSize size, u8 *versionKey, u8 *mac);
s32 encrypt_and_mac(void *buf, SceSize size, u8 *versionKey, u8 *headerKey, u8 *mac);

/* decrypt_wrapper.c */
s32 drmbb_decrypt(void *buf, SceSize size, u32 seed, u8 *versionKey, u8 *headerKey);
s32 drmbb_mac_check(SceUID fd, s32 offset, u32 size, u8 *versionKey, u8 *mac);
