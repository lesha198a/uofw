/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef LIBMP3_H
#define LIBMP3_H

#include <common_header.h>

/* The error names are descriptive: the official ones are unknown. */
#define SCE_ERROR_MP3_INVALID_ID                0x80671001
#define SCE_ERROR_MP3_INVALID_ADDRESS           0x80671002
#define SCE_ERROR_MP3_INVALID_SIZE              0x80671003
#define SCE_ERROR_MP3_UNALIGNED_ADDRESS         0x80671004
#define SCE_ERROR_MP3_RESOURCE_IN_USE           0x80671101
#define SCE_ERROR_MP3_NOT_RESERVED              0x80671102
#define SCE_ERROR_MP3_NOT_INITIALIZED           0x80671103
#define SCE_ERROR_MP3_NO_FREE_HANDLE            0x80671201
#define SCE_ERROR_MP3_UNSUPPORTED_FORMAT        0x80671301
#define SCE_ERROR_MP3_UNSUPPORTED_SAMPLING_RATE 0x80671302
#define SCE_ERROR_MP3_NO_OUTPUT                 0x80671401
#define SCE_ERROR_MP3_BAD_STREAM                0x80671402
#define SCE_ERROR_MP3_INVALID_POSITION          0x80671501
#define SCE_ERROR_MP3_CODEC                     0x80672001

typedef struct {
    s64 mp3StreamStart; // 0
    s64 mp3StreamEnd; // 8
    u8 *mp3Buf; // 16
    s32 mp3BufSize; // 20
    u8 *pcmBuf; // 24
    s32 pcmBufSize; // 28
} SceMp3InitArg;

s32 sceMp3StartEntry(SceSize args, void *argp);
s32 sceMp3EndEntry(SceSize args, void *argp);
s32 sceMp3InitResource(void);
s32 sceMp3TermResource(void);
s32 sceMp3ReserveMp3Handle(SceMp3InitArg *args);
s32 sceMp3ReleaseMp3Handle(s32 id);
s32 sceMp3Init(s32 id);
s32 sceMp3Decode(s32 id, u8 **pcm);
s32 sceMp3GetInfoToAddStreamData(s32 id, u8 **dst, s32 *toWrite, s32 *srcPos);
s32 sceMp3NotifyAddStreamData(s32 id, s32 size);
s32 sceMp3CheckStreamDataNeeded(s32 id);
s32 sceMp3ResetPlayPosition(s32 id);
s32 sceMp3ResetPlayPositionByFrame(s32 id, u32 frame);
s32 sceMp3SetLoopNum(s32 id, s32 loopNum);
s32 sceMp3GetLoopNum(s32 id);
s32 sceMp3GetFrameNum(s32 id);
s32 sceMp3GetMaxOutputSample(s32 id);
s32 sceMp3GetSumDecodedSample(s32 id);
s32 sceMp3GetMPEGVersion(s32 id);
s32 sceMp3GetSamplingRate(s32 id);
s32 sceMp3GetBitRate(s32 id);
s32 sceMp3GetMp3ChannelNum(s32 id);
s32 sceMp3LowLevelInit(s32 id, u8 *src);
s32 sceMp3LowLevelDecode(s32 id, u8 *src, s32 *srcUsed, u8 *pcm, s32 *pcmSize);

#endif /* LIBMP3_H */
