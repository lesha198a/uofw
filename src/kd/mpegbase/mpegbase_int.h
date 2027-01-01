/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef MPEGBASE_INT_H
#define MPEGBASE_INT_H

#include <common_header.h>

#include <avcodec_mpegbase.h>

/* The original expects these conditions to be false: the code for them is at the end of the functions. */
#define unlikely(x)                 __builtin_expect((x) != 0, 0)

/* sceDmacplus_driver (lowio) */
s32 sceDmacplus_driver_282CA0D7(void *lli); /* starts a linked-list transfer (PES packets) */
s32 sceDmacplus_driver_47D400CB(s32 unk1, s32 unk2); /* waits for it */
s32 sceDmacplus_driver_6945F1D3(void *lli); /* starts a linked-list transfer (YCbCr frames) */
s32 sceDmacplus_driver_5FCF43BD(s32 unk1, s32 unk2); /* waits for it */
s32 sceDmacplus_driver_B269EAC9(s32 mode, s32 frameWidth, const void *matrix); /* sets the CSC up */
s32 sceDmacplus_driver_D126494B(void *dst, void *dst2, const SceMpegBaseYCrCbBuffer *src); /* AVC frame CSC */
s32 sceDmacplus_driver_9C492B9B(void *dst, void *dst2, const void *src); /* VME frame CSC */
s32 sceDmacplus_driver_BF0DB45E(s32 unk1, s32 unk2); /* waits for the CSC */

/* One entry of a DMACplus transfer list. Addresses are physical, with bit 30 set for a user mode caller. */
typedef struct {
    u32 src; // 0
    u32 dst; // 4
    u32 next; // 8
    u32 ctrl; // 12: bits 0-11: number of 16-byte units, bit 31: interrupt at the end of the list
} SceMpegBaseLLI;

#define MPEGBASE_LLI_COUNT          100
#define MPEGBASE_LLI_MAX_SIZE       0xFFF0 /* bytes per entry of a frame copy */
#define MPEGBASE_LLI_CTRL_COPY      0x01909000
#define MPEGBASE_LLI_CTRL_PES       0x0A909000
#define MPEGBASE_LLI_CTRL_LAST      0x80000000

/* Most bytes one call of sceMpegBaseYCrCbCopy*() may copy to a luma plane. */
#define MPEGBASE_COPY_MAX_SIZE      0xBFF40

/* Bytes of one 16-pixel column of a frame buffer line. */
#define MPEGBASE_CSC_COLUMN_SIZE    0x40

#endif /* MPEGBASE_INT_H */
