/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceMpegbase_Driver (mpegbase_260.prx): copies decoded frames and PES packets with the linked-list DMA of the
 * DMACplus, and converts decoded YCbCr frames to RGB frame buffers with its color space conversion (CSC) unit.
 */

#include <common_imp.h>

#include <sysmem_kernel.h>
#include <sysmem_sysclib.h>
#include <sysmem_utils_kernel.h>
#include <threadman_kernel.h>

#include <avcodec_mpegbase.h>

#include "mpegbase_int.h"

SCE_MODULE_INFO("sceMpegbase_Driver", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_LOAD
    | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 3);
SCE_SDK_VERSION(SDK_VERSION);

static s32 mpegBaseCscSetup(s32 mode, s32 frameWidth, const void *matrix);
static s32 mpegBaseCscSetPlanes(SceMpegBaseYCrCbBuffer *dst, const SceMpegBaseYCrCbBuffer *src, const u32 *offsets,
    u32 mode);
static s32 mpegBaseCscAvc(void *dst, void *dst2, const SceMpegBaseYCrCbBuffer *src);
static s32 mpegBaseCscFirstColumn(void **dst, void **dst2, const SceMpegBaseCscRange *range,
    const SceMpegBaseYCrCbBuffer *src, u32 *offsets, u32 *odd);
static s32 mpegBaseCscAvcColumns(void *dst, void *dst2, const SceMpegBaseCscRange *range,
    const SceMpegBaseYCrCbBuffer *src);
static SceMpegBaseLLI *mpegBaseAddLLI(SceMpegBaseLLI *lli, void *dst, void *src, s32 size);
static s32 mpegBaseRunLLI(SceMpegBaseLLI *end);

/* .bss, at the offsets of the original */
typedef struct {
    SceMpegBaseLLI lli[MPEGBASE_LLI_COUNT + 1]; // 0, the last one is never used
    SceMpegBaseCscMatrix cscMatrix; // 0x650
    s32 frameWidth; // 0x668
    s32 cscMode; // 0x66C
    SceUID lliSema; // 0x670
    s32 writebackAll; // 0x674, set for the game ULJS00006
} SceMpegBaseState;

static SceMpegBaseState g_mpegBase __attribute__((aligned(64))); // 0x1840

/* YCbCr (video range) to RGB matrix, .rodata 0x1804 */
static const SceMpegBaseCscMatrix g_mpegBaseMatrixVideoRange = {
    { { 0x95, 0, 0xCC }, { 0x95, 0x3CE, 0x398 }, { 0x95, 0x102, 0 } }, 16, 1
};

/* Subroutine module_start - Address 0x00000000 */
s32 module_start(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    SceGameInfo *info;
    s32 writebackAll;

    g_mpegBase.lliSema = sceKernelCreateSema("SceMpegBaseLLI", 0, 1, 1, NULL);
    g_mpegBase.frameWidth = 0;
    g_mpegBase.cscMode = 0;
    info = sceKernelGetGameInfo();
    writebackAll = 0;
    if (info != NULL)
        writebackAll = strcmp((char *)info->param_product_string, "ULJS00006") == 0;
    g_mpegBase.writebackAll = writebackAll;
    return SCE_ERROR_OK;
}

/* Subroutine module_stop - Address 0x00000078 */
s32 module_stop(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    sceKernelDeleteSema(g_mpegBase.lliSema);
    return SCE_ERROR_OK;
}

/* Subroutine sceMpegBaseCscAvc - Address 0x000000A0 */
s32 sceMpegBaseCscAvc(void *dst, void *dst2, s32 frameWidth, SceMpegBaseYCrCbBuffer *src)
{
    s32 oldK1;
    s32 ret;
    s32 status;
    u32 size, lumaSize, chromaSize, dstSize;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(src, sizeof *src))
        goto priv;
    size = src->height * src->width * 256;
    lumaSize = size >> 2;
    chromaSize = size >> 3;
    dstSize = frameWidth != 0 ? frameWidth : g_mpegBase.frameWidth;
    dstSize = dstSize * src->width * 4;
    if (!pspK1StaBufOk(src, sizeof *src)
        || !pspK1StaBufOk(src->buffer[0], lumaSize) || !pspK1StaBufOk(src->buffer[2], lumaSize)
        || !pspK1StaBufOk(src->buffer[4], chromaSize) || !pspK1StaBufOk(src->buffer[6], chromaSize)
        || !pspK1StaBufOk(src->buffer[1], lumaSize) || !pspK1StaBufOk(src->buffer[3], lumaSize)
        || !pspK1StaBufOk(src->buffer[5], chromaSize) || !pspK1StaBufOk(src->buffer[7], chromaSize)
        || !pspK1DynBufOk(dst, dstSize) || (dst2 != NULL && !pspK1DynBufOk(dst2, dstSize))) {
priv:
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    if (unlikely(frameWidth != 0)) {
        ret = mpegBaseCscSetup(g_mpegBase.cscMode, frameWidth, &g_mpegBase.cscMatrix);
        if (ret != SCE_ERROR_OK)
            goto end;
    }
    for (;;) {
        ret = sceDmacplus_driver_D126494B(dst, dst2, src);
        if (unlikely(ret != SCE_ERROR_OK) && ret != (s32)SCE_ERROR_BUSY)
            break;
        status = sceDmacplus_driver_BF0DB45E(0, 0);
        if (unlikely(ret != SCE_ERROR_OK))
            continue;
        ret = status;
        break;
    }
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceMpegBaseCscVme - Address 0x000002D0 */
s32 sceMpegBaseCscVme(void *dst, void *dst2, s32 frameWidth, SceMpegBaseYCrCbBufferVme *src)
{
    s32 oldK1;
    s32 ret;
    s32 status;
    u32 lumaSize, chromaSize, dstSize;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(src, sizeof *src))
        goto priv;
    lumaSize = src->height * src->width * 256;
    chromaSize = lumaSize >> 3;
    lumaSize >>= 1;
    dstSize = frameWidth != 0 ? frameWidth : g_mpegBase.frameWidth;
    dstSize = dstSize * src->width * 4;
    if (!pspK1StaBufOk(src->buffer[0], lumaSize) || !pspK1StaBufOk(src->buffer[1], lumaSize)
        || !pspK1StaBufOk(src->buffer[2], chromaSize) || !pspK1StaBufOk(src->buffer[3], chromaSize)
        || !pspK1StaBufOk(src->buffer[4], chromaSize) || !pspK1StaBufOk(src->buffer[5], chromaSize)
        || !pspK1DynBufOk(dst, dstSize) || (dst2 != NULL && !pspK1DynBufOk(dst2, dstSize))) {
priv:
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    if (unlikely(frameWidth != 0)) {
        ret = mpegBaseCscSetup(g_mpegBase.cscMode, frameWidth, &g_mpegBase.cscMatrix);
        if (ret != SCE_ERROR_OK)
            goto end;
    }
    for (;;) {
        ret = sceDmacplus_driver_9C492B9B(dst, dst2, src);
        if (unlikely(ret != SCE_ERROR_OK) && ret != (s32)SCE_ERROR_BUSY)
            break;
        status = sceDmacplus_driver_BF0DB45E(0, 0);
        if (unlikely(ret != SCE_ERROR_OK))
            continue;
        ret = status;
        break;
    }
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceMpegBaseCscAvcRange - Address 0x000004C0 */
s32 sceMpegBaseCscAvcRange(void *dst, void *dst2, SceMpegBaseCscRange *range, s32 frameWidth,
    SceMpegBaseYCrCbBuffer *src)
{
    SceMpegBaseYCrCbBuffer part;
    u32 offsets[4];
    void *partDst;
    void *partDst2;
    u32 odd;
    s32 oldK1;
    s32 ret;
    u32 size, lumaSize, chromaSize, dstSize;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(range, sizeof *range) || !pspK1StaBufOk(src, sizeof *src))
        goto priv;
    size = src->height * src->width * 256;
    lumaSize = size >> 2;
    chromaSize = size >> 3;
    dstSize = frameWidth != 0 ? frameWidth : g_mpegBase.frameWidth;
    dstSize = dstSize * src->width * 4;
    if (!pspK1StaBufOk(src, sizeof *src)
        || !pspK1StaBufOk(src->buffer[0], lumaSize) || !pspK1StaBufOk(src->buffer[2], lumaSize)
        || !pspK1StaBufOk(src->buffer[4], chromaSize) || !pspK1StaBufOk(src->buffer[6], chromaSize)
        || !pspK1StaBufOk(src->buffer[1], lumaSize) || !pspK1StaBufOk(src->buffer[3], lumaSize)
        || !pspK1StaBufOk(src->buffer[5], chromaSize) || !pspK1StaBufOk(src->buffer[7], chromaSize)
        || !pspK1DynBufOk(dst, dstSize) || (dst2 != NULL && !pspK1DynBufOk(dst2, dstSize))) {
priv:
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    if ((u32)src->width < range->x + range->width || (u32)src->height < range->y + range->height) {
        ret = SCE_ERROR_INVALID_VALUE;
        goto end;
    }
    if (unlikely(frameWidth != 0)) {
        ret = mpegBaseCscSetup(g_mpegBase.cscMode, frameWidth, &g_mpegBase.cscMatrix);
        if (ret != SCE_ERROR_OK)
            goto end;
    }
    if (unlikely((u32)src->height == range->height)) {
        if (unlikely((u32)src->width == range->width))
            ret = mpegBaseCscAvc(dst, dst2, src);
        else {
            partDst = dst;
            partDst2 = dst2;
            ret = mpegBaseCscFirstColumn(&partDst, &partDst2, range, src, offsets, &odd);
            if (ret != SCE_ERROR_OK)
                goto end;
            part.unk8 = src->unk8;
            part.unk12 = src->unk12;
            part.height = range->height;
            part.width = range->width - odd;
            mpegBaseCscSetPlanes(&part, src, offsets, 0);
            ret = mpegBaseCscAvc(partDst, partDst2, &part);
        }
    } else
        ret = mpegBaseCscAvcColumns(dst, dst2, range, src);
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceMpegBaseCscChangePixelFormat - Address 0x000007B0 */
s32 sceMpegBaseCscChangePixelFormat(s32 mode)
{
    g_mpegBase.cscMode = mode;
    return mpegBaseCscSetup(mode, g_mpegBase.frameWidth, &g_mpegBase.cscMatrix);
}

/* Subroutine sceMpegBaseCscInitWithCoefficient - Address 0x000007DC */
s32 sceMpegBaseCscInitWithCoefficient(s32 frameWidth, const SceMpegBaseCscMatrix *matrix)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(matrix, sizeof *matrix)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    g_mpegBase.cscMode = 0;
    g_mpegBase.frameWidth = frameWidth;
    g_mpegBase.cscMatrix = *matrix;
    ret = mpegBaseCscSetup(0, frameWidth, matrix);
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceMpegBaseCscInit - Address 0x00000918 */
s32 sceMpegBaseCscInit(s32 frameWidth)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = sceMpegBaseCscInitWithCoefficient(frameWidth, &g_mpegBaseMatrixVideoRange);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine mpegBaseCscSetup - Address 0x0000094C */
static s32 mpegBaseCscSetup(s32 mode, s32 frameWidth, const void *matrix)
{
    s32 ret;

    for (;;) {
        ret = sceDmacplus_driver_B269EAC9(mode, frameWidth, matrix);
        if (ret != (s32)SCE_ERROR_BUSY)
            return ret;
        sceDmacplus_driver_BF0DB45E(0, 0);
    }
}

/* Subroutine mpegBaseCscSetPlanes - Address 0x000009C0 */
static s32 mpegBaseCscSetPlanes(SceMpegBaseYCrCbBuffer *dst, const SceMpegBaseYCrCbBuffer *src, const u32 *offsets,
    u32 mode)
{
    u8 *y, *y2, *c, *c2;

    if (mode & 2) {
        y = src->buffer[1] + offsets[1];
        y2 = src->buffer[3] + offsets[1];
        c = src->buffer[5] + offsets[3];
        c2 = src->buffer[7] + offsets[3];
    } else {
        y = src->buffer[0] + offsets[0];
        y2 = src->buffer[2] + offsets[0];
        c = src->buffer[4] + offsets[2];
        c2 = src->buffer[6] + offsets[2];
    }
    dst->buffer[0] = y;
    dst->buffer[2] = y2;
    dst->buffer[4] = c;
    dst->buffer[6] = c2;
    if (mode & 1) {
        y = src->buffer[0] + offsets[0];
        y2 = src->buffer[2] + offsets[0];
        c = src->buffer[4] + offsets[2];
        c2 = src->buffer[6] + offsets[2];
    } else {
        y = src->buffer[1] + offsets[1];
        y2 = src->buffer[3] + offsets[1];
        c = src->buffer[5] + offsets[3];
        c2 = src->buffer[7] + offsets[3];
    }
    dst->buffer[7] = c2;
    dst->buffer[1] = y;
    dst->buffer[3] = y2;
    dst->buffer[5] = c;
    return SCE_ERROR_OK;
}

/* Subroutine mpegBaseCscAvc - Address 0x00000AD0 */
static s32 mpegBaseCscAvc(void *dst, void *dst2, const SceMpegBaseYCrCbBuffer *src)
{
    s32 status;
    s32 ret;

    for (;;) {
        ret = sceDmacplus_driver_D126494B(dst, dst2, src);
        if (unlikely(ret != SCE_ERROR_OK) && ret != (s32)SCE_ERROR_BUSY)
            return ret;
        status = sceDmacplus_driver_BF0DB45E(0, 0);
        if (unlikely(ret != SCE_ERROR_OK))
            continue;
        return status;
    }
}

/* Subroutine mpegBaseCscFirstColumn - Address 0x00000B5C */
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

/* Subroutine mpegBaseCscAvcColumns - Address 0x00000CD4 */
static s32 mpegBaseCscAvcColumns(void *dst, void *dst2, const SceMpegBaseCscRange *range,
    const SceMpegBaseYCrCbBuffer *src)
{
    s32 ret;
    u32 i;
    u32 count;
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
    part.width = 2;
    for (i = 0; i < count >> 1; i++) {
        mpegBaseCscSetPlanes(&part, src, offsets, 0);
        ret = mpegBaseCscAvc(dst, dst2, &part);
        if (ret != SCE_ERROR_OK)
            return ret;
        dst = (u8 *)dst + 2 * MPEGBASE_CSC_COLUMN_SIZE;
        if (dst2 != NULL)
            dst2 = (u8 *)dst2 + 2 * MPEGBASE_CSC_COLUMN_SIZE;
        offsets[0] += src->height * 128;
        offsets[2] += (u32)(src->height * 128) >> 1;
        offsets[1] += src->height * 128;
        offsets[3] += (u32)(src->height * 128) >> 1;
    }
    if (count & 1) {
        part.width = 1;
        mpegBaseCscSetPlanes(&part, src, offsets, 0);
        ret = mpegBaseCscAvc(dst, dst2, &part);
    }
    return ret;
}

/* Subroutine sceMpegBasePESpacketCopy - Address 0x00000E64 */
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
            if (g_mpegBase.writebackAll == 0)
                sceKernelDcacheWritebackRange(g_mpegBase.lli, (u32)(lli + 1) - (u32)g_mpegBase.lli);
            else
                sceKernelDcacheWritebackAll();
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

/* Subroutine sceMpegBaseYCrCbCopy - Address 0x00001014 */
s32 sceMpegBaseYCrCbCopy(SceMpegBaseYCrCbBuffer *dst, SceMpegBaseYCrCbBuffer *src, u32 flags)
{
    s32 oldK1;
    s32 ret;
    u32 height;
    u32 size, size2;
    u32 chromaSize, chromaSize2;
    SceMpegBaseLLI *lli;
    SceMpegBaseState *state;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(src, sizeof *src) || !pspK1StaBufOk(dst, sizeof *dst)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    height = (u32)(src->height << 4) >> 1;
    size = (((u32)src->width + 16) >> 5) * height;
    size2 = ((u32)src->width >> 5) * height;
    chromaSize = size >> 1;
    chromaSize2 = size2 >> 1;
    if (size > MPEGBASE_COPY_MAX_SIZE) {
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

/* Subroutine sceMpegBaseYCrCbCopyVme - Address 0x00001210 */
s32 sceMpegBaseYCrCbCopyVme(SceMpegBaseYCrCbBufferVme *dst, SceMpegBaseYCrCbBufferVme *src, u32 flags)
{
    s32 oldK1;
    s32 ret;
    u32 extra;
    u32 area;
    u32 size, size2;
    SceMpegBaseLLI *lli;
    SceMpegBaseState *state;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(src, sizeof *src) || !pspK1StaBufOk(dst, sizeof *dst)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    extra = 3;
    if ((src->width & 0x7F) != 0x50)
        extra = 2;
    area = (((u32)src->width >> 4) + extra) * src->height;
    area <<= 4;
    size = area >> 1;
    size2 = area >> 3;
    if (size > MPEGBASE_COPY_MAX_SIZE) {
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

/* Subroutine mpegBaseAddLLI - Address 0x000013DC */
static SceMpegBaseLLI *mpegBaseAddLLI(SceMpegBaseLLI *lli, void *dst, void *src, s32 size)
{
    s32 n;
    u32 user;

    while (size != 0) {
        n = pspMin(size, MPEGBASE_LLI_MAX_SIZE);
        user = pspK1IsUserMode() << 30;
        size -= n;
        lli->ctrl = (n >> 4) | MPEGBASE_LLI_CTRL_COPY;
        lli->dst = user | ((u32)dst & 0x1FFFFFFF);
        lli->src = user | ((u32)src & 0x1FFFFFFF);
        lli->next = (u32)(lli + 1) & 0x1FFFFFFF;
        dst = (u8 *)dst + n;
        src = (u8 *)src + n;
        lli++;
    }
    return lli;
}

/* Subroutine mpegBaseRunLLI - Address 0x0000145C */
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
