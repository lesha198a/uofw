/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * psheet_kernel.h
 *
 * DRM package installer of scePsheet. The structure and error names are ours.
 */

#ifndef PSHEET_KERNEL_H
#define PSHEET_KERNEL_H

#include "common_header.h"

#define SCE_PSHEET_ERROR_INVALID_MAC        0x80510101
#define SCE_PSHEET_ERROR_CRYPTO             0x80510102
#define SCE_PSHEET_ERROR_NOT_INITIALIZED    0x80510108
#define SCE_PSHEET_ERROR_INVALID_ARGUMENT   0x80510109
#define SCE_PSHEET_ERROR_INVALID_DATA       0x80510110
#define SCE_PSHEET_ERROR_NOT_PACKAGE        0x80510111
#define SCE_PSHEET_ERROR_UNSUPPORTED        0x80510112
#define SCE_PSHEET_ERROR_HEADER_MAC         0x80510113
#define SCE_PSHEET_ERROR_ABORTED            0x80510120

typedef struct {
    u32 contentType;    // 0
    u32 numFiles;       // 4
    char title[8];      // 8
} SceDrmInstallPkgInfo; // 0x10

typedef struct {
    u32 attr;           // 0
    u32 size;           // 4 size of the file once installed
    char name[256];     // 8
} SceDrmInstallFileInfo; // 0x108

typedef struct {
    u32 done;           // 0
    u32 total;          // 4
} SceDrmInstallProgress;

s32 sceDRMInstallInit(void *buf, SceSize size);
s32 sceDRMInstallGetPkgInfo(const char *file, u8 *key, SceDrmInstallPkgInfo *info);
s32 sceDRMInstallGetFileInfo(const char *file, u8 *key, u32 index, SceDrmInstallFileInfo *info);
s32 sceDRMInstallInstall(const char *file, u8 *key, u8 *key2);
s32 sceDRMInstallEnd(void);
s32 sceDRMInstallAbort(void);
s32 sceDRMInstallGetProgress(SceDrmInstallProgress *progress);

#endif /* PSHEET_KERNEL_H */
