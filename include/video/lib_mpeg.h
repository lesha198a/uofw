/* Copyright (C) 2011 - 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
* uofw/include/video/lib_mpeg.h
*
* lib_mpeg is a library that can be used for demultiplexing a PSP Movie Format \n
* (for game) stream (PSMF), and decoding the demultiplexed video and audio streams.
*
* PSMF is based on the MPEG2 program stream, and multiplexes together multiple \n 
* video, audio, and user data streams into a single stream.
*/

#ifndef LIB_MPEG_H
#define	LIB_MPEG_H

#include "common/errors.h"
#include "common/types.h"

/* lib_mpeg specific error codes. */

/* for general libmpeg & Demux */

#define SCE_MPEG_ERROR_OK                       SCE_ERROR_OK
#define SCE_MPEG_ERROR_NOT_COMPLETED		    0x80618001
#define SCE_MPEG_ERROR_INVALID_VALUE		    0x806101FE
#define SCE_MPEG_ERROR_UNMATCHED_VERSION	    0x80610002
#define SCE_MPEG_ERROR_INVALID_POINTER		    0x80610103
#define SCE_MPEG_ERROR_OUT_OF_MEMORY		    0x80610022
#define SCE_MPEG_ERROR_NO_RAPI				    0x80618004
#define SCE_MPEG_ERROR_ALREADY_USED			    0x80618005
#define SCE_MPEG_ERROR_INTERNAL				    0x80618006
#define SCE_MPEG_ERROR_ILLEGAL_STREAM		    0x80618007
#define SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE	0x80618008
#define SCE_MPEG_ERROR_NOT_INITIALIZE		    0x80618009

/* for VIDEO Decoder */

#define SCE_MPEG_ERROR_VIDEO_INVALID_VALUE		0x806201FE
#define SCE_MPEG_ERROR_VIDEO_UNMATCHED_VERSION	0x80620002
#define SCE_MPEG_ERROR_VIDEO_ERROR 				0x80628001
#define SCE_MPEG_ERROR_VIDEO_FATAL 				0x80628002

/* for AUDIO Decoder */

#define SCE_MPEG_ERROR_AUDIO_UNKNOWN_ERROR		0x807F0001
#define SCE_MPEG_ERROR_AUDIO_FATAL 				0x807F00FC
#define SCE_MPEG_ERROR_AUDIO_ERROR 				0x807F00FD
#define SCE_MPEG_ERROR_AUDIO_INVALID_VALUE 		0x807F00FF


/* The handle of a library instance: sceMpegCreate() stores the address of its work area in it. */
typedef void *SceMpeg;

/* A registered elementary stream, returned by sceMpegRegistStream(). */
typedef struct SceMpegStream SceMpegStream;

/* An access unit. Time stamps are 33 bits wide; -1 in both halves means there is none. */
typedef struct {
    u32 ptsMsb; // 0
    u32 pts; // 4
    u32 dtsMsb; // 8
    u32 dts; // 12
    s32 esBuffer; // 16: the ID of an AVC ES buffer (sceMpegMallocAvcEsBuf()) or the address of an ES buffer
    u32 auSize; // 20
} SceMpegAu;

/* Fills "data" with up to "numPackets" packets and returns the number of packets written. */
typedef s32 (*SceMpegRingbufferCB)(void *data, s32 numPackets, void *arg);

typedef struct {
    s32 packets; // 0
    s32 readPos; // 4
    s32 writePos; // 8
    s32 usedPackets; // 12
    s32 packetSize; // 16
    u8 *data; // 20
    SceMpegRingbufferCB callback; // 24
    void *callbackArg; // 28
    void *dataUpperBound; // 32: the packet descriptors, 104 bytes per packet
    s32 unk36;
    SceMpeg *mpeg; // 40
    s32 gp; // 44: $gp of the module that constructed the ring buffer, set while the callback runs
} SceMpegRingbuffer;

/*
 * A decoded YCbCr frame, sizes in macroblocks. buffer[0] is 2 for a frame still held by the decoder (frameIndex
 * selects it) and 3 for a plain YCbCr 4:2:0 frame at buffer[1].
 */
typedef struct {
    s32 height; // 0
    s32 width; // 4
    s32 unk8;
    s32 unk12;
    u8 *buffer[8]; // 16
    s32 frameIndex; // 48
} SceMpegYCrCbBuffer;

/* A rectangle in pixels, multiples of 16. */
typedef struct {
    u32 x;
    u32 y;
    u32 width;
    u32 height;
} SceMpegCscRange;

typedef struct {
    s32 decodeMode; // 0: -1 (unchanged) to 2
    s32 pixelMode; // 4: -1 (unchanged) to 3
} SceMpegAvcMode;

typedef struct {
    u32 unk0;
    u32 picture0; // 4
    u32 info2; // 8: width
    u32 info3; // 12: height
    u32 info4; // 16
    u32 info5; // 20
    u32 info6; // 24
    u32 info7; // 28
    u32 numPictures; // 32
    u32 info9; // 36
    void *sei; // 40
    u32 picture1; // 44
    u32 picture2; // 48
} SceMpegAvcDetail;

/* The NAL units of an AVC access unit, as stored in MP4 files. */
typedef struct {
    u8 *sps; // 0
    s32 spsSize; // 4
    u8 *pps; // 8
    s32 ppsSize; // 12
    u32 lengthSize; // 16: size of the length field before each NAL unit: 1, 2 or 4
    u8 *nalData; // 20
    s32 nalDataSize; // 24
    u32 flags; // 28: 1 = add the SPS, 2 = add the PPS
} SceMpegAvcNal;

s32 sceMpegInit(void);
s32 sceMpegFinish(void);
s32 sceMpegQueryMemSize(s32 mode);
s32 sceMpegQueryMemSizeEx(s32 mode);
s32 sceMpegCreate(SceMpeg *mpeg, void *data, s32 size, SceMpegRingbuffer *ringbuffer, s32 frameWidth, s32 mode,
    void *ddrTop);
s32 sceMpegCreateEx(SceMpeg *mpeg, void *data, s32 size, SceMpegRingbuffer *ringbuffer, s32 frameWidth, s32 mode,
    void *ddrTop);
s32 sceMpegDelete(SceMpeg *mpeg);
s32 sceMpegQueryStreamOffset(SceMpeg *mpeg, const void *header, u32 *offset);
s32 sceMpegQueryStreamSize(const void *header, u32 *size);
SceMpegStream *sceMpegRegistStream(SceMpeg *mpeg, s32 type, s32 channel);
s32 sceMpegUnRegistStream(SceMpeg *mpeg, SceMpegStream *stream);
s32 sceMpegFlushStream(SceMpeg *mpeg, SceMpegStream *stream);
s32 sceMpegFlushAllStream(SceMpeg *mpeg);
s32 sceMpegMallocAvcEsBuf(SceMpeg *mpeg);
s32 sceMpegFreeAvcEsBuf(SceMpeg *mpeg, s32 esBuf);
s32 sceMpegQueryAtracEsSize(SceMpeg *mpeg, u32 *esSize, u32 *outSize);
s32 sceMpegQueryPcmEsSize(SceMpeg *mpeg, u32 *esSize, u32 *outSize);
s32 sceMpegQueryUserdataEsSize(SceMpeg *mpeg, u32 *esSize, u32 *outSize);
s32 sceMpegInitAu(SceMpeg *mpeg, s32 esBuf, SceMpegAu *au);
s32 sceMpegChangeGetAvcAuMode(SceMpeg *mpeg, SceMpegStream *stream, s32 mode);
s32 sceMpegChangeGetAuMode(SceMpeg *mpeg, SceMpegStream *stream, s32 mode);
s32 sceMpegNextAvcRpAu(SceMpeg *mpeg, SceMpegStream *stream);
s32 sceMpegGetAvcAu(SceMpeg *mpeg, SceMpegStream *stream, SceMpegAu *au, u32 *attr);
s32 sceMpegGetPcmAu(SceMpeg *mpeg, SceMpegStream *stream, SceMpegAu *au, u32 *attr);
s32 sceMpegGetAtracAu(SceMpeg *mpeg, SceMpegStream *stream, SceMpegAu *au, void **es);
s32 sceMpegGetUserdataAu(SceMpeg *mpeg, SceMpegStream *stream, SceMpegAu *au, void *header);
s32 sceMpegGetAvcEsAu(SceMpeg *mpeg, const void *es, s32 size, SceMpegAu *au);
s32 sceMpegGetAvcNalAu(SceMpeg *mpeg, SceMpegAvcNal *nal, SceMpegAu *au);
s32 sceMpegAvcDecode(SceMpeg *mpeg, SceMpegAu *au, s32 frameWidth, void **buffers, s32 *numPictures);
s32 sceMpegAvcDecodeStop(SceMpeg *mpeg, s32 frameWidth, void **buffers, s32 *numPictures);
s32 sceMpegAvcDecodeFlush(SceMpeg *mpeg);
s32 sceMpegAvcDecodeDetail(SceMpeg *mpeg, SceMpegAvcDetail *detail);
s32 sceMpegAvcDecodeDetailIndex(SceMpeg *mpeg, s32 index, SceMpegAvcDetail *detail);
s32 sceMpegAvcDecodeMode(SceMpeg *mpeg, SceMpegAvcMode *mode);
s32 sceMpegAvcQueryYCbCrSize(SceMpeg *mpeg, s32 mode, s32 width, s32 height, s32 *size);
s32 sceMpegAvcInitYCbCr(SceMpeg *mpeg, s32 mode, s32 width, s32 height, void *ycbcr);
s32 sceMpegAvcDecodeYCbCr(SceMpeg *mpeg, SceMpegAu *au, SceMpegYCrCbBuffer **buffers, s32 *numPictures);
s32 sceMpegAvcDecodeStopYCbCr(SceMpeg *mpeg, SceMpegYCrCbBuffer **buffers, s32 *numPictures);
s32 sceMpegAvcCsc(SceMpeg *mpeg, SceMpegYCrCbBuffer *src, SceMpegCscRange *range, s32 frameWidth, void *dst);
s32 sceMpegAvcCopyYCbCr(SceMpeg *mpeg, SceMpegYCrCbBuffer *dst, SceMpegYCrCbBuffer *src);
s32 sceMpegAvcConvertToYuv420(SceMpeg *mpeg, void *dst, SceMpegYCrCbBuffer *src, s32 flags);
s32 sceMpegAtracDecode(SceMpeg *mpeg, SceMpegAu *au, void *pcm, s32 init);
void *sceMpegAvcResourceGetAvcEsBuf(void);
void *sceMpegAvcResourceGetAvcDecTopAddr(void);
s32 sceMpegAvcResourceInit(s32 flags);
s32 sceMpegAvcResourceFinish(void);
s32 sceMpegRingbufferQueryMemSize(s32 packets);
s32 sceMpegRingbufferQueryPackNum(u32 memSize);
s32 sceMpegRingbufferConstruct(SceMpegRingbuffer *ringbuffer, s32 packets, void *data, s32 size,
    SceMpegRingbufferCB callback, void *callbackArg);
s32 sceMpegRingbufferDestruct(SceMpegRingbuffer *ringbuffer);
s32 sceMpegRingbufferPut(SceMpegRingbuffer *ringbuffer, s32 numPackets, s32 available);
s32 sceMpegRingbufferAvailableSize(SceMpegRingbuffer *ringbuffer);

#endif	/* LIB_MPEG_H */
