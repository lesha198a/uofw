/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceMpegbase (avcodec.prx): copies decoded frames and PES packets with the linked-list DMA of the DMACplus, and
 * converts decoded YCbCr frames to RGB frame buffers with its color space conversion (CSC) unit.
 *
 * The CSC unit is shared with sceJpeg: its setup (sceDmacplus_driver_B269EAC9) and the conversion are done with
 * g_mpegBaseCscMutex held, and a conversion is only started while a decoder runs (g_mpegBaseEvf).
 */

#include <common_imp.h>

#include <avcodec_mpegbase.h>
#include <sysmem_utils_kernel.h>
#include <threadman_kernel.h>

#include "avcodec_int.h"

/* sceDmacplus_driver (lowio) */
s32 sceDmacplus_driver_6945F1D3(void *lli); /* starts a linked-list transfer (sceMpegBaseYCrCbCopy) */
s32 sceDmacplus_driver_5FCF43BD(s32 unk1, s32 unk2); /* waits for it */
s32 sceDmacplus_driver_282CA0D7(void *lli); /* starts a linked-list transfer (sceMpegBasePESpacketCopy) */
s32 sceDmacplus_driver_47D400CB(s32 unk1, s32 unk2); /* waits for it */
s32 sceDmacplus_driver_B269EAC9(s32 mode, s32 frameWidth, const void *matrix); /* sets the CSC up */
s32 sceDmacplus_driver_D126494B(void *dst, void *dst2, const SceMpegBaseYCrCbBuffer *src); /* AVC frame CSC */
s32 sceDmacplus_driver_9C492B9B(void *dst, void *dst2, const void *src); /* VME frame CSC */
s32 sceDmacplus_driver_BF0DB45E(s32 unk1, s32 unk2); /* waits for the CSC */

/* One entry of a DMACplus transfer list. Addresses are physical, with bit 30 set for a user mode caller. */
typedef struct {
    u32 src;
    u32 dst;
    u32 next;
    u32 ctrl; // bits 0-11: number of 16-byte units, bit 31: interrupt at the end of the list
} SceMpegBaseLLI;

#define MPEGBASE_LLI_COUNT          100
#define MPEGBASE_LLI_MAX_UNITS      0xFFF /* units of 16 bytes per entry */
#define MPEGBASE_LLI_CTRL_COPY      0x01909000
#define MPEGBASE_LLI_CTRL_PES       0x0A909000
#define MPEGBASE_LLI_CTRL_LAST      0x80000000

/* Most units of 16 bytes one call of sceMpegBaseYCrCbCopy*() may copy to a plane. */
#define MPEGBASE_COPY_MAX_UNITS     0xBFF4

/* Size, in macroblocks, of the frame that sceMpegBaseCscAvcRange() hands to the CSC in one go. */
#define MPEGBASE_CSC_COLUMN_SIZE    0x40 /* bytes of one 16-pixel column of an RGBA frame buffer line */

static SceMpegBaseLLI *mpegBaseAddLLI(SceMpegBaseLLI *lli, void *dst, void *src, s32 count);
static s32 mpegBaseRunLLI(SceMpegBaseLLI *end);
static s32 mpegBaseCscSetPlanes(SceMpegBaseYCrCbBuffer *dst, const SceMpegBaseYCrCbBuffer *src, const u32 *offsets,
    u32 mode);
static s32 mpegBaseCscAvc(void *dst, void *dst2, const SceMpegBaseYCrCbBuffer *src);
static s32 mpegBaseCscFirstColumn(void **dst, void **dst2, const SceMpegBaseCscRange *range,
    const SceMpegBaseYCrCbBuffer *src, u32 *offsets, u32 *odd);
static s32 mpegBaseCscAvcColumns(void *dst, void *dst2, const SceMpegBaseCscRange *range,
    const SceMpegBaseYCrCbBuffer *src);

static SceMpegBaseLLI g_mpegBaseLLI[MPEGBASE_LLI_COUNT] __attribute__((aligned(64))); // 0x4B00
static SceMpegBaseCscMatrix g_mpegBaseCscMatrix; // 0x5150
static s16 g_mpegBaseCscMode; // 0x5166
static s32 g_mpegBaseFrameWidth; // 0x5168
SceUID g_mpegBaseCscMutex; // 0x516C
static SceUID g_mpegBaseLLISema; // 0x5170
SceUID g_mpegBaseEvf; // 0x5174

/* YCbCr to RGB matrices (rodata 0x4A28 and 0x4A40), used by sceJpeg. */
const SceMpegBaseCscMatrix g_mpegBaseMatrixFullRange = {
    { { 0x80, 0, 0xB3 }, { 0x80, 0x3D4, 0x3A5 }, { 0x80, 0xE3, 0 } }, 0, 1
};
const SceMpegBaseCscMatrix g_mpegBaseMatrixVideoRange = {
    { { 0x95, 0, 0xCC }, { 0x95, 0x3CE, 0x398 }, { 0x95, 0x102, 0 } }, 16, 1
};

/* Subroutine sub_00000000 - Address 0x00000000 */
s32 mpegBaseInit(void)
{
    g_mpegBaseLLISema = sceKernelCreateSema("SceMpegBaseLLI", 1, 1, 1, NULL);
    g_mpegBaseCscMutex = sceKernelCreateMutex("SceMpegBaseCSC", SCE_KERNEL_MUTEX_ATTR_RECURSIVE | 1, 0, NULL);
    g_mpegBaseFrameWidth = 0;
    g_mpegBaseCscMode = 0;
    g_mpegBaseEvf = sceKernelCreateEventFlag("SceMpegBaseCSC", SCE_KERNEL_EA_MULTI | 1, 0, NULL);
    return SCE_ERROR_OK;
}

/* Subroutine sub_00000094 - Address 0x00000094 */
s32 mpegBaseEnd(void)
{
    sceKernelDeleteEventFlag(g_mpegBaseEvf);
    sceKernelDeleteMutex(g_mpegBaseCscMutex);
    sceKernelDeleteSema(g_mpegBaseLLISema);
    return SCE_ERROR_OK;
}

/* Subroutine sceMpegBaseYCrCbCopy - Address 0x00001F58 */
s32 sceMpegBaseYCrCbCopy(SceMpegBaseYCrCbBuffer *dst, SceMpegBaseYCrCbBuffer *src, u32 flags)
{
    s32 oldK1;
    s32 ret;
    u32 size, size2;
    SceMpegBaseLLI *lli;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(src, sizeof *src) || !pspK1StaBufOk(dst, sizeof *dst)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    size = (((u32)src->width + 16) >> 5) * ((u32)src->height >> 1);
    size2 = ((u32)src->width >> 5) * ((u32)src->height >> 1);
    if (size > MPEGBASE_COPY_MAX_UNITS) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_SIZE;
    }
    lli = g_mpegBaseLLI;
    ret = sceKernelWaitSema(g_mpegBaseLLISema, 1, NULL);
    if (ret >= 0) {
        pspCache(0x18, g_mpegBaseLLI);
        if (flags & 1) {
            lli = mpegBaseAddLLI(g_mpegBaseLLI, dst->buffer[0], src->buffer[0], size);
            lli = mpegBaseAddLLI(lli, dst->buffer[1], src->buffer[1], size2);
            lli = mpegBaseAddLLI(lli, dst->buffer[4], src->buffer[4], size >> 1);
            lli = mpegBaseAddLLI(lli, dst->buffer[5], src->buffer[5], size2 >> 1);
        }
        if (flags & 2) {
            lli = mpegBaseAddLLI(lli, dst->buffer[2], src->buffer[2], size);
            lli = mpegBaseAddLLI(lli, dst->buffer[3], src->buffer[3], size2);
            lli = mpegBaseAddLLI(lli, dst->buffer[6], src->buffer[6], size >> 1);
            lli = mpegBaseAddLLI(lli, dst->buffer[7], src->buffer[7], size2 >> 1);
        }
        if (lli != g_mpegBaseLLI)
            ret = mpegBaseRunLLI(lli);
        sceKernelSignalSema(g_mpegBaseLLISema, 1);
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceMpegBaseYCrCbCopyVme - Address 0x0000214C */
s32 sceMpegBaseYCrCbCopyVme(SceMpegBaseYCrCbBufferVme *dst, SceMpegBaseYCrCbBufferVme *src, u32 flags)
{
    s32 oldK1;
    s32 ret;
    s32 width;
    u32 size, size2;
    SceMpegBaseLLI *lli;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(src, sizeof *src) || !pspK1StaBufOk(dst, sizeof *dst)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    width = src->width + 0x30;
    if ((src->width & 0x7F) != 0x50)
        width = src->width + 0x20;
    size = (u32)(width * src->height) >> 5;
    size2 = (u32)(width * src->height) >> 7;
    if (size > MPEGBASE_COPY_MAX_UNITS) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_SIZE;
    }
    lli = g_mpegBaseLLI;
    ret = sceKernelWaitSema(g_mpegBaseLLISema, 1, NULL);
    if (ret >= 0) {
        pspCache(0x18, g_mpegBaseLLI);
        if (flags & 1) {
            lli = mpegBaseAddLLI(g_mpegBaseLLI, dst->buffer[0], src->buffer[0], size);
            lli = mpegBaseAddLLI(lli, dst->buffer[2], src->buffer[2], size2);
            lli = mpegBaseAddLLI(lli, dst->buffer[3], src->buffer[3], size2);
        }
        if (flags & 2) {
            lli = mpegBaseAddLLI(lli, dst->buffer[1], src->buffer[1], size);
            lli = mpegBaseAddLLI(lli, dst->buffer[4], src->buffer[4], size2);
            lli = mpegBaseAddLLI(lli, dst->buffer[5], src->buffer[5], size2);
        }
        if (lli != g_mpegBaseLLI)
            ret = mpegBaseRunLLI(lli);
        sceKernelSignalSema(g_mpegBaseLLISema, 1);
    }
    pspSetK1(oldK1);
    return ret;
}

/*
 * Appends to the transfer list the entries copying count units of 16 bytes from src to dst, and returns the end of
 * the list.
 * Subroutine sub_00002308 - Address 0x00002308
 */
static SceMpegBaseLLI *mpegBaseAddLLI(SceMpegBaseLLI *lli, void *dst, void *src, s32 count)
{
    s32 n;
    u32 user;

    while (count != 0) {
        n = MPEGBASE_LLI_MAX_UNITS;
        if (count < MPEGBASE_LLI_MAX_UNITS)
            n = count;
        user = pspK1IsUserMode() << 30;
        count -= n;
        lli->ctrl = n | MPEGBASE_LLI_CTRL_COPY;
        lli->dst = user | ((u32)dst & 0x1FFFFFFF);
        lli->src = user | ((u32)src & 0x1FFFFFFF);
        lli->next = (u32)(lli + 1) & 0x1FFFFFFF;
        dst = (u8 *)dst + n * 16;
        src = (u8 *)src + n * 16;
        lli++;
    }
    return lli;
}

/*
 * Ends the transfer list at end, and runs it.
 * Subroutine sub_00002390 - Address 0x00002390
 */
static s32 mpegBaseRunLLI(SceMpegBaseLLI *end)
{
    s32 status;
    s32 ret;

    end[-1].next = 0;
    end[-1].ctrl |= MPEGBASE_LLI_CTRL_LAST;
    sceKernelDcacheWritebackInvalidateRange(g_mpegBaseLLI, (u32)end - (u32)g_mpegBaseLLI);
    do {
        status = sceDmacplus_driver_6945F1D3(g_mpegBaseLLI);
        if (status != SCE_ERROR_OK && status != (s32)SCE_ERROR_BUSY)
            return status;
        ret = sceDmacplus_driver_5FCF43BD(0, 0);
    } while (status != SCE_ERROR_OK);
    return ret;
}

/* Subroutine sceMpegBasePESpacketCopy - Address 0x00002420 */
s32 sceMpegBasePESpacketCopy(SceMpegBasePESpacket *packet)
{
    s32 oldK1;
    s32 ret;
    s32 status;
    u32 size;
    u32 user;
    SceMpegBaseLLI *lli;

    oldK1 = pspShiftK1();
    if (!pspK1PtrOk(packet)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = sceKernelWaitSema(g_mpegBaseLLISema, 1, NULL);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    pspCache(0x18, g_mpegBaseLLI);
    lli = g_mpegBaseLLI;
    do {
        user = pspK1IsUserMode() << 30;
        size = packet->size & 0xFFF;
        lli->src = user | ((u32)packet->src & 0x1FFFFFFF);
        lli->dst = user | ((u32)packet->dst & 0x1FFFFFFF);
        if (size == 0)
            break;
        if (packet->next == NULL) {
            lli->ctrl = size | MPEGBASE_LLI_CTRL_LAST | MPEGBASE_LLI_CTRL_PES;
            lli->next = 0;
            sceKernelDcacheWritebackRange(g_mpegBaseLLI, (u32)(lli + 1) - (u32)g_mpegBaseLLI);
            do {
                status = sceDmacplus_driver_282CA0D7(g_mpegBaseLLI);
                if (status != SCE_ERROR_OK && status != (s32)SCE_ERROR_BUSY) {
                    ret = status;
                    break;
                }
                ret = sceDmacplus_driver_47D400CB(0, 0);
            } while (status != SCE_ERROR_OK);
            sceKernelSignalSema(g_mpegBaseLLISema, 1);
            pspSetK1(oldK1);
            return ret;
        }
        lli->next = (u32)(lli + 1) & 0x1FFFFFFF;
        lli->ctrl = size | MPEGBASE_LLI_CTRL_PES;
        packet++;
        lli++;
    } while (lli != &g_mpegBaseLLI[MPEGBASE_LLI_COUNT]);
    /* A packet of size 0, or more packets than list entries. */
    sceKernelSignalSema(g_mpegBaseLLISema, 1);
    pspSetK1(oldK1);
    return SCE_ERROR_INVALID_SIZE;
}

/* Subroutine sceMpegBaseCscAvc - Address 0x0000323C */
s32 sceMpegBaseCscAvc(void *dst, void *dst2, s32 frameWidth, SceMpegBaseYCrCbBuffer *src)
{
    s32 oldK1;
    s32 ret;
    s32 status;
    u32 lumaSize, chromaSize, dstSize;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(src, sizeof *src)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    chromaSize = src->height * src->width * 32;
    lumaSize = src->height * src->width * 64;
    dstSize = (frameWidth != 0 ? frameWidth : g_mpegBaseFrameWidth) * src->width * 4;
    if (!pspK1StaBufOk(src->buffer[0], lumaSize) || !pspK1StaBufOk(src->buffer[2], lumaSize)
        || !pspK1StaBufOk(src->buffer[4], chromaSize) || !pspK1StaBufOk(src->buffer[6], chromaSize)
        || !pspK1StaBufOk(src->buffer[1], lumaSize) || !pspK1StaBufOk(src->buffer[3], lumaSize)
        || !pspK1StaBufOk(src->buffer[5], chromaSize) || !pspK1StaBufOk(src->buffer[7], chromaSize)
        || !pspK1DynBufOk(dst, dstSize) || (dst2 != NULL && !pspK1DynBufOk(dst2, dstSize))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = mpegBaseCscSetup(g_mpegBaseCscMode, frameWidth, NULL);
    if (ret == SCE_ERROR_OK) {
        ret = sceKernelPollEventFlag(g_mpegBaseEvf, AVCODEC_EVF_AVC | AVCODEC_EVF_MJPEG, SCE_KERNEL_EW_OR, NULL);
        if (ret < 0)
            ret = SCE_ERROR_NOT_INITIALIZED;
        else {
            do {
                status = sceDmacplus_driver_D126494B(dst, dst2, src);
                if (status != SCE_ERROR_OK && status != (s32)SCE_ERROR_BUSY) {
                    ret = status;
                    break;
                }
                ret = sceDmacplus_driver_BF0DB45E(0, 0);
            } while (status != SCE_ERROR_OK);
        }
    }
    sceKernelUnlockMutex(g_mpegBaseCscMutex, 1);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceMpegBaseCscVme - Address 0x0000348C */
s32 sceMpegBaseCscVme(void *dst, void *dst2, s32 frameWidth, SceMpegBaseYCrCbBufferVme *src)
{
    s32 oldK1;
    s32 ret;
    u32 lumaSize, chromaSize, dstSize;
    s32 width;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(src, sizeof *src)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    lumaSize = src->height * src->width * 128;
    chromaSize = lumaSize >> 2;
    width = frameWidth;
    if (frameWidth == 0)
        width = g_mpegBaseFrameWidth;
    if ((u32)width < (u32)(src->width << 4)) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_VALUE;
    }
    dstSize = width * src->width * 4;
    if (!pspK1DynBufOk(src->buffer[0], lumaSize) || !pspK1DynBufOk(src->buffer[1], lumaSize)
        || !pspK1StaBufOk(src->buffer[2], chromaSize) || !pspK1StaBufOk(src->buffer[3], chromaSize)
        || !pspK1StaBufOk(src->buffer[4], chromaSize) || !pspK1StaBufOk(src->buffer[5], chromaSize)
        || !pspK1DynBufOk(dst, dstSize) || (dst2 != NULL && !pspK1DynBufOk(dst2, dstSize))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = mpegBaseCscSetup(g_mpegBaseCscMode, frameWidth, NULL);
    if (ret == SCE_ERROR_OK)
        ret = mpegBaseCscVme(dst, dst2, src);
    sceKernelUnlockMutex(g_mpegBaseCscMutex, 1);
    pspSetK1(oldK1);
    return ret;
}

/*
 * Converts a VME frame, once the CSC is set up.
 * Subroutine sub_00003660 - Address 0x00003660
 */
s32 mpegBaseCscVme(void *dst, void *dst2, void *src)
{
    s32 status;
    s32 ret;

    if (sceKernelPollEventFlag(g_mpegBaseEvf, AVCODEC_EVF_AVC | AVCODEC_EVF_MJPEG, SCE_KERNEL_EW_OR, NULL) < 0)
        return SCE_ERROR_NOT_INITIALIZED;
    do {
        status = sceDmacplus_driver_9C492B9B(dst, dst2, src);
        if (status != SCE_ERROR_OK && status != (s32)SCE_ERROR_BUSY)
            return status;
        ret = sceDmacplus_driver_BF0DB45E(0, 0);
    } while (status != SCE_ERROR_OK);
    return ret;
}

/* Subroutine sceMpegBaseCscAvcRange - Address 0x0000371C */
s32 sceMpegBaseCscAvcRange(void *dst, void *dst2, SceMpegBaseCscRange *range, s32 frameWidth,
    SceMpegBaseYCrCbBuffer *src)
{
    s32 oldK1;
    s32 ret;
    u32 lumaSize, chromaSize, dstSize;
    u32 width;
    u32 offsets[4];
    SceMpegBaseYCrCbBuffer part;
    u32 odd;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(range, sizeof *range) || !pspK1StaBufOk(src, sizeof *src)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    lumaSize = src->height * src->width * 64;
    chromaSize = src->height * src->width * 32;
    width = frameWidth;
    if (frameWidth == 0)
        width = g_mpegBaseFrameWidth;
    if (width < range->width << 4) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_VALUE;
    }
    dstSize = width * src->width * 4;
    if (!pspK1DynBufOk(src->buffer[0], lumaSize) || !pspK1DynBufOk(src->buffer[2], lumaSize)
        || !pspK1StaBufOk(src->buffer[4], chromaSize) || !pspK1StaBufOk(src->buffer[6], chromaSize)
        || !pspK1DynBufOk(src->buffer[1], lumaSize) || !pspK1DynBufOk(src->buffer[3], lumaSize)
        || !pspK1StaBufOk(src->buffer[5], chromaSize) || !pspK1StaBufOk(src->buffer[7], chromaSize)
        || !pspK1DynBufOk(dst, dstSize) || (dst2 != NULL && !pspK1DynBufOk(dst2, dstSize))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if ((u32)src->width < range->x + range->width || (u32)src->height < range->y + range->height) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_VALUE;
    }
    ret = mpegBaseCscSetup(g_mpegBaseCscMode, frameWidth, NULL);
    if (ret == SCE_ERROR_OK) {
        if ((u32)src->height == range->height) {
            if ((u32)src->width != range->width) {
                ret = mpegBaseCscFirstColumn(&dst, &dst2, range, src, offsets, &odd);
                if (ret != SCE_ERROR_OK)
                    goto end;
                part.height = range->height;
                part.width = range->width - odd;
                part.unk8 = src->unk8;
                part.unk12 = src->unk12;
                mpegBaseCscSetPlanes(&part, src, offsets, 0);
                src = &part;
            }
            ret = mpegBaseCscAvc(dst, dst2, src);
        } else
            ret = mpegBaseCscAvcColumns(dst, dst2, range, src);
    }
end:
    sceKernelUnlockMutex(g_mpegBaseCscMutex, 1);
    pspSetK1(oldK1);
    return ret;
}

/*
 * Locks the CSC and sets it up, with the default frame width and matrix if frameWidth / matrix are 0 / NULL. The
 * caller unlocks g_mpegBaseCscMutex, whatever the result.
 * Subroutine sub_00003A38 - Address 0x00003A38
 */
s32 mpegBaseCscSetup(s16 mode, s32 frameWidth, const void *matrix)
{
    s32 ret;

    if (frameWidth == 0)
        frameWidth = g_mpegBaseFrameWidth;
    if (matrix == NULL)
        matrix = &g_mpegBaseCscMatrix;
    sceKernelLockMutex(g_mpegBaseCscMutex, 1, NULL);
    while ((ret = sceDmacplus_driver_B269EAC9(mode, frameWidth, matrix)) == (s32)SCE_ERROR_BUSY)
        sceDmacplus_driver_BF0DB45E(0, 0);
    return ret;
}

/* Subroutine sceMpegBaseCscChangePixelFormat - Address 0x00003AE0 */
s32 sceMpegBaseCscChangePixelFormat(s32 mode)
{
    g_mpegBaseCscMode = mode;
    return SCE_ERROR_OK;
}

/* Subroutine sceMpegBaseCscInitWithCoefficient - Address 0x00003AF0 */
s32 sceMpegBaseCscInitWithCoefficient(s32 frameWidth, const SceMpegBaseCscMatrix *matrix)
{
    s32 oldK1;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(matrix, sizeof *matrix)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    g_mpegBaseCscMode = 0;
    g_mpegBaseFrameWidth = frameWidth;
    g_mpegBaseCscMatrix = *matrix;
    pspSetK1(oldK1);
    return SCE_ERROR_OK;
}

/* Subroutine sceMpegBaseCscInit - Address 0x00003BF8 */
s32 sceMpegBaseCscInit(s32 frameWidth)
{
    return sceMpegBaseCscInitWithCoefficient(frameWidth, &g_mpegBaseMatrixVideoRange);
}

/*
 * Points the planes of dst at those of src, advanced by offsets (even columns: offsets[0] and [2], odd columns:
 * offsets[1] and [3]). With mode 2, both halves of dst get the odd columns.
 * Subroutine sub_00003C2C - Address 0x00003C2C
 */
static s32 mpegBaseCscSetPlanes(SceMpegBaseYCrCbBuffer *dst, const SceMpegBaseYCrCbBuffer *src, const u32 *offsets,
    u32 mode)
{
    u8 *y, *y2, *c, *c2;

    if ((mode & 2) == 0) {
        y2 = src->buffer[2] + offsets[0];
        y = src->buffer[0] + offsets[0];
        c2 = src->buffer[6] + offsets[2];
        c = src->buffer[4] + offsets[2];
    } else {
        y2 = src->buffer[3] + offsets[1];
        y = src->buffer[1] + offsets[1];
        c = src->buffer[5] + offsets[3];
        c2 = src->buffer[7] + offsets[3];
    }
    dst->buffer[0] = y;
    dst->buffer[2] = y2;
    dst->buffer[4] = c;
    dst->buffer[6] = c2;
    if (mode == 0) {
        y2 = src->buffer[3] + offsets[1];
        c2 = src->buffer[7] + offsets[3];
        y = src->buffer[1] + offsets[1];
        c = src->buffer[5] + offsets[3];
    }
    dst->buffer[7] = c2;
    dst->buffer[1] = y;
    dst->buffer[3] = y2;
    dst->buffer[5] = c;
    return SCE_ERROR_OK;
}

/*
 * Converts an AVC frame, once the CSC is set up.
 * Subroutine sub_00003CEC - Address 0x00003CEC
 */
static s32 mpegBaseCscAvc(void *dst, void *dst2, const SceMpegBaseYCrCbBuffer *src)
{
    s32 status;
    s32 ret;

    if (sceKernelPollEventFlag(g_mpegBaseEvf, AVCODEC_EVF_AVC | AVCODEC_EVF_MJPEG, SCE_KERNEL_EW_OR, NULL) < 0)
        return SCE_ERROR_NOT_INITIALIZED;
    do {
        status = sceDmacplus_driver_D126494B(dst, dst2, src);
        if (status != SCE_ERROR_OK && status != (s32)SCE_ERROR_BUSY)
            return status;
        ret = sceDmacplus_driver_BF0DB45E(0, 0);
    } while (status != SCE_ERROR_OK);
    return ret;
}

/*
 * Computes the offsets of macroblock column range->x in the planes of src. The CSC works on pairs of columns, the
 * even one in buffer[0/2/4/6] and the odd one in buffer[1/3/5/7]: an odd first column is converted alone here,
 * *dst / *dst2 and the offsets then move to the next column and *odd is set.
 * Subroutine sub_00003D9C - Address 0x00003D9C
 */
static s32 mpegBaseCscFirstColumn(void **dst, void **dst2, const SceMpegBaseCscRange *range,
    const SceMpegBaseYCrCbBuffer *src, u32 *offsets, u32 *odd)
{
    u32 x, height;
    u32 size;
    s32 ret;
    SceMpegBaseYCrCbBuffer column;

    x = range->x;
    height = src->height;
    column.width = 0;
    ret = SCE_ERROR_OK;
    if ((x & 1) == 0) {
        size = height * 8 * (x >> 1);
        offsets[3] = size * 8;
        offsets[1] = size * 16;
        offsets[0] = size * 16;
        offsets[2] = size * 8;
    } else {
        size = height * 8 * ((x + 1) >> 1);
        column.width = 1;
        offsets[2] = size * 8;
        offsets[0] = size * 16;
        size = height * 8 * (range->x >> 1);
        offsets[3] = size * 8;
        offsets[1] = size * 16;
        column.height = range->height;
        column.unk8 = src->unk8;
        column.unk12 = src->unk12;
        mpegBaseCscSetPlanes(&column, src, offsets, 2);
        ret = mpegBaseCscAvc(*dst, *dst2, &column);
        if (ret == SCE_ERROR_OK) {
            *dst = (u8 *)*dst + MPEGBASE_CSC_COLUMN_SIZE;
            if (*dst2 != NULL)
                *dst2 = (u8 *)*dst2 + MPEGBASE_CSC_COLUMN_SIZE;
            offsets[3] += height * 64;
            offsets[1] += height * 128;
        }
    }
    *odd = column.width;
    return ret;
}

/*
 * Converts the macroblock columns of range one pair at a time (when range is not as high as the frame).
 * Subroutine sub_00003F14 - Address 0x00003F14
 */
static s32 mpegBaseCscAvcColumns(void *dst, void *dst2, const SceMpegBaseCscRange *range,
    const SceMpegBaseYCrCbBuffer *src)
{
    s32 ret;
    u32 i, count, pairs;
    u32 offsets[4];
    u32 odd;
    SceMpegBaseYCrCbBuffer part;

    ret = mpegBaseCscFirstColumn(&dst, &dst2, range, src, offsets, &odd);
    if (ret != SCE_ERROR_OK)
        return ret;
    part.height = range->height;
    part.unk8 = src->unk8;
    part.unk12 = src->unk12;
    count = range->width - odd;
    pairs = count >> 1;
    i = 0;
    part.width = 2;
    while (i < pairs) {
        mpegBaseCscSetPlanes(&part, src, offsets, 0);
        i++;
        ret = mpegBaseCscAvc(dst, dst2, &part);
        if (ret != SCE_ERROR_OK)
            return ret;
        dst = (u8 *)dst + 2 * MPEGBASE_CSC_COLUMN_SIZE;
        offsets[0] += src->height * 128;
        offsets[2] += src->height * 64;
        offsets[1] += src->height * 128;
        offsets[3] += src->height * 64;
        if (dst2 != NULL)
            dst2 = (u8 *)dst2 + 2 * MPEGBASE_CSC_COLUMN_SIZE;
        ret = SCE_ERROR_OK;
    }
    if (count & 1) {
        part.width = 1;
        mpegBaseCscSetPlanes(&part, src, offsets, 0);
        ret = mpegBaseCscAvc(dst, dst2, &part);
    }
    return ret;
}
