/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef UMDCACHE_KERNEL_H
#define UMDCACHE_KERNEL_H

#include "common_header.h"

/* Link of the circular, doubly linked cache lists. */
typedef struct SceUmdCacheNode {
    struct SceUmdCacheNode *next; // 0
    struct SceUmdCacheNode *prev; // 4
} SceUmdCacheNode;

/* One cached chunk of the disc (up to 256 of them). */
typedef struct {
    SceUmdCacheNode node; // 0
    u16 hitCount; // 8
    u16 age; // 10
    u16 state; // 12, SCE_UMD_CACHE_CHUNK_*
    u16 seqCount; // 14
    u32 lastSectors; // 16, size of the last read served by the chunk
    u32 lba; // 20
    u32 numBlocks; // 24, size in blocks of 0x40 sectors
    u32 unk28; // 28
    u64 lastAccess; // 32, system time
    u32 unk40; // 40
    void *buf; // 44
} SceUmdCacheChunk;

#define SCE_UMD_CACHE_CHUNK_FREE    0x00
#define SCE_UMD_CACHE_CHUNK_FILLING 0x50
#define SCE_UMD_CACHE_CHUNK_VALID   0xF0

/* One read-ahead request (4 of them). */
typedef struct {
    SceUmdCacheNode node; // 0
    SceUID evfId; // 8
    s32 id; // 12, 1 to 4
    u32 sectors; // 16
    u32 lba; // 20
    u32 numBlocks; // 24
    u32 seqCount; // 28
    u16 used; // 32
    u16 state; // 34
    u16 flags; // 36
    u16 unk38; // 38
} SceUmdCacheReadAhead;

/* Returned by sceUmdCacheGetCacheParam(). */
typedef struct {
    u32 size; // 0, must be sizeof(SceUmdCacheInfo)
    u16 hitCount; // 4
    u16 age; // 6
    u16 state; // 8
    u16 num; // 10
    u32 lastSectors; // 12
    u32 numBlocks; // 16
    u32 lba; // 20
    void *buf; // 24
} SceUmdCacheInfo;

/* Opaque parameters stored by sceUmdCache_driver_46871FE5(). */
typedef struct {
    u8 unk0[10]; // 0, may be unaligned
} SceUmdCacheUnkParam;

s32 sceUmdCache_driver_FD44548C(u64 lba);
s32 sceUmdCache_driver_0DEEB393(void);
void sceUmdCache_driver_C7CAC7BD(void);
void sceUmdCache_driver_2A200660(u32 lastLba);
s32 sceUmdCache_driver_BBB3F604(void);
s32 sceUmdCache_driver_CF91F80F(void);
s32 sceUmdCache_driver_1FF73218(void);
s32 sceUmdCache_driver_EFE01E08(void);
s32 sceUmdCache_driver_4731C1A4(void);
void sceUmdCache_driver_DB97E432(s32 arg0);
void sceUmdCache_driver_576E0F06(s16 id);
void sceUmdCache_driver_46871FE5(SceUmdCacheUnkParam *param);
SceUmdCacheUnkParam *sceUmdCache_driver_A21D8213(void);
s32 sceUmdCache_driver_0A9E1368(void);
s32 sceUmdCache_driver_C024773B(u32 lba, u32 sectors, u32 seqCount, u16 flags);
s32 sceUmdCache_driver_755CD150(s32 id, s32 *state);
s32 sceUmdCache_driver_D53A5C0D(s32 id);
s32 sceUmdCache_driver_40632C0B(s32 id, u16 state);
s32 sceUmdCache_driver_0E629562(s32 id);
s32 sceUmdCache_driver_79D5BE47(s32 id);
s32 sceUmdCache_driver_4C649052(SceUmdCacheReadAhead *req);
s32 sceUmdCache_driver_BAF33C55(u32 lba, u32 sectors, u32 size, void *buf, u32 offset, s32 type);
void *sceUmdCache_driver_3AD8E403(u32 lba, u32 sectors, u32 *outSectors, s32 *outIndex, s32 *outError);
s32 sceUmdCache_driver_95E528B6(u32 index);
s32 sceUmdCache_driver_0EB8FFF4(u32 lba, s32 unk, void *buf);
s32 sceUmdCache_driver_867AD031(u32 size1, u32 unk, u32 size2, u8 *dst1, u8 *dst2, u8 *dst3, u8 *src, s32 mode);
s32 sceUmdCacheGetCacheParam(s32 num, SceUmdCacheInfo *info);
s32 sceUmdCache_driver_13316B7E(SceUmdCacheChunk *chunk);
s32 sceUmdCacheGetCacheNum(void);

#endif /* UMDCACHE_KERNEL_H */
