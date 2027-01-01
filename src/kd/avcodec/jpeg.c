/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceJpeg (avcodec.prx): (Motion) JPEG decoding by the Media Engine (sceMeCore_driver commands 0x140-0x152), and
 * the conversion of the decoded YCbCr picture to RGBA with the DMACplus CSC of sceMpegbase.
 *
 * sceJpegInitMJpeg() opens the ME decoder (as video codec type 3), sceJpegCreateMJpeg() sets the largest picture
 * sceJpegDecodeMJpeg*() accept. Those decode into the ME's memory at physical address 0x40 (1 MiB).
 */

#include <common_imp.h>

#include <avcodec_jpeg.h>
#include <avcodec_mpegbase.h>
#include <avcodec_videocodec.h>
#include <sysmem_kernel.h>
#include <sysmem_utils_kernel.h>
#include <threadman_kernel.h>

#include "avcodec_int.h"

/* sceMeCore_driver / sceMeVideo_driver / sceMeMemory_driver (me_wrapper) */
s32 sceMeCore_driver_FA398D71(s32 cmd, ...);
s32 sceMeCore_driver_635397BB(s32 cmd, ...);
s32 sceMeCore_driver_905A7500(void);
s32 sceMeVideo_driver_E8CD3C75(u32 type, SceVideocodecCodec *info);
s32 sceMeVideo_driver_8DD56014(u32 type, SceVideocodecCodec *info);
void *sceMeMalloc(s32 size);
void sceMeFree(void *ptr);

/* Commands of the ME JPEG decoder */
#define JPEG_ME_INIT_DECODER        0x140 /* (work, jpeg, size, 1, dhtMode): parses the headers */
#define JPEG_ME_GET_WORK_SIZE       0x141
#define JPEG_ME_DECODE_NEXT         0x142 /* (work): > 0 while there is more to decode */
#define JPEG_ME_START_DECODE        0x143 /* (work, yCbCr, 0, 0, 0, 0) */
#define JPEG_ME_DECODE              0x144 /* (jpeg, size, yCbCr, yCbCrSize, dhtMode): whole picture */
#define JPEG_ME_GET_SAMPLING        0x146 /* (work) */
#define JPEG_ME_END_DECODE          0x147 /* (work) */
#define JPEG_ME_CSC                 0x150
#define JPEG_ME_CSC_PART            0x151
#define JPEG_ME_CSC_INIT            0x152

/* ME memory the MJPEG functions decode into. */
#define JPEG_ME_BUFFER              ((u8 *)0x40)
#define JPEG_ME_BUFFER_SIZE         0x100000

/* Main memory (0x08000000, 0x48000000, 0x88000000 and their uncached mirrors): segments 1, 9, 17 and 21. */
#define JPEG_IS_MAIN_RAM(addr)      ((0x220202 >> ((u32)(addr) >> 27)) & 1)

#define JPEG_MAX_WIDTH              1024
#define JPEG_CSC_MAX_WIDTH          720
#define JPEG_CSC_MAX_HEIGHT         480

#define JPEG_MAGIC                  0x05100601

/* g_jpeg.state */
#define JPEG_STATE_NONE             0
#define JPEG_STATE_INIT             1 /* sceJpegInitMJpeg() */
#define JPEG_STATE_CREATED          2 /* sceJpegCreateMJpeg() */

typedef struct {
    SceUID sema; // 0
    s32 width; // 4
    s32 height; // 8
    s32 state; // 12
} SceJpegState;

static SceJpegState g_jpeg; // 0x4A80
static SceVideocodecCodec g_jpegCodec; // 0x4A90

/* The DHT mode argument of the decode functions, as the ME takes it. */
static inline s32 jpegDhtMode(u32 dhtMode)
{
    s32 mode;

    mode = 1;
    if (dhtMode != 0) {
        mode = 2;
        if (dhtMode == 2)
            mode = 3;
        if (dhtMode == 3)
            mode = 0;
    }
    return mode;
}

/* Subroutine sceJpegInitMJpeg - Address 0x000025B8 */
s32 sceJpegInitMJpeg(void)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = sceKernelWaitSema(g_jpeg.sema, 1, NULL);
    if (ret >= 0) {
        g_jpegCodec.magic = JPEG_MAGIC;
        ret = sceMeVideo_driver_E8CD3C75(3, &g_jpegCodec);
        if (ret < 0) {
            if (ret >= -9)
                ret = SCE_JPEG_ERROR_INIT_FAILED;
        } else {
            g_jpeg.state = JPEG_STATE_INIT;
            sceKernelSetEventFlag(g_mpegBase.evf, AVCODEC_EVF_MJPEG);
        }
        sceKernelSignalSema(g_jpeg.sema, 1);
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceJpegCreateMJpeg - Address 0x00002684 */
s32 sceJpegCreateMJpeg(s32 width, s32 height)
{
    s32 oldK1;
    s32 ret;

    if (width > JPEG_MAX_WIDTH)
        return SCE_JPEG_ERROR_INVALID_SIZE;
    oldK1 = pspShiftK1();
    ret = sceKernelWaitSema(g_jpeg.sema, 1, NULL);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    if (g_jpeg.state != JPEG_STATE_INIT) {
        sceKernelSignalSema(g_jpeg.sema, 1);
        pspSetK1(oldK1);
        return SCE_JPEG_ERROR_INVALID_STATE;
    }
    g_jpeg.state = JPEG_STATE_CREATED;
    g_jpeg.height = height;
    g_jpeg.width = width;
    sceKernelSignalSema(g_jpeg.sema, 1);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceJpegDeleteMJpeg - Address 0x00002764 */
s32 sceJpegDeleteMJpeg(void)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = sceKernelWaitSema(g_jpeg.sema, 1, NULL);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    if (g_jpeg.state != JPEG_STATE_CREATED) {
        sceKernelSignalSema(g_jpeg.sema, 1);
        pspSetK1(oldK1);
        return SCE_JPEG_ERROR_INVALID_STATE;
    }
    g_jpeg.state = JPEG_STATE_INIT;
    sceKernelSignalSema(g_jpeg.sema, 1);
    pspSetK1(oldK1);
    return SCE_ERROR_OK;
}

/* Subroutine sceJpegFinishMJpeg - Address 0x00002800 */
s32 sceJpegFinishMJpeg(void)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = sceKernelWaitSema(g_jpeg.sema, 1, NULL);
    if (ret >= 0) {
        if (g_jpeg.state != JPEG_STATE_INIT) {
            sceKernelSignalSema(g_jpeg.sema, 1);
            pspSetK1(oldK1);
            return SCE_JPEG_ERROR_INVALID_STATE;
        }
        sceKernelPollEventFlag(g_mpegBase.evf, AVCODEC_EVF_MJPEG, SCE_KERNEL_EW_OR | SCE_KERNEL_EW_CLEAR_PAT, NULL);
        g_jpegCodec.magic = JPEG_MAGIC;
        ret = sceMeVideo_driver_8DD56014(3, &g_jpegCodec);
        if (ret < 0) {
            if (ret >= -9)
                ret = SCE_JPEG_ERROR_FINISH_FAILED;
        } else
            g_jpeg.state = JPEG_STATE_NONE;
        sceKernelSignalSema(g_jpeg.sema, 1);
    }
    pspSetK1(oldK1);
    return ret;
}

/*
 * Converts a decoded picture (widthHeight: width << 16 | height, in pixels) to RGBA. colorOption bits 0-3 select
 * the CSC mode (0-3), bits 4+ the matrix: 0 for full range, 1 for video range.
 * Subroutine sceJpegMJpegCscWithColorOption - Address 0x000028FC
 */
s32 sceJpegMJpegCscWithColorOption(void *rgba, u8 *yCbCr, s32 widthHeight, s32 bufferWidth, u32 colorOption)
{
    s32 oldK1;
    s32 ret;
    s32 width, height;
    s32 mode;
    s32 size;
    SceMpegBaseYCrCbBufferVme src;

    width = (u32)(widthHeight & 0x0FFFFFFF) >> 16;
    height = widthHeight & 0xFFF;
    if (bufferWidth > JPEG_MAX_WIDTH || width > JPEG_CSC_MAX_WIDTH || height > JPEG_CSC_MAX_HEIGHT)
        return SCE_JPEG_ERROR_INVALID_SIZE;
    switch (colorOption & 0xF) {
    case 0:
        mode = 1;
        break;
    case 1:
        mode = 2;
        break;
    case 2:
        mode = 3;
        break;
    case 3:
        mode = 0;
        break;
    default:
        return SCE_JPEG_ERROR_INVALID_COLOR_OPTION;
    }
    if ((s32)sceKernelGetCompiledSdkVersion() < 0x06030011)
        mode <<= 1;
    if ((u32)((s32)colorOption >> 4) >= 2)
        return SCE_JPEG_ERROR_INVALID_COLOR_OPTION;
    if ((width & 0x70) == 0x70)
        width += 16;
    size = (width * height) / 2;
    oldK1 = pspShiftK1();
    if (!pspK1PtrOk(yCbCr) || !pspK1PtrOk(rgba)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    src.height = height >> 4;
    if (mode == 0)
        height <<= 1;
    src.buffer[0] = yCbCr;
    src.buffer[1] = yCbCr + size;
    src.buffer[2] = src.buffer[1] + size;
    src.buffer[4] = src.buffer[2] + size / 4;
    src.buffer[3] = src.buffer[4] + size / 4;
    src.width = width >> 4;
    src.buffer[5] = src.buffer[3] + size / 4;
    src.unk12 = 1;
    src.unk8 = 0;
    sceKernelDcacheInvalidateRange(rgba, bufferWidth * height * 2);
    mpegBaseCscSetup(mode, bufferWidth,
        ((s32)colorOption >> 4) == 0 ? &g_mpegBaseMatrixFullRange : &g_mpegBaseMatrixVideoRange);
    ret = mpegBaseCscVme(rgba, (u8 *)rgba + bufferWidth * height, &src);
    sceKernelUnlockMutex(g_mpegBase.cscMutex, 1);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceJpegDecodeMJpeg - Address 0x00002B30 */
s32 sceJpegDecodeMJpeg(u8 *jpeg, SceSize size, void *rgba, u32 dhtMode)
{
    s32 oldK1;
    s32 ret;
    s32 res;
    s32 mode;

    if ((sceMeCore_driver_905A7500() & ~8) != 0)
        return SCE_JPEG_ERROR_ME_BUSY;
    mode = jpegDhtMode(dhtMode);
    oldK1 = pspShiftK1();
    if (!pspK1DynBufOk(jpeg, size)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    sceKernelDcacheWritebackRange(jpeg, size);
    if (JPEG_IS_MAIN_RAM(jpeg))
        sceKernelDcacheInvalidateRange(JPEG_ME_BUFFER, JPEG_ME_BUFFER_SIZE);
    res = sceMeCore_driver_FA398D71(JPEG_ME_DECODE, jpeg, size, JPEG_ME_BUFFER, JPEG_ME_BUFFER_SIZE, mode);
    ret = res;
    if (res >= 0) {
        if ((s32)(res & 0xFFFF) > g_jpeg.height || (s32)((u32)res >> 16) > g_jpeg.width)
            ret = SCE_JPEG_ERROR_INVALID_SIZE;
        else {
            ret = sceJpegMJpegCscWithColorOption(rgba, JPEG_ME_BUFFER, res, g_jpeg.width, 3);
            if (ret >= 0)
                ret = res;
        }
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceJpegDecodeMJpegYCbCr - Address 0x00002CA4 */
s32 sceJpegDecodeMJpegYCbCr(u8 *jpeg, SceSize size, u8 *yCbCr, SceSize yCbCrSize, u32 dhtMode)
{
    s32 oldK1;
    s32 ret;
    s32 mode;

    mode = jpegDhtMode(dhtMode);
    if (!JPEG_IS_MAIN_RAM(jpeg))
        return SCE_JPEG_ERROR_INVALID_ADDR;
    oldK1 = pspShiftK1();
    if (!pspK1DynBufOk(jpeg, size) || !pspK1DynBufOk(yCbCr, yCbCrSize)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    sceKernelDcacheWritebackRange(jpeg, size);
    sceKernelDcacheInvalidateRange(yCbCr, yCbCrSize);
    ret = sceMeCore_driver_FA398D71(JPEG_ME_DECODE, jpeg, size, yCbCr, yCbCrSize, mode);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceJpegDecodeMJpegYCbCrSuccessively - Address 0x00002DBC */
s32 sceJpegDecodeMJpegYCbCrSuccessively(u8 *jpeg, SceSize size, u8 *yCbCr, SceSize yCbCrSize, u32 dhtMode)
{
    s32 oldK1;
    s32 ret;
    void *mem;
    void *work;

    oldK1 = pspShiftK1();
    ret = sceMeCore_driver_FA398D71(JPEG_ME_GET_WORK_SIZE);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    if (!pspK1DynBufOk(jpeg, size) || !pspK1DynBufOk(yCbCr, yCbCrSize)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    mem = sceMeMalloc(ret);
    if (mem == NULL) {
        pspSetK1(oldK1);
        return SCE_JPEG_ERROR_OUT_OF_MEMORY;
    }
    work = (void *)(((u32)mem + 127) & ~127);
    ret = sceMeCore_driver_FA398D71(JPEG_ME_INIT_DECODER, work, jpeg, size, 1, jpegDhtMode(dhtMode));
    if (ret >= 0) {
        if ((u32)ret > yCbCrSize)
            ret = SCE_JPEG_ERROR_OUT_OF_MEMORY;
        else {
            ret = sceMeCore_driver_FA398D71(JPEG_ME_START_DECODE, work, yCbCr, 0, 0, 0, 0);
            if (ret >= 0) {
                do
                    ret = sceMeCore_driver_635397BB(JPEG_ME_DECODE_NEXT, work);
                while (ret > 0);
                if (ret == 0)
                    ret = sceMeCore_driver_FA398D71(JPEG_ME_END_DECODE, work);
            }
        }
    }
    sceMeFree(mem);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceJpegDecodeMJpegSuccessively - Address 0x00002F5C */
s32 sceJpegDecodeMJpegSuccessively(u8 *jpeg, SceSize size, void *rgba, u32 dhtMode)
{
    s32 ret;
    s32 res;

    if ((sceMeCore_driver_905A7500() & ~8) != 0)
        return SCE_JPEG_ERROR_ME_BUSY;
    res = sceJpegDecodeMJpegYCbCrSuccessively(jpeg, size, JPEG_ME_BUFFER, JPEG_ME_BUFFER_SIZE, dhtMode);
    ret = res;
    if (res >= 0) {
        ret = SCE_JPEG_ERROR_INVALID_SIZE;
        if ((s32)(res & 0xFFFF) <= g_jpeg.height && (s32)((u32)res >> 16) <= g_jpeg.width) {
            ret = sceJpegMJpegCscWithColorOption(rgba, JPEG_ME_BUFFER, res, g_jpeg.width, 3);
            if (ret >= 0)
                ret = res;
        }
    }
    return ret;
}

/*
 * Parses the headers of a JPEG picture. *colorInfo receives (component count << 16) | (vertical chroma subsampling
 * << 8) | horizontal chroma subsampling, or 0 for a picture sceJpegCsc() does not handle.
 * Subroutine sceJpegGetOutputInfo - Address 0x00003038
 */
s32 sceJpegGetOutputInfo(u8 *jpeg, SceSize size, s32 *colorInfo, u32 dhtMode)
{
    s32 oldK1;
    s32 ret;
    u32 sampling;
    void *work;

    oldK1 = pspShiftK1();
    if (!pspK1DynBufOk(jpeg, size) || (colorInfo != NULL && !pspK1PtrOk(colorInfo))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = sceMeCore_driver_FA398D71(JPEG_ME_GET_WORK_SIZE);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    work = sceMeMalloc(ret);
    if (work == NULL) {
        pspSetK1(oldK1);
        return SCE_ERROR_OUT_OF_MEMORY;
    }
    sceKernelDcacheWritebackRange(jpeg, size);
    ret = sceMeCore_driver_FA398D71(JPEG_ME_INIT_DECODER, work, jpeg, size, 1, dhtMode == 0 ? 0 : 2);
    if (ret >= 0 && colorInfo != NULL) {
        sampling = sceMeCore_driver_FA398D71(JPEG_ME_GET_SAMPLING, work);
        *colorInfo = ((sampling & 0xFF) >> 4) << 16 | (1 << (((sampling & 0xF) >> 2) - 1)) << 8
            | 1 << ((sampling & 3) - 1);
        if ((sampling & 3) == 0 || (sampling & 0xC) == 0 || (sampling & 0xF0) == 0)
            *colorInfo = 0;
    }
    sceMeFree(work);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceJpegMJpegCsc - Address 0x000031A8 */
s32 sceJpegMJpegCsc(void *rgba, u8 *yCbCr, s32 widthHeight, s32 bufferWidth)
{
    return sceJpegMJpegCscWithColorOption(rgba, yCbCr, widthHeight, bufferWidth, 3);
}

/* Subroutine sub_000031C4 - Address 0x000031C4 */
s32 jpegInit(void)
{
    g_jpeg.state = JPEG_STATE_NONE;
    g_jpeg.sema = sceKernelCreateSema("SceJpeg", 1, 1, 1, NULL);
    if (g_jpeg.sema < 0)
        return 1;
    return 0;
}

/* Subroutine sub_00003214 - Address 0x00003214 */
s32 jpegEnd(void)
{
    sceKernelDeleteSema(g_jpeg.sema);
    return SCE_ERROR_OK;
}

/*
 * Converts a picture decoded by sceJpegDecodeMJpegYCbCr*() to RGBA on the ME. colorInfo is the one of
 * sceJpegGetOutputInfo(), plus bit 20 (?) and bit 21: convert in parts.
 * Subroutine sceJpegCsc - Address 0x000040A4
 */
s32 sceJpegCsc(void *rgba, u8 *yCbCr, s32 widthHeight, s32 bufferWidth, u32 colorInfo)
{
    s32 oldK1;
    s32 ret;
    u32 mode;
    void *work;
    s8 parts;
    s32 i;

    if (!JPEG_IS_MAIN_RAM(yCbCr) || !JPEG_IS_MAIN_RAM(rgba))
        return SCE_JPEG_ERROR_INVALID_ADDR;
    mode = colorInfo & 0xFFFFF;
    if (mode != 0x20101 && mode != 0x20201 && mode != 0x20202)
        return SCE_JPEG_ERROR_INVALID_COLORSPACE;
    mode = ((colorInfo & 0x1FFFFF) >> 20) << 7 | (colorInfo & 3) | (s32)(colorInfo & 0x300) >> 6;
    oldK1 = pspShiftK1();
    if (!pspK1PtrOk(rgba) || !pspK1PtrOk(yCbCr)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if ((colorInfo & 0x200000) == 0)
        ret = sceMeCore_driver_FA398D71(JPEG_ME_CSC, rgba, yCbCr, widthHeight, bufferWidth, mode);
    else {
        work = sceMeMalloc(0x2C);
        ret = SCE_JPEG_ERROR_OUT_OF_MEMORY;
        if (work != NULL) {
            ret = sceMeCore_driver_635397BB(JPEG_ME_CSC_INIT, work, rgba, yCbCr, (u32)widthHeight >> 16,
                widthHeight & 0xFFFF, mode, 0, bufferWidth);
            if (ret >= 0) {
                parts = ret;
                i = 0;
                do {
                    ret = sceMeCore_driver_FA398D71(JPEG_ME_CSC_PART, work, i, parts);
                    i += 16;
                } while (ret > 0);
            }
            sceMeFree(work);
        }
    }
    pspSetK1(oldK1);
    return ret;
}
