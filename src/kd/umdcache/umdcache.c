/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* UMD cache driver: keeps chunks of the disc in a volatile memory pool, serves reads from them and
 * queues read-ahead requests. */

#include <common_imp.h>
#include <dmacman.h>
#include <lowio_ddr.h>
#include <sysmem_kdebug.h>
#include <sysmem_kernel.h>
#include <sysmem_sysclib.h>
#include <sysmem_utils_kernel.h>
#include <threadman_kernel.h>
#include <interruptman.h>
#include <umd_error.h>
#include <umdcache_kernel.h>

#include "umdcache_int.h"

SCE_MODULE_INFO("sceUmdCache_driver", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_CANT_STOP | SCE_MODULE_ATTR_EXCLUSIVE_LOAD
    | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 1);
SCE_SDK_VERSION(SDK_VERSION);

typedef struct {
    SceUID mutexId; // 0
    s32 unk4; // 4
    SceUID eventId; // 8
} UmdCacheSync;

static UmdCacheSync g_sync; // 0x35C0
static SceUID g_vplId; // 0x35D0
static SceUID g_bhMutexId; // 0x35D4
static u32 g_discLastLba; // 0x35D8
static s32 g_threadPriority; // 0x35DC
static SceUmdCacheUnkParam g_unkParam; // 0x35E0
static s16 g_gameId; // 0x35EC
static s32 g_unk35F0; // 0x35F0
static SceUmdCacheChunk *g_chunks; // 0x35F4
static SceUmdCacheReadAhead *g_readAheads; // 0x35F8
static SceUmdCacheChunk g_unkChunk; // 0x3600
static SceUID g_chunkFplId; // 0x3630
static SceUID g_readAheadFplId; // 0x3634
static s32 g_hitCount; // 0x3638
static s32 g_missCount; // 0x363C
static u32 g_prevLba; // 0x3640
static u32 g_prevSectors; // 0x3644
static s32 g_seqCount; // 0x3648
static sceKernelDmaOperation *g_dmaOp; // 0x364C

static void umdCacheLock(void);
static void umdCacheUnlock(void);
static s32 umdCacheInitTables(void);
static s32 umdCacheReclaimBuffer(void);
static void umdCacheDcacheInvalidate(void *addr, u32 size);
static s32 umdCacheCopy(void *dst, void *src, u32 size, s32 srcOffset, s32 mode);
static s32 umdCacheDmaCopy(void *dst, void *src, u32 size, s32 mode);
static SceUmdCacheChunk *umdCacheLookup(u32 lba, u32 sectors, u32 *outSectors, s32 type);

/* Subroutine sceUmdCache_driver_FD44548C - Address 0x00000000 */
s32 sceUmdCache_driver_FD44548C(u64 lba)
{
    s32 hit = 0;

    if (g_unk35F0 != 3 || g_gameId <= 0)
        return 0;

    if (g_gameId == 1 || g_gameId == 2) {
        if (lba - 0x4BEF0 < 0xCA)
            hit = 1;
    } else if (g_gameId == 3) {
        if (lba - 0x23990 < 0xA800)
            hit = 1;
    } else if (g_gameId == 4) {
        if (lba - 0x1E7D0 < 0x26E1)
            hit = 1;
    } else if (g_gameId == 5 || g_gameId == 6) {
        if (lba - 0x29642 < 0x7E6)
            hit = 1;
    } else if (g_gameId == 7) {
        if (lba - 0x1B430 < 0x201 || lba - 0x16330 < 0x881) {
            sceKernelDelayThread(30000);
            hit = 1;
        }
    } else if (g_gameId == 8) {
        if (lba - 0x13F40 < 0x3011 || lba - 0x196A0 < 0x621) {
            sceKernelDelayThread(30000);
            hit = 1;
        }
    } else if (g_gameId == 9) {
        if (lba - 0x150D0 < 0x2EB1 || lba - 0x1C560 < 0x621) {
            sceKernelDelayThread(30000);
            hit = 1;
        }
    } else if (g_gameId == 10) {
        if (lba == 0x43B30 || lba - 0x525E0 < 0x2E1)
            hit = 1;
    } else if (g_gameId == 11) {
        if (lba - 0x5C < 0xD8)
            hit = 1;
    } else if (g_gameId == 12) {
        if (lba - 0x24980 < 0xC480)
            hit = 1;
    } else if (g_gameId == 13 || g_gameId == 14) {
        if (lba - 0x91410 < 0x18905)
            hit = 1;
    } else if (g_gameId == 15 || g_gameId == 16) {
        if (lba - 0x44170 < 0xEF)
            hit = 1;
    } else if (g_gameId == 17) {
        if (lba - 0x6B2B0 < 0x2A1)
            hit = 1;
    } else if (g_gameId == 18 || g_gameId == 19 || g_gameId == 21 || g_gameId == 20) {
        if (lba - 0x86C50 < 0x1600)
            hit = 1;
    } else if (g_gameId == 22) {
        if (lba - 0x961C < 0x8FF)
            hit = 1;
    } else if (g_gameId == 23 || g_gameId == 24) {
        if (lba - 0x3DFC0 < 0x43F0)
            hit = 1;
    } else if (g_gameId == 25) {
        if (lba - 0x1E7F0 < 0x43F0)
            hit = 1;
    } else if (g_gameId == 26) {
        if (lba - 0x764F0 < 0x441F)
            hit = 1;
    } else if (g_gameId == 27) {
        if (lba - 0x73F00 < 0x43BF)
            hit = 1;
    } else if (g_gameId == 28) {
        if (lba == 0xBE80)
            hit = 1;
    } else if (g_gameId == 29 || g_gameId == 30) {
        if (lba - 0x88340 < 0xB20)
            hit = 1;
    } else if (g_gameId == 31) {
        if (lba - 0xF300 < 0x5020)
            hit = 1;
    } else if (g_gameId == 32) {
        if (lba - 0x302D0 < 0x4670)
            hit = 1;
    } else if (g_gameId == 33) {
        if (lba - 0xFBD0 < 0x506)
            hit = 1;
    } else if (g_gameId == 34) {
        if (lba - 0x7BB0 < 0xAC3)
            hit = 1;
    } else if (g_gameId == 35) {
        if (lba - 0x5584 < 0xA4BC)
            hit = 1;
    } else if (g_gameId == 36) {
        if (lba == 0x27C50 || lba == 0x28300)
            hit = 1;
    } else if (g_gameId == 37) {
        if (lba - 0x39190 < 0x8FEC)
            hit = 1;
    } else if (g_gameId == 38) {
        if (lba - 0x33060 < 0x8EC0)
            hit = 1;
    } else if (g_gameId == 39 || g_gameId == 40) {
        if (lba - 0x2E5C0 < 0x8EC0)
            hit = 1;
    } else if (g_gameId == 41) {
        if (lba - 0x2E670 < 0x8EC0)
            hit = 1;
    } else if (g_gameId == 42) {
        if (lba == 0x2F8F0 || lba == 0x2BB20 || lba == 0x2BBC0 || lba == 0x21C90 || lba == 0x22040
            || lba == 0x21D40 || lba - 0x23160 < 0x43D1)
            hit = 1;
    }
    return hit;
}

/* Subroutine umdCacheDelayWorkaround - Address 0x000008E8 */
static s32 umdCacheDelayWorkaround(u32 lba)
{
    if (g_unk35F0 != 2 || g_gameId <= 0)
        return 0;

    if (g_gameId == 43) {
        if (lba == 0x35490)
            sceKernelDelayThread(200000);
    } else if (g_gameId == 44) {
        if (lba == 0x5B60)
            sceKernelDelayThread(1000000);
    } else if (g_gameId == 45) {
        if (lba == 0x30BD0)
            sceKernelDelayThread(1500000);
    } else if (g_gameId == 46) {
        if (lba == 0x263A0)
            sceKernelDelayThread(1500000);
    } else if (g_gameId < 48) {
        if (lba == 0x3C2F0)
            sceKernelDelayThread(500000);
    }
    return 0;
}

static inline s32 umdCacheCreatePool(void)
{
    SceUID id;

    sceKernelMemoryExtendSize();
    id = sceKernelCreateVpl("SceUmdCacheData", 9, 0, 0x1000000, NULL);
    if (id < 0) {
        sceKernelMemoryShrinkSize();
        return id;
    }
    g_vplId = id;
    g_threadPriority = sceKernelGetThreadCurrentPriority();
    sceKernelMemoryShrinkSize();
    return 0;
}

/* Subroutine module_start - Address 0x000009C8 */
s32 module_start(SceSize argc __attribute__((unused)), void *argp __attribute__((unused)))
{
    SceGameInfo *info;
    SceUID id;

    info = sceKernelGetGameInfo();
    if (sceKernelDipsw(0x36) != 0)
        return SCE_KERNEL_NO_RESIDENT;
    if ((info->flags & 0x200) && info->umd_cache_on == 0)
        return SCE_KERNEL_NO_RESIDENT;

    id = sceKernelCreateMutex("SceUmdCache", 0x201, 0, NULL);
    if (id < 0)
        return SCE_KERNEL_NO_RESIDENT;
    g_sync.mutexId = id;

    id = sceKernelCreateMutex("SceUmdCacheBh", 0x201, 0, NULL);
    if (id < 0) {
        sceKernelDeleteMutex(g_sync.mutexId);
        return SCE_KERNEL_NO_RESIDENT;
    }
    g_bhMutexId = id;

    id = sceKernelCreateEventFlag("SceUmdCacheIO", 0x201, 0, NULL);
    if (id < 0) {
        sceKernelDeleteMutex(g_sync.mutexId);
        sceKernelDeleteMutex(g_bhMutexId);
        return SCE_KERNEL_NO_RESIDENT;
    }
    g_sync.eventId = id;
    umdCacheListInit();

    if (umdCacheCreatePool() < 0) {
        sceKernelDeleteMutex(g_bhMutexId);
        sceKernelDeleteMutex(g_sync.mutexId);
        sceKernelDeleteEventFlag(g_sync.eventId);
        return SCE_KERNEL_NO_RESIDENT;
    }

    if (umdCacheInitTables() < 0) {
        sceKernelDeleteMutex(g_bhMutexId);
        sceKernelDeleteMutex(g_sync.mutexId);
        sceKernelDeleteEventFlag(g_sync.eventId);
        sceKernelMemoryExtendSize();
        sceKernelDeleteVpl(g_vplId);
        sceKernelMemoryShrinkSize();
        return SCE_KERNEL_NO_RESIDENT;
    }
    return SCE_KERNEL_RESIDENT;
}

/* Subroutine umdCacheUnlockBh - Address 0x00000B98 */
static void umdCacheUnlockBh(void)
{
    sceKernelUnlockMutex(g_bhMutexId, 1);
}

/* Subroutine umdCacheLock - Address 0x00000BBC */
static void umdCacheLock(void)
{
    if (sceKernelTryLockMutex(g_sync.mutexId, 1) < 0)
        sceKernelLockMutex(g_sync.mutexId, 1, NULL);
}

/* Subroutine umdCacheUnlock - Address 0x00000C04 */
static void umdCacheUnlock(void)
{
    sceKernelUnlockMutex(g_sync.mutexId, 1);
}

/* Subroutine sceUmdCache_driver_0DEEB393- Address 0x00000C28 */
s32 sceUmdCache_driver_0DEEB393(void)
{
    return g_threadPriority;
}

/* Subroutine sceUmdCache_driver_C7CAC7BD - Address 0x00000C34 */
void sceUmdCache_driver_C7CAC7BD(void)
{
    g_threadPriority = sceKernelGetThreadCurrentPriority();
}

/* Subroutine umdCacheAllocBuffer - Address 0x00000C58 */
static void *umdCacheAllocBuffer(u32 numBlocks)
{
    void *buf = NULL;

    if (sceKernelTryAllocateVpl(g_vplId, numBlocks << 17, &buf) < 0)
        return NULL;
    return buf;
}

/* Subroutine umdCacheFreeBuffer - Address 0x00000C94 */
static s32 umdCacheFreeBuffer(void *buf)
{
    return sceKernelFreeVpl(g_vplId, buf);
}

/* Subroutine sceUmdCache_driver_2A200660 - Address 0x00000CBC */
void sceUmdCache_driver_2A200660(u32 lastLba)
{
    g_discLastLba = lastLba;
}

/* Subroutine umdCacheGetDiscLastLba - Address 0x00000CC8 */
static u32 umdCacheGetDiscLastLba(void)
{
    return g_discLastLba;
}

/* Subroutine sceUmdCache_driver_BBB3F604 - Address 0x00000CD4 */
s32 sceUmdCache_driver_BBB3F604(void)
{
    sceKernelMemoryExtendSize();
    return 0;
}

/* Subroutine sceUmdCache_driver_CF91F80F - Address 0x00000CF4 */
s32 sceUmdCache_driver_CF91F80F(void)
{
    sceKernelMemoryShrinkSize();
    return 0;
}

/* Subroutine sceUmdCache_driver_1FF73218 - Address 0x00000D14 */
s32 sceUmdCache_driver_1FF73218(void)
{
    u32 bits;
    s32 ret = 0;

    if (umdCacheReqGetCount() == 0)
        ret = sceKernelWaitEventFlag(g_sync.eventId, 0x10, 0x20, &bits, NULL);
    return ret;
}

/* Subroutine sceUmdCache_driver_EFE01E08 - Address 0x00000D60 */
s32 sceUmdCache_driver_EFE01E08(void)
{
    return sceKernelSetEventFlag(g_sync.eventId, 0x10);
}

/* Subroutine sceUmdCache_driver_4731C1A4- Address 0x00000D84 */
s32 sceUmdCache_driver_4731C1A4(void)
{
    return sceKernelDeleteEventFlag(g_sync.eventId);
}

/* Subroutine sceUmdCache_driver_DB97E432 - Address 0x00000DA8 */
void sceUmdCache_driver_DB97E432(s32 arg0)
{
    g_unk35F0 = arg0;
}

/* Subroutine sceUmdCache_driver_576E0F06 - Address 0x00000DB4 */
void sceUmdCache_driver_576E0F06(s16 id)
{
    g_gameId = id;
}

/* Subroutine sceUmdCache_driver_46871FE5 - Address 0x00000DC0 */
void sceUmdCache_driver_46871FE5(SceUmdCacheUnkParam *param)
{
    if (param != NULL)
        g_unkParam = *param;
}

/* Subroutine sceUmdCache_driver_A21D8213 - Address 0x00000E04 */
SceUmdCacheUnkParam *sceUmdCache_driver_A21D8213(void)
{
    return &g_unkParam;
}

/* Subroutine umdCacheInitTables - Address 0x00000E10 */
static s32 umdCacheInitTables(void)
{
    SceUmdCacheChunk *chunk;
    SceUmdCacheReadAhead *readAheads;
    SceUID id;
    s32 ret;
    s32 i;
    s32 j;

    sceUmdCache_driver_BBB3F604();
    ret = sceKernelCreateFpl("SceUmdCacheBH", 9, 0, 0x3000, 1, NULL);
    if (ret < 0) {
        sceUmdCache_driver_CF91F80F();
        return ret;
    }
    g_chunkFplId = ret;

    ret = sceKernelAllocateFpl(g_chunkFplId, (void **)&chunk, NULL);
    if (ret < 0) {
        ret = sceKernelDeleteFpl(g_chunkFplId);
        sceUmdCache_driver_CF91F80F();
        return ret;
    }
    g_chunks = chunk;
    for (i = 0; i < 256; i++) {
        chunk->hitCount = 0;
        chunk->lastAccess = 0;
        chunk->age = 0;
        chunk->seqCount = 0;
        chunk->lastSectors = 0;
        chunk->lba = 0;
        chunk->numBlocks = 0;
        chunk->unk28 = 0;
        chunk->buf = NULL;
        chunk->state = SCE_UMD_CACHE_CHUNK_FREE;
        chunk++;
    }
    g_hitCount = 0;
    g_missCount = 0;
    g_seqCount = 0;

    ret = sceKernelCreateFpl("SceUmdCacheReadAhead", 9, 0, 4 * sizeof(SceUmdCacheReadAhead), 1, NULL);
    if (ret < 0) {
        ret = sceKernelDeleteFpl(g_chunkFplId);
        sceUmdCache_driver_CF91F80F();
        return ret;
    }
    g_readAheadFplId = ret;

    ret = sceKernelAllocateFpl(g_readAheadFplId, (void **)&readAheads, NULL);
    if (ret < 0) {
        sceKernelDeleteFpl(g_chunkFplId);
        sceKernelDeleteFpl(g_readAheadFplId);
        sceUmdCache_driver_CF91F80F();
        return ret;
    }
    g_readAheads = readAheads;
    for (i = 0; i < 4; i++) {
        id = sceKernelCreateEventFlag("SceUmdCacheReadAhead", 0x201, 0, NULL);
        if (id < 0) {
            for (j = 0; j < 4; j++) {
                if (g_readAheads[j].evfId > 0)
                    sceKernelDeleteEventFlag(g_readAheads[j].evfId);
            }
            return id;
        }
        g_readAheads[i].evfId = id;
        g_readAheads[i].used = 0;
        g_readAheads[i].sectors = 0;
        g_readAheads[i].lba = 0;
        g_readAheads[i].numBlocks = 0;
        g_readAheads[i].seqCount = 0;
        g_readAheads[i].id = i + 1;
        g_readAheads[i].state = 0x10;
    }
    g_dmaOp = sceKernelDmaOpAlloc();
    sceUmdCache_driver_CF91F80F();
    return 0;
}

/* Subroutine umdCacheRegisterChunk- Address 0x0000103C */
static s32 umdCacheRegisterChunk(u32 lba, u32 numBlocks, u32 sectors, void *buf, s32 *error)
{
    SceUmdCacheChunk *chunk;
    s32 i;

    if (error == NULL)
        return -1;
    if (buf == NULL) {
        *error = SCE_ERROR_ERRNO_INVALID_ARGUMENT;
        return -1;
    }
    umdCacheLock();
    *error = 0;
    if (umdCacheLruGetCount() < 255) {
        chunk = g_chunks;
        for (i = 0; i < 255; i++) {
            if (chunk->state == SCE_UMD_CACHE_CHUNK_FREE) {
                chunk->hitCount = 1;
                chunk->lastAccess = 0;
                chunk->lba = lba;
                chunk->numBlocks = numBlocks;
                chunk->buf = buf;
                chunk->state = SCE_UMD_CACHE_CHUNK_FILLING;
                chunk->lastSectors = sectors;
                chunk->age = 0;
                chunk->seqCount = 0;
                umdCacheLruInsertHead(&chunk->node);
                umdCacheUnlock();
                return i;
            }
            chunk++;
        }
        *error = 1;
        umdCacheUnlock();
    } else {
        for (i = 0; i <= 50; i++)
            umdCacheReclaimBuffer();
        umdCacheUnlock();
        *error = 1;
    }
    return -1;
}

/* Subroutine umdCacheReclaimBuffer - Address 0x00001184 */
static s32 umdCacheReclaimBuffer(void)
{
    SceUmdCacheChunk *chunk;
    s32 count;
    s32 i;
    s32 ret;

    umdCacheLock();
    count = umdCacheLruGetCount();
    if (count != 0) {
        chunk = (SceUmdCacheChunk *)umdCacheLruGetTail();
        for (i = 0; ; i++) {
            if (chunk != NULL) {
                chunk->age++;
                if (chunk->age >= 16 || chunk->age >= chunk->hitCount || i + 1 >= count)
                    break;
                chunk = (SceUmdCacheChunk *)chunk->node.prev;
            }
        }
        if (i >= count)
            chunk = (SceUmdCacheChunk *)umdCacheLruGetTail();
        if (chunk != NULL) {
            ret = umdCacheFreeBuffer(chunk->buf);
            chunk->lastAccess = 0;
            chunk->lba = 0;
            chunk->hitCount = 0;
            chunk->age = 0;
            chunk->seqCount = 0;
            chunk->numBlocks = 0;
            chunk->state = SCE_UMD_CACHE_CHUNK_FREE;
            chunk->buf = NULL;
            umdCacheLruRemove(&chunk->node);
            umdCacheUnlock();
            return ret;
        }
    }
    umdCacheUnlock();
    return 0;
}

/* Subroutine sceUmdCache_driver_0A9E1368 - Address 0x0000129C */
s32 sceUmdCache_driver_0A9E1368(void)
{
    SceUmdCacheChunk *chunk;
    s32 count;
    s32 i;

    umdCacheLock();
    sceUmdCache_driver_BBB3F604();
    count = umdCacheLruGetCount();
    for (i = 0; i < count; i++) {
        chunk = (SceUmdCacheChunk *)umdCacheLruGetTail();
        if (chunk == NULL)
            break;
        umdCacheFreeBuffer(chunk->buf);
        chunk->lastAccess = 0;
        chunk->lba = 0;
        chunk->hitCount = 0;
        chunk->age = 0;
        chunk->numBlocks = 0;
        chunk->seqCount = 0;
        chunk->state = SCE_UMD_CACHE_CHUNK_FREE;
        chunk->buf = NULL;
        umdCacheLruRemove(&chunk->node);
    }
    umdCacheListInit();
    sceUmdCache_driver_CF91F80F();
    umdCacheUnlock();
    return 0;
}

/* Subroutine sceUmdCache_driver_C024773B- Address 0x0000135C */
s32 sceUmdCache_driver_C024773B(u32 lba, u32 sectors, u32 seqCount, u16 flags)
{
    SceUmdCacheReadAhead *req;
    u32 numBlocks;
    s32 ret;
    s32 i;

    numBlocks = 1;
    umdCacheLock();
    sceUmdCache_driver_BBB3F604();
    if (sectors * 0x800 > 0x20000) {
        numBlocks = sectors / 64;
        if (sectors > 64 && (sectors % 64) != 0)
            numBlocks = sectors / 64 + 1;
    }
    for (i = 0; i < 4; i++) {
        req = &g_readAheads[i];
        if (req->used == 0) {
            req->sectors = sectors;
            req->lba = lba;
            req->numBlocks = numBlocks;
            req->seqCount = seqCount;
            req->state = 0x10;
            req->used = 1;
            req->flags = flags;
            ret = req->id;
            umdCacheReqInsertTail(&req->node);
            sceUmdCache_driver_C7CAC7BD();
            sceUmdCache_driver_EFE01E08();
            goto end;
        }
    }
    req = (SceUmdCacheReadAhead *)umdCacheReqGetTail();
    ret = SCE_UMD_ERROR_READAHEAD_REQ_FULL;
    if (req != NULL && req->used == 1 && (req->flags & 0xFF00) != 0) {
        ret = req->id;
        req->lba = lba;
        req->sectors = sectors;
        req->numBlocks = numBlocks;
        req->seqCount = seqCount;
        req->state = 0x10;
        req->used = 1;
        req->flags = flags;
        sceUmdCache_driver_C7CAC7BD();
        sceUmdCache_driver_EFE01E08();
    }
end:
    sceUmdCache_driver_CF91F80F();
    umdCacheUnlock();
    return ret;
}

/* Subroutine sceUmdCache_driver_755CD150 - Address 0x000014D8 */
s32 sceUmdCache_driver_755CD150(s32 id, s32 *state)
{
    s32 oldIntr;
    s32 ret;
    s32 i;

    if (state == NULL)
        return SCE_ERROR_ERRNO_INVALID_ARGUMENT;
    sceUmdCache_driver_BBB3F604();
    oldIntr = sceKernelCpuSuspendIntr();
    for (i = 0; i < 4; i++) {
        if (g_readAheads[i].used != 0) {
            ret = 0;
            if (g_readAheads[i].id == id) {
                u16 reqState = g_readAheads[i].state;

                if (reqState == 0) {
                    ret = 0;
                    *state = 0;
                } else if (reqState == 0x20) {
                    ret = 1;
                    sceUmdCache_driver_EFE01E08();
                    *state = 0x20;
                } else if (reqState == 0x10) {
                    ret = 1;
                    *state = 0x10;
                } else {
                    ret = SCE_UMD_ERROR_READAHEAD_NOREQ;
                    *state = -1;
                }
            } else {
                *state = 0;
            }
            sceKernelCpuResumeIntr(oldIntr);
            sceUmdCache_driver_CF91F80F();
            return ret;
        }
    }
    *state = 0;
    sceKernelCpuResumeIntr(oldIntr);
    sceUmdCache_driver_CF91F80F();
    return 0;
}

/* Subroutine sceUmdCache_driver_D53A5C0D - Address 0x000015F8 */
s32 sceUmdCache_driver_D53A5C0D(s32 id)
{
    u32 bits;
    s32 oldIntr;
    s32 ret = 0;
    s32 i;

    sceUmdCache_driver_BBB3F604();
    oldIntr = sceKernelCpuSuspendIntr();
    for (i = 0; i < 4; i++) {
        if (g_readAheads[i].used != 0 && g_readAheads[i].id == id) {
            sceKernelCpuResumeIntr(oldIntr);
            ret = sceKernelWaitEventFlag(g_readAheads[i].evfId, 0x20, 0x20, &bits, NULL);
            if (ret < 0 && ret != (s32)SCE_ERROR_KERNEL_WAIT_CANCELLED)
                goto end;
        }
    }
    sceKernelCpuResumeIntr(oldIntr);
end:
    sceUmdCache_driver_CF91F80F();
    return ret;
}

/* Subroutine sceUmdCache_driver_40632C0B - Address 0x000016F4 */
s32 sceUmdCache_driver_40632C0B(s32 id, u16 state)
{
    u32 i;

    umdCacheLock();
    sceUmdCache_driver_BBB3F604();
    for (i = 0; i < 4; i++) {
        if (id == 0) {
            g_readAheads[i].state = state;
        } else if (g_readAheads[i].id == id) {
            g_readAheads[i].state = state;
            break;
        }
    }
    sceUmdCache_driver_CF91F80F();
    umdCacheUnlock();
    return 0;
}

/* Subroutine sceUmdCache_driver_0E629562- Address 0x00001790 */
s32 sceUmdCache_driver_0E629562(s32 id)
{
    s32 ret = 0;
    s32 i;

    umdCacheLock();
    sceUmdCache_driver_BBB3F604();
    for (i = 0; i < 4; i++) {
        if (g_readAheads[i].used != 0) {
            if (id == 0) {
                if (g_readAheads[i].flags == 2)
                    ret = sceKernelSetEventFlag(g_readAheads[i].evfId, 0x20);
                umdCacheReqRemove(&g_readAheads[i].node);
                g_readAheads[i].sectors = 0;
                g_readAheads[i].used = 0;
                g_readAheads[i].state = 0;
                g_readAheads[i].flags = 0;
                g_readAheads[i].lba = 0;
            } else if (g_readAheads[i].id == id) {
                if (g_readAheads[i].state != 0x20) {
                    if (g_readAheads[i].flags == 2)
                        sceKernelSetEventFlag(g_readAheads[i].evfId, 0x20);
                    umdCacheReqRemove(&g_readAheads[i].node);
                    g_readAheads[i].sectors = 0;
                    g_readAheads[i].used = 0;
                    g_readAheads[i].state = 0;
                    g_readAheads[i].lba = 0;
                    g_readAheads[i].flags = 0;
                    sceUmdCache_driver_CF91F80F();
                    umdCacheUnlock();
                    return 0;
                }
                sceUmdCache_driver_CF91F80F();
                umdCacheUnlock();
                return SCE_UMD_ERROR_READAHEAD_BUSY;
            }
        }
    }
    sceUmdCache_driver_CF91F80F();
    umdCacheUnlock();
    return ret;
}

/* Subroutine sceUmdCache_driver_79D5BE47 - Address 0x0000190C */
s32 sceUmdCache_driver_79D5BE47(s32 id)
{
    s32 ret = 0;
    u32 i;

    umdCacheLock();
    sceUmdCache_driver_BBB3F604();
    for (i = 0; i < 4; i++) {
        if (id == 0) {
            if (g_readAheads[i].flags == 2) {
                ret = sceKernelCancelEventFlag(g_readAheads[i].evfId, 0, NULL);
                g_readAheads[i].flags = 0;
            }
        } else if (g_readAheads[i].id == id) {
            if (g_readAheads[i].used != 0 && g_readAheads[i].state != 0 && g_readAheads[i].flags == 2) {
                sceKernelCancelEventFlag(g_readAheads[i].evfId, 0, NULL);
                g_readAheads[i].flags = 0;
            }
            sceUmdCache_driver_CF91F80F();
            umdCacheUnlock();
            return 0;
        }
    }
    sceUmdCache_driver_CF91F80F();
    umdCacheUnlock();
    return ret;
}

/* Subroutine sceUmdCache_driver_4C649052 - Address 0x00001A3C */
s32 sceUmdCache_driver_4C649052(SceUmdCacheReadAhead *req)
{
    SceUmdCacheReadAhead *cur;
    s32 oldIntr;
    u32 count;
    u32 i;

    if (req == NULL)
        return SCE_ERROR_ERRNO_INVALID_ARGUMENT;
    sceUmdCache_driver_BBB3F604();
    oldIntr = sceKernelCpuSuspendIntr();
    count = umdCacheReqGetCount();
    cur = (SceUmdCacheReadAhead *)umdCacheReqGetHead();
    for (i = 0; i < count; i++) {
        if (cur == NULL) {
            sceKernelCpuResumeIntr(oldIntr);
            sceUmdCache_driver_CF91F80F();
            return SCE_UMD_ERROR_READAHEAD_NOREQ;
        }
        if (cur->used != 0) {
            req->used = cur->used;
            g_readAheads[i].state = 0x20;
            req->id = cur->id;
            req->evfId = cur->evfId;
            req->flags = cur->flags;
            req->lba = cur->lba;
            req->sectors = cur->sectors;
            req->numBlocks = cur->numBlocks;
            req->seqCount = cur->seqCount;
            sceKernelCpuResumeIntr(oldIntr);
            sceUmdCache_driver_CF91F80F();
            return 1;
        }
        cur = (SceUmdCacheReadAhead *)cur->node.next;
    }
    sceKernelCpuResumeIntr(oldIntr);
    sceUmdCache_driver_CF91F80F();
    return 0;
}

/* Subroutine sceUmdCache_driver_BAF33C55- Address 0x00001B68 */
s32 sceUmdCache_driver_BAF33C55(u32 lba, u32 sectors, u32 size, void *buf, u32 offset, s32 type)
{
    SceUmdCacheChunk *chunk;
    u32 outSectors;
    u32 curLba;
    u32 curSectors;
    u32 remaining;
    u32 done;
    u32 bytes;
    u32 firstBytes;
    u32 lbaOff;
    u32 srcOffset;
    u32 alignedEnd;
    u32 alignedStart;
    u32 head;
    u32 tail;
    u32 mid;
    u8 *dst;
    u8 *src;
    s32 curType;
    s32 unaligned;
    s32 ret;
    s32 mode;

    outSectors = 0;
    done = 0;
    if (buf == NULL)
        return SCE_ERROR_ERRNO_INVALID_ARGUMENT;
    curLba = lba;
    curSectors = sectors;
    remaining = size;
    curType = type;
    umdCacheLock();
    sceUmdCache_driver_BBB3F604();
    umdCacheDcacheInvalidate(buf, remaining);
    do {
        curSectors -= outSectors;
        curLba += outSectors;
        chunk = umdCacheLookup(curLba, curSectors, &outSectors, type);
        dst = (u8 *)buf + done;
        if (chunk == NULL) {
            ret = SCE_ERROR_ERRNO_INVALID_ARGUMENT;
            if (sectors != curSectors) {
                umdCacheDcacheInvalidate(buf, size);
                ret = -1;
            }
            sceUmdCache_driver_CF91F80F();
            umdCacheUnlock();
            if (type != 8) {
                g_missCount++;
                g_seqCount = 0;
            }
            return ret;
        }
        g_hitCount++;
        firstBytes = 0x800 - offset;
        lbaOff = curLba - chunk->lba;
        if (outSectors < curSectors) {
            if (curType == 3 || curType == 5 || curType == 7)
                bytes = outSectors * 0x800 - firstBytes;
            else
                bytes = outSectors * 0x800;
        } else {
            if (type == 8)
                goto end;
            bytes = remaining;
        }
        sceDdrFlush(5);
        if (done != 0)
            umdCacheDcacheInvalidate(dst, bytes);
        alignedEnd = (u32)(dst + bytes) & ~0x3F;
        alignedStart = (((u32)dst - 1) | 0x3F) + 1;
        tail = 0;
        if ((u32)(dst + bytes) != alignedEnd)
            tail = (u32)(dst + bytes) - alignedEnd;
        head = 0;
        if ((u32)dst != alignedStart)
            head = alignedStart - (u32)dst;

        unaligned = 0;
        if (curType == 3 || curType == 5 || curType == 7) {
            if (offset == 0x800) {
                srcOffset = lbaOff * 0x800;
            } else if (offset == 0 || (offset >= 4 && (offset & 3) == 0)) {
                srcOffset = lbaOff * 0x800 + firstBytes;
            } else {
                srcOffset = lbaOff * 0x800 + firstBytes;
                unaligned = 1;
            }
        } else {
            srcOffset = lbaOff * 0x800 + offset;
        }
        src = (u8 *)chunk->buf + srcOffset;

        if (bytes <= 0x1000) {
            sceKernelMemcpy(dst, src, bytes);
            sceKernelDcacheWritebackRange(dst, bytes);
        } else if (head != 0 || tail != 0) {
            if (head != 0) {
                memcpy(dst, src, head);
                sceKernelDcacheWritebackRange(dst, head);
            }
            mid = bytes - (head + tail);
            if (mid != 0) {
                if (mid <= 0x1000) {
                    memcpy((void *)alignedStart, src + head, mid);
                    sceKernelDcacheWritebackRange((void *)alignedStart, mid);
                } else {
                    umdCacheCopy((void *)alignedStart, src, mid, head, 0x11);
                }
            }
            if (tail != 0) {
                memcpy((void *)alignedEnd, src + (bytes - tail), tail);
                sceKernelDcacheWritebackRange((void *)alignedEnd, tail);
            }
        } else {
            mode = 0x11;
            if (!unaligned && (bytes & 3) == 0 && ((u32)src & 3) == 0 && ((u32)dst & 3) == 0)
                mode = 0x10;
            umdCacheCopy(dst, chunk->buf, bytes, srcOffset, mode);
        }
        offset = 0;
        remaining -= bytes;
        done += bytes;
        curType = 2;
    } while (remaining != 0);
    umdCacheDelayWorkaround(lba);
end:
    sceUmdCache_driver_CF91F80F();
    umdCacheUnlock();
    return size;
}

/* Subroutine umdCacheDcacheInvalidate- Address 0x00002038 */
static void umdCacheDcacheInvalidate(void *addr, u32 size)
{
    u32 start;
    u32 end;
    u32 alignedEnd;

    if ((((u32)addr | size) & 0x3F) == 0) {
        sceKernelDcacheInvalidateRange(addr, size);
    } else {
        start = (((u32)addr - 1) | 0x3F) + 1;
        end = (u32)addr + size;
        if (size < 64) {
            pspCache(0x1B, addr);
        } else {
            alignedEnd = end & ~0x3F;
            if ((u32)addr != start)
                sceKernelDcacheWritebackInvalidateRange(addr, start - (u32)addr);
            sceKernelDcacheInvalidateRange((void *)start, alignedEnd - start);
            if (end != alignedEnd)
                sceKernelDcacheWritebackInvalidateRange((void *)alignedEnd, end - alignedEnd);
        }
    }
}

/* Subroutine sceUmdCache_driver_3AD8E403 - Address 0x000020E0 */
void *sceUmdCache_driver_3AD8E403(u32 lba, u32 sectors, u32 *outSectors, s32 *outIndex, s32 *outError)
{
    void *buf;
    u32 numBlocks;
    u32 lastLba;
    s32 count;
    s32 err;
    s32 i;

    if (outSectors == NULL || outError == NULL || outIndex == NULL)
        return NULL;
    numBlocks = 1;
    if (sectors * 0x800 > 0x20000) {
        numBlocks = sectors / 64;
        if (sectors > 64 && (sectors % 64) != 0)
            numBlocks = sectors / 64 + 1;
        if (numBlocks > 200)
            return NULL;
    }
    umdCacheLock();
    sceUmdCache_driver_BBB3F604();
    count = umdCacheLruGetCount();
    if (count == 0)
        count = 1;
    for (i = 0; i < count; i++) {
        buf = umdCacheAllocBuffer(numBlocks);
        if (buf == NULL) {
            umdCacheReclaimBuffer();
        } else {
            *outIndex = umdCacheRegisterChunk(lba, numBlocks, sectors, buf, &err);
            *outError = err;
            if (err == 0) {
                *outSectors = numBlocks * 64;
                lastLba = umdCacheGetDiscLastLba();
                if (lastLba + 1 < lba + *outSectors)
                    *outSectors = lastLba - lba + 1;
                *outError = 0;
                sceUmdCache_driver_CF91F80F();
                umdCacheUnlock();
                return buf;
            }
            umdCacheFreeBuffer(buf);
        }
    }
    *outSectors = 0;
    *outError = SCE_ERROR_ERRNO_NO_MEMORY;
    sceUmdCache_driver_CF91F80F();
    umdCacheUnlock();
    return NULL;
}

/* Subroutine sceUmdCache_driver_95E528B6 - Address 0x000022A0 */
s32 sceUmdCache_driver_95E528B6(u32 index)
{
    s32 ret = 0;

    if (index >= 256)
        return SCE_ERROR_ERRNO_INVALID_ARGUMENT;
    sceUmdCache_driver_BBB3F604();
    if (g_chunks[index].state == SCE_UMD_CACHE_CHUNK_FILLING)
        g_chunks[index].state = SCE_UMD_CACHE_CHUNK_VALID;
    else
        ret = SCE_ERROR_ERRNO_INVALID_ARGUMENT;
    sceUmdCache_driver_CF91F80F();
    return ret;
}

/* Subroutine sceUmdCache_driver_0EB8FFF4 - Address 0x0000232C */
s32 sceUmdCache_driver_0EB8FFF4(u32 lba, s32 unk __attribute__((unused)), void *buf)
{
    SceUmdCacheChunk *chunk;
    s32 count;
    s32 i;

    sceUmdCache_driver_BBB3F604();
    if (buf != NULL) {
        chunk = (SceUmdCacheChunk *)umdCacheLruGetHead();
        count = umdCacheLruGetCount();
        if (count < 255) {
            for (i = 0; i < count; i++) {
                if (chunk == NULL)
                    break;
                if (chunk->state != SCE_UMD_CACHE_CHUNK_FREE && lba >= chunk->lba && chunk->buf == buf) {
                    umdCacheLock();
                    umdCacheFreeBuffer(buf);
                    umdCacheLruRemove(&chunk->node);
                    chunk->lastAccess = 0;
                    chunk->state = SCE_UMD_CACHE_CHUNK_FREE;
                    chunk->age = 0;
                    chunk->hitCount = 0;
                    chunk->seqCount = 0;
                    chunk->lastSectors = 0;
                    chunk->buf = NULL;
                    chunk->lba = 0;
                    sceUmdCache_driver_CF91F80F();
                    umdCacheUnlock();
                    return 0;
                }
                chunk = (SceUmdCacheChunk *)chunk->node.next;
            }
        }
    }
    sceUmdCache_driver_CF91F80F();
    return SCE_ERROR_ERRNO_INVALID_ARGUMENT;
}

/* Subroutine sceUmdCache_driver_867AD031- Address 0x0000243C */
s32 sceUmdCache_driver_867AD031(u32 size1, u32 unk __attribute__((unused)), u32 size2, u8 *dst1, u8 *dst2, u8 *dst3,
    u8 *src, s32 mode)
{
    s32 ret = 0;

    sceUmdCache_driver_BBB3F604();
    switch (mode) {
    case 1:
        if (((u32)src & 3) == 0)
            ret = umdCacheCopy(dst1, src, 0x800, 0, 0x10);
        else
            ret = umdCacheCopy(dst1, src, 0x800, 0, 0x11);
        break;
    case 2:
        if (size2 <= 0x1000)
            sceKernelMemcpy(dst2, src, size1);
        else if ((size1 & 3) == 0 && ((u32)dst2 & 3) == 0 && ((u32)(src + 0x800) & 3) == 0)
            ret = umdCacheCopy(dst2, src, size1, 0, 0x10);
        else
            ret = umdCacheCopy(dst2, src, size2, 0, 0x11);
        break;
    case 3:
        ret = umdCacheCopy(dst1, src, 0x800, 0, 0x11);
        if (size2 <= 0x1000)
            sceKernelMemcpy(dst2, src + 0x800, size2);
        else if ((size2 & 3) == 0 && ((u32)(src + 0x800) & 3) == 0 && ((u32)dst2 & 3) == 0)
            ret = umdCacheCopy(dst2, src, size2, 0x800, 0x10);
        else
            ret = umdCacheCopy(dst2, src, size2, 0x800, 0x11);
        break;
    case 4:
        if (((u32)src & 3) == 0)
            ret = umdCacheCopy(dst3, src, 0x800, 0, 0x10);
        else
            ret = umdCacheCopy(dst3, src, 0x800, 0, 0x11);
        break;
    case 5:
        umdCacheCopy(dst1, src, 0x800, 0, 0x11);
        ret = umdCacheCopy(dst3, src, 0x800, 0x800, 0x11);
        break;
    case 6:
        if (size2 <= 0x1000)
            sceKernelMemcpy(dst2, src, size2);
        else if ((size2 & 3) == 0 && ((u32)dst2 & 3) == 0 && ((u32)src & 3) == 0)
            umdCacheCopy(dst2, src, size2, 0, 0x10);
        else
            umdCacheCopy(dst2, src, size2, 0, 0x11);
        ret = umdCacheCopy(dst3, src, 0x800, size2, 0x11);
        break;
    case 7:
        umdCacheCopy(dst1, src, 0x800, 0, 0x11);
        if (size2 <= 0x1000)
            sceKernelMemcpy(dst2, src + 0x800, size2);
        else if ((size2 & 3) == 0 && ((u32)dst2 & 3) == 0 && ((u32)(src + 0x800) & 3) == 0)
            umdCacheCopy(dst2, src, size2, 0x800, 0x10);
        else
            umdCacheCopy(dst2, src, size2, 0x800, 0x11);
        ret = umdCacheCopy(dst3, src, 0x800, size2 + 0x800, 0x11);
        break;
    default:
    case 0:
        ret = SCE_ERROR_ERRNO_INVALID_ARGUMENT;
        break;
    }
    sceUmdCache_driver_CF91F80F();
    return ret;
}

/* Subroutine umdCacheCopy - Address 0x00002768 */
static s32 umdCacheCopy(void *dst, void *src, u32 size, s32 srcOffset, s32 mode)
{
    u32 pos = 0;
    u32 remaining;
    u32 len;
    s32 ret;

    if (dst == NULL || src == NULL)
        return SCE_ERROR_ERRNO_INVALID_ARGUMENT;
    ret = 0;
    if (mode == 0x10) {
        for (remaining = size; remaining != 0; remaining -= len) {
            len = 0x3FFC;
            if (remaining < 0x3FFC)
                len = remaining;
            ret = umdCacheDmaCopy((u8 *)dst + pos, (u8 *)src + srcOffset + pos, len, 0x10);
            pos += len;
            if (ret < 0) {
                sceKernelMemcpy(dst, (u8 *)src + srcOffset, size);
                break;
            }
        }
    } else {
        for (remaining = size; remaining != 0; remaining -= len) {
            len = 0xFFF;
            if (remaining < 0xFFF)
                len = remaining;
            ret = umdCacheDmaCopy((u8 *)dst + pos, (u8 *)src + srcOffset + pos, len, 0x11);
            pos += len;
            if (ret < 0) {
                sceKernelMemcpy(dst, (u8 *)src + srcOffset, size);
                break;
            }
        }
    }
    return ret;
}

/* Subroutine umdCacheDmaCopy - Address 0x000028A4 */
static s32 umdCacheDmaCopy(void *dst, void *src, u32 size, s32 mode)
{
    s32 ret;

    if (g_dmaOp == NULL || src == NULL || dst == NULL)
        return SCE_ERROR_ERRNO_INVALID_ARGUMENT;
    umdCacheLock();
    ret = sceKernelDmaOpAssign(g_dmaOp, 0xC0, 0xC0, 0, 0);
    if (ret >= 0) {
        if (mode == 0x10)
            sceKernelDmaOpSetupMemcpy(g_dmaOp, (u32)dst & 0x1FFFFFFF, (u32)src & 0x1FFFFFFF, size >> 2);
        else
            sceKernelDmaOpSetupNormal(g_dmaOp, 0, (u32)dst & 0x1FFFFFFF, (u32)src & 0x1FFFFFFF, size | 0x0C03F000);
        ret = sceKernelDmaOpEnQueue(g_dmaOp);
        if (ret >= 0) {
            ret = sceKernelDmaOpSync(g_dmaOp, 1, 0);
            if (ret >= 0)
                sceDdrFlush(5);
        }
    }
    umdCacheUnlock();
    return ret;
}

/* Subroutine sceUmdCacheGetCacheParam- Address 0x000029D0 */
s32 sceUmdCacheGetCacheParam(s32 num, SceUmdCacheInfo *info)
{
    SceUmdCacheChunk *chunk;
    s32 oldK1;
    s32 i;

    oldK1 = pspShiftK1();
    if (info == NULL) {
        pspSetK1(oldK1);
        return SCE_ERROR_ERRNO_INVALID_ARGUMENT;
    }
    umdCacheLock();
    if (umdCacheLruGetCount() < num || !pspK1PtrOk(info) || !pspK1StaBufOk(info, 4)
        || info->size != sizeof(SceUmdCacheInfo)) {
        umdCacheUnlock();
        pspSetK1(oldK1);
        return SCE_ERROR_ERRNO_INVALID_ARGUMENT;
    }
    chunk = (SceUmdCacheChunk *)umdCacheLruGetHead();
    for (i = 0; i < num; i++) {
        if (chunk == NULL) {
            umdCacheUnlock();
            pspSetK1(oldK1);
            return SCE_ERROR_ERRNO_INVALID_ARGUMENT;
        }
        info->hitCount = chunk->hitCount;
        info->age = chunk->age;
        info->state = chunk->state;
        info->num = num;
        info->lastSectors = chunk->lastSectors;
        info->numBlocks = chunk->numBlocks;
        info->lba = chunk->lba;
        info->buf = chunk->buf;
        chunk = (SceUmdCacheChunk *)chunk->node.next;
    }
    umdCacheUnlock();
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceUmdCache_driver_13316B7E - Address 0x00002AE8 */
s32 sceUmdCache_driver_13316B7E(SceUmdCacheChunk *chunk)
{
    if (chunk == NULL) {
        umdCacheUnlockBh();
        return SCE_ERROR_ERRNO_INVALID_ARGUMENT;
    }
    chunk->seqCount = g_unkChunk.seqCount;
    chunk->buf = g_unkChunk.buf;
    chunk->hitCount = g_unkChunk.hitCount;
    chunk->age = g_unkChunk.age;
    chunk->lba = g_unkChunk.lba;
    chunk->numBlocks = g_unkChunk.numBlocks;
    chunk->state = g_unkChunk.state;
    chunk->lastSectors = g_unkChunk.lastSectors;
    umdCacheUnlockBh();
    return 0;
}

/* Subroutine sceUmdCacheGetCacheNum - Address 0x00002B68 */
s32 sceUmdCacheGetCacheNum(void)
{
    s32 oldK1;
    s32 count;

    oldK1 = pspShiftK1();
    umdCacheLock();
    count = umdCacheLruGetCount();
    umdCacheUnlock();
    pspSetK1(oldK1);
    return count;
}

/* Subroutine umdCacheLookup - Address 0x00002BB0 */
static SceUmdCacheChunk *umdCacheLookup(u32 lba, u32 sectors, u32 *outSectors, s32 type)
{
    SceUmdCacheChunk *chunk;
    u32 end;
    u64 time;
    s32 count;
    s32 left;
    s32 limit;
    s32 i;

    if (outSectors == NULL)
        return NULL;
    chunk = (SceUmdCacheChunk *)umdCacheLruGetHead();
    if (chunk == NULL) {
        *outSectors = 0;
        return NULL;
    }
    count = umdCacheLruGetCount();
    if (count < 255) {
        for (i = 0; i < count; i++) {
            if (chunk == NULL) {
                *outSectors = 0;
                return NULL;
            }
            end = chunk->lba + chunk->numBlocks * 64 - 1;
            if (chunk->state == SCE_UMD_CACHE_CHUNK_VALID && lba >= chunk->lba && lba <= end) {
                if (lba + sectors - 1 <= end) {
                    umdCacheLruRemove(&chunk->node);
                    umdCacheLruInsertHead(&chunk->node);
                    chunk->age = 0;
                    chunk->hitCount++;
                    chunk->lastSectors = sectors;
                    left = chunk->numBlocks * 64 - ((lba - chunk->lba) + sectors);
                    limit = (s32)(chunk->numBlocks * 0xF00) / 100;
                    time = sceKernelGetSystemTimeWide();
                    if (chunk->seqCount != 0 && chunk->lastAccess != 0 && time - chunk->lastAccess > 10000000) {
                        chunk->seqCount = 0;
                        chunk->lastAccess = sceKernelGetSystemTimeWide();
                    }
                    if (type < 8 && ((chunk->hitCount >= 3 && left <= limit && sectors < 64)
                                     || (sectors > 64 && left == 0))) {
                        if (g_prevSectors <= 16 || g_prevSectors == sectors) {
                            if (g_prevLba + g_prevSectors == lba || g_prevLba + g_prevSectors - 1 == lba) {
                                chunk->seqCount++;
                                sceUmdCache_driver_C024773B(chunk->lba, chunk->lastSectors, chunk->seqCount, 0);
                            }
                        }
                    }
                    *outSectors = sectors;
                    if (type != 8) {
                        g_prevLba = lba;
                        g_prevSectors = sectors;
                    }
                    if (sectors < 64 || type == 8)
                        g_seqCount++;
                    else
                        g_seqCount = 0;
                    chunk->lastAccess = sceKernelGetSystemTimeWide();
                    return chunk;
                } else if (lba >= chunk->lba) {
                    *outSectors = end - lba + 1;
                    if (type != 8) {
                        g_prevLba = lba;
                        g_prevSectors = sectors;
                    }
                    chunk->lastAccess = sceKernelGetSystemTimeWide();
                    return chunk;
                }
            }
            chunk = (SceUmdCacheChunk *)chunk->node.next;
        }
    }
    return NULL;
}
