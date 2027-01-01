/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef AVCODEC_INT_H
#define AVCODEC_INT_H

#include <common_header.h>

#include <avcodec_mpegbase.h>

/* One entry of a DMACplus transfer list. Addresses are physical, with bit 30 set for a user mode caller. */
typedef struct {
    u32 src;
    u32 dst;
    u32 next;
    u32 ctrl; // bits 0-11: number of 16-byte units, bit 31: interrupt at the end of the list
} SceMpegBaseLLI;

#define MPEGBASE_LLI_COUNT          100

/* The state of mpegbase.c. */
typedef struct {
    SceMpegBaseLLI lli[MPEGBASE_LLI_COUNT + 1]; // 0, the last one is never used
    SceMpegBaseCscMatrix cscMatrix; // 0x650
    s16 cscMode; // 0x666
    s32 frameWidth; // 0x668
    SceUID cscMutex; // 0x66C: held while the CSC is used
    SceUID lliSema; // 0x670
    SceUID evf; // 0x674: a decoder is running
} SceMpegBaseState;

extern SceMpegBaseState g_mpegBase;

/* Held from mpegBaseCscSetup() to the end of a conversion. */
/* The YCbCr to RGB matrices of sceJpeg (full range) and sceMpegBaseCscInit() (video range). */
extern const SceMpegBaseCscMatrix g_mpegBaseMatrixFullRange;
extern const SceMpegBaseCscMatrix g_mpegBaseMatrixVideoRange;

/* The original expects these conditions to be false: the code for them is at the end of the functions. */
#define unlikely(x)         __builtin_expect((x) != 0, 0)

#define AVCODEC_EVF_AVC     0x1 /* set by sceVideocodecInit(), cleared by sceVideocodecDelete() */
#define AVCODEC_EVF_MJPEG   0x2 /* set by sceJpegInitMJpeg(), cleared by sceJpegFinishMJpeg() */

/* mpegbase.c */
s32 mpegBaseInit(void);
s32 mpegBaseEnd(void);
s32 mpegBaseCscSetup(s32 mode, s32 frameWidth, const void *matrix);
s32 mpegBaseCscVme(void *dst, void *dst2, void *src);

/* videocodec.c */
s32 videocodecStart(void);

/* jpeg.c */
s32 jpegInit(void);
s32 jpegEnd(void);

#endif /* AVCODEC_INT_H */
