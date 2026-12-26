/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/libgameupdate.h
 *
 * The game patch check library (libgameupdate.prx, sceGameUpdate).
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/libgameupdate), checked against and corrected for the 6.60 module.
 */

#ifndef LIBGAMEUPDATE_H
#define LIBGAMEUPDATE_H

#include <common/types.h>

#define SCE_GAMEUPDATE_ERROR_NOT_INITIALIZED        0x80560001
#define SCE_GAMEUPDATE_ERROR_ALREADY_INITIALIZED    0x80560002
#define SCE_GAMEUPDATE_ERROR_INVALID_ARGUMENT       0x80560003
#define SCE_GAMEUPDATE_ERROR_HTTP_OUT_OF_MEMORY     0x80560004
#define SCE_GAMEUPDATE_ERROR_HTTP_LOCAL             0x80560005
#define SCE_GAMEUPDATE_ERROR_HTTP_CONNECTION        0x80560006
#define SCE_GAMEUPDATE_ERROR_HTTP_PROXY             0x80560007
#define SCE_GAMEUPDATE_ERROR_HTTP_BAD_RESPONSE      0x80560008
#define SCE_GAMEUPDATE_ERROR_PARSER_FAILED          0x80560009
#define SCE_GAMEUPDATE_ERROR_BAD_RESPONSE           0x8056000A
#define SCE_GAMEUPDATE_ERROR_BUSY                   0x8056000B
#define SCE_GAMEUPDATE_ERROR_ABORTED                0x8056000C
#define SCE_GAMEUPDATE_ERROR_INTERNAL               0x80560080
#define SCE_GAMEUPDATE_ERROR_OUT_OF_MEMORY          0x80560081
#define SCE_GAMEUPDATE_ERROR_NOT_FOUND              0x80560082

/* SceGameUpdateResult.status */
#define SCE_GAMEUPDATE_STATUS_NO_UPDATE             0
#define SCE_GAMEUPDATE_STATUS_UPDATE_FOUND          1
#define SCE_GAMEUPDATE_STATUS_SYSTEM_UPDATE_NEEDED  2
#define SCE_GAMEUPDATE_STATUS_MAINTENANCE           3

typedef struct {
    void *(*allocFunc)(SceSize size); // 0x0
    void (*freeFunc)(void *ptr); // 0x4
    char titleId[13]; // 0x8
    char appVersion[6]; // 0x15, "xx.yy" or empty
    char systemVersion[9]; // 0x1B, "x.yy" or "xx.yy"
} SceGameUpdateInitParam;

typedef struct {
    SceSize size; // 0x0, 16
    s32 status; // 0x4
    char version[6]; // 0x8, version of the newest patch
} SceGameUpdateResult; // size: 16

typedef struct {
    char tag[20]; // 0x0
    char title[128]; // 0x14, title of the newest patch
    u32 numPackages; // 0x94
} SceGameUpdateDetail;

typedef struct {
    u64 size; // 0x0
    u8 sha1sum[20]; // 0x8
    char url[256]; // 0x1C
} SceGameUpdatePackageInfo;

s32 sceGameUpdateInit(s32 mode);
s32 sceGameUpdateInitInternal(s32 mode, const SceGameUpdateInitParam *param);
s32 sceGameUpdateTerm(void);
s32 sceGameUpdateRun(SceGameUpdateResult *result);
s32 sceGameUpdateRunInternal(SceGameUpdateResult *result, SceGameUpdateDetail *detail);
s32 sceGameUpdateAbort(void);
/* Gets the information of the index-th patch package, oldest first. */
s32 sceGameUpdate_D92F50CA(u32 index, SceGameUpdatePackageInfo *info);

#endif /* LIBGAMEUPDATE_H */
