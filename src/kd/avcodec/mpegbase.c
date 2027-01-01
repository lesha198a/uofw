/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceMpegbase (avcodec.prx): copies decoded frames and PES packets with the linked-list DMA of the DMACplus, and
 * converts decoded YCbCr frames to RGB frame buffers with its color space conversion (CSC) unit.
 *
 * The CSC unit is shared with sceJpeg: its setup (sceDmacplus_driver_B269EAC9) and the conversion are done with
 * g_mpegBase.cscMutex held, and a conversion is only started while a decoder runs (g_mpegBase.evf).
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

SceMpegBaseState g_mpegBase __attribute__((aligned(64))); // 0x4B00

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
    g_mpegBase.lliSema = sceKernelCreateSema("SceMpegBaseLLI", 1, 1, 1, NULL);
    g_mpegBase.cscMutex = sceKernelCreateMutex("SceMpegBaseCSC", SCE_KERNEL_MUTEX_ATTR_RECURSIVE | 1, 0, NULL);
    g_mpegBase.frameWidth = 0;
    g_mpegBase.cscMode = 0;
    g_mpegBase.evf = sceKernelCreateEventFlag("SceMpegBaseCSC", SCE_KERNEL_EA_MULTI | 1, 0, NULL);
    return SCE_ERROR_OK;
}

/* Subroutine sub_00000094 - Address 0x00000094 */
s32 mpegBaseEnd(void)
{
    sceKernelDeleteEventFlag(g_mpegBase.evf);
    sceKernelDeleteMutex(g_mpegBase.cscMutex);
    sceKernelDeleteSema(g_mpegBase.lliSema);
    return SCE_ERROR_OK;
}

/* Subroutine sceMpegBaseYCrCbCopy - Address 0x00001F58 */
s32 sceMpegBaseYCrCbCopy(SceMpegBaseYCrCbBuffer *dst, SceMpegBaseYCrCbBuffer *src, u32 flags)
{
    s32 oldK1;
    s32 ret;
    u32 size, size2;
    u32 chromaSize, chromaSize2;
    SceMpegBaseLLI *lli;
    SceMpegBaseState *state;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(src, sizeof *src) || !pspK1StaBufOk(dst, sizeof *dst)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    size = (((u32)src->width + 16) >> 5) * ((u32)src->height >> 1);
    size2 = ((u32)src->width >> 5) * ((u32)src->height >> 1);
    chromaSize = size >> 1;
    chromaSize2 = size2 >> 1;
    if (size > MPEGBASE_COPY_MAX_UNITS) {
        ret = SCE_ERROR_INVALID_SIZE;
        goto end;
    }

    state = &g_mpegBase;
    ret = sceKernelWaitSema(state->lliSema, 1, NULL);
    if (ret < 0)
        goto end;
    lli = state->lli;
    pspCache(0x18, state->lli);
    if (flags & 1) {
        lli = mpegBaseAddLLI(lli, dst->buffer[0], src->buffer[0], size);
        lli = mpegBaseAddLLI(lli, dst->buffer[1], src->buffer[1], size2);
        lli = mpegBaseAddLLI(lli, dst->buffer[4], src->buffer[4], chromaSize);
        lli = mpegBaseAddLLI(lli, dst->buffer[5], src->buffer[5], chromaSize2);
    }
    if (flags & 2) {
        lli = mpegBaseAddLLI(lli, dst->buffer[2], src->buffer[2], size);
        lli = mpegBaseAddLLI(lli, dst->buffer[3], src->buffer[3], size2);
        lli = mpegBaseAddLLI(lli, dst->buffer[6], src->buffer[6], chromaSize);
        lli = mpegBaseAddLLI(lli, dst->buffer[7], src->buffer[7], chromaSize2);
    }
    if (lli != state->lli)
        ret = mpegBaseRunLLI(lli);
    sceKernelSignalSema(state->lliSema, 1);
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceMpegBaseYCrCbCopyVme - Address 0x0000214C */
s32 sceMpegBaseYCrCbCopyVme(SceMpegBaseYCrCbBufferVme *dst, SceMpegBaseYCrCbBufferVme *src, u32 flags)
{
    s32 oldK1;
    s32 ret;
    s32 width;
    u32 area;
    u32 size, size2;
    SceMpegBaseLLI *lli;
    SceMpegBaseState *state;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(src, sizeof *src) || !pspK1StaBufOk(dst, sizeof *dst)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    if ((src->width & 0x7F) == 0x50)
        width = src->width + 0x30;
    else
        width = src->width + 0x20;
    area = width * src->height;
    size = area >> 5;
    size2 = area >> 7;
    if (size > MPEGBASE_COPY_MAX_UNITS) {
        ret = SCE_ERROR_INVALID_SIZE;
        goto end;
    }

    state = &g_mpegBase;
    ret = sceKernelWaitSema(state->lliSema, 1, NULL);
    if (ret < 0)
        goto end;
    lli = state->lli;
    pspCache(0x18, state->lli);
    if (flags & 1) {
        lli = mpegBaseAddLLI(lli, dst->buffer[0], src->buffer[0], size);
        lli = mpegBaseAddLLI(lli, dst->buffer[2], src->buffer[2], size2);
        lli = mpegBaseAddLLI(lli, dst->buffer[3], src->buffer[3], size2);
    }
    if (flags & 2) {
        lli = mpegBaseAddLLI(lli, dst->buffer[1], src->buffer[1], size);
        lli = mpegBaseAddLLI(lli, dst->buffer[4], src->buffer[4], size2);
        lli = mpegBaseAddLLI(lli, dst->buffer[5], src->buffer[5], size2);
    }
    if (lli != state->lli)
        ret = mpegBaseRunLLI(lli);
    sceKernelSignalSema(state->lliSema, 1);
end:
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
    sceKernelDcacheWritebackInvalidateRange(g_mpegBase.lli, (u32)end - (u32)g_mpegBase.lli);
    do {
        status = sceDmacplus_driver_6945F1D3(g_mpegBase.lli);
        if (unlikely(status != SCE_ERROR_OK) && status != (s32)SCE_ERROR_BUSY)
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
    ret = sceKernelWaitSema(g_mpegBase.lliSema, 1, NULL);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    pspCache(0x18, g_mpegBase.lli);
    lli = g_mpegBase.lli;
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
            sceKernelDcacheWritebackRange(g_mpegBase.lli, (u32)(lli + 1) - (u32)g_mpegBase.lli);
            do {
                status = sceDmacplus_driver_282CA0D7(g_mpegBase.lli);
                if (status != SCE_ERROR_OK && status != (s32)SCE_ERROR_BUSY) {
                    ret = status;
                    break;
                }
                ret = sceDmacplus_driver_47D400CB(0, 0);
            } while (status != SCE_ERROR_OK);
            sceKernelSignalSema(g_mpegBase.lliSema, 1);
            pspSetK1(oldK1);
            return ret;
        }
        lli->next = (u32)(lli + 1) & 0x1FFFFFFF;
        lli->ctrl = size | MPEGBASE_LLI_CTRL_PES;
        packet++;
        lli++;
    } while (lli != &g_mpegBase.lli[MPEGBASE_LLI_COUNT]);
    /* A packet of size 0, or more packets than list entries. */
    sceKernelSignalSema(g_mpegBase.lliSema, 1);
    pspSetK1(oldK1);
    return SCE_ERROR_INVALID_SIZE;
}

/* The same as mpegBaseCscAvc(), which the original does not call in sceMpegBaseCscAvc(). */
static inline s32 mpegBaseCscConvert(void *dst, void *dst2, const SceMpegBaseYCrCbBuffer *src)
{
    s32 status;
    s32 ret;

    if (unlikely(sceKernelPollEventFlag(g_mpegBase.evf, AVCODEC_EVF_AVC | AVCODEC_EVF_MJPEG, SCE_KERNEL_EW_OR, NULL)
        < 0)) {
        ret = SCE_ERROR_NOT_INITIALIZED;
        goto end;
    }
    do {
        status = sceDmacplus_driver_D126494B(dst, dst2, src);
        if (unlikely(status != SCE_ERROR_OK) && status != (s32)SCE_ERROR_BUSY) {
            ret = status;
            goto end;
        }
        ret = sceDmacplus_driver_BF0DB45E(0, 0);
    } while (status != SCE_ERROR_OK);
end:
    return ret;
}

/* Subroutine sceMpegBaseCscAvc - Address 0x0000323C */
s32 sceMpegBaseCscAvc(void *dst, void *dst2, s32 frameWidth, SceMpegBaseYCrCbBuffer *src)
{
    s32 oldK1;
    s32 ret;
    u32 lumaSize, chromaSize;
    u32 dstSize;
    s32 width;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(src, sizeof *src))
        goto priv;
    lumaSize = src->height * src->width * 256;
    width = src->width;
    chromaSize = lumaSize >> 3;
    lumaSize >>= 2;
    dstSize = frameWidth;
    if (dstSize == 0)
        dstSize = g_mpegBase.frameWidth;
    dstSize = dstSize * width * 4;
    if (!pspK1StaBufOk(src->buffer[0], lumaSize) || !pspK1StaBufOk(src->buffer[2], lumaSize)
        || !pspK1StaBufOk(src->buffer[4], chromaSize) || !pspK1StaBufOk(src->buffer[6], chromaSize)
        || !pspK1StaBufOk(src->buffer[1], lumaSize) || !pspK1StaBufOk(src->buffer[3], lumaSize)
        || !pspK1StaBufOk(src->buffer[5], chromaSize) || !pspK1StaBufOk(src->buffer[7], chromaSize)
        || !pspK1DynBufOk(dst, dstSize)
        || (dst2 != NULL && !pspK1DynBufOk(dst2, dstSize))) {
priv:
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    ret = mpegBaseCscSetup(g_mpegBase.cscMode, frameWidth, NULL);
    if (ret != SCE_ERROR_OK)
        goto unlock;
    ret = mpegBaseCscConvert(dst, dst2, src);
unlock:
    sceKernelUnlockMutex(g_mpegBase.cscMutex, 1);
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceMpegBaseCscVme - Address 0x0000348C */
s32 sceMpegBaseCscVme(void *dst, void *dst2, s32 frameWidth, SceMpegBaseYCrCbBufferVme *src)
{
    s32 oldK1;
    s32 ret;
    u32 lumaSize, chromaSize;
    u32 dstSize;
    s32 width;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(src, sizeof *src))
        goto priv;
    width = src->width;
    lumaSize = src->height * width * 128;
    chromaSize = lumaSize >> 2;
    dstSize = frameWidth;
    if (dstSize == 0)
        dstSize = g_mpegBase.frameWidth;
    if (dstSize < (u32)(width << 4)) {
        ret = SCE_ERROR_INVALID_VALUE;
        goto end;
    }
    dstSize = dstSize * width * 4;
    if (!pspK1DynBufOk(src->buffer[0], lumaSize) || !pspK1DynBufOk(src->buffer[1], lumaSize)
        || !pspK1StaBufOk(src->buffer[2], chromaSize) || !pspK1StaBufOk(src->buffer[3], chromaSize)
        || !pspK1StaBufOk(src->buffer[4], chromaSize) || !pspK1StaBufOk(src->buffer[5], chromaSize)
        || !pspK1DynBufOk(dst, dstSize)
        || (dst2 != NULL && !pspK1DynBufOk(dst2, dstSize))) {
priv:
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    ret = mpegBaseCscSetup(g_mpegBase.cscMode, frameWidth, NULL);
    if (ret != SCE_ERROR_OK)
        goto unlock;
    ret = mpegBaseCscVme(dst, dst2, src);
unlock:
    sceKernelUnlockMutex(g_mpegBase.cscMutex, 1);
end:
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

    status = sceKernelPollEventFlag(g_mpegBase.evf, AVCODEC_EVF_AVC | AVCODEC_EVF_MJPEG, SCE_KERNEL_EW_OR, NULL);
    if (status < 0)
        return SCE_ERROR_NOT_INITIALIZED;
    do {
        ret = sceDmacplus_driver_9C492B9B(dst, dst2, src);
        if (ret != SCE_ERROR_OK)
            goto failed;
started:
        status = ret;
        ret = sceDmacplus_driver_BF0DB45E(0, 0);
        if (status != SCE_ERROR_OK)
            continue;
        return ret;

failed:
        if (ret == (s32)SCE_ERROR_BUSY)
            goto started;
        return ret;
    } while (1);
}

/* Converts the macroblock columns of range in one go (when range is as high as the frame). */
static inline s32 mpegBaseCscAvcWidth(void *dst, void *dst2, const SceMpegBaseCscRange *range,
    const SceMpegBaseYCrCbBuffer *src)
{
    SceMpegBaseYCrCbBuffer part;
    u32 offsets[4];
    u32 odd;
    s32 ret;

    ret = mpegBaseCscFirstColumn(&dst, &dst2, range, src, offsets, &odd);
    if (ret != SCE_ERROR_OK)
        goto end;
    part.unk8 = src->unk8;
    part.unk12 = src->unk12;
    part.height = range->height;
    part.width = range->width - odd;
    mpegBaseCscSetPlanes(&part, src, offsets, 0);
    ret = mpegBaseCscAvc(dst, dst2, &part);
end:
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

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(range, sizeof *range) || !pspK1StaBufOk(src, sizeof *src))
        goto priv;
    lumaSize = src->height * src->width * 64;
    chromaSize = lumaSize >> 1;
    width = frameWidth;
    if (frameWidth == 0)
        width = g_mpegBase.frameWidth;
    if (width < range->width << 4) {
        ret = SCE_ERROR_INVALID_VALUE;
        goto end;
    }
    dstSize = width * src->width * 4;
    if (!pspK1DynBufOk(src->buffer[0], lumaSize) || !pspK1DynBufOk(src->buffer[2], lumaSize)
        || !pspK1StaBufOk(src->buffer[4], chromaSize) || !pspK1StaBufOk(src->buffer[6], chromaSize)
        || !pspK1DynBufOk(src->buffer[1], lumaSize) || !pspK1DynBufOk(src->buffer[3], lumaSize)
        || !pspK1StaBufOk(src->buffer[5], chromaSize) || !pspK1StaBufOk(src->buffer[7], chromaSize)
        || !pspK1DynBufOk(dst, dstSize)
        || (dst2 != NULL && !pspK1DynBufOk(dst2, dstSize))) {
priv:
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    if ((u32)src->width < range->x + range->width || (u32)src->height < range->y + range->height) {
        ret = SCE_ERROR_INVALID_VALUE;
        goto end;
    }

    ret = mpegBaseCscSetup(g_mpegBase.cscMode, frameWidth, NULL);
    if (ret != SCE_ERROR_OK)
        goto unlock;
    if (unlikely((u32)src->height == range->height)) {
        if (unlikely((u32)src->width == range->width))
            ret = mpegBaseCscAvc(dst, dst2, src);
        else
            ret = mpegBaseCscAvcWidth(dst, dst2, range, src);
    } else {
        ret = mpegBaseCscAvcColumns(dst, dst2, range, src);
    }
unlock:
    sceKernelUnlockMutex(g_mpegBase.cscMutex, 1);
end:
    pspSetK1(oldK1);
    return ret;
}

/*
 * Locks the CSC and sets it up, with the default frame width and matrix if frameWidth / matrix are 0 / NULL. The
 * caller unlocks g_mpegBase.cscMutex, whatever the result.
 * Subroutine sub_00003A38 - Address 0x00003A38
 */
s32 mpegBaseCscSetup(s32 mode, s32 frameWidth, const void *matrix)
{
    s32 ret;

    if (frameWidth == 0)
        frameWidth = g_mpegBase.frameWidth;
    if (matrix == NULL)
        matrix = &g_mpegBase.cscMatrix;
    sceKernelLockMutex(g_mpegBase.cscMutex, 1, NULL);
    for (;;) {
        ret = sceDmacplus_driver_B269EAC9(mode, frameWidth, matrix);
        if (ret == (s32)SCE_ERROR_BUSY) {
            sceDmacplus_driver_BF0DB45E(0, 0);
            continue;
        }
        return ret;
    }
}

/* Subroutine sceMpegBaseCscChangePixelFormat - Address 0x00003AE0 */
s32 sceMpegBaseCscChangePixelFormat(s32 mode)
{
    g_mpegBase.cscMode = mode;
    return SCE_ERROR_OK;
}

/* Subroutine sceMpegBaseCscInitWithCoefficient - Address 0x00003AF0 */
s32 sceMpegBaseCscInitWithCoefficient(s32 frameWidth, const SceMpegBaseCscMatrix *matrix)
{
    s32 ret;
    s32 oldK1;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(matrix, sizeof *matrix)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    g_mpegBase.cscMode = 0;
    g_mpegBase.frameWidth = frameWidth;
    g_mpegBase.cscMatrix = *matrix;
    ret = SCE_ERROR_OK;
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceMpegBaseCscInit - Address 0x00003BF8 */
s32 sceMpegBaseCscInit(s32 frameWidth)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = sceMpegBaseCscInitWithCoefficient(frameWidth, &g_mpegBaseMatrixVideoRange);
    pspSetK1(oldK1);
    return ret;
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

    status = sceKernelPollEventFlag(g_mpegBase.evf, AVCODEC_EVF_AVC | AVCODEC_EVF_MJPEG, SCE_KERNEL_EW_OR, NULL);
    if (status < 0)
        return SCE_ERROR_NOT_INITIALIZED;
    do {
        ret = sceDmacplus_driver_D126494B(dst, dst2, src);
        if (ret != SCE_ERROR_OK)
            goto failed;
started:
        status = ret;
        ret = sceDmacplus_driver_BF0DB45E(0, 0);
    } while (status != SCE_ERROR_OK);
end:
    return ret;

failed:
    if (ret == (s32)SCE_ERROR_BUSY)
        goto started;
    goto end;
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
    SceMpegBaseYCrCbBuffer column;
    u32 x, height;
    u32 half;
    u32 size;
    s32 ret;

    height = src->height;
    x = range->x;
    column.width = 0;
    ret = SCE_ERROR_OK;
    if (!(range->x & 1)) {
        offsets[0] = offsets[1] = ((height * 16) >> 1) * (x >> 1) * 16;
        offsets[3] = offsets[2] = offsets[0] >> 1;
    } else {
        column.width = 1;
        half = (height * 16) >> 1;
        offsets[0] = half * ((x + 1) >> 1) * 16;
        offsets[2] = offsets[0] >> 1;
        offsets[1] = half * (range->x >> 1) * 16;
        offsets[3] = offsets[1] >> 1;
        column.height = range->height;
        column.unk8 = src->unk8;
        column.unk12 = src->unk12;
        mpegBaseCscSetPlanes(&column, src, offsets, 2);
        ret = mpegBaseCscAvc(*dst, *dst2, &column);
        if (ret == SCE_ERROR_OK) {
            *dst = (u8 *)*dst + MPEGBASE_CSC_COLUMN_SIZE;
            if (*dst2 != NULL)
                *dst2 = (u8 *)*dst2 + MPEGBASE_CSC_COLUMN_SIZE;
            size = half * 16;
            offsets[1] += size;
            offsets[3] += size >> 1;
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
    SceMpegBaseYCrCbBuffer part;
    u32 offsets[4];
    void *curDst = dst;
    void *curDst2 = dst2;
    u32 odd;
    s32 ret;
    u32 i, count, pairs;
    u32 lumaSize, chromaSize;

    ret = mpegBaseCscFirstColumn(&curDst, &curDst2, range, src, offsets, &odd);
    if (ret != SCE_ERROR_OK)
        goto end;
    count = range->width - odd;
    pairs = count >> 1;
    part.unk8 = src->unk8;
    part.unk12 = src->unk12;
    part.width = 2;
    part.height = range->height;
    i = 0;
    if (i < pairs) {
        lumaSize = src->height * 128;
        chromaSize = lumaSize >> 1;
        do {
            mpegBaseCscSetPlanes(&part, src, offsets, 0);
            ret = mpegBaseCscAvc(curDst, curDst2, &part);
            if (ret != SCE_ERROR_OK)
                goto end;
            curDst = (u8 *)curDst + 2 * MPEGBASE_CSC_COLUMN_SIZE;
            if (curDst2 != NULL)
                curDst2 = (u8 *)curDst2 + 2 * MPEGBASE_CSC_COLUMN_SIZE;
            offsets[0] += lumaSize;
            offsets[2] += chromaSize;
            offsets[1] += lumaSize;
            offsets[3] += chromaSize;
            i++;
        } while (i < pairs);
    }
    if (unlikely(count & 1)) {
        part.width = 1;
        mpegBaseCscSetPlanes(&part, src, offsets, 0);
        ret = mpegBaseCscAvc(curDst, curDst2, &part);
    }
end:
    return ret;
}
