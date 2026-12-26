/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.

   Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2, sys661/kernel/src/mpeg),
   checked against and corrected for the 6.60 module.
*/

#ifndef MPEG_INT_H
#define MPEG_INT_H

#include <avcodec_audiocodec.h>
#include <avcodec_mpegbase.h>
#include <avcodec_videocodec.h>
#include <video/lib_mpeg.h>

/* Bits of g_initFlags. */
#define SCE_MPEG_FLAG_INIT          0x1
#define SCE_MPEG_FLAG_CREATED       0x2
#define SCE_MPEG_FLAG_AVC_RESOURCE  0x4

/* sceMpegCreate() mode: AVC decoding only, without ring buffer and audio. */
#define SCE_MPEG_MODE_AVC_ONLY      1

/* Stream types of sceMpegRegistStream(). */
#define SCE_MPEG_STREAM_AVC         0
#define SCE_MPEG_STREAM_ATRAC       1
#define SCE_MPEG_STREAM_PCM         2
#define SCE_MPEG_STREAM_USERDATA    3
#define SCE_MPEG_STREAM_EP          6
#define SCE_MPEG_STREAM_TYPES       7

#define SCE_MPEG_NUM_STREAMS        112
#define SCE_MPEG_NUM_ES_DESCS       100
#define SCE_MPEG_EP_BUF_SIZE        0x8000
#define SCE_MPEG_PACKET_SIZE        2048
#define SCE_MPEG_NO_ENTRY           0x7FFF

/* Bits of SceMpegStream.mode. */
#define SCE_MPEG_AU_MODE_SKIP       0x1
#define SCE_MPEG_AU_MODE_NO_COPY    0x2
#define SCE_MPEG_AU_MODE_RETRY      0x4
#define SCE_MPEG_AU_MODE_EP         0x80000000

/* The PES header of a demultiplexed packet. */
typedef struct {
    u32 streamId; // 0
    u32 length; // 4
    u32 scrambling; // 8
    u32 ptsMsb; // 12
    u32 pts; // 16
    u32 dtsMsb; // 20
    u32 dts; // 24
    u8 *data; // 28
    s32 dataSize; // 32
    u8 *start; // 36
    u32 unk40;
} SceMpegPesInfo;

/* A queued packet; there are two per ring buffer packet. */
typedef struct SceMpegPacket {
    struct SceMpegPacket *next; // 0
    struct SceMpegPacket *prev; // 4
    SceMpegPesInfo pes; // 8
} SceMpegPacket;

/* The packet queue of a stream. */
typedef struct {
    SceMpegPacket *tail; // 0
    SceMpegPacket *head; // 4
    SceMpegStream *stream; // 8
    s32 count; // 12
} SceMpegStreamSlot;

struct SceMpegStream {
    u32 id; // 0
    u32 idMask; // 4
    SceMpegStreamSlot *epSlot; // 8: AVC streams only
    u8 *epBuf; // 12: AVC streams only
    s32 epIndex; // 16
    s32 headerSize; // 20: bytes before the data of each packet
    u32 needPts; // 24
    s16 offset; // 28: in the data of the first packet of the queue
    s16 unk30;
    s32 numPopped; // 32
    s32 remSize; // 36: bytes missing from the current access unit
    s32 alignment; // 40
    s32 auSize; // 44: bytes of the current access unit already copied
    u32 mode; // 48
    u32 incomplete; // 52
    s32 headerRem; // 56: bytes of the access unit header still to be read
    u8 header[4]; // 60
    u32 attr; // 64
};

typedef struct {
    s32 count; // 0
    SceMpegBasePESpacket desc[SCE_MPEG_NUM_ES_DESCS];
} SceMpegEsTable;

/* State of the construction of a DMA list in an SceMpegEsTable. */
typedef struct {
    const u8 *src; // 0
    u8 *dst; // 4
    s32 size; // 8
    s32 done; // 12
    s32 index; // 16
    s32 max; // 20
    SceMpegEsTable *table; // 24
} SceMpegEsCopy;

/* Written by the Media Engine (SceVideocodecCodec.unk16). */
typedef struct {
    u32 unk0;
    u32 unk4;
    u32 width; // 8
    u32 height; // 12
    u32 unk16;
    u32 unk20;
    u32 unk24;
    u32 unk28;
    s32 numPictures; // 32
    u32 unk36;
} SceMpegAvcInfo;

/* Written by the Media Engine (SceVideocodecCodec.unk44). */
typedef struct {
    u8 *buffer[8]; // 0
    u32 unk32;
    u32 unk36;
    u32 unk40;
} SceMpegAvcPicture;

/* The work area, at the first 64-byte boundary of the memory given to sceMpegCreate(). */
typedef struct {
    char magic[8]; // 0: "LIBMPEG"
    u32 version; // 8: "001"
    s32 psmfVersion; // 12
    SceMpegRingbuffer *ringbuffer; // 16
    u8 *packets; // 20
    SceMpegStreamSlot *slots; // 24
    SceMpegStream *streams; // 28
    u8 *epBuf; // 32
    s32 esTableIndex; // 36
    SceMpegEsTable esTable[1]; // 40
    SceLwMutex dataMutex; // 0x66C
    SceLwMutex putMutex; // 0x68C
    s32 mode; // 0x6AC
    s32 numEsBufs; // 0x6B0
    u8 esBufUsed[2]; // 0x6B4
    s32 esBuf[2]; // 0x6B8
    SceVideocodecCodec *videoCodec; // 0x6C0
    SceMpegAvcInfo *avcInfo; // 0x6C4
    SceMpegAvcPicture *avcPictures; // 0x6C8
    void *sei; // 0x6CC
    s32 codecFlags; // 0x6D0
    s32 unk6D4;
    void *edramAddr; // 0x6D8
    void *ddrTop; // 0x6DC
    s32 width; // 0x6E0
    s32 height; // 0x6E4
    s32 numFrames; // 0x6E8
    s32 extraParam; // 0x6EC
    s32 unk6F0;
    void *atracEdramAddr; // 0x6F4
    u32 atracMemSize; // 0x6F8
    SceAudiocodecCodec *audioCodec; // 0x6FC
    s32 unk700;
} SceMpegWork;

typedef struct {
    s32 pl;
    void *block;
} SceMpegAvcResource;

/* The bit reader of the demultiplexer. */
typedef struct {
    u32 cache; // 0: the next 32 bits
    u32 bitPos; // 4
    u8 *start; // 8
    u8 *cur; // 12
    s32 bits; // 16: valid bits in the cache
    u8 *bufStart; // 20
    u8 *bufEnd; // 24
    u32 bufSize; // 28
} SceMpegBitstream;

typedef struct {
    u32 scrExt; // 0
    u32 scr; // 4
    u32 scrMsb; // 8
    u32 hasSystemHeader; // 12
    u32 unk16;
    u32 unk20;
} SceMpegPackHeader;

#endif /* MPEG_INT_H */
