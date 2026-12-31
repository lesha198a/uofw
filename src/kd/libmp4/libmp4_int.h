/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * Private structures of libmp4 and the functions of mp4msv it uses.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2, sys661/kernel/src/libmp4).
 */

#ifndef LIBMP4_INT_H
#define LIBMP4_INT_H

#include <avcodec_audiocodec.h>
#include <avcodec_mpegbase.h>
#include <threadman_user.h>
#include <video/lib_mp4.h>

#define SCE_MP4_LIB_MAGIC       0x2034504D /* "MP4 " */
#define SCE_MP4_CONTEXT_MAGIC   0x5444344D /* "M4DT" */

#define SCE_MP4_AAC_CODEC       0x1003
#define SCE_MP4_AAC_WORK_SIZE   102176
#define SCE_MP4_AU_MAX_SIZE     99328
#define SCE_MP4_AAC_AU_MAX_SIZE 8192
#define SCE_MP4_MAX_AVC_DESC    100
#define SCE_MP4_PARAM_SET_SIZE  4096

/* The handlers, sample entry types and errors of mp4msv. */
#define SMF_HANDLER_ODSM        0x6F64736D /* "odsm" */
#define SMF_HANDLER_SOUND       0x736F756E /* "soun" */
#define SMF_HANDLER_VIDEO       0x76696465 /* "vide" */
#define SMF_TYPE_MP4A           0x6D703461 /* "mp4a" */
#define SMF_TYPE_AVC1           0x61766331 /* "avc1" */
#define SMF_BRAND_MSNV          0x4D534E56 /* "MSNV" */

/* mp4msv */
typedef void *SmfMovie;
typedef struct SmfTrack *SmfTrackHandle;
typedef struct SmfSampleDes *SmfSampleDesHandle;
typedef struct SmfMetaData *SmfMetaDataHandle;

/* A sample as smf_ApPl_GetSampleInfo_M() returns it. */
typedef struct {
    u32 size; // 0
    u32 duration; // 4
    u32 offsetLo; // 8
    u32 offsetHi; // 12
    u32 unk16;
    u32 ctsOffset; // 20
    u32 unk24;
    u32 unk28;
    u32 unk32;
    SmfSampleDesHandle sampleDes; // 36
} SmfSampleInfo;

typedef struct {
    u32 format; // 0: "mp4a"
    u32 dataRefIndex; // 4
    u16 channelCount; // 8
    u16 sampleSize;
    u16 compressionId;
    u16 sampleRate; // 14
} SmfSoundSampleDes;

typedef struct {
    u32 format; // 0: "avc1"
    u32 dataRefIndex; // 4
    u32 unk8[6];
} SmfVideoSampleDes;

typedef struct {
    u32 unk0;
    u32 format; // 4
    u32 unk8[6];
} SmfAudioProfileInfo;

typedef struct {
    u32 unk0;
    u32 format; // 4
    u32 unk8[8];
} SmfVideoProfileInfo;

typedef struct {
    u32 unk0;
    u32 unk4;
    u32 unk8; // 8: 1 for the tracks that are used
    u32 unk12[5];
} SmfTrackInfo;

typedef struct {
    u8 profile; // 0: AVCProfileIndication
    u8 unk1;
    u8 unk2;
    u8 nalLengthSize; // 3: lengthSizeMinusOne
    u8 unk4[12];
} SmfAvcConfig;

s32 smf_ApCm_NewMovie(SmfMovie *movie);
s32 smf_ApCm_DeleteMovie(SmfMovie movie);
s32 smf_ApCm_SetFileDescriptor(SmfMovie movie, void *io);
s32 smf_ApCm_ChangeTimeScale(u32 value, u32 srcScale, u32 dstScale, u32 *out);
s32 smf_ApPl_SchSyncSampleNo(SmfTrackHandle track, u32 sample, s32 direction, s32 *outSample, void *info);
s32 smf_ApPl_GetSampleNoByTime(SmfTrackHandle track, u32 time, s32 *outSample, s32 mode, u32 *outTime, u32 *outFlag);
s32 smf_ApPl_GetMediaTimeBySampleNo(SmfTrackHandle track, u32 sample, u32 *time, u32 *flag);
s32 smf_ApPl_InitPlayStatus(SmfMovie movie);
s32 smf_ApPl_IsCompatibleBrand(SmfMovie movie, u32 brand, u32 *out);
s32 smf_ApPl_GetSampleInfo_M(SmfTrackHandle track, u32 sample, u32 flags, SmfSampleInfo *info);
s32 smf_ApPs_ReadFileProperty(SmfMovie movie, void *property);
s32 smf_ApPs_ReadMovieRes_M(SmfMovie movie, void *property, u32 mode);
s32 smf_ApPs_GetDataRefLocStrLen(u32 dataRefIndex, u32 *length);
s32 smf_ApPs_GetTrackNum(SmfMovie movie, u32 *num);
s32 smf_ApPs_GetTrackHndl(SmfMovie movie, u32 index, SmfTrackHandle *track);
s32 smf_ApPs_GetTrackInfo2(SmfTrackHandle track, SmfTrackInfo *info);
s32 smf_ApPs_GetMediaType(SmfTrackHandle track, u32 *handler);
s32 smf_ApPs_GetFileProfileInfo(SmfMovie movie, void *info);
s32 smf_ApPs_GetAudioProfileInfo(SmfMovie movie, u32 index, SmfAudioProfileInfo *info);
s32 smf_ApPs_GetVideoProfileInfo(SmfMovie movie, u32 index, SmfVideoProfileInfo *info);
s32 smf_ApPs_GetMovieDuration(SmfMovie movie, u32 *duration);
s32 smf_ApPs_GetMovieTimeScale(SmfMovie movie, u32 *timeScale);
s32 smf_ApPs_GetMediaTimeScale(SmfTrackHandle track, u32 *timeScale);
s32 smf_ApPs_GetMediaDuration(SmfTrackHandle track, u32 *duration);
s32 smf_ApPs_GetSampleNum(SmfTrackHandle track, u32 *num);
s32 smf_ApPs_GetSampleDesNum(SmfTrackHandle track, u32 *num);
s32 smf_ApPs_GetSampleDesHndl(SmfTrackHandle track, u32 index, SmfSampleDesHandle *des);
s32 smf_ApPs_GetSoundSampleDes2(SmfSampleDesHandle des, SmfSoundSampleDes *info);
s32 smf_ApPs_GetVideoSampleDes2(SmfSampleDesHandle des, SmfVideoSampleDes *info);
s32 smf_ApPs_GetAVCDecoderConfigInfo(SmfSampleDesHandle des, SmfAvcConfig *config, u8 *numSps, u8 *numPps);
s32 smf_ApPs_GetAVCSeqParamSetSize(SmfSampleDesHandle des, u32 index, u16 *size);
s32 smf_ApPs_GetAVCSeqParamSet(SmfSampleDesHandle des, u32 index, u32 offset, u32 size, u8 *buf);
s32 smf_ApPs_GetAVCPicParamSetSize(SmfSampleDesHandle des, u32 index, u16 *size);
s32 smf_ApPs_GetAVCPicParamSet(SmfSampleDesHandle des, u32 index, u32 offset, u32 size, u8 *buf);
s32 smf_ApPs_GetEditListEntryNum(SmfTrackHandle track, s32 *num);
s32 smf_ApPs_GetEditListEntry(SmfTrackHandle track, u32 index, u32 *segmentDuration, s32 *mediaTime, s32 *mediaRate);
s32 smf_ApPs_GetMetaDataNum(SmfMovie movie, SmfTrackHandle track, s32 *num);
s32 smf_ApPs_GetMetaDataHndlByIndex(SmfMovie movie, SmfTrackHandle track, u32 index, SmfMetaDataHandle *handle,
    u32 *type, u16 *language, u16 *encoding, u16 *size);
s32 smf_ApPs_GetMetaData(SmfMetaDataHandle handle, u32 offset, u32 size, void *buf);
/* Set the debug level and the callbacks of mp4msv. */
void mp4msvSetConfigParam(u32 arg0, const u32 *config);
void mp4msv_9CA13D1A(u32 arg0, const void *const *functions);


/* The callbacks of the application, with the gp to call them with. */
typedef struct {
    void *handle; // 0
    s64 (*tell)(void *handle); // 4
    s64 (*seek)(void *handle, s64 offset, s32 whence); // 8
    s32 (*read)(void *handle, void *buf, SceSize size); // 12
    SceMp4 *mp4; // 16
    u32 tellGp; // 20
    u32 seekGp; // 24
    u32 readGp; // 28
} Mp4Callbacks;

/* A file read through the callbacks, one block at a time. */
typedef struct {
    s64 start; // 0: position of the buffered block
    Mp4Callbacks callbacks; // 8
    u8 *buf; // 40
    s32 bufSize; // 44
    s32 validSize; // 48
    u32 buffered; // 52
} Mp4Cache; // size: 56

/* The file object given to mp4msv. */
typedef struct {
    s64 pos; // 0
    u32 unk8;
    u32 size; // 12
    Mp4Cache *cache; // 16
    u32 unk20;
    Mp4Cache cacheData; // 24
} Mp4Io; // size: 80

struct SceMp4Context {
    u32 magic; // 0
    SmfMovie movie; // 4
    Mp4Io io; // 8
    void *readBuf; // 88
    u32 msnvBrand; // 92
    u32 hasAac; // 96
    u32 hasAvc; // 100
    SmfAudioProfileInfo audioProfile; // 104
    SmfVideoProfileInfo videoProfile; // 136
    u32 numTracks; // 176
    u32 timeScale; // 180
    u32 duration; // 184
    SceLwMutex *dataMutex; // 188
    SceLwMutex *sampleBufMutex; // 192
    SceLwMutex dataMutexWork; // 196
    SceLwMutex sampleBufMutexWork; // 228
    u32 unk260;
}; // size: 264

typedef s32 (*Mp4ReadFunc)(void *dst, s64 offset, s32 size, void *arg);

/* A ring buffer of elements. */
typedef struct {
    u32 capacity; // 0, in elements
    u32 readPos; // 4
    u32 writePos; // 8
    u32 used; // 12
    u32 elemSize; // 16
    u8 *buf; // 20
    Mp4ReadFunc read; // 24
    void *readArg; // 28
    u32 unk32;
    SceMp4 *mp4; // 36
} Mp4Ring; // size: 40

/* What is queued for every sample in the sample buffer. */
typedef struct {
    u32 sample; // 0
    u32 pts; // 4, in 90 kHz units
    u32 dts; // 8
    u32 duration; // 12
    u32 mediaDts; // 16, in the time scale of the track
    u32 mediaPts; // 20
    SmfSampleInfo info; // 24
} Mp4Sample; // size: 64

typedef struct {
    u32 sampleRate; // 0
    u16 numChannels; // 4
    u16 unk6;
} Mp4AacDesc;

typedef struct {
    SmfSampleDesHandle sampleDes; // 0
    u8 *sps; // 4
    u8 *pps; // 8
    u32 spsSize; // 12
    u32 ppsSize; // 16
    u32 nalLengthSize; // 20: lengthSizeMinusOne
} Mp4AvcDesc; // size: 24

typedef struct {
    union {
        Mp4AacDesc *aac;
        Mp4AvcDesc *avc;
    } cur; // 0
    u32 count; // 4
    union {
        Mp4AacDesc aac;
        Mp4AvcDesc avc[SCE_MP4_MAX_AVC_DESC];
    } entry; // 8
} Mp4DescTable;

typedef struct {
    u32 maxSamples; // 0
    u32 avgSampleSize; // 4
    u32 maxSampleSize; // 8
    u8 *dataBuf; // 12
    u32 dataBufSize; // 16
    u8 *sampleBuf; // 20
    u32 sampleBufSize; // 24
    Mp4Ring data; // 28
    Mp4Ring samples; // 68
    Mp4Cache *cache; // 108
    Mp4Cache cacheData; // 112
} Mp4SampleBuf; // size: 168

typedef struct {
    SceMp4Callbacks callbacks; // 0
    SceMp4 *mp4; // 16
    u32 unk20[3];
    SmfTrackHandle handle; // 32
    u32 curSample; // 36
    u32 timeScale; // 40
    u32 duration; // 44
    u32 numSamples; // 48
    Mp4DescTable *descTable; // 52
    Mp4SampleBuf *sampleBuf; // 56
    u32 type; // 60
    u32 unk64;
    void *buf; // 68
    Mp4SampleBuf sampleBufData; // 72
    Mp4DescTable descTableData; // 240
    u8 paramSets[SCE_MP4_PARAM_SET_SIZE]; // 2648
} Mp4Track; // size: 6744

/* The parameter sets and the data of an AVC sample, for mp4PacketizeAvcNal(). */
typedef struct {
    u8 *sps; // 0
    u32 spsSize; // 4
    u8 *pps; // 8
    u32 ppsSize; // 12
    u32 nalPrefixSize; // 16
    SceMpegBasePESpacket *data; // 20: here the size is the length of the segment at src
    u32 flags; // 24: 1 = SPS, 2 = PPS
} Mp4AvcPacket;

/* State of the copy of an access unit through the DMA. */
typedef struct {
    const u8 *src; // 0
    u8 *dst; // 4
    u32 size; // 8
    u32 done; // 12
    u32 numPackets; // 16
    u32 maxPackets; // 20
    u32 *packetList; // 24: the maximum number of packets, followed by the packets
} Mp4Pes;

typedef struct {
    u32 maxPackets;
    SceMpegBasePESpacket packets[100];
} Mp4PesList;

/* The operations mp4SgListTraverse() applies to a list of segments. */
typedef struct {
    void (*emit)(void *addr, u32 size, void *arg); // 0
    void (*finish)(void *arg); // 4
    void (*next)(void *arg); // 8
    void *arg; // 12
} Mp4SgOps;

typedef struct {
    SceMpegBasePESpacket *cur; // 0
    Mp4Pes *pes; // 4
} Mp4SgBuild;

/* The heap the objects of the library are allocated from: segments from a fixed pool each, managed in 8 byte units. */
typedef struct Mp4Block {
    struct Mp4Block *next; // 0: the arena for an allocated block
    s32 units; // 4
} Mp4Block;

typedef struct {
    u32 magic; // 0: address of the arena - 1
    SceUID fpl; // 4: of the segment (grown segments only)
    u32 size; // 8
    u32 usedUnits; // 12
    u32 unk16;
    Mp4Block *rover; // 20
} Mp4Arena; // followed by the blocks

typedef struct Mp4Segment {
    struct Mp4Segment *next; // 0
    struct Mp4Segment *prev; // 4
    Mp4Arena arena; // 8
} Mp4Segment;

typedef struct {
    u32 magic; // 0: address of the heap + 1
    SceUID fpl; // 4
    u32 flags; // 8: segment size, or 0 to not grow, plus 1 for high memory
    char name[32]; // 12
    u32 size; // 44
    u32 numAllocs; // 48
    u32 numSegments; // 52
    SceLwMutex mutex; // 56
    Mp4Segment *next; // 88: the list head doubles as the first segment
    Mp4Segment *prev; // 92
    Mp4Arena arena; // 96
} Mp4Heap;

/* One AAC decoder. */
typedef struct {
    SceAudiocodecCodec codec; // 0
    u32 unk108[5];
    s32 state; // 128
    u32 unk132;
    u8 work[SCE_MP4_AAC_WORK_SIZE]; // 136
    u8 unk102312[24];
} Mp4AacSlot; // size: 102336

typedef struct {
    u32 magic; // 0
    u32 version; // 4
    Mp4Heap *heap; // 8
    u32 heapSize; // 12
    u32 mutexFlags; // 16
    SceLwMutex mutex; // 20
    SceLwMutex aacMutex; // 52
} Mp4State;

#endif /* LIBMP4_INT_H */
