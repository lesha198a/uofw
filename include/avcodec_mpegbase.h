/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef AVCODEC_MPEGBASE_H
#define AVCODEC_MPEGBASE_H

#include <common_header.h>

/*
 * sceMpegbase (avcodec.prx): copies of decoded frames and PES packets through the DMACplus linked-list DMA, and the
 * DMACplus color space conversion (CSC) of decoded YCbCr frames to RGB frame buffers.
 */

/*
 * A frame decoded by the AVC decoder, as the CSC reads it. width and height are in macroblocks (16 pixels): the
 * luma buffers are checked for width * height * 64 bytes, the chroma buffers for width * height * 32. The odd
 * entries of buffer[] hold the second half of each plane (sceMpegBaseCscAvcRange() starts odd macroblock columns
 * there).
 */
typedef struct {
    s32 height; // 0
    s32 width; // 4
    s32 unk8;
    s32 unk12;
    u8 *buffer[8]; // 16: Y, Y (2nd half), ?, ? (2nd half), Cr?, Cr? (2nd half), Cb?, Cb? (2nd half)
} SceMpegBaseYCrCbBuffer;

/* A frame decoded into VME memory (the MJPEG decoder's output), the source of sceMpegBaseCscVme(). */
typedef struct {
    s32 height; // 0, in macroblocks
    s32 width; // 4, in macroblocks
    s32 unk8;
    s32 unk12;
    u8 *buffer[6]; // 16: two luma halves of width * height * 128 bytes, four chroma blocks of width * height * 32
} SceMpegBaseYCrCbBufferVme;

/* Part of a frame to convert, in macroblocks. */
typedef struct {
    u32 x;
    u32 y;
    u32 width;
    u32 height;
} SceMpegBaseCscRange;

/*
 * YCbCr to RGB matrix of the DMACplus CSC. The coefficients are 10-bit two's complement fixed point numbers with 7
 * fractional bits (0x80 is 1.0).
 */
typedef struct {
    s16 coef[3][3]; // [R, G, B][Y, Cb, Cr]
    s16 offsetY; // subtracted from Y: 0 (full range) or 16 (video range)
    s16 unk20; // always 1
} SceMpegBaseCscMatrix;

/* A packet copied by sceMpegBasePESpacketCopy(): the list ends with next == NULL or size == 0. */
typedef struct SceMpegBasePESpacket {
    void *src;
    void *dst;
    struct SceMpegBasePESpacket *next;
    u32 size; // only the low 12 bits are used
} SceMpegBasePESpacket;

s32 sceMpegBaseYCrCbCopy(SceMpegBaseYCrCbBuffer *dst, SceMpegBaseYCrCbBuffer *src, u32 flags);
s32 sceMpegBaseYCrCbCopyVme(SceMpegBaseYCrCbBufferVme *dst, SceMpegBaseYCrCbBufferVme *src, u32 flags);
s32 sceMpegBasePESpacketCopy(SceMpegBasePESpacket *packet);
s32 sceMpegBaseCscAvc(void *dst, void *dst2, s32 frameWidth, SceMpegBaseYCrCbBuffer *src);
s32 sceMpegBaseCscVme(void *dst, void *dst2, s32 frameWidth, SceMpegBaseYCrCbBufferVme *src);
s32 sceMpegBaseCscAvcRange(void *dst, void *dst2, SceMpegBaseCscRange *range, s32 frameWidth,
    SceMpegBaseYCrCbBuffer *src);
s32 sceMpegBaseCscInit(s32 frameWidth);
s32 sceMpegBaseCscChangePixelFormat(s32 mode);
s32 sceMpegBaseCscInitWithCoefficient(s32 frameWidth, const SceMpegBaseCscMatrix *matrix);

#endif /* AVCODEC_MPEGBASE_H */
