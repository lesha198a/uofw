/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * libmp4: registers the AVC and AAC tracks of MP4 files parsed by mp4msv, buffers their samples, turns them into
 * access units (H.264 in the Annex B format) and decodes the AAC ones.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2, sys661/kernel/src/libmp4),
 * checked against and corrected for the 6.60 module.
 */

#include <common_imp.h>
#include <interruptman.h>
#include <iofilemgr_kernel.h>
#include <modulemgr_user.h>
#include <sysmem_utils_kernel.h>
#include <threadman_kernel.h>
#include <threadman_user.h>
#include <usersystemlib_kernel.h>

#include "libmp4_int.h"

SCE_MODULE_INFO("sceMp4_library", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 1);
SCE_SDK_VERSION(SDK_VERSION);

#define MP4_CHECK_STACK(size) \
    do { \
        if (_sceKernelCheckThreadStack() < (size)) \
            return SCE_MP4_ERROR_STACK_OVERFLOW; \
    } while (0)

static s32 mp4ValidateHandle(SceMp4 *mp4);
static s32 mp4CreateInternal(SceMp4 *mp4, const SceMp4Callbacks *callbacks, void *readBuf, s32 readBufSize);
static s32 mp4DeleteInternal(SceMp4 *mp4);
static s32 mp4GetMovieInfoInternal(SceMp4 *mp4, SceMp4MovieInfo *info);
static s32 mp4SampleBufConstructInternal(SceMp4 *mp4, Mp4Track *track, void *buf, s32 bufSize, s32 maxSamples,
    s32 avgSampleSize, s32 maxSampleSize, s32 readBufSize);
static s32 mp4SampleBufAvailableInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track, s32 *samples,
    s32 *bytes);
static s32 mp4GetSampleNumWithTsInternal(SceMp4 *mp4, Mp4Track *track, const u32 *timeStamp);
static s32 mp4SearchSyncSampleInternal(SceMp4 *mp4, Mp4Track *track, s32 direction, s32 sample);
static s32 mp4GetEditListInternal(SceMp4 *mp4, Mp4Track *track, SceMp4EditListEntry *entries, s32 maxEntries);
static s32 mp4GetAvcTrackInfoInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track, SceMp4AvcTrackInfo *info);
static s32 mp4GetAacTrackInfoInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track, SceMp4AacTrackInfo *info);
static s32 mp4RegistTrackInternal(SceMp4 *mp4, u32 type, s32 index, const SceMp4Callbacks *callbacks, Mp4Track *track);
static s32 mp4SampleBufPutInternal(SceMp4 *mp4, Mp4Track *track, s32 maxSamples);
static s32 mp4GetAvcAuInternal(SceMp4 *mp4, Mp4Track *track, SceMpegAu *au, SceMp4SampleInfo *outInfo);
static s32 mp4GetAacAuInternal(SceMp4 *mp4, Mp4Track *track, SceMpegAu *au, SceMp4SampleInfo *outInfo);
static s32 mp4ConvertSampleInfo(const Mp4Sample *sample, SceMp4SampleInfo *info);
static s32 mp4CheckSampleIndex(Mp4Track *track, u32 sample);
static s32 mp4AdvanceSampleIndex(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track, s32 force);
static s32 mp4GetSampleInfoInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track, s32 index,
    SceMp4SampleInfo *info);
static s32 mp4FetchSampleMeta(Mp4Track *track, s32 index, Mp4Sample *sample);
static s32 mp4AssembleAvcAu(SceMp4 *mp4, Mp4Track *track, const Mp4Sample *sample, Mp4AvcPacket *packet,
    SceMpegBasePESpacket *data, SceMpegAu *au);
static s32 mp4AssembleAacAu(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track __attribute__((unused)),
    const Mp4Sample *sample, const SceMpegBasePESpacket *data, SceMpegAu *au);
static s32 mp4GetAvcParamSetInternal(SceMp4 *mp4, Mp4Track *track, s32 index, SceMp4AvcParamSet *paramSet);
static s32 mp4GetAvcAuDirectInternal(SceMp4 *mp4, Mp4Track *track, s32 index, void *esBuf, SceSize esSize,
    SceMpegAu *au);
static SceLwMutex *mp4GetDataMutex(SceMp4 *mp4);
static SceLwMutex *mp4GetSampleBufMutex(SceMp4 *mp4);
static s32 mp4InitAuInternal(SceMp4 *mp4 __attribute__((unused)), s32 esBuf, SceMpegAu *au);
static s32 mp4CountTracksInternal(SceMp4 *mp4, u32 type);
static s32 mp4QuerySampleBufSizeInternal(SceMp4 *mp4 __attribute__((unused)), s32 maxSamples, s32 avgSampleSize,
    s32 maxSampleSize, s32 readBufSize);
static s32 mp4SampleBufDestructInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track);
static s32 mp4SampleBufFlushInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track);
static s32 mp4GetEditListCountInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track);
static s32 mp4UnregistTrackInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track __attribute__((unused)));
static s32 mp4PutSampleNumInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track, u32 sample);
static s32 mp4GetSampleNumInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track);
static s32 mp4GetAacAuDirectInternal(SceMp4 *mp4, Mp4Track *track, s32 index, void *esBuf, SceSize esSize,
    SceMpegAu *au);
static s32 mp4FindTrackByType(SceMp4 *mp4, u32 type, s32 index, u32 *outCount, Mp4Track *track);
static s32 mp4ParseAacDescriptors(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track);
static s32 mp4ParseAvcDescriptors(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track);
static s32 mp4LookupAvcParamSet(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track, const Mp4Sample *sample,
    Mp4AvcPacket *packet);
static void mp4InitCallbackBundle(Mp4Callbacks *dst, const Mp4Callbacks *src);
static s32 mp4IoSeek(Mp4Io *io, s64 offset, s16 whence);
static s32 mp4IoReadBE(u8 *dst, u32 size, Mp4Io *io);
static void *mp4Alloc(u32 size);
static s32 mp4Free(void *ptr);
static void *mp4GetGlobalCopyCtx(SceMp4 *mp4);
static s64 mp4CbTell(Mp4Callbacks *callbacks);
static s32 mp4CbRead(Mp4Callbacks *callbacks, void *buf, SceSize size);
static s64 mp4CbSeek(Mp4Callbacks *callbacks, s64 offset, s32 whence);
static void *mp4MemcpyWrap(void *dst, const void *src, SceSize size);
static s32 mp4IoOpen(void);
static s32 mp4IoClose(void);
static s64 mp4IoTell(Mp4Io *io);
static s64 mp4IoGetSize(Mp4Io *io);
static s32 mp4IoRead(void *dst, s32 size, Mp4Io *io);
static void *mp4MemAllocCb(u32 size);
static void *mp4MemCallocCb(u32 size);
static s32 mp4MemFreeCb(void *ptr);
static void *mp4MemCopyCb(void *dst, SceSize dstSize, const void *src, SceSize size);
static void *mp4MemSetCb(void *dst, s32 val, SceSize size);
static s32 mp4StrCmpWrap(const char *lhs, const char *rhs);
static s32 mp4StrLenCb(const u8 *str);
static s32 mp4SgListTotalSize(const SceMpegBasePESpacket *list);
static s32 mp4PacketizeAvcNal(const Mp4AvcPacket *packet, SceMpegAu *au);
static s32 mp4SgListInit(SceMpegBasePESpacket *list, s32 count);
static s32 mp4SetCopyFn(void *(*copy)(void *dst, const void *src, SceSize size));
static s32 mp4SgListTraverse(const SceMpegBasePESpacket *list, s32 offset, s32 size, const Mp4SgOps *ops);
static void mp4SgBuildEmit(void *addr, u32 size, void *arg);
static void mp4SgBuildFinish(void *arg);
static void mp4SgBuildNext(void *arg);
static void mp4SgCopyEmit(void *addr, u32 size, void *arg);
static void mp4SgNoop1(void *arg __attribute__((unused)));
static void mp4SgNoop2(void *arg __attribute__((unused)));
static s32 mp4PesFlushLli(Mp4Pes *pes, SceMpegAu *au);
static s32 mp4PesAppendData(Mp4Pes *pes, const void *src, s32 size, s32 maxSize, SceMpegAu *au);
static s32 mp4PesFlushDcacheChain(const SceMpegBasePESpacket *list);
static s32 mp4PesQueueLliEntries(Mp4Pes *pes);
static s32 mp4CacheInit(Mp4Cache *cache, const void *callbacks, void *buf, s32 bufSize, u32 buffered);
static s32 mp4CacheTerm(Mp4Cache *cache);
static s32 mp4CacheReadDispatch(void *dst, s64 offset, s32 size, void *arg);
static s32 mp4IoCtxInit(Mp4Io *io, const Mp4Callbacks *callbacks, void *buf, s32 bufSize, u32 buffered);
static s32 mp4IoCtxTerm(Mp4Io *io);
static s32 mp4CacheReadBuffered(u8 *dst, s64 offset, s32 size, Mp4Cache *cache);
static s32 mp4CbGetFileSize(Mp4Callbacks *callbacks);
static s32 mp4RingPeekSg(Mp4Ring *ring, s32 count, SceMpegBasePESpacket *list);
static s32 mp4RingRead(Mp4Ring *ring, s32 count, u8 *dst, s32 advance);
static s32 mp4RingFillFromCb(Mp4Ring *ring, s64 offset, s32 count);
static s32 mp4RingWrite(Mp4Ring *ring, s32 count, const u8 *src);
static s32 mp4RingInit(SceMp4 *mp4, Mp4Ring *ring, u32 elemSize, u32 capacity, u8 *buf, Mp4ReadFunc read,
    void *readArg);
static s32 mp4RingTerm(Mp4Ring *ring __attribute__((unused)));
static s32 mp4RingGetUsed(const Mp4Ring *ring);
static s32 mp4RingReset(Mp4Ring *ring);
static s32 mp4RingGetFree(const Mp4Ring *ring);
static s32 mp4RingConsume(Mp4Ring *ring, s32 count, u8 *dst, s32 advance);
static s32 mp4AacTermPool(void);
static s32 mp4AacReleaseSlot(s32 id);
static s32 mp4AacInitResourceWrap(s32 count);
static s32 mp4AacTermResourceWrap(void);
static s32 mp4AacOpenSlot(s32 *id, s32 sampleRate);
static s32 mp4AacCloseSlot(const s32 *id);
static s32 mp4AacDecodeSlotWrap(s32 *id, const SceMpegAu *au, void *pcm, s32 reinit, s32 sampleRate);
static s32 mp4AacInitPool(s32 count);
static s32 mp4AacAcquireSlot(s32 sampleRate);
static s32 mp4AacDecodeFrame(s32 id, const SceMpegAu *au, void *pcm);
static s32 mp4AacInitCodecSlot(s32 id, s32 sampleRate);
static s32 mp4DeleteGlobalMutexes(void);
static s32 mp4DeleteLwMutex(SceLwMutex *mutex);
static s32 mp4CreateGlobalMutexes(void);
static s32 mp4CreateLwMutex(SceLwMutex *mutex, const char *name, s32 initCount);
static s32 mp4LockLwMutex(SceLwMutex *mutex);
static s32 mp4UnlockLwMutex(SceLwMutex *mutex);
static s32 mp4IsInitialized(void);
static s32 mp4InitHeap(u32 size);
static s32 mp4TermHeap(void);
static void *mp4HeapAllocWrap(Mp4Heap *heap, u32 size);
static s32 mp4HeapFreeWrap(Mp4Heap *heap, void *ptr);
static s32 mp4GetMetaCountInternal(SceMp4 *mp4, Mp4Track *track);
static s32 mp4GetMetaInfoInternal(SceMp4 *mp4, Mp4Track *track, s32 index, SmfMetaDataHandle *handle,
    SceMp4MetaDataInfo *info);
static s32 mp4GetMetaDataInternal(SceMp4 *mp4, Mp4Track *track, s32 index, void *buf, s32 size);
static s32 mp4StrCmp(const char *lhs, const char *rhs);
static u32 mp4ReadBeUint(const u8 *p, s32 size);
static Mp4Heap *mp4UserHeapCreate(const char *name, u32 size, u32 attr, void *option __attribute__((unused)));
static s32 mp4UserHeapDelete(Mp4Heap *heap);
static void *mp4UserHeapAllocOpt(Mp4Heap *heap, u32 size, const u32 *option);
static s32 mp4UserHeapFree(Mp4Heap *heap, void *ptr);
static void *mp4UserHeapAlloc(Mp4Heap *heap, u32 size);
static void *mp4BlockAlloc(Mp4Arena *arena, u32 size, u32 align);
static s32 mp4BlockFree(Mp4Arena *arena, void *ptr);
static void mp4BlockInit(Mp4Arena *arena, u32 size);
static s32 mp4BlockIsEmpty(const Mp4Arena *arena);

/* Globals */
static s32 g_mp4AacFpl = -1; // 0x7BC0
static const u32 g_mp4SgCount = 2; // 0x7B84
static const u8 g_mp4StartCode[4] = { 0, 0, 0, 1 }; // 0x7B88
static Mp4State g_mp4; // 0x7C00
static void *(*g_mp4CopyFn)(void *dst, const void *src, SceSize size); // 0x7C80
static Mp4PesList g_mp4PesList; // 0x7C84
static Mp4AacSlot *g_mp4AacSlots; // 0x82C8
static s32 g_mp4AacNumSlots; // 0x82CC
static s32 g_mp4HeapCount; // 0x82D0

/* The functions mp4msv is given. */
typedef struct {
    const void *func[32];
} Mp4MsvFunctions;

typedef struct {
    u32 mode[2][32];
} Mp4MsvConfig;

static Mp4MsvFunctions g_mp4MsvFunctions = { // 0x7894
    { mp4IoOpen, mp4IoClose, mp4IoTell, mp4IoSeek, mp4IoGetSize, mp4IoRead, mp4IoReadBE, mp4MemAllocCb,
      mp4MemCallocCb, mp4MemFreeCb, mp4MemCopyCb, mp4MemSetCb, NULL, NULL, mp4StrCmpWrap, NULL, mp4StrLenCb }
};

static Mp4MsvConfig g_mp4MsvConfig = { // 0x7914
    { { 100, 1, 1, 3 }, { 500, 1, 1, 3 } }
};

/* Subroutine mp4ValidateHandle - Address 0x000005D4 */
static s32 mp4ValidateHandle(SceMp4 *mp4)
{
    u32 *context;

    if (mp4 == NULL)
        return SCE_MP4_ERROR_INVALID_VALUE;

    context = (u32 *)*mp4;
    if (context == NULL)
        return SCE_MP4_ERROR_NOT_INITIALIZED;
    if ((u32)context < (u32)g_mp4.heap || (u32)context >= (u32)g_mp4.heap + g_mp4.heapSize)
        return SCE_MP4_ERROR_NOT_INITIALIZED;
    if (*context != SCE_MP4_CONTEXT_MAGIC)
        return SCE_MP4_ERROR_NOT_INITIALIZED;

    return 0;
}

/* Subroutine mp4CreateInternal - Address 0x00000640 */
static s32 mp4CreateInternal(SceMp4 *mp4, const SceMp4Callbacks *callbacks, void *readBuf, s32 readBufSize)
{
    Mp4Callbacks cb;
    u8 property[4];
    u8 fileProfile[12];
    struct SceMp4Context *context;
    s32 ret;
    s32 res;
    u8 buffered = 0;

    mp4GetGlobalCopyCtx(mp4);
    if (readBufSize < 1024)
        return SCE_MP4_ERROR_INVALID_VALUE;

    context = mp4Alloc(sizeof(struct SceMp4Context));
    *mp4 = context;
    if (context == NULL)
        return SCE_MP4_ERROR_NO_MEMORY;

    context->dataMutex = NULL;
    context->sampleBufMutex = NULL;

    ret = mp4CreateLwMutex(&context->dataMutexWork, "SceMp4Data", 0);
    if (ret < 0)
        goto errorMutex;
    context->dataMutex = &context->dataMutexWork;

    ret = mp4CreateLwMutex(&context->sampleBufMutexWork, "SceMp4SampleBuf", 0);
    if (ret < 0)
        goto errorMutex;
    context->sampleBufMutex = &context->sampleBufMutexWork;

    if (readBufSize != 0) {
        context->readBuf = readBuf;
        buffered = 1;
        if (readBuf == NULL) {
            ret = SCE_MP4_ERROR_INVALID_VALUE;
            goto errorMutex;
        }
    }

    ret = SCE_MP4_ERROR_NO_MEMORY;
    mp4LockLwMutex((*mp4)->dataMutex);
    cb.handle = callbacks->handle;
    cb.tell = callbacks->tell;
    cb.seek = callbacks->seek;
    cb.read = callbacks->read;
    cb.mp4 = mp4;
    mp4IoCtxInit(&context->io, &cb, context->readBuf, readBufSize, buffered);

    if (smf_ApCm_NewMovie(&context->movie) != 0)
        goto errorIo;

    ret = SCE_MP4_ERROR_INVALID_VALUE;
    if (smf_ApCm_SetFileDescriptor(context->movie, &context->io) != 0)
        goto errorMovie;

    smf_ApPs_ReadFileProperty(context->movie, property);
    smf_ApPl_IsCompatibleBrand(context->movie, SMF_BRAND_MSNV, &context->msnvBrand);

    res = smf_ApPs_GetFileProfileInfo(context->movie, fileProfile);
    if (res != 0 && (res < 0 || (u32)(res - 0x2002) >= 2))
        goto errorMovie;

    res = smf_ApPs_GetVideoProfileInfo(context->movie, 1, &context->videoProfile);
    if (res != 0) {
        if (res < 0 || (u32)(res - 0x2002) >= 2)
            goto errorMovie;
        context->hasAvc = 0;
    } else {
        context->hasAvc = (context->videoProfile.format == SMF_TYPE_AVC1);
    }

    res = smf_ApPs_GetAudioProfileInfo(context->movie, 1, &context->audioProfile);
    if (res != 0) {
        if (res < 0 || (u32)(res - 0x2002) >= 2)
            goto errorMovie;
        context->hasAac = 0;
    } else {
        context->hasAac = (context->audioProfile.format == SMF_TYPE_MP4A);
    }

    res = smf_ApPs_ReadMovieRes_M(context->movie, property, 3);
    if (res != 0) {
        ret = (res == 0x2003) ? SCE_MP4_ERROR_BAD_DATA : SCE_MP4_ERROR_INVALID_VALUE;
        goto errorMovie;
    }

    res = smf_ApPl_InitPlayStatus(context->movie);
    if (res == 1) {
        ret = SCE_MP4_ERROR_NO_MEMORY;
        goto errorMovie;
    }
    if (res != 0) {
        ret = (res == 0x2003) ? SCE_MP4_ERROR_BAD_DATA : SCE_MP4_ERROR_INVALID_VALUE;
        goto errorMovie;
    }

    res = smf_ApPs_GetTrackNum(context->movie, &context->numTracks);
    if (res == 0)
        res = smf_ApPs_GetMovieTimeScale(context->movie, &context->timeScale);
    if (res != 0) {
        ret = (res == 0x2003) ? SCE_MP4_ERROR_BAD_DATA : SCE_MP4_ERROR_INVALID_VALUE;
        goto errorMovie;
    }

    res = smf_ApPs_GetMovieDuration(context->movie, &context->duration);
    if (res == 0) {
        context->magic = SCE_MP4_CONTEXT_MAGIC;
        mp4UnlockLwMutex((*mp4)->dataMutex);
        return 0;
    }
    switch (res) {
    case 1:
        ret = SCE_MP4_ERROR_NO_MEMORY;
        break;
    case 2:
        ret = SCE_MP4_ERROR_IO_FAILED;
        break;
    case 8:
        ret = SCE_MP4_ERROR_END_OF_TRACK;
        break;
    case 0x2003:
        ret = SCE_MP4_ERROR_BAD_DATA;
        break;
    default:
        ret = SCE_MP4_ERROR_INVALID_VALUE;
        break;
    }

errorMovie:
    smf_ApCm_DeleteMovie(context->movie);
errorIo:
    mp4UnlockLwMutex((*mp4)->dataMutex);
    mp4IoCtxTerm(&context->io);
errorMutex:
    if (context->sampleBufMutex != NULL) {
        mp4DeleteLwMutex(context->sampleBufMutex);
        context->sampleBufMutex = NULL;
    }
    if (context->dataMutex != NULL) {
        mp4DeleteLwMutex(context->dataMutex);
        context->dataMutex = NULL;
    }
    mp4Free(*mp4);
    *mp4 = NULL;

    return ret;
}

/* Subroutine mp4DeleteInternal - Address 0x00000A20 */
static s32 mp4DeleteInternal(SceMp4 *mp4)
{
    struct SceMp4Context *context = *mp4;
    s32 ret = SCE_MP4_ERROR_INVALID_VALUE;

    mp4GetGlobalCopyCtx(mp4);
    context->magic = 0;
    mp4IoCtxTerm(&context->io);
    if (smf_ApCm_DeleteMovie(context->movie) == 0)
        ret = 0;
    if (context->sampleBufMutex != NULL) {
        mp4DeleteLwMutex(context->sampleBufMutex);
        context->sampleBufMutex = NULL;
    }
    if (context->dataMutex != NULL) {
        mp4DeleteLwMutex(context->dataMutex);
        context->dataMutex = NULL;
    }
    context->magic = 0;
    mp4Free(*mp4);
    *mp4 = NULL;

    return ret;
}

/* Subroutine mp4GetMovieInfoInternal - Address 0x00000AC4 */
static s32 mp4GetMovieInfoInternal(SceMp4 *mp4, SceMp4MovieInfo *info)
{
    struct SceMp4Context *context = *mp4;
    u32 duration;
    s32 res;

    if (info == NULL)
        return SCE_MP4_ERROR_INVALID_VALUE;

    res = smf_ApCm_ChangeTimeScale(context->duration, context->timeScale, 90000, &duration);
    info->numTracks = (u16)context->numTracks;
    info->durationMsb = 0;
    info->duration = duration;

    return (res == 0) ? 0 : SCE_MP4_ERROR_END_OF_TRACK;
}

/* Subroutine mp4SampleBufConstructInternal - Address 0x00000B38 */
static s32 mp4SampleBufConstructInternal(SceMp4 *mp4, Mp4Track *track, void *buf, s32 bufSize, s32 maxSamples,
    s32 avgSampleSize, s32 maxSampleSize, s32 readBufSize)
{
    u8 *sampleBuf;
    u8 *dataBuf;
    s32 dataSize;
    s32 size;
    s32 ret;

    mp4GetGlobalCopyCtx(mp4);
    sampleBuf = (u8 *)UPALIGN64((u32)buf);
    dataBuf = sampleBuf + maxSamples * sizeof(Mp4Sample);
    dataSize = pspMax(maxSamples * avgSampleSize, 2 * maxSampleSize);

    if (bufSize < maxSamples * (s32)sizeof(Mp4Sample) + dataSize + readBufSize + 256)
        return SCE_MP4_ERROR_INTERNAL;

    track->buf = buf;
    track->sampleBufData.maxSamples = maxSamples;
    track->sampleBufData.avgSampleSize = avgSampleSize;
    track->sampleBufData.maxSampleSize = maxSampleSize;
    track->sampleBufData.sampleBuf = sampleBuf;
    track->sampleBufData.sampleBufSize = maxSamples * sizeof(Mp4Sample);
    track->sampleBufData.cache = &track->sampleBufData.cacheData;

    ret = mp4RingInit(mp4, &track->sampleBufData.samples, sizeof(Mp4Sample), maxSamples, sampleBuf, NULL, NULL);
    if (ret < 0)
        return ret;

    size = pspMax((s32)(track->sampleBufData.maxSamples * track->sampleBufData.avgSampleSize),
        (s32)(2 * track->sampleBufData.maxSampleSize));
    track->sampleBufData.dataBuf = dataBuf;
    track->sampleBufData.dataBufSize = size;

    if (readBufSize < 1024)
        return SCE_MP4_ERROR_INVALID_VALUE;

    mp4CacheInit(track->sampleBufData.cache, &track->callbacks, dataBuf + UPALIGN64(size), readBufSize,
        readBufSize != 0);
    ret = mp4RingInit(mp4, &track->sampleBufData.data, 1, track->sampleBufData.dataBufSize,
        track->sampleBufData.dataBuf, mp4CacheReadDispatch, track->sampleBufData.cache);
    if (ret < 0) {
        mp4RingTerm(&track->sampleBufData.samples);
        return ret;
    }
    track->sampleBuf = &track->sampleBufData;

    return ret;
}

/* Subroutine mp4SampleBufAvailableInternal - Address 0x00000CF4 */
static s32 mp4SampleBufAvailableInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track, s32 *samples,
    s32 *bytes)
{
    Mp4SampleBuf *sampleBuf = track->sampleBuf;
    s32 freeSamples;
    s32 freeBytes;
    s32 ret;

    freeSamples = mp4RingGetFree(&sampleBuf->samples);
    freeBytes = mp4RingGetFree(&sampleBuf->data);
    ret = (freeBytes < 0) ? SCE_MP4_ERROR_INTERNAL : 0;
    if (freeSamples < 0)
        ret = SCE_MP4_ERROR_INTERNAL;
    if (samples != NULL)
        *samples = freeSamples;
    if (bytes != NULL)
        *bytes = freeBytes;

    return ret;
}

/* Subroutine mp4GetSampleNumWithTsInternal - Address 0x00000D80 */
static s32 mp4GetSampleNumWithTsInternal(SceMp4 *mp4, Mp4Track *track, const u32 *timeStamp)
{
    u32 time;
    s32 sample;
    u32 outTime;
    u32 outFlag;
    s32 res;

    if (mp4 == NULL || track == NULL || timeStamp == NULL)
        return SCE_MP4_ERROR_INVALID_VALUE;

    if (smf_ApCm_ChangeTimeScale(timeStamp[1], 90000, track->timeScale, &time) != 0)
        return SCE_MP4_ERROR_END_OF_TRACK;

    res = smf_ApPl_GetSampleNoByTime(track->handle, time, &sample, 1, &outTime, &outFlag);
    if (sample == 0)
        res = 8;

    switch (res) {
    case 0:
        return sample - 1;
    case 1:
        return SCE_MP4_ERROR_NO_MEMORY;
    case 2:
        return SCE_MP4_ERROR_IO_FAILED;
    case 8:
    case 0x2005:
        return SCE_MP4_ERROR_END_OF_TRACK;
    case 0x2003:
        return SCE_MP4_ERROR_BAD_DATA;
    case 0x2009:
        return SCE_MP4_ERROR_INTERNAL;
    default:
        return SCE_MP4_ERROR_INVALID_VALUE;
    }
}

/* Subroutine mp4SearchSyncSampleInternal - Address 0x00000E94 */
static s32 mp4SearchSyncSampleInternal(SceMp4 *mp4, Mp4Track *track, s32 direction, s32 sample)
{
    s32 outSample;
    u8 info[12];
    s32 msvDirection;
    s32 res;

    if (mp4 == NULL || track == NULL)
        return SCE_MP4_ERROR_INVALID_VALUE;

    if (direction == 0)
        msvDirection = 0;
    else if (direction == 1)
        msvDirection = 1;
    else
        return SCE_MP4_ERROR_INVALID_VALUE;

    res = smf_ApPl_SchSyncSampleNo(track->handle, sample + 1, msvDirection, &outSample, info);
    if (outSample == 0)
        res = 8;

    switch (res) {
    case 0:
        return outSample - 1;
    case 1:
        return SCE_MP4_ERROR_NO_MEMORY;
    case 2:
        return SCE_MP4_ERROR_IO_FAILED;
    case 8:
    case 0x2009:
        return SCE_MP4_ERROR_END_OF_TRACK;
    case 0x2003:
        return SCE_MP4_ERROR_BAD_DATA;
    case 0x2008:
        return SCE_MP4_ERROR_BUFFER_EMPTY;
    default:
        return SCE_MP4_ERROR_INVALID_VALUE;
    }
}

/* Subroutine mp4GetEditListInternal - Address 0x00000F94 */
static s32 mp4GetEditListInternal(SceMp4 *mp4, Mp4Track *track, SceMp4EditListEntry *entries, s32 maxEntries)
{
    struct SceMp4Context *context = *mp4;
    s32 count;
    s32 res;
    s32 i;

    if (entries == NULL)
        return SCE_MP4_ERROR_INVALID_VALUE;

    res = smf_ApPs_GetEditListEntryNum(track->handle, &count);
    if (res != 0)
        return (res == 0x2002) ? SCE_MP4_ERROR_BAD_DATA : SCE_MP4_ERROR_INVALID_VALUE;
    if (count < 0)
        return count;
    if (maxEntries < count)
        return SCE_MP4_ERROR_INVALID_VALUE;

    for (i = 1; i <= count; i++) {
        u32 segmentDuration;
        s32 mediaTime;
        s32 mediaRate;
        u32 scaledDuration;
        u32 scaledTime;

        res = smf_ApPs_GetEditListEntry(track->handle, i, &segmentDuration, &mediaTime, &mediaRate);
        if (res != 0)
            return (res == 0x2002) ? SCE_MP4_ERROR_BAD_DATA : SCE_MP4_ERROR_INVALID_VALUE;
        if (smf_ApCm_ChangeTimeScale(segmentDuration, context->timeScale, 90000, &scaledDuration) != 0)
            return SCE_MP4_ERROR_END_OF_TRACK;
        entries->segmentDurationMsb = 0;
        entries->segmentDuration = scaledDuration;
        if (mediaTime == -1) {
            entries->mediaTimeMsb = -1;
            entries->mediaTime = -1;
        } else {
            if (smf_ApCm_ChangeTimeScale(mediaTime, track->timeScale, 90000, &scaledTime) != 0)
                return SCE_MP4_ERROR_END_OF_TRACK;
            entries->mediaTimeMsb = 0;
            entries->mediaTime = scaledTime;
        }
        entries->mediaRate = mediaRate;
        entries++;
    }

    return 0;
}

/* Subroutine mp4GetAvcTrackInfoInternal - Address 0x00001114 */
static s32 mp4GetAvcTrackInfoInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track, SceMp4AvcTrackInfo *info)
{
    u32 duration;

    if (!(track->type & SCE_MP4_TRACK_TYPE_AVC) || info == NULL)
        return SCE_MP4_ERROR_INVALID_VALUE;

    info->numSamples = track->numSamples;
    if (smf_ApCm_ChangeTimeScale(track->duration, track->timeScale, 90000, &duration) == 0) {
        info->durationMsb = 0;
        info->duration = duration;
    }

    return 0;
}

/* Subroutine mp4GetAacTrackInfoInternal - Address 0x00001190 */
static s32 mp4GetAacTrackInfoInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track, SceMp4AacTrackInfo *info)
{
    Mp4AacDesc *desc;
    u32 duration;

    if (!(track->type & SCE_MP4_TRACK_TYPE_AAC))
        return SCE_MP4_ERROR_INVALID_VALUE;
    desc = track->descTable->cur.aac;
    if (desc == NULL || info == NULL)
        return SCE_MP4_ERROR_INVALID_VALUE;

    info->numSamples = track->numSamples;
    info->sampleRate = desc->sampleRate;
    info->numChannels = desc->numChannels;
    if (smf_ApCm_ChangeTimeScale(track->duration, track->timeScale, 90000, &duration) == 0) {
        info->durationMsb = 0;
        info->duration = duration;
    }

    return 0;
}

/* Subroutine mp4RegistTrackInternal - Address 0x00001230 */
static s32 mp4RegistTrackInternal(SceMp4 *mp4, u32 type, s32 index, const SceMp4Callbacks *callbacks, Mp4Track *track)
{
    u32 count;
    s32 ret;
    s32 res;

    ret = mp4FindTrackByType(mp4, type, index, &count, track);
    if (ret != 0 || (s32)count - 1 < index)
        return SCE_MP4_ERROR_END_OF_TRACK;

    res = smf_ApPs_GetMediaTimeScale(track->handle, &track->timeScale);
    if (res != 0)
        return (res == 0x2003) ? SCE_MP4_ERROR_BAD_DATA : SCE_MP4_ERROR_INVALID_VALUE;

    res = smf_ApPs_GetMediaDuration(track->handle, &track->duration);
    switch (res) {
    case 0:
        break;
    case 1:
        return SCE_MP4_ERROR_NO_MEMORY;
    case 2:
        return SCE_MP4_ERROR_IO_FAILED;
    case 8:
        return SCE_MP4_ERROR_END_OF_TRACK;
    case 0x2003:
        return SCE_MP4_ERROR_BAD_DATA;
    default:
        return SCE_MP4_ERROR_INVALID_VALUE;
    }

    res = smf_ApPs_GetSampleNum(track->handle, &track->numSamples);
    switch (res) {
    case 0:
        break;
    case 1:
        return SCE_MP4_ERROR_NO_MEMORY;
    case 2:
        return SCE_MP4_ERROR_IO_FAILED;
    case 8:
        return SCE_MP4_ERROR_END_OF_TRACK;
    case 0x2003:
        return SCE_MP4_ERROR_BAD_DATA;
    default:
        return SCE_MP4_ERROR_INVALID_VALUE;
    }

    if (type & SCE_MP4_TRACK_TYPE_AVC)
        ret = mp4ParseAvcDescriptors(mp4, track);
    if (ret == 0 && (type & SCE_MP4_TRACK_TYPE_AAC))
        ret = mp4ParseAacDescriptors(mp4, track);

    track->type = type;
    track->curSample = 0;
    track->callbacks.handle = callbacks->handle;
    track->callbacks.tell = callbacks->tell;
    track->callbacks.seek = callbacks->seek;
    track->callbacks.read = callbacks->read;
    track->mp4 = mp4;
    track->sampleBuf = NULL;

    return ret;
}

/* Subroutine mp4SampleBufPutInternal - Address 0x000013F0 */
static s32 mp4SampleBufPutInternal(SceMp4 *mp4, Mp4Track *track, s32 maxSamples)
{
    Mp4Sample sample;
    SceMp4SampleInfo info;
    Mp4SampleBuf *sampleBuf = track->sampleBuf;
    s32 numSamples;
    s32 numPut = 0;
    s32 ret;

    if (sampleBuf == NULL)
        return SCE_MP4_ERROR_INVALID_VALUE;

    numSamples = pspMin(maxSamples, mp4RingGetFree(&sampleBuf->samples));
    ret = mp4CheckSampleIndex(track, track->curSample);
    if (ret < 0)
        return ret;
    numSamples = pspMin((s32)(track->numSamples - track->curSample), numSamples);

    while (numPut < numSamples) {
        ret = mp4FetchSampleMeta(track, track->curSample, &sample);
        if (ret < 0)
            return ret;
        ret = mp4ConvertSampleInfo(&sample, &info);
        if (ret < 0)
            return ret;
        if (mp4RingGetFree(&sampleBuf->data) < (s32)info.sampleSize)
            break;
        numPut++;
        ret = mp4CheckSampleIndex(track, track->curSample);
        if (ret < 0)
            return ret;
        if (mp4RingFillFromCb(&sampleBuf->data, ((s64)info.offsetHi << 32) | info.offsetLo, info.sampleSize)
            != (s32)info.sampleSize)
            return SCE_MP4_ERROR_IO_FAILED;
        if (mp4RingWrite(&sampleBuf->samples, 1, (u8 *)&sample) != 1)
            return SCE_MP4_ERROR_INTERNAL;
        ret = 0;
        mp4AdvanceSampleIndex(mp4, track, 1);
    }

    return (ret == 0) ? numPut : ret;
}

/* Subroutine mp4GetAvcAuInternal - Address 0x0000157C */
static s32 mp4GetAvcAuInternal(SceMp4 *mp4, Mp4Track *track, SceMpegAu *au, SceMp4SampleInfo *outInfo)
{
    SceMp4SampleInfo info;
    Mp4Sample sample;
    Mp4AvcPacket packet;
    SceMpegBasePESpacket data[2];
    Mp4SampleBuf *sampleBuf = track->sampleBuf;
    s32 ret;

    if (sampleBuf == NULL)
        return SCE_MP4_ERROR_INVALID_VALUE;
    if (mp4RingGetUsed(&sampleBuf->samples) == 0)
        return SCE_MP4_ERROR_BUFFER_EMPTY;
    if (mp4RingConsume(&sampleBuf->samples, 1, (u8 *)&sample, 0) != 1)
        return SCE_MP4_ERROR_INTERNAL;
    if (mp4ConvertSampleInfo(&sample, &info) < 0)
        return SCE_MP4_ERROR_INVALID_VALUE;

    mp4SgListInit(data, 2);
    mp4RingPeekSg(&sampleBuf->data, info.sampleSize, data);
    ret = mp4AssembleAvcAu(mp4, track, &sample, &packet, data, au);
    if (outInfo != NULL)
        mp4ConvertSampleInfo(&sample, outInfo);
    if (mp4RingConsume(&sampleBuf->samples, 1, NULL, 1) != 1)
        return SCE_MP4_ERROR_INTERNAL;

    return ret;
}

/* Subroutine mp4GetAacAuInternal - Address 0x000016E0 */
static s32 mp4GetAacAuInternal(SceMp4 *mp4, Mp4Track *track, SceMpegAu *au, SceMp4SampleInfo *outInfo)
{
    SceMp4SampleInfo info;
    Mp4Sample sample;
    SceMpegBasePESpacket data[2];
    Mp4SampleBuf *sampleBuf = track->sampleBuf;
    s32 ret;

    if (sampleBuf == NULL)
        return SCE_MP4_ERROR_INVALID_VALUE;
    if (mp4RingGetUsed(&sampleBuf->samples) == 0)
        return SCE_MP4_ERROR_BUFFER_EMPTY;
    if (mp4RingConsume(&sampleBuf->samples, 1, (u8 *)&sample, 0) != 1)
        return SCE_MP4_ERROR_INTERNAL;
    if (mp4ConvertSampleInfo(&sample, &info) < 0)
        return SCE_MP4_ERROR_INVALID_VALUE;

    mp4SgListInit(data, 2);
    mp4RingPeekSg(&sampleBuf->data, info.sampleSize, data);
    ret = mp4AssembleAacAu(mp4, track, &sample, data, au);
    if (outInfo != NULL)
        mp4ConvertSampleInfo(&sample, outInfo);
    if (mp4RingConsume(&sampleBuf->samples, 1, NULL, 1) != 1)
        return SCE_MP4_ERROR_INTERNAL;

    return ret;
}

/* Subroutine mp4ConvertSampleInfo - Address 0x00001840 */
static s32 mp4ConvertSampleInfo(const Mp4Sample *sample, SceMp4SampleInfo *info)
{
    info->sample = sample->sample;
    info->sampleSize = sample->info.size;
    info->offsetLo = sample->info.offsetLo;
    info->offsetHi = sample->info.offsetHi;
    info->duration = sample->duration;
    info->unk20 = sample->info.unk16;
    info->ptsMsb = 0;
    info->pts = sample->pts;
    info->dtsMsb = 0;
    info->dts = sample->dts;

    return 0;
}

/* Subroutine mp4CheckSampleIndex - Address 0x00001890 */
static s32 mp4CheckSampleIndex(Mp4Track *track, u32 sample)
{
    return (sample < track->numSamples) ? 0 : SCE_MP4_ERROR_END_OF_TRACK;
}

/* Subroutine mp4AdvanceSampleIndex - Address 0x000018A8 */
static s32 mp4AdvanceSampleIndex(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track, s32 force)
{
    u32 sample = track->curSample;

    if (force == 0 && sample >= track->numSamples - 1)
        return SCE_MP4_ERROR_END_OF_TRACK;
    track->curSample = sample + 1;

    return 0;
}

/* Subroutine mp4GetSampleInfoInternal - Address 0x000018E4 */
static s32 mp4GetSampleInfoInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track, s32 index,
    SceMp4SampleInfo *info)
{
    Mp4Sample sample;
    s32 ret;

    if (index == -1)
        index = track->curSample;
    ret = mp4FetchSampleMeta(track, index, &sample);
    if (ret >= 0)
        return mp4ConvertSampleInfo(&sample, info);

    return ret;
}

/* Subroutine mp4FetchSampleMeta - Address 0x00001950 */
static s32 mp4FetchSampleMeta(Mp4Track *track, s32 index, Mp4Sample *sample)
{
    u32 flag;
    s32 res;

    sample->sample = index;
    res = smf_ApPl_GetSampleInfo_M(track->handle, index + 1, 0, &sample->info);
    switch (res) {
    case 0:
        break;
    case 1:
        return SCE_MP4_ERROR_NO_MEMORY;
    case 2:
        return SCE_MP4_ERROR_IO_FAILED;
    case 4:
        return SCE_MP4_ERROR_INVALID_VALUE;
    case 8:
    case 0x2009:
        return SCE_MP4_ERROR_END_OF_TRACK;
    case 0x2003:
        return SCE_MP4_ERROR_BAD_DATA;
    default:
        return SCE_MP4_ERROR_INVALID_VALUE;
    }

    res = smf_ApPl_GetMediaTimeBySampleNo(track->handle, index + 1, &sample->mediaDts, &flag);
    switch (res) {
    case 0:
        break;
    case 1:
        return SCE_MP4_ERROR_NO_MEMORY;
    case 2:
        return SCE_MP4_ERROR_IO_FAILED;
    case 4:
        return SCE_MP4_ERROR_INVALID_VALUE;
    case 8:
    case 0x2009:
        return SCE_MP4_ERROR_END_OF_TRACK;
    case 0x2003:
        return SCE_MP4_ERROR_BAD_DATA;
    default:
        return SCE_MP4_ERROR_INVALID_VALUE;
    }

    sample->mediaPts = sample->mediaDts + sample->info.ctsOffset;
    if (smf_ApCm_ChangeTimeScale(sample->mediaDts, track->timeScale, 90000, &sample->dts) != 0)
        return SCE_MP4_ERROR_END_OF_TRACK;
    if (smf_ApCm_ChangeTimeScale(sample->mediaPts, track->timeScale, 90000, &sample->pts) != 0)
        return SCE_MP4_ERROR_END_OF_TRACK;
    if (smf_ApCm_ChangeTimeScale(sample->info.duration, track->timeScale, 90000, &sample->duration) != 0)
        return SCE_MP4_ERROR_END_OF_TRACK;

    return 0;
}

/* Subroutine mp4AssembleAvcAu - Address 0x00001AF8 */
static s32 mp4AssembleAvcAu(SceMp4 *mp4, Mp4Track *track, const Mp4Sample *sample, Mp4AvcPacket *packet,
    SceMpegBasePESpacket *data, SceMpegAu *au)
{
    SceMp4SampleInfo info;
    s32 ret;

    ret = mp4LookupAvcParamSet(mp4, track, sample, packet);
    if (ret != 0)
        return ret;
    packet->data = data;
    ret = mp4PacketizeAvcNal(packet, au);
    if (ret != 0)
        return ret;
    ret = mp4ConvertSampleInfo(sample, &info);
    if (ret == 0) {
        au->ptsMsb = info.ptsMsb;
        au->pts = info.pts;
        au->dtsMsb = info.dtsMsb;
        au->dts = info.dts;
    }

    return ret;
}

/* Subroutine mp4AssembleAacAu - Address 0x00001BA4 */
static s32 mp4AssembleAacAu(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track __attribute__((unused)),
    const Mp4Sample *sample, const SceMpegBasePESpacket *data, SceMpegAu *au)
{
    SceMp4SampleInfo info;
    s32 size;
    s32 offset;
    s32 ret;

    size = mp4SgListTotalSize(data);
    if (size > SCE_MP4_AAC_AU_MAX_SIZE)
        return SCE_MP4_ERROR_BAD_DATA;

    for (offset = 0; offset < size; data = data->next) {
        u32 len = data->size;
        void *dst = (u8 *)au->esBuffer + offset;

        sceKernelMemcpy(dst, data->src, len);
        sceKernelDcacheWritebackRange(dst, len);
        offset += data->size;
    }
    au->auSize = size;
    ret = mp4ConvertSampleInfo(sample, &info);
    if (ret == 0) {
        au->ptsMsb = info.ptsMsb;
        au->pts = info.pts;
        au->dtsMsb = info.dtsMsb;
        au->dts = info.dts;
    }

    return ret;
}

/* Subroutine mp4GetAvcParamSetInternal - Address 0x00001C9C */
static s32 mp4GetAvcParamSetInternal(SceMp4 *mp4, Mp4Track *track, s32 index, SceMp4AvcParamSet *paramSet)
{
    Mp4Sample sample;
    Mp4AvcPacket packet;
    s32 ret;

    if (!(track->type & SCE_MP4_TRACK_TYPE_AVC) || paramSet == NULL)
        return SCE_MP4_ERROR_INVALID_VALUE;

    ret = mp4FetchSampleMeta(track, index, &sample);
    if (ret != 0)
        return ret;
    ret = mp4LookupAvcParamSet(mp4, track, &sample, &packet);
    if (ret == 0) {
        paramSet->sps = packet.sps;
        paramSet->spsSize = packet.spsSize;
        paramSet->pps = packet.pps;
        paramSet->ppsSize = packet.ppsSize;
        paramSet->nalPrefixSize = packet.nalPrefixSize;
        paramSet->flags = packet.flags;
    }

    return ret;
}

/* Subroutine mp4GetAvcAuDirectInternal - Address 0x00001D6C */
static s32 mp4GetAvcAuDirectInternal(SceMp4 *mp4, Mp4Track *track, s32 index, void *esBuf, SceSize esSize,
    SceMpegAu *au)
{
    Mp4Sample sample;
    Mp4AvcPacket packet;
    SceMpegBasePESpacket data;
    s32 ret;

    ret = mp4FetchSampleMeta(track, index, &sample);
    if (ret != 0)
        return ret;
    data.src = esBuf;
    data.dst = NULL;
    data.next = NULL;
    data.size = esSize;

    return mp4AssembleAvcAu(mp4, track, &sample, &packet, &data, au);
}

/* Subroutine mp4GetDataMutex - Address 0x00001E0C */
static SceLwMutex *mp4GetDataMutex(SceMp4 *mp4)
{
    return (*mp4)->dataMutex;
}

/* Subroutine mp4GetSampleBufMutex - Address 0x00001E18 */
static SceLwMutex *mp4GetSampleBufMutex(SceMp4 *mp4)
{
    return (*mp4)->sampleBufMutex;
}

/* Subroutine mp4InitAuInternal - Address 0x00001E24 */
static s32 mp4InitAuInternal(SceMp4 *mp4 __attribute__((unused)), s32 esBuf, SceMpegAu *au)
{
    if (au == NULL)
        return SCE_MP4_ERROR_INVALID_VALUE;
    au->esBuffer = esBuf;
    au->auSize = 0;

    return 0;
}

/* Subroutine mp4CountTracksInternal - Address 0x00001E44 */
static s32 mp4CountTracksInternal(SceMp4 *mp4, u32 type)
{
    u32 count;
    s32 ret = mp4FindTrackByType(mp4, type, 655535, &count, NULL);

    return (ret == 0) ? (s32)count : ret;
}

/* Subroutine mp4QuerySampleBufSizeInternal - Address 0x00001E74 */
static s32 mp4QuerySampleBufSizeInternal(SceMp4 *mp4 __attribute__((unused)), s32 maxSamples, s32 avgSampleSize,
    s32 maxSampleSize, s32 readBufSize)
{
    return maxSamples * (s32)sizeof(Mp4Sample) + pspMax(maxSamples * avgSampleSize, 2 * maxSampleSize)
        + readBufSize + 256;
}

/* Subroutine mp4SampleBufDestructInternal - Address 0x00001E98 */
static s32 mp4SampleBufDestructInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track)
{
    Mp4SampleBuf *sampleBuf;

    mp4GetGlobalCopyCtx(mp4);
    sampleBuf = track->sampleBuf;
    if (sampleBuf == NULL)
        return SCE_MP4_ERROR_INVALID_VALUE;

    mp4RingTerm(&sampleBuf->data);
    sampleBuf->dataBuf = NULL;
    mp4CacheTerm(sampleBuf->cache);
    mp4RingTerm(&sampleBuf->samples);
    sampleBuf->sampleBuf = NULL;
    sampleBuf->cache = NULL;
    track->buf = NULL;
    track->descTable = NULL;
    track->sampleBuf = NULL;

    return 0;
}

/* Subroutine mp4SampleBufFlushInternal - Address 0x00001F0C */
static s32 mp4SampleBufFlushInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track)
{
    Mp4SampleBuf *sampleBuf = track->sampleBuf;

    mp4RingReset(&sampleBuf->samples);
    mp4RingReset(&sampleBuf->data);

    return 0;
}

/* Subroutine mp4GetEditListCountInternal - Address 0x00001F44 */
static s32 mp4GetEditListCountInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track)
{
    s32 count;
    s32 res = smf_ApPs_GetEditListEntryNum(track->handle, &count);

    if (res == 0)
        return count;

    return (res == 0x2002) ? SCE_MP4_ERROR_BAD_DATA : SCE_MP4_ERROR_INVALID_VALUE;
}

/* Subroutine mp4UnregistTrackInternal - Address 0x00001F88 */
static s32 mp4UnregistTrackInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track __attribute__((unused)))
{
    return 0;
}

/* Subroutine mp4PutSampleNumInternal - Address 0x00001F90 */
static s32 mp4PutSampleNumInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track, u32 sample)
{
    s32 ret = mp4CheckSampleIndex(track, sample);

    if (ret >= 0) {
        track->curSample = sample;
        return 0;
    }

    return ret;
}

/* Subroutine mp4GetSampleNumInternal - Address 0x00001FDC */
static s32 mp4GetSampleNumInternal(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track)
{
    return track->curSample;
}

/* Subroutine mp4GetAacAuDirectInternal - Address 0x00001FE4 */
static s32 mp4GetAacAuDirectInternal(SceMp4 *mp4, Mp4Track *track, s32 index, void *esBuf, SceSize esSize,
    SceMpegAu *au)
{
    Mp4Sample sample;
    SceMpegBasePESpacket data;
    s32 ret;

    data.next = NULL;
    data.src = esBuf;
    data.dst = NULL;
    data.size = esSize;

    ret = mp4FetchSampleMeta(track, index, &sample);
    if (ret == 0)
        return mp4AssembleAacAu(mp4, track, &sample, &data, au);

    return ret;
}

/* Subroutine mp4FindTrackByType - Address 0x0000206C */
static s32 mp4FindTrackByType(SceMp4 *mp4, u32 type, s32 index, u32 *outCount, Mp4Track *track)
{
    struct SceMp4Context *context = *mp4;
    u32 numTracks = (u16)context->numTracks;
    u32 count = 0;
    s32 found = 0;
    SmfTrackInfo trackInfo;
    SmfVideoSampleDes videoDes;
    SmfSoundSampleDes soundDes;
    SmfAvcConfig config;
    u8 numSps = 0;
    u8 numPps[3];
    SmfTrackHandle handle = NULL;
    u32 handler = 0;
    SmfSampleDesHandle des = NULL;
    u32 refLength = 0;
    s32 res;
    u16 i;

    for (i = 1; i <= numTracks; i++) {
        res = smf_ApPs_GetTrackHndl(context->movie, i, &handle);
        if (res != 0) {
            if (res == 0x2003)
                return SCE_MP4_ERROR_BAD_DATA;
            if (res == 0x200B)
                return SCE_MP4_ERROR_END_OF_TRACK;
            return SCE_MP4_ERROR_INVALID_VALUE;
        }
        res = smf_ApPs_GetTrackInfo2(handle, &trackInfo);
        if (res != 0)
            return (res == 0x2003) ? SCE_MP4_ERROR_BAD_DATA : SCE_MP4_ERROR_INVALID_VALUE;
        if (trackInfo.unk8 != 1)
            continue;
        res = smf_ApPs_GetMediaType(handle, &handler);
        if (res != 0)
            return (res == 0x2003) ? SCE_MP4_ERROR_BAD_DATA : SCE_MP4_ERROR_INVALID_VALUE;
        res = smf_ApPs_GetSampleDesHndl(handle, 1, &des);
        if (res != 0) {
            if (res == 0x2002)
                return SCE_MP4_ERROR_END_OF_TRACK;
            if (res == 0x2003)
                return SCE_MP4_ERROR_BAD_DATA;
            return SCE_MP4_ERROR_INVALID_VALUE;
        }
        switch (handler) {
        case SMF_HANDLER_SOUND:
            if (smf_ApPs_GetSoundSampleDes2(des, &soundDes) != 0)
                return SCE_MP4_ERROR_INVALID_VALUE;
            if (soundDes.format != SMF_TYPE_MP4A)
                continue;
            if (smf_ApPs_GetDataRefLocStrLen(soundDes.dataRefIndex, &refLength) != 0)
                return SCE_MP4_ERROR_INVALID_VALUE;
            if (refLength != 0)
                continue;
            if (type == SCE_MP4_TRACK_TYPE_AAC)
                count++;
            break;
        case SMF_HANDLER_VIDEO:
            if (smf_ApPs_GetVideoSampleDes2(des, &videoDes) != 0)
                return SCE_MP4_ERROR_INVALID_VALUE;
            if (videoDes.format != SMF_TYPE_AVC1)
                continue;
            if (smf_ApPs_GetAVCDecoderConfigInfo(des, &config, &numSps, numPps) != 0)
                continue;
            if (smf_ApPs_GetDataRefLocStrLen(videoDes.dataRefIndex, &refLength) != 0)
                return SCE_MP4_ERROR_INVALID_VALUE;
            if (refLength != 0)
                continue;
            if (config.profile == 66) {
                if (type == SCE_MP4_TRACK_TYPE_AVC || type == SCE_MP4_TRACK_TYPE_AVC_BASELINE)
                    count++;
            } else if (config.profile == 77) {
                if (type == SCE_MP4_TRACK_TYPE_AVC || type == SCE_MP4_TRACK_TYPE_AVC_MAIN)
                    count++;
            } else {
                if (type == SCE_MP4_TRACK_TYPE_AVC)
                    count++;
            }
            break;
        case SMF_HANDLER_ODSM:
        default:
            break;
        }
        if (!found && index == (s32)count - 1) {
            found = 1;
            if (track != NULL)
                track->handle = handle;
        }
    }
    if (outCount != NULL)
        *outCount = count;

    return 0;
}

/* Subroutine mp4ParseAacDescriptors - Address 0x0000239C */
static s32 mp4ParseAacDescriptors(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track)
{
    Mp4DescTable *table = &track->descTableData;
    SmfTrackHandle handle = track->handle;
    u32 count;
    SmfSampleDesHandle des;
    SmfSoundSampleDes info;
    s32 res;

    track->descTable = table;
    table->cur.aac = NULL;
    mp4MemSetCb(&table->entry.aac, 0, sizeof(table->entry.aac));

    res = smf_ApPs_GetSampleDesNum(handle, &count);
    if (res != 0)
        return (res == 0x2003) ? SCE_MP4_ERROR_BAD_DATA : SCE_MP4_ERROR_INVALID_VALUE;
    if (count == 0)
        return SCE_MP4_ERROR_NO_RESOURCE;

    table->count = count;
    res = smf_ApPs_GetSampleDesHndl(handle, 1, &des);
    switch (res) {
    case 0:
        break;
    case 0x2002:
        return SCE_MP4_ERROR_END_OF_TRACK;
    case 0x2003:
        return SCE_MP4_ERROR_BAD_DATA;
    default:
        return SCE_MP4_ERROR_INVALID_VALUE;
    }
    if (smf_ApPs_GetSoundSampleDes2(des, &info) != 0)
        return SCE_MP4_ERROR_INVALID_VALUE;
    if (info.format != SMF_TYPE_MP4A)
        return SCE_MP4_ERROR_BAD_DATA;
    table->entry.aac.sampleRate = info.sampleRate;
    table->entry.aac.numChannels = info.channelCount;
    table->entry.aac.unk6 = 0;
    table->cur.aac = &table->entry.aac;

    return 0;
}

/* Subroutine mp4ParseAvcDescriptors - Address 0x00002508 */
static s32 mp4ParseAvcDescriptors(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track)
{
    Mp4DescTable *table = &track->descTableData;
    u8 *paramSets = track->paramSets;
    u16 freeSize = SCE_MP4_PARAM_SET_SIZE;
    u32 count = 0;
    SmfSampleDesHandle des = NULL;
    SmfVideoSampleDes info;
    SmfAvcConfig config;
    u8 numSps = 0;
    u8 numPps[15];
    u16 len = 0;
    s32 res;
    u32 i;

    track->descTable = table;
    table->cur.avc = NULL;
    mp4MemSetCb(table->entry.avc, 0, sizeof(table->entry.avc));
    mp4MemSetCb(paramSets, 0, SCE_MP4_PARAM_SET_SIZE);

    res = smf_ApPs_GetSampleDesNum(track->handle, &count);
    if (res != 0)
        return (res == 0x2003) ? SCE_MP4_ERROR_BAD_DATA : SCE_MP4_ERROR_INVALID_VALUE;
    if (count == 0 || count > SCE_MP4_MAX_AVC_DESC)
        return SCE_MP4_ERROR_NO_RESOURCE;

    table->count = count;
    for (i = 0; i < count; i++) {
        numSps = 0;
        numPps[0] = 0;
        res = smf_ApPs_GetSampleDesHndl(track->handle, i + 1, &des);
        if (res != 0) {
            if (res == 0x2002)
                return SCE_MP4_ERROR_END_OF_TRACK;
            if (res == 0x2003)
                return SCE_MP4_ERROR_BAD_DATA;
            return SCE_MP4_ERROR_INVALID_VALUE;
        }
        if (smf_ApPs_GetVideoSampleDes2(des, &info) != 0)
            return SCE_MP4_ERROR_INVALID_VALUE;
        if (info.format == SMF_TYPE_AVC1) {
            Mp4AvcDesc *entry;

            if (smf_ApPs_GetAVCDecoderConfigInfo(des, &config, &numSps, numPps) != 0)
                return SCE_MP4_ERROR_INVALID_VALUE;
            entry = &table->entry.avc[i];
            entry->nalLengthSize = config.nalLengthSize;
            if (smf_ApPs_GetAVCSeqParamSetSize(des, 1, &len) != 0)
                return SCE_MP4_ERROR_INVALID_VALUE;
            entry->spsSize = len;
            if (freeSize < len)
                return SCE_MP4_ERROR_NO_RESOURCE;
            if (smf_ApPs_GetAVCSeqParamSet(des, 1, 0, 0, paramSets) != 0)
                return SCE_MP4_ERROR_INVALID_VALUE;
            entry->sps = paramSets;
            paramSets += entry->spsSize;
            freeSize -= (u16)entry->spsSize;

            if (smf_ApPs_GetAVCPicParamSetSize(des, 1, &len) != 0)
                return SCE_MP4_ERROR_INVALID_VALUE;
            entry->ppsSize = len;
            if (freeSize < len)
                return SCE_MP4_ERROR_NO_RESOURCE;
            if (smf_ApPs_GetAVCPicParamSet(des, 1, 0, 0, paramSets) != 0)
                return SCE_MP4_ERROR_INVALID_VALUE;
            entry->pps = paramSets;
            paramSets += entry->ppsSize;
            freeSize -= (u16)entry->ppsSize;
            entry->sampleDes = des;
        }
    }
    table->cur.avc = table->entry.avc;

    return 0;
}

/* Subroutine mp4LookupAvcParamSet - Address 0x000027B8 */
static s32 mp4LookupAvcParamSet(SceMp4 *mp4 __attribute__((unused)), Mp4Track *track, const Mp4Sample *sample,
    Mp4AvcPacket *packet)
{
    Mp4DescTable *table = track->descTable;
    Mp4AvcDesc *entry;
    u32 i;

    if (table == NULL || table->cur.avc == NULL)
        return SCE_MP4_ERROR_INVALID_VALUE;

    entry = table->cur.avc;
    if (entry->sampleDes != sample->info.sampleDes) {
        for (i = 0; i < table->count; i++) {
            if (table->entry.avc[i].sampleDes == sample->info.sampleDes)
                break;
        }
        if (i >= table->count)
            return SCE_MP4_ERROR_BAD_DATA;
        entry = &table->entry.avc[i];
        table->cur.avc = entry;
    }

    packet->sps = entry->sps;
    packet->spsSize = entry->spsSize;
    packet->pps = entry->pps;
    packet->ppsSize = entry->ppsSize;
    packet->nalPrefixSize = entry->nalLengthSize + 1;
    packet->flags = 3;

    return 0;
}

/* Subroutine mp4InitCallbackBundle - Address 0x00002880 */
static void mp4InitCallbackBundle(Mp4Callbacks *dst, const Mp4Callbacks *src)
{
    dst->handle = src->handle;
    dst->tell = src->tell;
    dst->seek = src->seek;
    dst->read = src->read;
    dst->mp4 = src->mp4;
    if (sceKernelGetModuleGPByAddress(dst->tell, &dst->tellGp) < 0)
        dst->tellGp = pspGetGp();
    if (sceKernelGetModuleGPByAddress(dst->seek, &dst->seekGp) < 0)
        dst->seekGp = pspGetGp();
    if (sceKernelGetModuleGPByAddress(dst->read, &dst->readGp) < 0)
        dst->readGp = pspGetGp();
}

/* Subroutine sceMp4Init - Address 0x00002928 */
s32 sceMp4Init(s32 mode, s32 version)
{
    u32 heapSizes[2] = { 0x10000, 0x40000 };
    u32 heapSize;
    s32 ret;

    MP4_CHECK_STACK(4080);
    if ((u32)(mode - 1) >= 2)
        return SCE_MP4_ERROR_INVALID_VALUE;
    if (version != 1)
        return SCE_MP4_ERROR_INVALID_VALUE;

    heapSize = heapSizes[mode - 1];
    if (mp4IsInitialized() == 0)
        return SCE_MP4_ERROR_ALREADY_INITIALIZED;

    mp4CreateGlobalMutexes();
    ret = mp4InitHeap(heapSize);
    if (ret < 0) {
        mp4DeleteGlobalMutexes();
        return ret;
    }

    mp4SetCopyFn(sceKernelMemcpy);
    {
        Mp4MsvFunctions functions = g_mp4MsvFunctions;
        Mp4MsvConfig config = g_mp4MsvConfig;

        mp4msv_9CA13D1A(1, functions.func);
        mp4msvSetConfigParam(1, config.mode[mode - 1]);
    }

    return ret;
}

/* Subroutine mp4IoSeek - Address 0x00002AA4 */
static s32 mp4IoSeek(Mp4Io *io, s64 offset, s16 whence)
{
    s64 cur = io->pos;
    s64 pos;

    switch (whence) {
    case SCE_SEEK_SET:
        pos = offset;
        break;
    case SCE_SEEK_CUR:
        pos = cur + offset;
        break;
    case SCE_SEEK_END:
        pos = (s64)io->size - offset;
        break;
    default:
        return -1;
    }
    if (pos < 0)
        pos = 0;
    else if (pos > (s64)io->size)
        pos = io->size;
    io->pos = pos;

    return 0;
}

/* Subroutine mp4IoReadBE - Address 0x00002B60 */
static s32 mp4IoReadBE(u8 *dst, u32 size, Mp4Io *io)
{
    u8 tmp[16];
    s32 req = (size > 8) ? 8 : size;
    s32 res = mp4CacheReadDispatch(tmp, io->pos, req, io->cache);
    u32 i;

    if (res > 0)
        io->pos += res;
    if (res == req) {
        for (i = 0; i < (u32)res; i++)
            dst[res - 1 - i] = tmp[i];
    }

    return res;
}

/* Subroutine mp4Alloc - Address 0x00002C28 */
static void *mp4Alloc(u32 size)
{
    return mp4HeapAllocWrap(g_mp4.heap, size);
}

/* Subroutine mp4Free - Address 0x00002C50 */
static s32 mp4Free(void *ptr)
{
    return mp4HeapFreeWrap(g_mp4.heap, ptr);
}

/* Subroutine sceMp4Finish - Address 0x00002C78 */
s32 sceMp4Finish(void)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    if (mp4IsInitialized() != 0)
        return SCE_MP4_ERROR_NOT_INITIALIZED;
    ret = mp4TermHeap();
    mp4DeleteGlobalMutexes();

    return ret;
}

/* Subroutine mp4GetGlobalCopyCtx - Address 0x00002CD4 */
static void *mp4GetGlobalCopyCtx(SceMp4 *mp4 __attribute__((unused)))
{
    return &g_mp4CopyFn;
}

/* Subroutine mp4CbTell - Address 0x00002CE0 */
static s64 mp4CbTell(Mp4Callbacks *callbacks)
{
    SceMp4 *mp4 = callbacks->mp4;
    s32 oldGp;
    s64 ret;

    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
    oldGp = pspSetGp(callbacks->tellGp);
    ret = callbacks->tell(callbacks->handle);
    pspSetGp(oldGp);
    mp4LockLwMutex(mp4GetDataMutex(mp4));

    return ret;
}

/* Subroutine mp4CbSeek - Address 0x00002D74 */
static s64 mp4CbSeek(Mp4Callbacks *callbacks, s64 offset, s32 whence)
{
    SceMp4 *mp4 = callbacks->mp4;
    s32 oldGp;
    s64 ret;

    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
    oldGp = pspSetGp(callbacks->seekGp);
    ret = callbacks->seek(callbacks->handle, offset, whence);
    pspSetGp(oldGp);
    mp4LockLwMutex(mp4GetDataMutex(mp4));

    return ret;
}

/* Subroutine mp4CbRead - Address 0x00002E28 */
static s32 mp4CbRead(Mp4Callbacks *callbacks, void *buf, SceSize size)
{
    SceMp4 *mp4 = callbacks->mp4;
    s32 oldGp;
    s32 ret;

    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
    oldGp = pspSetGp(callbacks->readGp);
    ret = callbacks->read(callbacks->handle, buf, size);
    pspSetGp(oldGp);
    mp4LockLwMutex(mp4GetDataMutex(mp4));

    return ret;
}

/* Subroutine mp4MemcpyWrap - Address 0x00002EC4 */
static void *mp4MemcpyWrap(void *dst, const void *src, SceSize size)
{
    return sceKernelMemcpy(dst, src, size);
}

/* Subroutine mp4IoOpen - Address 0x00002EE0 */
static s32 mp4IoOpen(void)
{
    return 0;
}

/* Subroutine mp4IoClose - Address 0x00002EE8 */
static s32 mp4IoClose(void)
{
    return 0;
}

/* Subroutine mp4IoTell - Address 0x00002EF0 */
static s64 mp4IoTell(Mp4Io *io)
{
    return io->pos;
}

/* Subroutine mp4IoGetSize - Address 0x00002EFC */
static s64 mp4IoGetSize(Mp4Io *io)
{
    return io->size;
}

/* Subroutine mp4IoRead - Address 0x00002F08 */
static s32 mp4IoRead(void *dst, s32 size, Mp4Io *io)
{
    s32 res = mp4CacheReadDispatch(dst, io->pos, size, io->cache);

    if (res > 0)
        io->pos += res;

    return res;
}

/* Subroutine mp4MemAllocCb - Address 0x00002F64 */
static void *mp4MemAllocCb(u32 size)
{
    return mp4HeapAllocWrap(g_mp4.heap, size);
}

/* Subroutine mp4MemCallocCb - Address 0x00002F8C */
static void *mp4MemCallocCb(u32 size)
{
    void *ptr = mp4HeapAllocWrap(g_mp4.heap, size);

    if (ptr != NULL)
        sceKernelMemset(ptr, 0, size);

    return ptr;
}

/* Subroutine mp4MemFreeCb - Address 0x00002FE4 */
static s32 mp4MemFreeCb(void *ptr)
{
    return mp4HeapFreeWrap(g_mp4.heap, ptr);
}

/* Subroutine mp4MemCopyCb - Address 0x0000300C */
static void *mp4MemCopyCb(void *dst, SceSize dstSize, const void *src, SceSize size)
{
    if (size > dstSize)
        size = dstSize;

    return sceKernelMemcpy(dst, src, size);
}

/* Subroutine mp4MemSetCb - Address 0x00003034 */
static void *mp4MemSetCb(void *dst, s32 val, SceSize size)
{
    return sceKernelMemset(dst, val, size);
}

/* Subroutine mp4StrCmpWrap - Address 0x00003050 */
static s32 mp4StrCmpWrap(const char *lhs, const char *rhs)
{
    return mp4StrCmp(lhs, rhs);
}

/* Subroutine mp4StrLenCb - Address 0x0000306C */
static s32 mp4StrLenCb(const u8 *str)
{
    s32 len = 0;

    while (*str++ != '\0')
        len++;

    return len;
}

/* Subroutine mp4SgListTotalSize - Address 0x0000308C */
static s32 mp4SgListTotalSize(const SceMpegBasePESpacket *list)
{
    s32 total = 0;
    s32 count = 0;

    for (;;) {
        total += list->size;
        list = list->next;
        if (list == NULL)
            break;
        if (++count >= 2)
            return -1;
    }

    return total;
}

/* Subroutine mp4PacketizeAvcNal - Address 0x000030D8 */
static s32 mp4PacketizeAvcNal(const Mp4AvcPacket *packet, SceMpegAu *au)
{
    Mp4Pes pes;
    Mp4SgOps ops;
    u32 nalPrefix;
    u8 *nalPrefixPtr;
    Mp4SgBuild build;
    u32 prefixSize;
    s32 skipZero = 0;
    s32 pos = 0;
    s32 total;
    s32 ret;

    g_mp4PesList.maxPackets = 100;
    au->auSize = 0;
    SceMpegBasePESpacket segments[g_mp4SgCount];

    prefixSize = packet->nalPrefixSize;
    if (prefixSize == 0 || (prefixSize > 2 && prefixSize != 4))
        return SCE_MP4_ERROR_INVALID_VALUE;

    pes.packetList = &g_mp4PesList.maxPackets;
    pes.maxPackets = g_mp4PesList.maxPackets;
    pes.numPackets = 0;

    if ((packet->flags & 1) && packet->sps != NULL) {
        ret = mp4PesAppendData(&pes, g_mp4StartCode, 4, SCE_MP4_AU_MAX_SIZE, au);
        if (ret != 0)
            return ret;
        ret = mp4PesAppendData(&pes, packet->sps, packet->spsSize, SCE_MP4_AU_MAX_SIZE, au);
        if (ret != 0)
            return ret;
        skipZero = 1;
    }
    if ((packet->flags & 2) && packet->pps != NULL) {
        ret = mp4PesAppendData(&pes, g_mp4StartCode, 4, SCE_MP4_AU_MAX_SIZE, au);
        if (ret != 0)
            return ret;
        ret = mp4PesAppendData(&pes, packet->pps, packet->ppsSize, SCE_MP4_AU_MAX_SIZE, au);
        if (ret != 0)
            return ret;
        skipZero = 1;
    }

    total = mp4SgListTotalSize(packet->data);
    if (total < 0)
        return SCE_MP4_ERROR_INTERNAL;

    while (pos < total) {
        s32 nalSize;
        s32 skip;
        s32 i;
        const SceMpegBasePESpacket *segment;

        nalPrefix = 0;
        nalPrefixPtr = (u8 *)&nalPrefix;
        ops.emit = mp4SgCopyEmit;
        ops.finish = mp4SgNoop1;
        ops.next = mp4SgNoop2;
        ops.arg = &nalPrefixPtr;
        if (mp4SgListTraverse(packet->data, pos, prefixSize, &ops) < 0)
            return SCE_MP4_ERROR_INTERNAL;
        nalSize = mp4ReadBeUint((u8 *)&nalPrefix, packet->nalPrefixSize);
        if (nalSize <= 0)
            return SCE_MP4_ERROR_BAD_DATA;

        segments[0].next = &segments[1];
        segments[1].next = NULL;
        build.cur = segments;
        build.pes = &pes;
        ops.emit = mp4SgBuildEmit;
        ops.finish = mp4SgBuildFinish;
        ops.next = mp4SgBuildNext;
        ops.arg = &build;
        pos += prefixSize;
        if (mp4SgListTraverse(packet->data, pos, nalSize, &ops) < 0)
            return SCE_MP4_ERROR_BAD_DATA;
        pos += nalSize;

        skip = 0;
        if (skipZero)
            skip = ((u32)((*(u8 *)segments[0].src & 0x1F) - 7) >= 2);
        ret = mp4PesAppendData(&pes, g_mp4StartCode + skip, 4 - skip, SCE_MP4_AU_MAX_SIZE, au);
        if (ret != 0)
            return ret;
        skipZero = 1;

        segment = segments;
        i = 0;
        for (;;) {
            ret = mp4PesAppendData(&pes, segment->src, segment->size, SCE_MP4_AU_MAX_SIZE, au);
            if (ret != 0)
                return ret;
            if (segment->next == NULL)
                break;
            segment++;
            if (++i >= 2)
                return SCE_MP4_ERROR_INTERNAL;
        }
    }

    if (total < pos)
        return SCE_MP4_ERROR_BAD_DATA;
    ret = mp4PesFlushLli(&pes, au);
    if (ret == 0) {
        pes.numPackets = 0;
        pes.maxPackets = *pes.packetList;
    }

    return ret;
}

/* Subroutine mp4SgListInit - Address 0x00003488 */
static s32 mp4SgListInit(SceMpegBasePESpacket *list, s32 count)
{
    s32 i;

    for (i = 0; i < count - 1; i++)
        list[i].next = &list[i + 1];
    list[i].next = NULL;

    return 0;
}

/* Subroutine mp4SetCopyFn - Address 0x000034C8 */
static s32 mp4SetCopyFn(void *(*copy)(void *dst, const void *src, SceSize size))
{
    g_mp4CopyFn = copy;

    return 0;
}

/* Subroutine mp4SgListTraverse - Address 0x000034D8 */
static s32 mp4SgListTraverse(const SceMpegBasePESpacket *list, s32 offset, s32 size, const Mp4SgOps *ops)
{
    s32 total;
    s32 start = 0;
    s32 index = 0;
    s32 done = 0;
    s32 pos;

    total = mp4SgListTotalSize(list);
    if (total < 0)
        return total;
    if (offset < 0 || offset + size <= 0 || total < offset + size)
        return -2;

    while (index < 2) {
        if (offset >= start && offset < start + (s32)list->size)
            break;
        start += list->size;
        list = list->next;
        index++;
    }
    if (index >= 2)
        return -1;

    pos = offset - start;
    for (;;) {
        s32 chunk = pspMin(size - done, (s32)list->size - pos);

        ops->emit((u8 *)list->src + pos, chunk, ops->arg);
        done += chunk;
        index++;
        pos = 0;
        if (done >= size)
            break;
        ops->next(ops->arg);
        list = list->next;
        if (index >= 2)
            return -1;
    }
    ops->finish(ops->arg);

    return (done > size) ? -3 : 0;
}

/* Subroutine mp4SgBuildEmit - Address 0x00003624 */
static void mp4SgBuildEmit(void *addr, u32 size, void *arg)
{
    SceMpegBasePESpacket *cur = ((Mp4SgBuild *)arg)->cur;

    cur->src = addr;
    cur->size = size;
    cur->dst = NULL;
}

/* Subroutine mp4SgBuildFinish - Address 0x00003638 */
static void mp4SgBuildFinish(void *arg)
{
    ((Mp4SgBuild *)arg)->cur->next = NULL;
}

/* Subroutine mp4SgBuildNext - Address 0x00003644 */
static void mp4SgBuildNext(void *arg)
{
    Mp4SgBuild *build = arg;

    build->cur = build->cur->next;
}

/* Subroutine mp4SgCopyEmit - Address 0x00003654 */
static void mp4SgCopyEmit(void *addr, u32 size, void *arg)
{
    u8 **dst = arg;

    g_mp4CopyFn(*dst, addr, size);
    *dst += size;
}

/* Subroutine mp4SgNoop1 - Address 0x000036A0 */
static void mp4SgNoop1(void *arg __attribute__((unused)))
{
}

/* Subroutine mp4SgNoop2 - Address 0x000036A8 */
static void mp4SgNoop2(void *arg __attribute__((unused)))
{
}

/* Subroutine mp4PesFlushLli - Address 0x000036B0 */
static s32 mp4PesFlushLli(Mp4Pes *pes, SceMpegAu *au)
{
    u32 count = pes->numPackets;
    SceMpegBasePESpacket *list;
    u32 dst;

    if (count == 0)
        return 0;
    list = (SceMpegBasePESpacket *)(pes->packetList + 1);
    list[count - 1].next = NULL;
    dst = au->esBuffer;
    mp4PesFlushDcacheChain(list);
    if ((dst & 0x1FFFFFFF) > 0x3FFFFF)
        sceKernelDcacheWritebackInvalidateRange((void *)dst, au->auSize);

    return sceMpegBasePESpacketCopy(list);
}

/* Subroutine mp4PesAppendData - Address 0x0000374C */
static s32 mp4PesAppendData(Mp4Pes *pes, const void *src, s32 size, s32 maxSize, SceMpegAu *au)
{
    s32 ret;

    if (maxSize != 0 && (s32)au->auSize + size > maxSize)
        return 0;

    pes->src = src;
    pes->dst = (u8 *)au->esBuffer + au->auSize;
    pes->size = size;
    pes->done = 0;
    for (;;) {
        u32 done;

        ret = mp4PesQueueLliEntries(pes);
        if (ret != 0)
            return ret;
        done = pes->done;
        pes->size -= done;
        pes->src += done;
        pes->dst += done;
        au->auSize += done;
        if (pes->numPackets < pes->maxPackets || (s32)done >= (s32)pes->size)
            return 0;
        ret = mp4PesFlushLli(pes, au);
        if (ret != 0)
            return ret;
        pes->numPackets = 0;
        pes->maxPackets = *pes->packetList;
    }
}

/* Subroutine mp4PesFlushDcacheChain - Address 0x00003854 */
static s32 mp4PesFlushDcacheChain(const SceMpegBasePESpacket *list)
{
    s32 i = 0;

    do {
        sceKernelDcacheWritebackInvalidateRange(list->src, list->size & 0xFFF);
        list = list->next;
        i++;
    } while (list != NULL && i < 100);

    return i < 100;
}

/* Subroutine mp4PesQueueLliEntries - Address 0x000038AC */
static s32 mp4PesQueueLliEntries(Mp4Pes *pes)
{
    SceMpegBasePESpacket *list = (SceMpegBasePESpacket *)(pes->packetList + 1);
    const u8 *src;
    u8 *dst;

    pes->done = 0;
    src = pes->src;
    dst = pes->dst;
    while ((s32)pes->numPackets < (s32)pes->maxPackets && (s32)pes->size > (s32)pes->done) {
        u32 index = pes->numPackets;
        s32 chunk = pspMin((s32)(pes->size - pes->done), 4080);
        SceMpegBasePESpacket *packet = &list[index];

        packet->src = (void *)src;
        packet->dst = dst;
        packet->next = &list[index + 1];
        if ((u32)chunk >= 0x1000) {
            packet->size = 0;
            return SCE_MP4_ERROR_INVALID_VALUE;
        }
        packet->size = chunk;
        src += 4080;
        dst += 4080;
        pes->done += chunk;
        pes->numPackets = index + 1;
    }

    return 0;
}

/* Subroutine mp4CacheInit - Address 0x00003978 */
static s32 mp4CacheInit(Mp4Cache *cache, const void *callbacks, void *buf, s32 bufSize, u32 buffered)
{
    mp4InitCallbackBundle(&cache->callbacks, callbacks);
    cache->start = -1;
    if (buffered & 1) {
        cache->buffered = 1;
        cache->bufSize = bufSize;
        cache->buf = buf;
    } else {
        cache->buffered = 0;
        cache->buf = NULL;
        cache->bufSize = 0;
    }
    cache->validSize = 0;

    return 0;
}

/* Subroutine mp4CacheTerm - Address 0x00003A04 */
static s32 mp4CacheTerm(Mp4Cache *cache)
{
    cache->buf = NULL;

    return 0;
}

/* Subroutine mp4CacheReadDispatch - Address 0x00003A10 */
static s32 mp4CacheReadDispatch(void *dst, s64 offset, s32 size, void *arg)
{
    Mp4Cache *cache = arg;

    if (cache->buffered & 1)
        return mp4CacheReadBuffered(dst, offset, size, cache);
    if (mp4CbSeek(&cache->callbacks, offset, SCE_SEEK_SET) < 0)
        return SCE_MP4_ERROR_IO_FAILED;

    return mp4CbRead(&cache->callbacks, dst, size);
}

/* Subroutine mp4IoCtxInit - Address 0x00003A94 */
static s32 mp4IoCtxInit(Mp4Io *io, const Mp4Callbacks *callbacks, void *buf, s32 bufSize, u32 buffered)
{
    Mp4Cache *cache = &io->cacheData;

    io->cache = cache;
    mp4InitCallbackBundle(&cache->callbacks, callbacks);
    cache->start = -1;
    if (buffered & 1) {
        cache->buffered = 1;
        cache->buf = buf;
        cache->bufSize = bufSize;
    } else {
        cache->buffered = 0;
        cache->buf = NULL;
        cache->bufSize = 0;
    }
    cache->validSize = 0;
    io->pos = 0;
    io->unk8 = 0;
    io->size = mp4CbGetFileSize(&io->cache->callbacks);

    return 0;
}

/* Subroutine mp4IoCtxTerm - Address 0x00003B58 */
static s32 mp4IoCtxTerm(Mp4Io *io)
{
    Mp4Cache *cache = io->cache;

    io->cache = NULL;
    cache->buf = NULL;

    return 0;
}

/* Subroutine mp4CacheReadBuffered - Address 0x00003B6C */
static s32 mp4CacheReadBuffered(u8 *dst, s64 offset, s32 size, Mp4Cache *cache)
{
    s32 copied = 0;

    while (copied < size) {
        s64 pos = offset + copied;

        if (pos >= cache->start && pos < cache->start + cache->validSize) {
            s32 cacheOffset = (s32)(pos - cache->start);
            s32 chunk = pspMin(size - copied, cache->validSize - cacheOffset);

            if (mp4MemcpyWrap(dst + copied, cache->buf + cacheOffset, chunk) == NULL)
                return SCE_MP4_ERROR_INTERNAL;
            copied += chunk;
        } else {
            s64 blockSize = cache->bufSize;
            s64 start = (pos / blockSize) * blockSize;
            s32 res;

            cache->start = start;
            if (mp4CbSeek(&cache->callbacks, start, SCE_SEEK_SET) < 0)
                return SCE_MP4_ERROR_IO_FAILED;
            res = mp4CbRead(&cache->callbacks, cache->buf, cache->bufSize);
            cache->validSize = res;
            if (res < 0)
                return SCE_MP4_ERROR_IO_FAILED;
        }
    }

    return (copied > size) ? (s32)SCE_MP4_ERROR_INTERNAL : size;
}

/* Subroutine mp4CbGetFileSize - Address 0x00003D60 */
static s32 mp4CbGetFileSize(Mp4Callbacks *callbacks)
{
    s64 pos = mp4CbTell(callbacks);
    s64 end;
    s32 size;

    if ((s32)mp4CbSeek(callbacks, 0, SCE_SEEK_END) < 0)
        return 0;
    end = mp4CbTell(callbacks);
    size = (end == -1) ? 0 : (u32)end;
    mp4CbSeek(callbacks, pos, SCE_SEEK_SET);

    return size;
}

/* Subroutine mp4RingPeekSg - Address 0x00003E08 */
static s32 mp4RingPeekSg(Mp4Ring *ring, s32 count, SceMpegBasePESpacket *list)
{
    s32 take;
    s32 rem;

    mp4GetGlobalCopyCtx(ring->mp4);
    take = pspMin(count, (s32)ring->used);
    rem = take;
    for (;;) {
        u32 pos = ring->readPos;
        s32 chunk = ((s32)ring->capacity < (s32)(pos + rem)) ? (s32)(ring->capacity - pos) : rem;

        rem -= chunk;
        list->src = ring->buf + pos * ring->elemSize;
        list->size = chunk * ring->elemSize;
        pos += chunk;
        if (pos == ring->capacity)
            pos = 0;
        ring->readPos = pos;
        if (rem <= 0)
            break;
        list = list->next;
    }
    list->next = NULL;
    ring->used -= take;

    return take;
}

/* Subroutine mp4RingRead - Address 0x00003ED8 */
static s32 mp4RingRead(Mp4Ring *ring, s32 count, u8 *dst, s32 advance)
{
    u32 oldPos = 0;
    u32 oldUsed = 0;
    s32 take;
    s32 rem;
    s32 copied = 0;

    mp4GetGlobalCopyCtx(ring->mp4);
    if (!advance) {
        oldUsed = ring->used;
        oldPos = ring->readPos;
    }
    take = pspMin(count, (s32)ring->used);
    rem = take;
    while (rem > 0) {
        u32 pos = ring->readPos;
        s32 chunk = ((s32)ring->capacity < (s32)(pos + rem)) ? (s32)(ring->capacity - pos) : rem;

        rem -= chunk;
        if (dst != NULL)
            mp4MemcpyWrap(dst + copied * ring->elemSize, ring->buf + pos * ring->elemSize, chunk * ring->elemSize);
        copied += chunk;
        pos += chunk;
        if (pos == ring->capacity)
            pos = 0;
        ring->readPos = pos;
    }
    ring->used -= take;
    if (!advance) {
        ring->used = oldUsed;
        ring->readPos = oldPos;
    }

    return take;
}

/* Subroutine mp4RingFillFromCb - Address 0x0000400C */
static s32 mp4RingFillFromCb(Mp4Ring *ring, s64 offset, s32 count)
{
    Mp4ReadFunc read = ring->read;
    s32 rem = pspMin(count, (s32)(ring->capacity - ring->used));
    s32 done = 0;

    while (rem > 0) {
        u32 pos = ring->writePos;
        s32 chunk = ((s32)ring->capacity < (s32)(pos + rem)) ? (s32)(ring->capacity - pos) : rem;
        s32 res;
        s32 elems;

        if (read == NULL)
            return SCE_MP4_ERROR_INVALID_VALUE;
        res = read(ring->buf + pos * ring->elemSize, offset + (s32)(done * ring->elemSize), chunk * ring->elemSize,
            ring->readArg);
        if (res < 0)
            return res;
        elems = res / (s32)ring->elemSize;
        pos += elems;
        if (pos == ring->capacity)
            pos = 0;
        ring->writePos = pos;
        ring->used += elems;
        rem -= elems;
        done += elems;
    }

    return done;
}

/* Subroutine mp4RingWrite - Address 0x00004150 */
static s32 mp4RingWrite(Mp4Ring *ring, s32 count, const u8 *src)
{
    s32 rem;
    s32 done = 0;

    mp4GetGlobalCopyCtx(ring->mp4);
    rem = pspMin(count, (s32)(ring->capacity - ring->used));
    while (rem > 0) {
        u32 pos = ring->writePos;
        s32 chunk = ((s32)ring->capacity < (s32)(pos + rem)) ? (s32)(ring->capacity - pos) : rem;

        mp4MemcpyWrap(ring->buf + pos * ring->elemSize, src + done * ring->elemSize, chunk * ring->elemSize);
        pos += chunk;
        if (pos == ring->capacity)
            pos = 0;
        ring->writePos = pos;
        ring->used += chunk;
        rem -= chunk;
        done += chunk;
    }

    return done;
}

/* Subroutine mp4RingInit - Address 0x0000424C */
static s32 mp4RingInit(SceMp4 *mp4, Mp4Ring *ring, u32 elemSize, u32 capacity, u8 *buf, Mp4ReadFunc read,
    void *readArg)
{
    ring->capacity = capacity;
    ring->readPos = 0;
    ring->writePos = 0;
    ring->used = 0;
    ring->elemSize = elemSize;
    ring->buf = buf;
    ring->read = read;
    ring->readArg = readArg;
    ring->mp4 = mp4;

    return 0;
}

/* Subroutine mp4RingTerm - Address 0x00004278 */
static s32 mp4RingTerm(Mp4Ring *ring __attribute__((unused)))
{
    return 0;
}

/* Subroutine mp4RingGetUsed - Address 0x00004280 */
static s32 mp4RingGetUsed(const Mp4Ring *ring)
{
    return ring->used;
}

/* Subroutine mp4RingReset - Address 0x00004288 */
static s32 mp4RingReset(Mp4Ring *ring)
{
    ring->readPos = 0;
    ring->writePos = 0;
    ring->used = 0;

    return 0;
}

/* Subroutine mp4RingGetFree - Address 0x0000429C */
static s32 mp4RingGetFree(const Mp4Ring *ring)
{
    return ring->capacity - ring->used;
}

/* Subroutine mp4RingConsume - Address 0x000042AC */
static s32 mp4RingConsume(Mp4Ring *ring, s32 count, u8 *dst, s32 advance)
{
    return mp4RingRead(ring, count, dst, advance);
}

static Mp4AacSlot *mp4AacGetSlot(s32 id) __attribute__((always_inline));

static inline Mp4AacSlot *mp4AacGetSlot(s32 id)
{
    if (g_mp4AacSlots == NULL || g_mp4AacNumSlots == 0 || id < 0 || id >= g_mp4AacNumSlots)
        return NULL;

    return &g_mp4AacSlots[id];
}

/* Subroutine mp4AacTermPool - Address 0x000042C8 */
static s32 mp4AacTermPool(void)
{
    s32 i;

    if (g_mp4AacSlots == NULL || g_mp4AacNumSlots == 0 || g_mp4AacFpl == -1)
        return 0;
    for (i = 0; i < g_mp4AacNumSlots; i++) {
        if (mp4AacGetSlot(i)->state == 1)
            return SCE_MP4_ERROR_AAC_FREE_FAILED;
    }
    if (sceKernelFreeFpl(g_mp4AacFpl, g_mp4AacSlots) < 0)
        return SCE_MP4_ERROR_AAC_FREE_FAILED;
    g_mp4AacSlots = NULL;
    if (sceKernelDeleteFpl(g_mp4AacFpl) < 0)
        return SCE_MP4_ERROR_AAC_FREE_FAILED;
    g_mp4AacFpl = -1;

    return 0;
}

/* Subroutine mp4AacReleaseSlot - Address 0x000043CC */
static s32 mp4AacReleaseSlot(s32 id)
{
    Mp4AacSlot *slot = mp4AacGetSlot(id);
    s32 intr;

    if (slot == NULL)
        return SCE_MP4_ERROR_AAC_NOT_INITIALIZED;
    if (id < 0 || id >= g_mp4AacNumSlots)
        return SCE_MP4_ERROR_AAC_INVALID_ID;
    intr = sceKernelCpuSuspendIntr();
    if (slot->state > 0)
        slot->state = 0;
    sceKernelCpuResumeIntr(intr);

    return 0;
}

/* Subroutine mp4AacInitResourceWrap - Address 0x00004480 */
static s32 mp4AacInitResourceWrap(s32 count)
{
    return mp4AacInitPool(count);
}

/* Subroutine mp4AacTermResourceWrap - Address 0x0000449C */
static s32 mp4AacTermResourceWrap(void)
{
    return mp4AacTermPool();
}

/* Subroutine mp4AacOpenSlot - Address 0x000044B8 */
static s32 mp4AacOpenSlot(s32 *id, s32 sampleRate)
{
    s32 ret = mp4AacAcquireSlot(sampleRate);

    if (ret < 0)
        return ret;
    *id = ret;

    return 0;
}

/* Subroutine mp4AacCloseSlot - Address 0x000044F4 */
static s32 mp4AacCloseSlot(const s32 *id)
{
    return mp4AacReleaseSlot(*id);
}

/* Subroutine mp4AacDecodeSlotWrap - Address 0x00004510 */
static s32 mp4AacDecodeSlotWrap(s32 *id, const SceMpegAu *au, void *pcm, s32 reinit, s32 sampleRate)
{
    if (reinit == 1) {
        s32 ret;

        mp4AacReleaseSlot(*id);
        ret = mp4AacAcquireSlot(sampleRate);
        if (ret < 0)
            return ret;
        *id = ret;
    }

    return mp4AacDecodeFrame(*id, au, pcm);
}

/* Subroutine mp4AacInitPool - Address 0x0000459C */
static s32 mp4AacInitPool(s32 count)
{
    s32 size;
    s32 i;

    if (g_mp4AacSlots != NULL)
        return SCE_MP4_ERROR_AAC_ALREADY_INITIALIZED;
    size = count * sizeof(Mp4AacSlot);
    g_mp4AacFpl = sceKernelCreateFpl("SceMp4AacResource", 2, 0, size, 1, NULL);
    if (g_mp4AacFpl < 0)
        return SCE_MP4_ERROR_AAC_ALLOC_FAILED;
    if (sceKernelAllocateFpl(g_mp4AacFpl, (void **)&g_mp4AacSlots, NULL) < 0) {
        sceKernelDeleteFpl(g_mp4AacFpl);
        g_mp4AacFpl = -1;
        g_mp4AacSlots = NULL;
        return SCE_MP4_ERROR_AAC_ALLOC_FAILED;
    }
    for (i = 0; i < size; i++)
        ((u8 *)g_mp4AacSlots)[i] = 0;
    g_mp4AacNumSlots = count;

    return 0;
}

/* Subroutine mp4AacAcquireSlot - Address 0x0000469C */
static s32 mp4AacAcquireSlot(s32 sampleRate)
{
    Mp4AacSlot *slot = NULL;
    s32 id = -1;
    s32 intr;
    s32 ret;
    s32 i;

    if (sampleRate != 24000 && sampleRate != 32000 && sampleRate != 44100 && sampleRate != 48000)
        return SCE_MP4_ERROR_INVALID_VALUE;
    intr = sceKernelCpuSuspendIntr();
    for (i = 0; i < g_mp4AacNumSlots; i++) {
        slot = mp4AacGetSlot(i);
        if (slot->state == 0) {
            id = i;
            slot->state = 1;
            break;
        }
    }
    sceKernelCpuResumeIntr(intr);
    if (id < 0)
        return SCE_MP4_ERROR_AAC_NO_SLOT;
    slot->state = 2;
    ret = mp4AacInitCodecSlot(id, sampleRate);
    if (ret < 0) {
        mp4AacReleaseSlot(id);
        return ret;
    }
    slot->state = 3;

    return id;
}

/* Subroutine mp4AacDecodeFrame - Address 0x000047E4 */
static s32 mp4AacDecodeFrame(s32 id, const SceMpegAu *au, void *pcm)
{
    Mp4AacSlot *slot;

    if (id < 0 || id >= g_mp4AacNumSlots)
        return SCE_MP4_ERROR_AAC_INVALID_ID;
    slot = mp4AacGetSlot(id);
    if (slot == NULL)
        return SCE_MP4_ERROR_AAC_NOT_INITIALIZED;
    if (slot->state < 3)
        return SCE_MP4_ERROR_AAC_NOT_READY;
    slot->codec.inBuf = (void *)au->esBuffer;
    slot->codec.outBuf = pcm;
    if (sceAudiocodecDecode(&slot->codec, SCE_MP4_AAC_CODEC) < 0)
        return SCE_MP4_ERROR_AAC_DECODE_FAILED;
    if (slot->codec.decodedSample == 0)
        sceKernelMemset(slot->codec.outBuf, 0, 4096);

    return 0;
}

/* Subroutine mp4AacInitCodecSlot - Address 0x000048C4 */
static s32 mp4AacInitCodecSlot(s32 id, s32 sampleRate)
{
    Mp4AacSlot *slot = mp4AacGetSlot(id);
    s32 ret;

    if (slot == NULL)
        return SCE_MP4_ERROR_AAC_NOT_INITIALIZED;
    slot->codec.edramAddr = slot->work;
    slot->codec.neededMem = SCE_MP4_AAC_WORK_SIZE;
    slot->codec.unk20 = 1;
    slot->codec.unk40.v32 = sampleRate;
    slot->codec.unk44.v8.u44 = 0;
    slot->codec.unk44.v8.u45 = 0;
    ret = sceAudiocodecInit(&slot->codec, SCE_MP4_AAC_CODEC);

    return (ret < 0) ? ret : 0;
}

/* Subroutine mp4DeleteGlobalMutexes - Address 0x00004970 */
static s32 mp4DeleteGlobalMutexes(void)
{
    s32 ret = 0;
    s32 res;

    if (g_mp4.mutexFlags & 2) {
        res = mp4DeleteLwMutex(&g_mp4.aacMutex);
        g_mp4.mutexFlags &= ~2;
        if (res < 0)
            ret = res;
    }
    if (g_mp4.mutexFlags & 1) {
        res = mp4DeleteLwMutex(&g_mp4.mutex);
        g_mp4.mutexFlags &= ~1;
        if (res < 0)
            ret = res;
    }

    return ret;
}

/* Subroutine mp4DeleteLwMutex - Address 0x00004A08 */
static s32 mp4DeleteLwMutex(SceLwMutex *mutex)
{
    return sceKernelDeleteLwMutex(mutex);
}

/* Subroutine mp4CreateGlobalMutexes - Address 0x00004A24 */
static s32 mp4CreateGlobalMutexes(void)
{
    s32 ret = sceKernelCreateLwMutex(&g_mp4.mutex, "SceMp4", 0x300, 0, NULL);

    if (ret >= 0) {
        g_mp4.mutexFlags |= 1;
        ret = sceKernelCreateLwMutex(&g_mp4.aacMutex, "SceMp4AacDec", 0x300, 0, NULL);
        if (ret >= 0)
            g_mp4.mutexFlags |= 2;
    }

    return ret;
}

/* Subroutine mp4CreateLwMutex - Address 0x00004ABC */
static s32 mp4CreateLwMutex(SceLwMutex *mutex, const char *name, s32 initCount)
{
    return sceKernelCreateLwMutex(mutex, name, 0x300, initCount, NULL);
}

/* Subroutine mp4LockLwMutex - Address 0x00004AE0 */
static s32 mp4LockLwMutex(SceLwMutex *mutex)
{
    return sceKernelLockLwMutex(mutex, 1, NULL);
}

/* Subroutine mp4UnlockLwMutex - Address 0x00004B00 */
static s32 mp4UnlockLwMutex(SceLwMutex *mutex)
{
    return sceKernelUnlockLwMutex(mutex, 1);
}

/* Subroutine mp4IsInitialized - Address 0x00004B1C */
static s32 mp4IsInitialized(void)
{
    return (g_mp4.magic == SCE_MP4_LIB_MAGIC) ? 0 : SCE_MP4_ERROR_NOT_INITIALIZED;
}

/* Subroutine mp4InitHeap - Address 0x00004B40 */
static s32 mp4InitHeap(u32 size)
{
    if (g_mp4.magic == SCE_MP4_LIB_MAGIC)
        return SCE_MP4_ERROR_ALREADY_INITIALIZED;
    g_mp4.heap = mp4UserHeapCreate("SceMp4DemuxResource", size, 0, NULL);
    if (g_mp4.heap == NULL)
        return SCE_MP4_ERROR_NOT_INITIALIZED;
    g_mp4.magic = SCE_MP4_LIB_MAGIC;
    g_mp4.heapSize = size;
    g_mp4.version = 0x31303030;

    return 0;
}

/* Subroutine mp4TermHeap - Address 0x00004BE0 */
static s32 mp4TermHeap(void)
{
    s32 ret;

    if (g_mp4.magic != SCE_MP4_LIB_MAGIC)
        return SCE_MP4_ERROR_NOT_INITIALIZED;
    ret = mp4UserHeapDelete(g_mp4.heap);
    g_mp4.magic = 0;
    g_mp4.version = 0;
    g_mp4.heap = NULL;
    g_mp4.heapSize = 0;

    return ret;
}

/* Subroutine mp4HeapAllocWrap - Address 0x00004C44 */
static void *mp4HeapAllocWrap(Mp4Heap *heap, u32 size)
{
    return mp4UserHeapAlloc(heap, size);
}

/* Subroutine mp4HeapFreeWrap - Address 0x00004C60 */
static s32 mp4HeapFreeWrap(Mp4Heap *heap, void *ptr)
{
    return mp4UserHeapFree(heap, ptr);
}

/* Subroutine sceMp4Create - Address 0x00004C7C */
s32 sceMp4Create(SceMp4 *mp4, const SceMp4Callbacks *callbacks, void *readBuf, s32 readBufSize)
{
    s32 ret;

    MP4_CHECK_STACK(4064);
    ret = mp4IsInitialized();
    if (ret < 0)
        return ret;
    if (mp4 == NULL)
        return SCE_MP4_ERROR_INVALID_VALUE;
    if (mp4ValidateHandle(mp4) == 0)
        return SCE_MP4_ERROR_ALREADY_INITIALIZED;
    mp4LockLwMutex(&g_mp4.mutex);
    ret = mp4CreateInternal(mp4, callbacks, readBuf, readBufSize);
    mp4UnlockLwMutex(&g_mp4.mutex);

    return ret;
}

/* Subroutine sceMp4Delete - Address 0x00004D54 */
s32 sceMp4Delete(SceMp4 *mp4)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(&g_mp4.mutex);
    mp4LockLwMutex(mp4GetSampleBufMutex(mp4));
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4DeleteInternal(mp4);
    mp4UnlockLwMutex(&g_mp4.mutex);
end:
    return ret;
}

/* Subroutine sceMp4InitAu - Address 0x00004E0C */
s32 sceMp4InitAu(SceMp4 *mp4, s32 esBuf, SceMpegAu *au)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4InitAuInternal(mp4, esBuf, au);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4GetMovieInfo - Address 0x00004EC0 */
s32 sceMp4GetMovieInfo(SceMp4 *mp4, SceMp4MovieInfo *info)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4GetMovieInfoInternal(mp4, info);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4GetNumberOfSpecificTrack - Address 0x00004F64 */
s32 sceMp4GetNumberOfSpecificTrack(SceMp4 *mp4, u32 type)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4CountTracksInternal(mp4, type);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4RegistTrack - Address 0x00005008 */
s32 sceMp4RegistTrack(SceMp4 *mp4, u32 type, s32 index, const SceMp4Callbacks *callbacks, SceMp4Track *track)
{
    s32 ret;

    MP4_CHECK_STACK(4064);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4RegistTrackInternal(mp4, type, index, callbacks, (Mp4Track *)track);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4UnregistTrack - Address 0x000050DC */
s32 sceMp4UnregistTrack(SceMp4 *mp4, SceMp4Track *track)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4UnregistTrackInternal(mp4, (Mp4Track *)track);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4GetAvcTrackInfoData - Address 0x00005180 */
s32 sceMp4GetAvcTrackInfoData(SceMp4 *mp4, SceMp4Track *track, SceMp4AvcTrackInfo *info)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4GetAvcTrackInfoInternal(mp4, (Mp4Track *)track, info);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4GetAacTrackInfoData - Address 0x00005234 */
s32 sceMp4GetAacTrackInfoData(SceMp4 *mp4, SceMp4Track *track, SceMp4AacTrackInfo *info)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4GetAacTrackInfoInternal(mp4, (Mp4Track *)track, info);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4GetTrackNumOfEditList - Address 0x000052E8 */
s32 sceMp4GetTrackNumOfEditList(SceMp4 *mp4, SceMp4Track *track)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4GetEditListCountInternal(mp4, (Mp4Track *)track);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4GetTrackEditList - Address 0x0000538C */
s32 sceMp4GetTrackEditList(SceMp4 *mp4, SceMp4Track *track, SceMp4EditListEntry *entries, s32 maxEntries)
{
    s32 ret;

    MP4_CHECK_STACK(4064);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4GetEditListInternal(mp4, (Mp4Track *)track, entries, maxEntries);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4GetNumberOfMetaData - Address 0x00005450 */
s32 sceMp4GetNumberOfMetaData(SceMp4 *mp4, SceMp4Track *track)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4GetMetaCountInternal(mp4, (Mp4Track *)track);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4GetMetaDataInfo - Address 0x000054F4 */
s32 sceMp4GetMetaDataInfo(SceMp4 *mp4, SceMp4Track *track, s32 index, SceMp4MetaDataInfo *info)
{
    SmfMetaDataHandle handle = NULL;
    s32 ret;

    MP4_CHECK_STACK(4064);
    ret = mp4IsInitialized();
    if (ret < 0)
        return ret;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        return ret;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4GetMetaInfoInternal(mp4, (Mp4Track *)track, index, &handle, info);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));

    return ret;
}

/* Subroutine sceMp4GetMetaData - Address 0x000055BC */
s32 sceMp4GetMetaData(SceMp4 *mp4, SceMp4Track *track, s32 index, void *buf, s32 size)
{
    s32 ret;

    MP4_CHECK_STACK(4064);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4GetMetaDataInternal(mp4, (Mp4Track *)track, index, buf, size);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4GetSampleNumWithTimeStamp - Address 0x00005690 */
s32 sceMp4GetSampleNumWithTimeStamp(SceMp4 *mp4, SceMp4Track *track, const u32 *timeStamp)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4GetSampleNumWithTsInternal(mp4, (Mp4Track *)track, timeStamp);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4SearchSyncSampleNum - Address 0x00005744 */
s32 sceMp4SearchSyncSampleNum(SceMp4 *mp4, SceMp4Track *track, s32 direction, s32 sample)
{
    s32 ret;

    MP4_CHECK_STACK(4064);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4SearchSyncSampleInternal(mp4, (Mp4Track *)track, direction, sample);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4TrackSampleBufConstruct - Address 0x00005808 */
s32 sceMp4TrackSampleBufConstruct(SceMp4 *mp4, SceMp4Track *track, void *buf, s32 bufSize, s32 maxSamples,
    s32 avgSampleSize, s32 maxSampleSize, s32 readBufSize)
{
    s32 ret;

    MP4_CHECK_STACK(4048);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4SampleBufConstructInternal(mp4, (Mp4Track *)track, buf, bufSize, maxSamples, avgSampleSize, maxSampleSize,
        readBufSize);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4TrackSampleBufDestruct - Address 0x0000590C */
s32 sceMp4TrackSampleBufDestruct(SceMp4 *mp4, SceMp4Track *track)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4SampleBufDestructInternal(mp4, (Mp4Track *)track);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4TrackSampleBufFlush - Address 0x000059B0 */
s32 sceMp4TrackSampleBufFlush(SceMp4 *mp4, SceMp4Track *track)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4SampleBufFlushInternal(mp4, (Mp4Track *)track);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4TrackSampleBufAvailableSize - Address 0x00005A54 */
s32 sceMp4TrackSampleBufAvailableSize(SceMp4 *mp4, SceMp4Track *track, s32 *samples, s32 *bytes)
{
    s32 ret;

    MP4_CHECK_STACK(4064);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4SampleBufAvailableInternal(mp4, (Mp4Track *)track, samples, bytes);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4TrackSampleBufPut - Address 0x00005B18 */
s32 sceMp4TrackSampleBufPut(SceMp4 *mp4, SceMp4Track *track, s32 maxSamples)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetSampleBufMutex(mp4));
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4SampleBufPutInternal(mp4, (Mp4Track *)track, maxSamples);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
    mp4UnlockLwMutex(mp4GetSampleBufMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4GetAvcAu - Address 0x00005BEC */
s32 sceMp4GetAvcAu(SceMp4 *mp4, SceMp4Track *track, SceMpegAu *au, SceMp4SampleInfo *info)
{
    s32 ret;

    MP4_CHECK_STACK(4064);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4GetAvcAuInternal(mp4, (Mp4Track *)track, au, info);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4GetAacAu - Address 0x00005CB0 */
s32 sceMp4GetAacAu(SceMp4 *mp4, SceMp4Track *track, SceMpegAu *au, SceMp4SampleInfo *info)
{
    s32 ret;

    MP4_CHECK_STACK(4064);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4GetAacAuInternal(mp4, (Mp4Track *)track, au, info);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4PutSampleNum - Address 0x00005D74 */
s32 sceMp4PutSampleNum(SceMp4 *mp4, SceMp4Track *track, u32 sample)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4PutSampleNumInternal(mp4, (Mp4Track *)track, sample);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4GetSampleNum - Address 0x00005E28 */
s32 sceMp4GetSampleNum(SceMp4 *mp4, SceMp4Track *track)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4GetSampleNumInternal(mp4, (Mp4Track *)track);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4GetSampleInfo - Address 0x00005ECC */
s32 sceMp4GetSampleInfo(SceMp4 *mp4, SceMp4Track *track, s32 sample, SceMp4SampleInfo *info)
{
    s32 ret;

    MP4_CHECK_STACK(4064);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4GetSampleInfoInternal(mp4, (Mp4Track *)track, sample, info);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4GetAvcParamSet - Address 0x00005F90 */
s32 sceMp4GetAvcParamSet(SceMp4 *mp4, SceMp4Track *track, s32 sample, SceMp4AvcParamSet *paramSet)
{
    s32 ret;

    MP4_CHECK_STACK(4064);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4GetAvcParamSetInternal(mp4, (Mp4Track *)track, sample, paramSet);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4GetAvcAuWithoutSampleBuf - Address 0x00006054 */
s32 sceMp4GetAvcAuWithoutSampleBuf(SceMp4 *mp4, SceMp4Track *track, s32 sample, void *esBuf, SceSize esSize,
    SceMpegAu *au)
{
    s32 ret;

    MP4_CHECK_STACK(4064);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4GetAvcAuDirectInternal(mp4, (Mp4Track *)track, sample, esBuf, esSize, au);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4GetAacAuWithoutSampleBuf - Address 0x00006138 */
s32 sceMp4GetAacAuWithoutSampleBuf(SceMp4 *mp4, SceMp4Track *track, s32 sample, void *esBuf, SceSize esSize,
    SceMpegAu *au)
{
    s32 ret;

    MP4_CHECK_STACK(4064);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4ValidateHandle(mp4);
    if (ret < 0)
        goto end;
    mp4LockLwMutex(mp4GetDataMutex(mp4));
    ret = mp4GetAacAuDirectInternal(mp4, (Mp4Track *)track, sample, esBuf, esSize, au);
    mp4UnlockLwMutex(mp4GetDataMutex(mp4));
end:
    return ret;
}

/* Subroutine sceMp4AacDecodeInitResource - Address 0x0000621C */
s32 sceMp4AacDecodeInitResource(s32 count)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        return ret;
    mp4LockLwMutex(&g_mp4.aacMutex);
    ret = mp4AacInitResourceWrap(count);
    mp4UnlockLwMutex(&g_mp4.aacMutex);

    return ret;
}

/* Subroutine sceMp4AacDecodeTermResource - Address 0x000062A0 */
s32 sceMp4AacDecodeTermResource(void)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    mp4LockLwMutex(&g_mp4.aacMutex);
    ret = mp4AacTermResourceWrap();
    mp4UnlockLwMutex(&g_mp4.aacMutex);
end:
    return ret;
}

/* Subroutine sceMp4AacDecodeInit - Address 0x00006318 */
s32 sceMp4AacDecodeInit(s32 *id)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    mp4LockLwMutex(&g_mp4.aacMutex);
    ret = mp4AacOpenSlot(id, 48000);
    mp4UnlockLwMutex(&g_mp4.aacMutex);
end:
    return ret;
}

/* Subroutine sceMp4AacDecodeExit - Address 0x000063A0 */
s32 sceMp4AacDecodeExit(const s32 *id)
{
    s32 ret;

    MP4_CHECK_STACK(4080);
    ret = mp4IsInitialized();
    if (ret < 0)
        return ret;
    mp4LockLwMutex(&g_mp4.aacMutex);
    ret = mp4AacCloseSlot(id);
    mp4UnlockLwMutex(&g_mp4.aacMutex);

    return ret;
}

/* Subroutine sceMp4AacDecode - Address 0x00006424 */
s32 sceMp4AacDecode(s32 *id, const SceMpegAu *au, void *pcm, s32 reinit, s32 sampleRate)
{
    s32 ret;

    MP4_CHECK_STACK(4064);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    mp4LockLwMutex(&g_mp4.aacMutex);
    ret = mp4AacDecodeSlotWrap(id, au, pcm, reinit, sampleRate);
    mp4UnlockLwMutex(&g_mp4.aacMutex);
end:
    return ret;
}

/* Subroutine sceMp4TrackSampleBufQueryMemSize - Address 0x000064E4 */
s32 sceMp4TrackSampleBufQueryMemSize(SceMp4 *mp4, s32 maxSamples, s32 avgSampleSize, s32 maxSampleSize,
    s32 readBufSize)
{
    s32 ret;

    MP4_CHECK_STACK(4064);
    ret = mp4IsInitialized();
    if (ret < 0)
        goto end;
    ret = mp4QuerySampleBufSizeInternal(mp4, maxSamples, avgSampleSize, maxSampleSize, readBufSize);
end:
    return ret;
}

/* Subroutine mp4GetMetaCountInternal - Address 0x00006574 */
static s32 mp4GetMetaCountInternal(SceMp4 *mp4, Mp4Track *track)
{
    SmfTrackHandle handle = (track != NULL) ? track->handle : NULL;
    s32 count;
    s32 res;

    res = smf_ApPs_GetMetaDataNum((*mp4)->movie, handle, &count);
    if (res == 0)
        return count;

    return (res == 0x2003) ? SCE_MP4_ERROR_BAD_DATA : SCE_MP4_ERROR_INVALID_VALUE;
}

/* Subroutine mp4GetMetaInfoInternal - Address 0x000065D0 */
static s32 mp4GetMetaInfoInternal(SceMp4 *mp4, Mp4Track *track, s32 index, SmfMetaDataHandle *handle,
    SceMp4MetaDataInfo *info)
{
    struct SceMp4Context *context = *mp4;
    SmfTrackHandle trackHandle = (track != NULL) ? track->handle : NULL;
    u16 size;
    s32 count;
    s32 res;
    u16 language;

    count = mp4GetMetaCountInternal(mp4, track);
    if (count < 0)
        return count;
    if (index >= count || info == NULL)
        return SCE_MP4_ERROR_INVALID_VALUE;

    res = smf_ApPs_GetMetaDataHndlByIndex(context->movie, trackHandle, index + 1, handle, &info->type, &info->language,
        &info->encoding, &size);
    info->dataSize = size;
    if (res != 0)
        return (res == 0x2003) ? SCE_MP4_ERROR_BAD_DATA : SCE_MP4_ERROR_INVALID_VALUE;

    language = info->language;
    info->index = index;
    info->isIso639 = language >> 15;
    info->language = language & 0x7FFF;
    info->unk9[0] = 0;
    info->unk9[1] = 0;
    info->unk9[2] = 0;

    return 0;
}

/* Subroutine mp4GetMetaDataInternal - Address 0x000066D4 */
static s32 mp4GetMetaDataInternal(SceMp4 *mp4, Mp4Track *track, s32 index, void *buf, s32 size)
{
    SceMp4MetaDataInfo info;
    SmfMetaDataHandle handle;
    s32 ret;
    s32 res;

    if (buf == NULL || size < 0)
        return SCE_MP4_ERROR_INVALID_VALUE;
    ret = mp4GetMetaInfoInternal(mp4, track, index, &handle, &info);
    if (ret < 0)
        return ret;
    if (info.dataSize < size)
        return SCE_MP4_ERROR_INVALID_VALUE;
    res = smf_ApPs_GetMetaData(handle, 0, 0, buf);
    if (res != 0)
        return (res == 0x2003) ? SCE_MP4_ERROR_BAD_DATA : SCE_MP4_ERROR_INVALID_VALUE;

    return 0;
}

/* Subroutine mp4StrCmp - Address 0x00006780 */
static s32 mp4StrCmp(const char *lhs, const char *rhs)
{
    if (lhs == NULL || rhs == NULL) {
        if (lhs == rhs)
            return 0;
        return (lhs != NULL) ? 1 : -1;
    }
    while (*lhs == *rhs) {
        if (*lhs == '\0')
            return 0;
        lhs++;
        rhs++;
    }

    return *lhs - *rhs;
}

/* Subroutine mp4ReadBeUint - Address 0x00006800 */
static u32 mp4ReadBeUint(const u8 *p, s32 size)
{
    switch (size) {
    case 1:
        return p[0];
    case 2:
        return (u16)((p[0] << 8) + p[1]);
    case 3:
        return (p[0] << 16) + (p[1] << 8) + p[2];
    case 4:
        return (p[0] << 24) + (p[1] << 16) + (p[2] << 8) + p[3];
    default:
        return 0;
    }
}

/* Subroutine mp4UserHeapCreate - Address 0x000068A8 */
static Mp4Heap *mp4UserHeapCreate(const char *name, u32 size, u32 attr, void *option __attribute__((unused)))
{
    Mp4Heap *heap = NULL;
    u32 alignedSize = UPALIGN256(size);
    SceUID fpl;
    s32 intr;
    s32 i;

    fpl = sceKernelCreateFpl(name, 2, (attr & 0x4000) ? 0x4000 : 0, alignedSize, 1, NULL);
    if (fpl < 0)
        return NULL;
    if (sceKernelTryAllocateFpl(fpl, (void **)&heap) < 0) {
        sceKernelDeleteFpl(fpl);
        return NULL;
    }
    heap->fpl = fpl;
    heap->flags = ((attr & 1) ? alignedSize : 0) | ((attr & 0x4000) ? 1 : 0);
    for (i = 0; name[i] != '\0' && i < 31; i++)
        heap->name[i] = name[i];
    heap->name[i] = '\0';
    heap->size = alignedSize;
    heap->numAllocs = 0;
    heap->numSegments = 1;
    if (sceKernelCreateLwMutex(&heap->mutex, name, SCE_KERNEL_LWMUTEX_RECURSIVE, 0, NULL) < 0) {
        sceKernelDeleteFpl(fpl);
        return NULL;
    }
    heap->next = (Mp4Segment *)&heap->next;
    heap->prev = (Mp4Segment *)&heap->next;
    mp4BlockInit(&heap->arena, alignedSize - 96);
    intr = sceKernelCpuSuspendIntr();
    heap->magic = (u32)heap + 1;
    g_mp4HeapCount++;
    sceKernelCpuResumeIntr(intr);

    return heap;
}

/* Subroutine mp4UserHeapDelete - Address 0x00006A1C */
static s32 mp4UserHeapDelete(Mp4Heap *heap)
{
    Mp4Segment *segment;
    SceUID fpl;
    s32 intr;
    s32 ret;

    if (heap == NULL || heap->magic != (u32)heap + 1)
        return SCE_ERROR_INVALID_ID;
    ret = sceKernelLockLwMutex(&heap->mutex, 1, NULL);
    if (ret < 0)
        return ret;
    heap->magic = 0;
    sceKernelUnlockLwMutex(&heap->mutex, 1);
    sceKernelDeleteLwMutex(&heap->mutex);

    segment = heap->next;
    for (;;) {
        segment->arena.magic = 0;
        sceKernelDeleteFpl(segment->arena.fpl);
        if (segment == (Mp4Segment *)&heap->next)
            break;
        segment = segment->next;
    }
    fpl = heap->fpl;
    heap->arena.magic = 0;
    sceKernelDeleteFpl(fpl);
    intr = sceKernelCpuSuspendIntr();
    g_mp4HeapCount--;
    sceKernelCpuResumeIntr(intr);

    return 0;
}

/* Subroutine mp4UserHeapAllocOpt - Address 0x00006AF0 */
static void *mp4UserHeapAllocOpt(Mp4Heap *heap, u32 size, const u32 *option)
{
    Mp4Segment *segment;
    void *ptr;
    void *mem;
    u32 align = 0;
    u32 grow;
    u32 need;
    SceUID fpl;

    if (option != NULL) {
        if (option[0] < 8)
            return NULL;
        align = option[1];
        if (align == 0 || (align & 3) != 0 || (align & (align - 1)) != 0)
            return NULL;
    }
    if (heap == NULL || heap->magic != (u32)heap + 1)
        return NULL;
    if (sceKernelLockLwMutex(&heap->mutex, 1, NULL) < 0)
        return NULL;

    segment = heap->next;
    for (;;) {
        ptr = mp4BlockAlloc(&segment->arena, size, align);
        if (ptr != NULL) {
            heap->numAllocs++;
            sceKernelUnlockLwMutex(&heap->mutex, 1);
            return ptr;
        }
        if (segment == (Mp4Segment *)&heap->next)
            break;
        segment = segment->next;
    }

    if ((s32)heap->flags < 4) {
        heap->numAllocs++;
        sceKernelUnlockLwMutex(&heap->mutex, 1);
        return NULL;
    }

    grow = heap->flags & ~0xFF;
    need = UPALIGN8(size);
    if (align != 0) {
        u32 rem = (align - 1) & 0x28;
        u32 pad = (rem != 0) ? (align - rem) : 0;

        if (grow - 48 < need + pad)
            grow = UPALIGN256(need + pad + 48);
    } else {
        if (grow - 48 < size)
            grow = UPALIGN256(need + 48);
    }

    fpl = sceKernelCreateFpl(heap->name, 2, (heap->flags & 1) ? 0x4000 : 0, grow, 1, NULL);
    if (fpl >= 0) {
        mem = NULL;
        if (sceKernelTryAllocateFpl(fpl, &mem) >= 0) {
            Mp4Segment *newSegment = mem;

            heap->size += grow;
            heap->numSegments++;
            if (newSegment != NULL) {
                Mp4Segment *head = heap->next;

                newSegment->arena.fpl = fpl;
                newSegment->next = head;
                newSegment->prev = head->prev;
                head->prev = newSegment;
                newSegment->prev->next = newSegment;
                mp4BlockInit(&newSegment->arena, grow - 8);
                ptr = mp4BlockAlloc(&newSegment->arena, size, align);
            }
            heap->numAllocs++;
            sceKernelUnlockLwMutex(&heap->mutex, 1);
            return ptr;
        }
        sceKernelDeleteFpl(fpl);
    }
    sceKernelUnlockLwMutex(&heap->mutex, 1);

    return NULL;
}

/* Subroutine mp4UserHeapFree - Address 0x00006D44 */
static s32 mp4UserHeapFree(Mp4Heap *heap, void *ptr)
{
    Mp4Segment *segment;
    s32 ret;

    if (heap == NULL || heap->magic != (u32)heap + 1)
        return SCE_ERROR_INVALID_ID;
    ret = sceKernelLockLwMutex(&heap->mutex, 1, NULL);
    if (ret < 0)
        return ret;
    if (ptr != NULL) {
        segment = heap->next;
        while (mp4BlockFree(&segment->arena, ptr) != 0) {
            if (segment == (Mp4Segment *)&heap->next) {
                sceKernelUnlockLwMutex(&heap->mutex, 1);
                return SCE_ERROR_INVALID_POINTER;
            }
            segment = segment->next;
        }
        if (segment != (Mp4Segment *)&heap->next && mp4BlockIsEmpty(&segment->arena)) {
            segment->arena.magic = 0;
            segment->next->prev = segment->prev;
            segment->prev->next = segment->next;
            heap->numSegments--;
            heap->size -= UPALIGN256(segment->arena.size);
            sceKernelDeleteFpl(segment->arena.fpl);
        }
        heap->numAllocs--;
    }
    sceKernelUnlockLwMutex(&heap->mutex, 1);

    return 0;
}

/* Subroutine mp4UserHeapAlloc - Address 0x00006E9C */
static void *mp4UserHeapAlloc(Mp4Heap *heap, u32 size)
{
    return mp4UserHeapAllocOpt(heap, size, NULL);
}

/* Subroutine mp4BlockAlloc - Address 0x00006EB8 */
static void *mp4BlockAlloc(Mp4Arena *arena, u32 size, u32 align)
{
    Mp4Block *start;
    Mp4Block *prev;
    Mp4Block *cur;
    s32 units;

    if (arena == NULL || arena->magic != (u32)arena - 1)
        return NULL;
    if (size < 8)
        size = 8;
    units = ((size + 7) >> 3) + 1;
    start = arena->rover;
    prev = start;
    cur = prev->next;

    for (;;) {
        s32 curUnits = cur->units;

        if (curUnits >= units) {
            if (curUnits == units) {
                void *ptr = cur + 1;

                if (align == 0 || (u32)ptr % align == 0) {
                    prev->next = cur->next;
                    arena->rover = prev;
                    cur->next = (Mp4Block *)arena;
                    arena->usedUnits += cur->units;
                    return ptr;
                }
            } else {
                u32 tailUnits = 0;
                s32 needUnits = units;
                Mp4Block *link = NULL;
                s32 fits = 1;

                if (align != 0) {
                    u32 mis = (u32)(cur + (curUnits - units) + 1) % align;

                    if (mis != 0) {
                        tailUnits = mis >> 3;
                        needUnits = units + tailUnits;
                        if (curUnits < needUnits) {
                            fits = 0;
                        } else {
                            link = cur;
                            if (curUnits == needUnits) {
                                link = prev;
                                prev->next = cur->next;
                            }
                        }
                    }
                }
                if (fits) {
                    void *ptr;

                    cur->units = curUnits - needUnits;
                    cur += curUnits - needUnits;
                    ptr = cur + 1;
                    cur->units = units;
                    if (tailUnits != 0) {
                        Mp4Block *tail = cur + units;

                        tail->next = link->next;
                        tail->units = tailUnits;
                        link->next = tail;
                    }
                    arena->rover = prev;
                    cur->next = (Mp4Block *)arena;
                    arena->usedUnits += cur->units;
                    return ptr;
                }
            }
        }
        if (cur == start)
            return NULL;
        prev = cur;
        cur = cur->next;
    }
}

/* Subroutine mp4BlockFree - Address 0x00007008 */
static s32 mp4BlockFree(Mp4Arena *arena, void *ptr)
{
    Mp4Block *block;
    Mp4Block *p;
    Mp4Block *next;

    if (arena == NULL || arena->magic != (u32)arena - 1)
        return -4;
    if (ptr == NULL)
        return -1;
    block = (Mp4Block *)ptr - 1;
    if (block->next != (Mp4Block *)arena || block->units <= 0)
        return -1;
    if (block < (Mp4Block *)(arena + 1) || (u8 *)block >= (u8 *)arena + arena->size)
        return -2;

    p = arena->rover;
    while (!(block > p && block < p->next)) {
        if (block == p)
            return -3;
        if (p >= p->next && (block > p || block < p->next))
            break;
        p = p->next;
    }
    next = p->next;
    if (block < next && next < block + block->units)
        return -3;
    if (p < block && block < p + p->units)
        return -3;

    if (block->units >= 2) {
        block[1].next = (Mp4Block *)0xDEADBEEF;
        block[1].units = 0xDEADBEEF;
        if (p->units >= 3) {
            Mp4Block *end = block + block->units;

            end[-1].units = 0xDEADBEEF;
            end[-1].next = (Mp4Block *)0xDEADBEEF;
        }
    }
    arena->usedUnits -= block->units;
    if (block + block->units == next && next->units > 0) {
        block->units += next->units;
        block->next = next->next;
        next->next = NULL;
        next->units = 0;
    } else {
        block->next = next;
    }
    if (p + p->units == block) {
        p->units += block->units;
        p->next = block->next;
        block->next = NULL;
        block->units = 0;
    } else {
        p->next = block;
    }
    arena->rover = p;

    return 0;
}

/* Subroutine mp4BlockInit - Address 0x000071F0 */
static void mp4BlockInit(Mp4Arena *arena, u32 size)
{
    Mp4Block *first;
    Mp4Block *last;
    u32 units;

    if (arena == NULL || size < 49)
        return;
    units = (size - sizeof(Mp4Arena)) >> 3;
    first = (Mp4Block *)(arena + 1);
    last = first + units - 1;
    arena->magic = (u32)arena - 1;
    arena->size = size;
    arena->usedUnits = 0;
    arena->rover = first;
    first->next = last;
    first->units = units - 1;
    last->next = first;
    last->units = 0;
}

/* Subroutine mp4BlockIsEmpty - Address 0x00007248 */
static s32 mp4BlockIsEmpty(const Mp4Arena *arena)
{
    if (arena == NULL || arena->magic != (u32)arena - 1)
        return 0;
    return (arena->usedUnits == 0) ? 1 : 0;
}
