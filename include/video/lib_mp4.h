/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * libmp4: reads the video (H.264/AVC) and audio (AAC) access units out of MP4 files and decodes the AAC ones.
 * The box parsing itself is done by mp4msv.
 */

#ifndef LIB_MP4_H
#define LIB_MP4_H

#include <common_header.h>
#include <video/lib_mpeg.h>

#define SCE_MP4_ERROR_NOT_INITIALIZED           0x80617001
#define SCE_MP4_ERROR_ALREADY_INITIALIZED       0x80617002
#define SCE_MP4_ERROR_INVALID_VALUE             0x80617003
#define SCE_MP4_ERROR_NO_RESOURCE               0x80617004
#define SCE_MP4_ERROR_BAD_DATA                  0x80617005
#define SCE_MP4_ERROR_END_OF_TRACK              0x80617006
#define SCE_MP4_ERROR_IO_FAILED                 0x80617007
#define SCE_MP4_ERROR_NO_MEMORY                 0x80617008
#define SCE_MP4_ERROR_INTERNAL                  0x80617009
#define SCE_MP4_ERROR_BUFFER_EMPTY              0x8061700A

#define SCE_MP4_ERROR_AAC_INVALID_ID            0x80617101
#define SCE_MP4_ERROR_AAC_NOT_READY             0x80617113
#define SCE_MP4_ERROR_AAC_NO_SLOT               0x80617121
#define SCE_MP4_ERROR_AAC_DECODE_FAILED         0x80617141
#define SCE_MP4_ERROR_AAC_ALLOC_FAILED          0x80617151
#define SCE_MP4_ERROR_AAC_FREE_FAILED           0x80617152
#define SCE_MP4_ERROR_AAC_NOT_INITIALIZED       0x80617153
#define SCE_MP4_ERROR_AAC_ALREADY_INITIALIZED   0x80617154

#define SCE_MP4_ERROR_STACK_OVERFLOW            0x8061800B

/* Track types of sceMp4GetNumberOfSpecificTrack() and sceMp4RegistTrack(). */
#define SCE_MP4_TRACK_TYPE_AVC                  0x10
#define SCE_MP4_TRACK_TYPE_AVC_MAIN             0x11
#define SCE_MP4_TRACK_TYPE_AVC_BASELINE         0x12
#define SCE_MP4_TRACK_TYPE_AAC                  0x20

/* A movie, created by sceMp4Create(). */
typedef struct SceMp4Context *SceMp4;

/* The I/O functions of the application. They are called with the gp of the module they belong to. */
typedef struct {
    void *handle; // 0: passed to the functions
    s64 (*tell)(void *handle); // 4
    s64 (*seek)(void *handle, s64 offset, s32 whence); // 8
    s32 (*read)(void *handle, void *buf, SceSize size); // 12
} SceMp4Callbacks;

/* A registered track. The application provides the memory. */
typedef struct {
    u32 unk0[1686];
} SceMp4Track; // size: 6744

typedef struct {
    u32 numTracks; // 0
    u32 durationMsb; // 4
    u32 duration; // 8, in 90 kHz units
} SceMp4MovieInfo;

typedef struct {
    u32 durationMsb; // 0
    u32 duration; // 4, in 90 kHz units
    u32 numSamples; // 8
} SceMp4AvcTrackInfo;

typedef struct {
    u32 durationMsb; // 0
    u32 duration; // 4, in 90 kHz units
    u32 numSamples; // 8
    u32 sampleRate; // 12
    u32 numChannels; // 16
} SceMp4AacTrackInfo;

typedef struct {
    u32 sample; // 0
    u32 sampleSize; // 4
    u32 offsetLo; // 8: position in the file
    u32 offsetHi; // 12
    u32 duration; // 16, in 90 kHz units
    u32 unk20;
    u32 ptsMsb; // 24
    u32 pts; // 28
    u32 dtsMsb; // 32
    u32 dts; // 36
} SceMp4SampleInfo;

typedef struct {
    u32 segmentDurationMsb; // 0
    u32 segmentDuration; // 4, in 90 kHz units
    u32 mediaTimeMsb; // 8: -1 in both halves for an empty edit
    u32 mediaTime; // 12
    s32 mediaRate; // 16
} SceMp4EditListEntry;

typedef struct {
    u32 index; // 0
    u32 type; // 4
    u8 isIso639; // 8: bit 15 of the language code
    u8 unk9[3];
    u16 language; // 12
    u16 encoding; // 14
    s32 dataSize; // 16
} SceMp4MetaDataInfo;

/* The parameter sets of an AVC sample. */
typedef struct {
    u8 *sps; // 0
    u32 spsSize; // 4
    u8 *pps; // 8
    u32 ppsSize; // 12
    u32 nalPrefixSize; // 16
    u32 unk20;
    u32 unk24;
    u32 flags; // 28
} SceMp4AvcParamSet;

s32 sceMp4Init(s32 mode, s32 version);
s32 sceMp4Finish(void);
s32 sceMp4Create(SceMp4 *mp4, const SceMp4Callbacks *callbacks, void *readBuf, s32 readBufSize);
s32 sceMp4Delete(SceMp4 *mp4);
s32 sceMp4InitAu(SceMp4 *mp4, s32 esBuf, SceMpegAu *au);
s32 sceMp4GetMovieInfo(SceMp4 *mp4, SceMp4MovieInfo *info);
s32 sceMp4GetNumberOfSpecificTrack(SceMp4 *mp4, u32 type);
s32 sceMp4RegistTrack(SceMp4 *mp4, u32 type, s32 index, const SceMp4Callbacks *callbacks, SceMp4Track *track);
s32 sceMp4UnregistTrack(SceMp4 *mp4, SceMp4Track *track);
s32 sceMp4GetAvcTrackInfoData(SceMp4 *mp4, SceMp4Track *track, SceMp4AvcTrackInfo *info);
s32 sceMp4GetAacTrackInfoData(SceMp4 *mp4, SceMp4Track *track, SceMp4AacTrackInfo *info);
s32 sceMp4GetTrackNumOfEditList(SceMp4 *mp4, SceMp4Track *track);
s32 sceMp4GetTrackEditList(SceMp4 *mp4, SceMp4Track *track, SceMp4EditListEntry *entries, s32 maxEntries);
s32 sceMp4GetNumberOfMetaData(SceMp4 *mp4, SceMp4Track *track);
s32 sceMp4GetMetaDataInfo(SceMp4 *mp4, SceMp4Track *track, s32 index, SceMp4MetaDataInfo *info);
s32 sceMp4GetMetaData(SceMp4 *mp4, SceMp4Track *track, s32 index, void *buf, s32 size);
s32 sceMp4GetSampleNumWithTimeStamp(SceMp4 *mp4, SceMp4Track *track, const u32 *timeStamp);
s32 sceMp4SearchSyncSampleNum(SceMp4 *mp4, SceMp4Track *track, s32 direction, s32 sample);
s32 sceMp4PutSampleNum(SceMp4 *mp4, SceMp4Track *track, u32 sample);
s32 sceMp4GetSampleNum(SceMp4 *mp4, SceMp4Track *track);
s32 sceMp4GetSampleInfo(SceMp4 *mp4, SceMp4Track *track, s32 sample, SceMp4SampleInfo *info);
s32 sceMp4TrackSampleBufQueryMemSize(SceMp4 *mp4, s32 maxSamples, s32 avgSampleSize, s32 maxSampleSize,
    s32 readBufSize);
s32 sceMp4TrackSampleBufConstruct(SceMp4 *mp4, SceMp4Track *track, void *buf, s32 bufSize, s32 maxSamples,
    s32 avgSampleSize, s32 maxSampleSize, s32 readBufSize);
s32 sceMp4TrackSampleBufDestruct(SceMp4 *mp4, SceMp4Track *track);
s32 sceMp4TrackSampleBufFlush(SceMp4 *mp4, SceMp4Track *track);
s32 sceMp4TrackSampleBufAvailableSize(SceMp4 *mp4, SceMp4Track *track, s32 *samples, s32 *bytes);
s32 sceMp4TrackSampleBufPut(SceMp4 *mp4, SceMp4Track *track, s32 maxSamples);
s32 sceMp4GetAvcAu(SceMp4 *mp4, SceMp4Track *track, SceMpegAu *au, SceMp4SampleInfo *info);
s32 sceMp4GetAacAu(SceMp4 *mp4, SceMp4Track *track, SceMpegAu *au, SceMp4SampleInfo *info);
s32 sceMp4GetAvcParamSet(SceMp4 *mp4, SceMp4Track *track, s32 sample, SceMp4AvcParamSet *paramSet);
s32 sceMp4GetAvcAuWithoutSampleBuf(SceMp4 *mp4, SceMp4Track *track, s32 sample, void *esBuf, SceSize esSize,
    SceMpegAu *au);
s32 sceMp4GetAacAuWithoutSampleBuf(SceMp4 *mp4, SceMp4Track *track, s32 sample, void *esBuf, SceSize esSize,
    SceMpegAu *au);
s32 sceMp4AacDecodeInitResource(s32 count);
s32 sceMp4AacDecodeTermResource(void);
s32 sceMp4AacDecodeInit(s32 *id);
s32 sceMp4AacDecodeExit(const s32 *id);
s32 sceMp4AacDecode(s32 *id, const SceMpegAu *au, void *pcm, s32 reinit, s32 sampleRate);

#endif /* LIB_MP4_H */
