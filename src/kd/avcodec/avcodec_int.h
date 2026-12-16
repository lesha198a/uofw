/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef AVCODEC_INT_H
#define AVCODEC_INT_H

#include <common_header.h>

#include <avcodec_mpegbase.h>

/*
 * Event flag of sceMpegbase (mpegbase.c), telling the color space conversion that a decoder whose output it
 * converts is running.
 */
extern SceUID g_mpegBaseEvf;

/* Held from mpegBaseCscSetup() to the end of a conversion. */
extern SceUID g_mpegBaseCscMutex;

/* The YCbCr to RGB matrices of sceJpeg (full range) and sceMpegBaseCscInit() (video range). */
extern const SceMpegBaseCscMatrix g_mpegBaseMatrixFullRange;
extern const SceMpegBaseCscMatrix g_mpegBaseMatrixVideoRange;

#define AVCODEC_EVF_AVC     0x1 /* set by sceVideocodecInit(), cleared by sceVideocodecDelete() */
#define AVCODEC_EVF_MJPEG   0x2 /* set by sceJpegInitMJpeg(), cleared by sceJpegFinishMJpeg() */

/* mpegbase.c */
s32 mpegBaseInit(void);
s32 mpegBaseEnd(void);
s32 mpegBaseCscSetup(s16 mode, s32 frameWidth, const void *matrix);
s32 mpegBaseCscVme(void *dst, void *dst2, void *src);

/* videocodec.c */
s32 videocodecStart(void);

/* jpeg.c */
s32 jpegInit(void);
s32 jpegEnd(void);

#endif /* AVCODEC_INT_H */
