/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/libupdown.h
 *
 * The system software update download library (libupdown.prx, sceLibUpdateDL).
 */

#ifndef LIBUPDOWN_H
#define LIBUPDOWN_H

#include <common/types.h>

#define SCE_UPDATEDL_ERROR_NO_MEMORY            0x805F0001
#define SCE_UPDATEDL_ERROR_NOT_INITIALIZED      0x805F0002
#define SCE_UPDATEDL_ERROR_NOT_CONNECTED        0x805F0003
#define SCE_UPDATEDL_ERROR_NO_UPDATE            0x805F0004
#define SCE_UPDATEDL_ERROR_NET                  0x805F0005
#define SCE_UPDATEDL_ERROR_UNK06                0x805F0006
#define SCE_UPDATEDL_ERROR_HTTP                 0x805F0007
#define SCE_UPDATEDL_ERROR_NOT_FOUND            0x805F0008
#define SCE_UPDATEDL_ERROR_ABORTED              0x805F0009
#define SCE_UPDATEDL_ERROR_NO_REQUEST           0x805F000A
#define SCE_UPDATEDL_ERROR_INVALID_ARGUMENT     0x805F000B
#define SCE_UPDATEDL_ERROR_NO_URL               0x805F000C
#define SCE_UPDATEDL_ERROR_ALREADY_INITIALIZED  0x805F000D
#define SCE_UPDATEDL_ERROR_UNK0E                0x805F000E
#define SCE_UPDATEDL_ERROR_UNK0F                0x805F000F

s32 sceUpdateDownloadInit(void);
s32 sceUpdateDownloadInitEx(void *(*allocFunc)(SceSize), void (*freeFunc)(void *));
s32 sceUpdateDownloadEnd(void);
s32 sceUpdateDownloadConnectServer(u32 *size, s32 *error);
s32 sceUpdateDownloadReadData(void *data, SceSize size, s32 *error);
s32 sceUpdateDownloadAbort(void);
s32 sceUpdateDownloadSetServerRegion(u8 region, s32 arg1);
s32 sceUpdateDownloadSetVersion(u32 version);
s32 sceUpdateDownloadSetSystemSoftwareVersion(const char *version);
s32 sceUpdateDownloadSetUpdateMode(s32 ignore);
s32 sceUpdateDownloadSetDestCode(u8 dest);
s32 sceUpdateDownloadSetUrl(const char *url);

#endif /* LIBUPDOWN_H */
