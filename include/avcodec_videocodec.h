/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef AVCODEC_VIDEOCODEC_H
#define AVCODEC_VIDEOCODEC_H

#include "common_header.h"

/*
 * Video codec context shared with the Media Engine (sceVideocodec_Driver, videocodec_260.prx). The second argument
 * of every export is the codec type, 0..2 (0 is the only one with decoded-frame output buffers; the types are not
 * identified yet). Only the fields the kernel module touches are described.
 */
typedef struct {
    s32 magic; // 0, set to 0x05100601 by sceVideocodecOpen()
    s32 unk4;
    s32 unk8;
    void *unk12; // only its address is checked
    void *unk16; // 0x28 bytes for type 0, 0x100 for types 1 and 2, written back before each call
    void *edramAddr; // 20, set by sceVideocodecGetEDRAM()
    SceSize edramSize; // 24, read by sceVideocodecGetEDRAM()
    void *unk28;
    SceSize unk32; // size of unk28
    void *unk36; // input buffer?
    SceSize unk40; // size of unk36
    void *unk44; // unk60 entries of 0x2C bytes, written by the ME
    void *unk48; // 100 bytes, written by the ME
    s32 unk52; // flags: bit 31 enables unk80, bit 30 enables unk84
    void *unk56; // NULL or unk60 entries of 0x148 bytes, written by the ME
    s32 unk60; // number of entries of unk44 / unk56
    s32 unk64;
    s32 unk68;
    s32 unk72;
    s32 unk76;
    void *unk80; // NULL or 0xA4 bytes (SEI), written by the ME
    void *unk84; // NULL or 0x10 bytes
    s32 unk88;
    void *allocMem; // 92, block allocated by sceVideocodecGetEDRAM()
} SceVideocodecCodec;

s32 sceVideocodecOpen(SceVideocodecCodec *info, u32 type);
s32 sceVideocodecInit(SceVideocodecCodec *info, u32 type);
s32 sceVideocodecDecode(SceVideocodecCodec *info, u32 type);
s32 sceVideocodecStop(SceVideocodecCodec *info, u32 type);
s32 sceVideocodecDelete(SceVideocodecCodec *info, u32 type);
s32 sceVideocodecSetMemory(SceVideocodecCodec *info, u32 type);
s32 sceVideocodecScanHeader(SceVideocodecCodec *info, u32 type);
s32 sceVideocodecGetVersion(SceVideocodecCodec *info, u32 type);
s32 sceVideocodecGetSEI(SceVideocodecCodec *info, u32 type);
s32 sceVideocodecGetEDRAM(SceVideocodecCodec *info);
s32 sceVideocodecReleaseEDRAM(SceVideocodecCodec *info);
s32 sceVideocodecEndEntry(void);

#endif /* AVCODEC_VIDEOCODEC_H */
