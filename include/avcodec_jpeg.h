/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef AVCODEC_JPEG_H
#define AVCODEC_JPEG_H

#include <common_header.h>

/*
 * sceJpeg (avcodec.prx): (Motion) JPEG decoding on the Media Engine. The decoded YCbCr picture is converted to a
 * 32-bit RGBA frame buffer by the DMACplus CSC (see avcodec_mpegbase.h).
 */

/* Errors of the JPEG facility (names chosen by uOFW). */
#define SCE_JPEG_ERROR_INVALID_COLORSPACE   0x80650013 /* sceJpegCsc(): unsupported sampling */
#define SCE_JPEG_ERROR_INVALID_SIZE         0x80650020
#define SCE_JPEG_ERROR_INVALID_STATE        0x80650039
#define SCE_JPEG_ERROR_OUT_OF_MEMORY        0x80650041
#define SCE_JPEG_ERROR_INIT_FAILED          0x80650042
#define SCE_JPEG_ERROR_FINISH_FAILED        0x80650043
#define SCE_JPEG_ERROR_INVALID_COLOR_OPTION 0x80650050
#define SCE_JPEG_ERROR_INVALID_ADDR         0x80650051 /* buffer not in main RAM */
#define SCE_JPEG_ERROR_ME_BUSY              0x80650052

s32 sceJpegInitMJpeg(void);
s32 sceJpegFinishMJpeg(void);
s32 sceJpegCreateMJpeg(s32 width, s32 height);
s32 sceJpegDeleteMJpeg(void);
s32 sceJpegDecodeMJpeg(u8 *jpeg, SceSize size, void *rgba, u32 dhtMode);
s32 sceJpegDecodeMJpegSuccessively(u8 *jpeg, SceSize size, void *rgba, u32 dhtMode);
s32 sceJpegDecodeMJpegYCbCr(u8 *jpeg, SceSize size, u8 *yCbCr, SceSize yCbCrSize, u32 dhtMode);
s32 sceJpegDecodeMJpegYCbCrSuccessively(u8 *jpeg, SceSize size, u8 *yCbCr, SceSize yCbCrSize, u32 dhtMode);
s32 sceJpegGetOutputInfo(u8 *jpeg, SceSize size, s32 *colorInfo, u32 dhtMode);
s32 sceJpegMJpegCsc(void *rgba, u8 *yCbCr, s32 widthHeight, s32 bufferWidth);
s32 sceJpegMJpegCscWithColorOption(void *rgba, u8 *yCbCr, s32 widthHeight, s32 bufferWidth, u32 colorOption);
s32 sceJpegCsc(void *rgba, u8 *yCbCr, s32 widthHeight, s32 bufferWidth, u32 colorInfo);

#endif /* AVCODEC_JPEG_H */
