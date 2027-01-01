/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * libmpeg: demultiplexes PSMF (MPEG2 program) streams from a ring buffer into access units and decodes them with
 * the AVC decoder of the Media Engine and the ATRAC decoder.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2, sys661/kernel/src/mpeg),
 * checked against and corrected for the 6.60 module.
 */

#include <common_imp.h>
#include <sysmem_utils_kernel.h>
#include <threadman_kernel.h>
#include <threadman_user.h>
#include <usersystemlib_kernel.h>

#include "mpeg_int.h"

SCE_MODULE_INFO("sceMpeg_library", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 10);
SCE_SDK_VERSION(SDK_VERSION);

#define ALIGN_64(x) (((u32)(x) + 63) & ~63)

#define CHECK_STACK(size, ret) \
    if (mpegCheckThreadStack() < (size)) \
        return (ret)

static s32 mpegFlushStreamInternal(SceMpeg *mpeg, SceMpegStream *stream);
static s32 mpegFlushAllStreamInternal(SceMpeg *mpeg);
static s32 mpegUnRegistStreamInternal(SceMpeg *mpeg, SceMpegStream *stream);
static SceMpegStream *mpegRegistStreamInternal(SceMpeg *mpeg, s32 type, s32 ch);
static s32 mpegInitInternal(void);
static s32 mpegFinishInternal(void);
static s32 mpegQueryMemSizeInternal(s32 mode);
static s32 mpegCreateInternal(SceMpeg *mpeg, void *data, s32 size, SceMpegRingbuffer *rb, s32 frameWidth, s32 mode,
    void *ddrTop);
static s32 mpegDeleteInternal(SceMpeg *mpeg);
static s32 mpegInitAuInternal(SceMpeg *mpeg, s32 esBuf, SceMpegAu *au);
static SceMpegAvcResource *mpegGetAvcResource(void);
static u32 mpegGetInitFlags(void);
static u32 mpegSetInitFlags(u32 flags);
static s32 mpegInitStream(SceMpeg *mpeg, s32 type, s32 ch, u8 *epBuf, SceMpegStream *stream);
static s32 mpegAvcDecodeModeInternal(SceMpeg *mpeg, SceMpegAvcMode *mode);
static s32 mpegAvcDecodeDetailIndexInternal(SceMpeg *mpeg, s32 index, SceMpegAvcDetail *detail);
static s32 mpegGetVideoCodec(SceMpeg *mpeg, SceVideocodecCodec **codec);
static s32 mpegAvcDecodeInternal(SceMpeg *mpeg, SceMpegAu *au, s32 frameWidth, void **buffers, s32 *numPictures);
static s32 mpegAvcDecodeStopInternal(SceMpeg *mpeg, s32 frameWidth, void **buffers, s32 *numPictures);
static s32 mpegAvcDecodeFlushInternal(SceMpeg *mpeg);
static s32 mpegAvcDecodeDetailInternal(SceMpeg *mpeg, SceMpegAvcDetail *detail);
static s32 mpegAvcInitYCbCrInternal(SceMpeg *mpeg, s32 mode, s32 width, s32 height, void *ycbcr);
static s32 mpegAvcQueryYCbCrSizeInternal(SceMpeg *mpeg, s32 mode, s32 width, s32 height, s32 *size);
static s32 mpegAvcCscInternal(SceMpeg *mpeg, SceMpegYCrCbBuffer *src, SceMpegCscRange *range, s32 frameWidth,
    void *dst);
static s32 mpegAvcCopyYCbCrInternal(SceMpeg *mpeg, SceMpegYCrCbBuffer *dst, SceMpegYCrCbBuffer *src);
static s32 mpegAvcConvertToYuv420Internal(SceMpeg *mpeg, void *dst, SceMpegYCrCbBuffer *src, s32 flags);
static s32 mpegAvcDecodeYCbCrInternal(SceMpeg *mpeg, SceMpegAu *au, SceMpegYCrCbBuffer **buffers, s32 *numPictures);
static s32 mpegAvcDecodeStopYCbCrInternal(SceMpeg *mpeg, SceMpegYCrCbBuffer **buffers, s32 *numPictures);
static s32 mpegAvcGetPlaneSizes(u32 width, u32 height, u32 *evenSize, u32 *oddSize);
static s32 mpegAvcConvertYCbCr(SceMpeg *mpeg, SceMpegYCrCbBuffer *dst, SceMpegYCrCbBuffer *src, s32 index);
static s32 mpegAvcCopyPictures(SceMpeg *mpeg, SceMpegYCrCbBuffer **buffers, s32 *numPictures);
static s32 mpegAvcConvertPicture(SceMpegYCrCbBuffer *dst, s32 index, u32 widthMb, u32 heightMb, u8 **planes);
static s32 mpegAtracDecodeInternal(SceMpeg *mpeg, SceMpegAu *au, void *pcm, s32 init);
static s32 mpegQueryStreamOffsetInternal(SceMpeg *mpeg, const u8 *header, u32 *offset);
static s32 mpegCheckHandle(SceMpeg *mpeg);
static s32 mpegQueryStreamSizeInternal(const u8 *header, u32 *size);
static s32 mpegGetPsmfVersion(const u8 *header);
static void *mpegFindStreamEntry(u32 id, SceMpegWork *work, s32 kind);
static s32 mpegPeekPackets(SceMpegStreamSlot *slot, s32 skip, s32 maxCount, SceMpegPesInfo *pes, s32 *count);
static s32 mpegPopPackets(SceMpegStreamSlot *slot, s32 count, s32 *popped);
static s32 mpegDemux(SceMpeg *mpeg, SceMpegRingbuffer *rb, s32 numPackets, u32 *numParsed);
static void mpegBitstreamSkip(SceMpegBitstream *bs, u32 numBits);
static s32 mpegParsePackHeader(SceMpegBitstream *bs, SceMpegPackHeader *pack);
static s32 mpegParsePesPacket(SceMpegBitstream *bs, SceMpegPesInfo *pes);
static s32 mpegRingbufferPutInternal(SceMpegRingbuffer *rb, s32 numPackets, s32 available);
static s32 mpegRingbufferWritePackets(SceMpegRingbuffer *rb, s32 numPackets, s32 available);
static s32 mpegRingbufferAvailableSizeInternal(SceMpegRingbuffer *rb);
static s32 mpegRingbufferQueryMemSizeInternal(s32 packets);
static s32 mpegRingbufferQueryPackNumInternal(u32 memSize);
static s32 mpegRingbufferConstructInternal(SceMpegRingbuffer *rb, s32 packets, void *data, s32 size,
    SceMpegRingbufferCB callback, void *callbackArg);
static s32 mpegRingbufferDestructInternal(SceMpegRingbuffer *rb);
static s32 mpegRingbufferGetUsedSize(SceMpegRingbuffer *rb);
static s32 mpegRingbufferConsume(SceMpegRingbuffer *rb, s32 numPackets);
static void mpegRingbufferUpdateOldest(SceMpegRingbuffer *rb, s32 *oldest, u8 *data);
static s32 mpegGetAu(SceMpeg *mpeg, SceMpegStream *stream, u32 type, SceMpegAu *au);
static s32 mpegGetPcmAuInternal(SceMpeg *mpeg, SceMpegStream *stream, SceMpegAu *au, u32 *attr);
static s32 mpegGetUserdataAuInternal(SceMpeg *mpeg, SceMpegStream *stream, u32 type, SceMpegAu *au, u8 *header);
static s32 mpegGetAtracAuInternal(SceMpeg *mpeg, SceMpegStream *stream, SceMpegAu *au, void **es);
static s32 mpegRingbufferCompareData(SceMpegRingbuffer *rb, u8 *a, u8 *b);
static s32 mpegGetAvcAuInternal(SceMpeg *mpeg, SceMpegStream *stream, SceMpegAu *au, u32 *attr);
static s32 mpegGetAvcEsAuInternal(SceMpeg *mpeg, const void *es, s32 size, SceMpegAu *au);
static s32 mpegGetAvcNalAuInternal(SceMpeg *mpeg, SceMpegAvcNal *nal, SceMpegAu *au);
static s32 mpegEsDescInit(SceMpegBasePESpacket *desc, const void *src, void *dst, SceMpegBasePESpacket *next,
    u32 size);
static s32 mpegEsDescSetNext(SceMpegBasePESpacket *desc, SceMpegBasePESpacket *next);
static s32 mpegGetUserdataAuType3(SceMpeg *mpeg, SceMpegStream *stream, SceMpegAu *au, u8 *header);
static void mpegEsDescFlushCache(SceMpegBasePESpacket *desc);
static s32 mpegEsCopyFlush(SceMpeg *mpeg, SceMpegEsCopy *copy, SceMpegAu *au);
static s32 mpegEsCopyAppend(SceMpeg *mpeg, SceMpegEsCopy *copy, const void *src, s32 size, u32 type, SceMpegAu *au);
static s32 mpegEsCopyFillTable(SceMpegEsCopy *copy);
static s32 mpegMallocAvcEsBufInternal(SceMpeg *mpeg);
static s32 mpegFreeAvcEsBufInternal(SceMpeg *mpeg, s32 esBuf);
static u8 *mpegGetEsAddr(SceMpeg *mpeg, s32 esBuf);
static s32 mpegQueryAtracEsSizeInternal(SceMpeg *mpeg, u32 *esSize, u32 *outSize);
static s32 mpegQueryPcmEsSizeInternal(SceMpeg *mpeg, u32 *esSize, u32 *outSize);
static s32 mpegQueryUserdataEsSizeInternal(SceMpeg *mpeg, u32 *esSize, u32 *outSize);
static s32 psmfGetUserdataSize(const u8 *data);
static u32 psmfGetAudioStreamType(const u8 *entry);
static u32 psmfGetEpMapFlag(const u8 *entry);
static u32 psmfGetEpOffset(const u8 *entry);
static u32 psmfGetEpCount(const u8 *map);
static const u8 *psmfGetEpEntry(const u8 *map, s32 index);
static const u8 *psmfGetEpMap(const u8 *data);
static SceMpegEsTable *mpegGetEsTable(SceMpeg *mpeg);
static s32 mpegReleaseEsTable(SceMpeg *mpeg);
static s32 mpegNextAvcRpAuInternal(SceMpeg *mpeg, SceMpegStream *stream);
static s32 mpegChangeGetAvcAuModeInternal(SceMpeg *mpeg, SceMpegStream *stream, s32 mode);
static s32 mpegChangeGetAuModeInternal(SceMpeg *mpeg, SceMpegStream *stream, s32 mode);
static s32 mpegCreateLwMutex(s32 count, const char *name, SceLwMutex *mutex);
static s32 mpegDeleteLwMutex(SceLwMutex *mutex);
static s32 mpegLockLwMutex(SceLwMutex *mutex);
static s32 mpegUnlockLwMutex(SceLwMutex *mutex);
static s32 mpegCheckThreadStack(void);
static s32 mpegAvcResourceInit(void);
static void *mpegAvcResourceGetEsBuf(void);
static void *mpegAvcResourceGetTopAddr(void);
static s32 mpegAvcResourceTerm(void);
static s32 mpegVideocodecCreate(void);
static s32 mpegVideocodecOpenGlobal(u32 *edramSize);
static s32 mpegVideocodecSetup(SceVideocodecCodec *codec, SceMpegAvcInfo *info, SceMpegAvcPicture *pictures,
    void *sei, s32 codecFlags, void **edramAddr, void *ddrTop, s32 width, s32 height, s32 numFrames, s32 extraParam);
static s32 mpegVideocodecReleaseEdram(void);
static void *mpegVideocodecGetEdramAddr(void);
static s32 mpegVideocodecDecode(SceVideocodecCodec *codec);
static s32 mpegVideocodecStop(SceVideocodecCodec *codec);
static s32 mpegVideocodecDelete(SceVideocodecCodec *codec);
static s32 mpegVideocodecSetOption(SceVideocodecCodec *codec, s32 option);
static s32 mpegAudiocodecCreate(s32 mode);
static s32 mpegAudiocodecCheckNeedMem(u32 *neededMem, s32 mode, u32 *isMode3);
static s32 mpegAudiocodecSetup(SceAudiocodecCodec *codec, void *edramAddr, u32 memSize, const u8 *param40,
    const u8 *param44);
static void mpegAudiocodecReleaseEdram(void);
static s32 mpegAudiocodecQueryMem(u32 *neededMem, s32 mode);
static void *mpegAudiocodecGetEdramAddr(u32 *isMode3);
static s32 mpegAudiocodecDecode(SceAudiocodecCodec *codec);
static s32 mpegStrncmp(const u8 *s1, const u8 *s2, s32 n);
static s32 mpegStrcmp(const char *s1, const char *s2);
static s32 mpegAbs(s32 value);
static u32 mpegMakeStreamId(s32 type, s32 ch);
static s32 mpegParseStreamId(s32 *type, u32 *ch, u32 id);
static u32 mpegGetStreamIdMask(s32 type);
static u16 mpegReadBe16(const u8 *data);
static s32 mpegReadBe24(const u8 *data);
static s32 mpegReadBe32(const u8 *data);
static u32 mpegReadBe(const u8 *data, s32 size);

/* 0x7E28: per stream type, the alignment of an access unit and the size of the header of each packet. */
static const struct {
    s32 alignment;
    s32 headerSize;
} g_streamParams[SCE_MPEG_STREAM_TYPES] = {
    { 0, 0 }, { 0, 4 }, { 0, 4 }, { 0, 2 }, { 0, 0 }, { 0, 2 }, { 0, 0 }
};

/* 0x7EB4: argument of sceMpegBaseCscChangePixelFormat() for each pixel mode. */
static const s32 g_pixelModes[4] = { 1, 2, 3, 0 };

/* 0x7EC4: size of the optional PES header fields, indexed by the four flags before the extension flag. */
static const u8 g_pesFieldBits[16] = {
    0x00, 0x10, 0x08, 0x18, 0x08, 0x18, 0x10, 0x20, 0x18, 0x28, 0x20, 0x30, 0x20, 0x30, 0x28, 0x38
};

/* 0x7ED4 */
static const u8 g_zeroPadding[128] = { 0 };

/* 0x7F54: maximum size of an access unit per stream type. */
static const s32 g_maxAuSizes[SCE_MPEG_STREAM_TYPES] = { 0x18400, 0x800, 0x140, 0xA0000, 0, 0x19100, 0x800 };

/* 0x7F70 */
static const u8 g_startCode[4] = { 0, 0, 0, 1 };

/* 0x7F74 */
static const u8 g_audioParam40[2][2] = { { 0x28, 0x5C }, { 0x5C, 0x5C } };

/* 0x7F78 */
static const u8 g_audioParam44[2][4] = { { 0 } };

/* 0x7F80: stream id and mask of each stream type. */
static const struct {
    u32 id;
    u32 mask;
} g_streamIds[19] = {
    { 0xE0000000, 0xFF000000 },
    { 0xBD000000, 0xFFFF0000 },
    { 0xBD100000, 0xFFFF0000 },
    { 0xBD200000, 0xFFFF0000 },
    { 0xC0000000, 0xFF000000 },
    { 0xBD800000, 0xFFFF0000 },
    { 0xBF01E000, 0xFFFFFF00 },
    { 0xBD300000, 0xFFFF0000 },
    { 0xBD400000, 0xFFFF0000 },
    { 0xE0000000, 0xFF000000 },
    { 0xBDFFC000, 0xFFFFFFFF },
    { 0xBDFFA000, 0xFFFFFFFF },
    { 0xBDFFA100, 0xFFFFFFFF },
    { 0xBDFF9000, 0xFFFFFFFF },
    { 0xC0000000, 0xFF000000 },
    { 0xBD800000, 0xFFFF0000 },
    { 0xBDA00000, 0xFFFF0000 },
    { 0xBD880000, 0xFFFF0000 },
    { 0xBD900000, 0xFFFF0000 }
};

static u32 g_initFlags; // 0x8040
/* Added to the plane addresses of a decoded picture; nothing in the module writes them. */
u32 g_cscOffsets[4]; // 0x8044
static SceVideocodecCodec *g_videoCodec; // 0x8054
static u32 *g_videoInfo; // 0x8058
static SceVideocodecCodec g_videoCodecBuf __attribute__((aligned(64))); // 0x8080
static u32 g_videoInfoBuf[10] __attribute__((aligned(64))); // 0x8100
static SceAudiocodecCodec *g_audioCodec; // 0x8140
static SceAudiocodecCodec g_audioCodecBuf __attribute__((aligned(64))); // 0x8180
static u32 g_audioIsMode3; // 0x8200
static SceLwMutex g_avcMutex; // 0x8204
static SceLwMutex g_atracMutex; // 0x8224
static SceLwMutex g_libMutex; // 0x8244
static SceMpegAvcResource g_avcResource; // 0x8264

/* Subroutine mpegFlushStreamInternal - Address 0x00000000 */
static s32 mpegFlushStreamInternal(SceMpeg *mpeg, SceMpegStream *stream)
{
    SceMpegWork *work = *mpeg;
    SceMpegStreamSlot *slot, *epSlot;
    s32 ret;
    s32 type;
    u32 ch[3];

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    mpegLockLwMutex(&work->dataMutex);
    slot = mpegFindStreamEntry(stream->id, *mpeg, 1);
    if (slot == (void *)-1) {
        mpegUnlockLwMutex(&work->dataMutex);
        return SCE_MPEG_ERROR_INVALID_VALUE;
    }
    if (slot->stream != (void *)-1) {
        epSlot = stream->epSlot;
        slot->count = 0;
        slot->tail = (void *)-1;
        slot->head = (void *)-1;
        if (epSlot != (void *)-1) {
            epSlot->count = 0;
            epSlot->head = (void *)-1;
            epSlot->tail = (void *)-1;
        }
    }
    stream->epIndex = SCE_MPEG_NO_ENTRY;
    stream->auSize = 0;
    mpegParseStreamId(&type, ch, stream->id);
    stream->alignment = g_streamParams[type].alignment;
    stream->headerSize = g_streamParams[type].headerSize;
    stream->needPts = 1;
    stream->mode &= ~SCE_MPEG_AU_MODE_RETRY;
    stream->attr = 0;
    stream->numPopped = 0;
    stream->incomplete = 0;
    stream->headerRem = 0;
    mpegUnlockLwMutex(&work->dataMutex);
    return 0;
}

/* Subroutine mpegFlushAllStreamInternal - Address 0x0000012C */
static s32 mpegFlushAllStreamInternal(SceMpeg *mpeg)
{
    SceMpegWork *work = *mpeg;
    s32 ret;
    s32 i;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    for (i = 0; i < SCE_MPEG_NUM_STREAMS; i++) {
        SceMpegStream *stream = work->slots[i].stream;

        if (stream != (void *)-1) {
            ret = mpegFlushStreamInternal(mpeg, stream);
            if (ret != 0)
                break;
        }
    }
    return ret;
}

/* Subroutine mpegUnRegistStreamInternal - Address 0x000001BC */
static s32 mpegUnRegistStreamInternal(SceMpeg *mpeg, SceMpegStream *stream)
{
    SceMpegWork *work = *mpeg;
    SceMpegStreamSlot *slot, *epSlot;
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    mpegLockLwMutex(&work->dataMutex);
    slot = mpegFindStreamEntry(stream->id, work, 1);
    if (slot == (void *)-1) {
        mpegUnlockLwMutex(&work->dataMutex);
        return SCE_MPEG_ERROR_INVALID_VALUE;
    }
    if (slot->stream != (void *)-1) {
        epSlot = stream->epSlot;
        slot->count = 0;
        slot->stream = (void *)-1;
        slot->tail = (void *)-1;
        slot->head = (void *)-1;
        if (epSlot != (void *)-1) {
            epSlot->head = (void *)-1;
            epSlot->count = 0;
            epSlot->stream = (void *)-1;
            epSlot->tail = (void *)-1;
        }
    }
    mpegUnlockLwMutex(&work->dataMutex);
    return 0;
}

/* Subroutine mpegRegistStreamInternal - Address 0x00000284 */
static SceMpegStream *mpegRegistStreamInternal(SceMpeg *mpeg, s32 type, s32 ch)
{
    SceMpegWork *work = *mpeg;
    SceMpegStream *stream;
    u8 *epBuf = (u8 *)-1;

    if (mpegCheckHandle(mpeg) != 0)
        return NULL;

    mpegLockLwMutex(&work->dataMutex);
    stream = mpegFindStreamEntry(mpegMakeStreamId(type, ch), work, 2);
    if (stream == (void *)-1) {
        mpegUnlockLwMutex(&work->dataMutex);
        return NULL;
    }
    if (type == SCE_MPEG_STREAM_AVC)
        epBuf = work->epBuf + ch * SCE_MPEG_PACKET_SIZE;
    if (mpegInitStream(mpeg, type, ch, epBuf, stream) != 0) {
        mpegUnlockLwMutex(&work->dataMutex);
        return NULL;
    }
    mpegUnlockLwMutex(&work->dataMutex);
    return stream;
}

/* Subroutine mpegInitInternal - Address 0x0000037C */
static s32 mpegInitInternal(void)
{
    if (g_initFlags != 0)
        return SCE_MPEG_ERROR_ALREADY_USED;

    g_initFlags = SCE_MPEG_FLAG_INIT;
    if (mpegCreateLwMutex(0, "SceMpegLibmpeg", &g_libMutex) != 0)
        return SCE_MPEG_ERROR_INTERNAL;
    if (mpegCreateLwMutex(0, "SceMpegAvc", &g_avcMutex) != 0)
        return SCE_MPEG_ERROR_INTERNAL;
    if (mpegCreateLwMutex(0, "SceMpegAtrac", &g_atracMutex) != 0)
        return SCE_MPEG_ERROR_INTERNAL;

    mpegVideocodecCreate();
    mpegAudiocodecCreate(0);
    return 0;
}

/* Subroutine mpegFinishInternal - Address 0x00000438 */
static s32 mpegFinishInternal(void)
{
    if ((g_initFlags & SCE_MPEG_FLAG_INIT) == 0)
        return SCE_MPEG_ERROR_NOT_INITIALIZE;
    if (g_initFlags & SCE_MPEG_FLAG_CREATED)
        return SCE_MPEG_ERROR_NOT_INITIALIZE;

    g_initFlags &= ~SCE_MPEG_FLAG_INIT;
    mpegAudiocodecReleaseEdram();
    mpegVideocodecReleaseEdram();
    if (mpegDeleteLwMutex(&g_libMutex) != 0)
        return SCE_MPEG_ERROR_INTERNAL;
    if (mpegDeleteLwMutex(&g_avcMutex) != 0)
        return SCE_MPEG_ERROR_INTERNAL;
    if (mpegDeleteLwMutex(&g_atracMutex) != 0)
        return SCE_MPEG_ERROR_INTERNAL;
    return 0;
}

/* Subroutine mpegQueryMemSizeInternal - Address 0x000004DC */
static s32 mpegQueryMemSizeInternal(s32 mode)
{
    if (mode == SCE_MPEG_MODE_AVC_ONLY && mpegAudiocodecGetEdramAddr(NULL) != NULL)
        mpegAudiocodecReleaseEdram();
    return 0x10000;
}

/* Subroutine mpegCreateInternal - Address 0x00000524 */
static s32 mpegCreateInternal(SceMpeg *mpeg, void *data, s32 size, SceMpegRingbuffer *rb, s32 frameWidth, s32 mode,
    void *ddrTop)
{
    SceMpegWork *work;
    u8 *cur;
    u32 neededMem;
    s32 ret;
    s32 i, j;

    if ((g_initFlags & SCE_MPEG_FLAG_INIT) == 0)
        return SCE_MPEG_ERROR_NOT_INITIALIZE;
    if (g_initFlags & SCE_MPEG_FLAG_CREATED)
        return SCE_MPEG_ERROR_ALREADY_USED;
    g_initFlags |= SCE_MPEG_FLAG_CREATED;

    if (size < mpegQueryMemSizeInternal(mode))
        return SCE_MPEG_ERROR_OUT_OF_MEMORY;

    mpegLockLwMutex(&g_libMutex);
    sceKernelMemset(data, 0, size);
    work = (SceMpegWork *)ALIGN_64(data);
    *mpeg = work;
    work->psmfVersion = -1;
    __builtin_memcpy(work->magic, "LIBMPEG", 8);
    work->version = 0x00313030; /* "001" */
    work->mode = mode;
    if (mpegCreateLwMutex(0, "SceMpegRingBufferPut", &work->putMutex) != 0
        || mpegCreateLwMutex(0, "SceMpegMpegData", &work->dataMutex) != 0) {
        mpegUnlockLwMutex(&g_libMutex);
        return SCE_MPEG_ERROR_INTERNAL;
    }
    if (work->mode == SCE_MPEG_MODE_AVC_ONLY) {
        work->ringbuffer = NULL;
        work->packets = NULL;
    } else {
        rb->mpeg = mpeg;
        work->packets = rb->dataUpperBound;
        work->ringbuffer = rb;
    }

    cur = (u8 *)work + sizeof(SceMpegWork);
    cur = (u8 *)ALIGN_64(cur);
    work->slots = (SceMpegStreamSlot *)cur;
    for (i = 0; i < SCE_MPEG_NUM_STREAMS; i++) {
        work->slots[i].tail = (void *)-1;
        work->slots[i].head = (void *)-1;
        work->slots[i].stream = (void *)-1;
        work->slots[i].count = 0;
    }
    cur += SCE_MPEG_NUM_STREAMS * sizeof(SceMpegStreamSlot) + 4;
    cur = (u8 *)ALIGN_64(cur);
    work->streams = (SceMpegStream *)cur;
    /* The loop body was compiled away. */
    for (i = 0; i < SCE_MPEG_NUM_STREAMS; i++)
        ;
    cur += SCE_MPEG_NUM_STREAMS * sizeof(SceMpegStream) + 4;
    cur = (u8 *)ALIGN_64(cur);
    work->epBuf = cur;
    sceKernelMemset(cur, 0, SCE_MPEG_EP_BUF_SIZE);
    work->esTableIndex = 0;
    cur += SCE_MPEG_EP_BUF_SIZE;
    cur += sizeof(SceMpegEsTable);
    for (i = 0; i < 1; i++) {
        SceMpegEsTable *table = &work->esTable[i];

        table->count = SCE_MPEG_NUM_ES_DESCS - 1;
        j = 0;
        do {
            mpegEsDescInit(&table->desc[j], NULL, NULL, &table->desc[j + 1], 0);
            j++;
        } while (j < table->count);
        mpegEsDescSetNext(&table->desc[j - 1], NULL);
    }

    cur = (u8 *)ALIGN_64(cur);
    work->videoCodec = (SceVideocodecCodec *)cur;
    cur += 128;
    work->avcInfo = (SceMpegAvcInfo *)cur;
    cur += 64;
    work->avcPictures = (SceMpegAvcPicture *)cur;
    cur += 192;
    work->sei = cur;
    cur += 128;
    work->codecFlags = 0;

    work->edramAddr = mpegVideocodecGetEdramAddr();
    if (work->edramAddr == NULL) {
        mpegUnlockLwMutex(&g_libMutex);
        return SCE_MPEG_ERROR_OUT_OF_MEMORY;
    }

    if (mode == SCE_MPEG_MODE_AVC_ONLY) {
        work->numEsBufs = 0;
        work->esBufUsed[0] = 1;
        work->esBufUsed[1] = 1;
        work->esBuf[0] = 0;
        work->esBuf[1] = 0;
    } else {
        work->esBufUsed[0] = 0;
        work->esBufUsed[1] = 0;
        work->numEsBufs = 2;
        work->esBuf[0] = 0x4A000;
        work->esBuf[1] = 0x62400;
        if (ddrTop == NULL)
            ddrTop = (void *)0x09000000;
    }

    switch (mode) {
    default:
        work->width = 480;
        work->height = 272;
        work->numFrames = 2;
        work->ddrTop = ddrTop;
        break;
    case 0:
        work->width = 480;
        work->height = 272;
        work->numFrames = 2;
        work->ddrTop = ddrTop;
        break;
    case SCE_MPEG_MODE_AVC_ONLY:
        work->width = 480;
        work->height = 272;
        work->numFrames = 3;
        work->ddrTop = ddrTop;
        break;
    }
    work->extraParam = 0;

    ret = mpegVideocodecSetup(work->videoCodec, work->avcInfo, work->avcPictures, work->sei, work->codecFlags,
        &work->edramAddr, work->ddrTop, work->width, work->height, work->numFrames, work->extraParam);
    if (ret != 0) {
        mpegUnlockLwMutex(&g_libMutex);
        return ret;
    }
    if (mode == SCE_MPEG_MODE_AVC_ONLY)
        mpegVideocodecSetOption(work->videoCodec, 1);
    ret = sceMpegBaseCscInit(frameWidth);
    if (ret != 0) {
        mpegUnlockLwMutex(&g_libMutex);
        return ret;
    }

    if (mode == SCE_MPEG_MODE_AVC_ONLY) {
        work->audioCodec = NULL;
        work->atracMemSize = 0;
    } else {
        work->audioCodec = (SceAudiocodecCodec *)cur;
        ret = mpegAudiocodecQueryMem(&neededMem, mode);
        cur += 128;
        if (ret != 0) {
            mpegUnlockLwMutex(&g_libMutex);
            return ret;
        }
        work->atracMemSize = neededMem;
    }
    if (mode == SCE_MPEG_MODE_AVC_ONLY) {
        work->atracEdramAddr = NULL;
    } else {
        work->atracEdramAddr = mpegAudiocodecGetEdramAddr(NULL);
        if (work->atracEdramAddr == NULL) {
            mpegUnlockLwMutex(&g_libMutex);
            return SCE_MPEG_ERROR_OUT_OF_MEMORY;
        }
    }

    if (cur >= (u8 *)data + size)
        ret = SCE_MPEG_ERROR_OUT_OF_MEMORY;
    mpegUnlockLwMutex(&g_libMutex);
    return ret;
}

/* Subroutine mpegDeleteInternal - Address 0x00000A00 */
static s32 mpegDeleteInternal(SceMpeg *mpeg)
{
    SceMpegWork *work;
    s32 ret;
    s32 i;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    work = *mpeg;
    g_initFlags &= ~SCE_MPEG_FLAG_CREATED;
    mpegVideocodecDelete(work->videoCodec);
    mpegLockLwMutex(&g_libMutex);
    for (i = 0; i < SCE_MPEG_NUM_STREAMS; i++) {
        work->slots[i].tail = (void *)-1;
        work->slots[i].head = (void *)-1;
        work->slots[i].stream = (void *)-1;
        work->slots[i].count = 0;
    }
    if (mpegDeleteLwMutex(&work->dataMutex) == 0 && mpegDeleteLwMutex(&work->putMutex) == 0) {
        mpegUnlockLwMutex(&g_libMutex);
    } else {
        mpegUnlockLwMutex(&g_libMutex);
        ret = SCE_MPEG_ERROR_INTERNAL;
    }
    return ret;
}

/* Subroutine mpegInitAuInternal - Address 0x00000AD0 */
static s32 mpegInitAuInternal(SceMpeg *mpeg, s32 esBuf, SceMpegAu *au)
{
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    au->esBuffer = esBuf;
    au->auSize = 0;
    return 0;
}

/* Subroutine mpegGetAvcResource - Address 0x00000B18 */
static SceMpegAvcResource *mpegGetAvcResource(void)
{
    return &g_avcResource;
}

/* Subroutine mpegGetInitFlags - Address 0x00000B24 */
static u32 mpegGetInitFlags(void)
{
    return g_initFlags;
}

/* Subroutine mpegSetInitFlags - Address 0x00000B30 */
static u32 mpegSetInitFlags(u32 flags)
{
    u32 old = g_initFlags;

    g_initFlags = flags;
    return old;
}

/* Subroutine mpegInitStream - Address 0x00000B40 */
static s32 mpegInitStream(SceMpeg *mpeg, s32 type, s32 ch, u8 *epBuf, SceMpegStream *stream)
{
    SceMpegWork *work;
    SceMpegStreamSlot *slot, *epSlot;
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;
    if (type >= SCE_MPEG_STREAM_TYPES)
        return SCE_MPEG_ERROR_INVALID_VALUE;

    work = *mpeg;
    stream->id = mpegMakeStreamId(type, ch);
    stream->idMask = mpegGetStreamIdMask(type);
    stream->epBuf = type == SCE_MPEG_STREAM_AVC ? epBuf : NULL;
    stream->epIndex = SCE_MPEG_NO_ENTRY;
    stream->needPts = 1;
    stream->alignment = g_streamParams[type].alignment;
    stream->headerSize = g_streamParams[type].headerSize;
    stream->auSize = 0;
    stream->numPopped = 0;
    stream->incomplete = 0;
    stream->headerRem = 0;
    stream->mode = 0;
    stream->attr = 0;

    slot = mpegFindStreamEntry(stream->id, work, 1);
    if (slot == (void *)-1)
        return SCE_MPEG_ERROR_INVALID_VALUE;
    if (slot->stream != (void *)-1)
        return SCE_MPEG_ERROR_ALREADY_USED;
    slot->head = (void *)-1;
    slot->stream = stream;
    slot->count = 0;
    slot->tail = (void *)-1;

    if (type == SCE_MPEG_STREAM_AVC) {
        epSlot = mpegFindStreamEntry(mpegMakeStreamId(SCE_MPEG_STREAM_EP, ch), work, 1);
        if (epSlot == (void *)-1)
            return SCE_MPEG_ERROR_INVALID_VALUE;
        if (epSlot->stream != (void *)-1)
            return SCE_MPEG_ERROR_ALREADY_USED;
        epSlot->head = (void *)-1;
        stream->epSlot = epSlot;
        epSlot->stream = stream;
        epSlot->count = 0;
        epSlot->tail = (void *)-1;
    } else {
        stream->epSlot = (void *)-1;
    }
    return 0;
}

/* Subroutine mpegAvcDecodeModeInternal - Address 0x00000CCC */
static s32 mpegAvcDecodeModeInternal(SceMpeg *mpeg, SceMpegAvcMode *mode)
{
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    if (mode->decodeMode != -1) {
        if (mode->decodeMode < -1)
            goto invalid;
        if (mode->decodeMode > 2)
            goto invalid;
        ((SceMpegWork *)*mpeg)->videoCodec->unk52 = mode->decodeMode;
    }
    if (mode->pixelMode != -1) {
        if (mode->pixelMode < -1)
            goto invalid;
        if (mode->pixelMode > 3)
            goto invalid;
        sceMpegBaseCscChangePixelFormat(g_pixelModes[mode->pixelMode]);
    }
    return 0;

invalid:
    return SCE_MPEG_ERROR_INVALID_VALUE;
}

/* Subroutine mpegAvcDecodeDetailIndexInternal - Address 0x00000D78 */
static s32 mpegAvcDecodeDetailIndexInternal(SceMpeg *mpeg, s32 index, SceMpegAvcDetail *detail)
{
    SceVideocodecCodec *codec;
    SceMpegAvcInfo *info;
    u32 *pictures;
    u32 *picture;
    void *sei;
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;
    if (detail == NULL)
        return SCE_MPEG_ERROR_INVALID_VALUE;
    ret = mpegGetVideoCodec(mpeg, &codec);
    if (ret != 0)
        return ret;

    pictures = codec->unk44;
    sei = codec->unk48;
    info = codec->unk16;
    detail->unk0 = codec->unk8;
    if (index < 0 || index >= info->numPictures)
        return SCE_MPEG_ERROR_VIDEO_INVALID_VALUE;

    picture = pictures + index * (sizeof(SceMpegAvcPicture) / 4);
    detail->sei = sei;
    detail->picture0 = picture[8];
    detail->picture1 = picture[9];
    detail->info2 = info->width;
    detail->picture2 = picture[10];
    detail->info3 = info->height;
    detail->info4 = info->unk16;
    detail->info5 = info->unk20;
    detail->info6 = info->unk24;
    detail->info7 = info->unk28;
    detail->numPictures = info->numPictures;
    detail->info9 = info->unk36;
    return 0;
}

/* Subroutine mpegGetVideoCodec - Address 0x00000E88 */
static s32 mpegGetVideoCodec(SceMpeg *mpeg, SceVideocodecCodec **codec)
{
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    *codec = ((SceMpegWork *)*mpeg)->videoCodec;
    return 0;
}

/* Subroutine mpegAvcDecodeInternal - Address 0x00000ED4 */
static s32 mpegAvcDecodeInternal(SceMpeg *mpeg, SceMpegAu *au, s32 frameWidth, void **buffers, s32 *numPictures)
{
    SceMpegWork *work;
    SceVideocodecCodec *codec;
    SceMpegAvcInfo *info;
    SceMpegAvcPicture *picture;
    SceMpegBaseYCrCbBuffer src;
    u8 *es;
    s32 ret;
    s32 i;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    work = *mpeg;
    picture = work->avcPictures;
    codec = work->videoCodec;
    info = work->avcInfo;
    es = mpegGetEsAddr(mpeg, au->esBuffer);
    codec->unk36 = (void *)((u32)es & 0x0FFFFFFF);
    codec->unk40 = au->auSize;
    ret = mpegVideocodecDecode(codec);
    au->auSize = 0;
    if (ret != 0)
        return ret;

    *numPictures = info->numPictures;
    if ((u32)(work->mode - 3) > 3 && *numPictures > 0) {
        i = 0;
        do {
            void *dst = buffers[i];

            i++;
            if (dst == NULL)
                return SCE_MPEG_ERROR_INVALID_VALUE;
            src.height = info->height >> 4;
            src.width = info->width >> 4;
            src.unk8 = 0;
            src.unk12 = 0;
            src.buffer[0] = picture->buffer[0];
            src.buffer[1] = picture->buffer[1];
            src.buffer[2] = picture->buffer[2];
            src.buffer[3] = picture->buffer[3];
            src.buffer[4] = picture->buffer[4];
            src.buffer[5] = picture->buffer[5];
            src.buffer[6] = picture->buffer[6];
            src.buffer[7] = picture->buffer[7];
            picture++;
            ret = sceMpegBaseCscAvc(dst, NULL, frameWidth, &src);
            if (ret != 0)
                return ret;
        } while (i < *numPictures);
    }
    return ret;
}

/* Subroutine mpegAvcDecodeStopInternal - Address 0x0000106C */
static s32 mpegAvcDecodeStopInternal(SceMpeg *mpeg, s32 frameWidth, void **buffers, s32 *numPictures)
{
    SceMpegWork *work = *mpeg;
    SceMpegAvcPicture *picture = work->avcPictures;
    SceMpegAvcInfo *info = work->avcInfo;
    SceMpegBaseYCrCbBuffer src;
    s32 ret;
    s32 i;

    ret = mpegAvcDecodeFlushInternal(mpeg);
    if (ret != 0)
        return ret;

    *numPictures = info->numPictures;
    if ((u32)(work->mode - 3) > 3 && *numPictures > 0) {
        i = 0;
        do {
            void *dst = buffers[i];

            i++;
            if (dst == NULL)
                return SCE_MPEG_ERROR_INVALID_VALUE;
            src.height = info->height >> 4;
            src.width = info->width >> 4;
            src.unk8 = 0;
            src.unk12 = 0;
            src.buffer[0] = picture->buffer[0];
            src.buffer[1] = picture->buffer[1];
            src.buffer[2] = picture->buffer[2];
            src.buffer[3] = picture->buffer[3];
            src.buffer[4] = picture->buffer[4];
            src.buffer[5] = picture->buffer[5];
            src.buffer[6] = picture->buffer[6];
            src.buffer[7] = picture->buffer[7];
            picture++;
            ret = sceMpegBaseCscAvc(dst, NULL, frameWidth, &src);
            if (ret != 0)
                return ret;
        } while (i < *numPictures);
    }
    return ret;
}

/* Subroutine mpegAvcDecodeFlushInternal - Address 0x000011BC */
static s32 mpegAvcDecodeFlushInternal(SceMpeg *mpeg)
{
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    return mpegVideocodecStop(((SceMpegWork *)*mpeg)->videoCodec);
}

/* Subroutine mpegAvcDecodeDetailInternal - Address 0x00001200 */
static s32 mpegAvcDecodeDetailInternal(SceMpeg *mpeg, SceMpegAvcDetail *detail)
{
    return mpegAvcDecodeDetailIndexInternal(mpeg, 0, detail);
}

/* Subroutine mpegAvcInitYCbCrInternal - Address 0x00001220 */
static s32 mpegAvcInitYCbCrInternal(SceMpeg *mpeg, s32 mode, s32 width, s32 height, void *ycbcr)
{
    SceMpegYCrCbBuffer *buf = ycbcr;
    u32 evenSize;
    u32 oddSize;
    u8 *base;
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    if (mode == 3) {
        u32 ySize = width * height;
        u32 cSize = ySize >> 2;

        if (((width / 16) & 7) == 7) {
            ySize += height * 16;
            cSize += height * 4;
        }
        base = ycbcr;
        sceKernelMemset(base, 0x10, ySize);
        sceKernelMemset(base + ySize, 0x80, cSize);
        sceKernelMemset(base + ySize + cSize, 0x80, cSize);
        sceKernelDcacheWritebackRange(base, ySize);
        sceKernelDcacheWritebackRange(base + ySize, cSize);
        sceKernelDcacheWritebackRange(base + ySize + cSize, cSize);
        return 0;
    }

    sceKernelMemset(ycbcr, 0, 128);
    if (mode == 2) {
        buf->buffer[7] = (u8 *)2;
        buf->buffer[0] = (u8 *)2;
        buf->buffer[2] = (u8 *)2;
        buf->buffer[4] = (u8 *)2;
        buf->buffer[6] = (u8 *)2;
        buf->buffer[1] = (u8 *)2;
        buf->buffer[3] = (u8 *)2;
        buf->buffer[5] = (u8 *)2;
    } else if (mode == 1) {
        u8 *y2;
        u8 *cr;
        u8 *cr2;
        u8 *odd;

        ret = mpegAvcGetPlaneSizes(width, height, &evenSize, &oddSize);
        if (ret != 0)
            return ret;
        base = (u8 *)ycbcr + 128;
        y2 = base + evenSize;
        cr = y2 + evenSize;
        cr2 = cr + (evenSize >> 1);
        odd = cr2 + (evenSize >> 1);
        buf->buffer[0] = base;
        buf->buffer[7] = odd + oddSize * 2 + (oddSize >> 1);
        buf->buffer[2] = y2;
        buf->buffer[4] = cr;
        buf->buffer[6] = cr2;
        buf->buffer[1] = odd;
        buf->buffer[3] = odd + oddSize;
        buf->buffer[5] = odd + oddSize * 2;
    } else {
        return SCE_MPEG_ERROR_INVALID_VALUE;
    }
    return ret;
}

/* Subroutine mpegAvcQueryYCbCrSizeInternal - Address 0x000013EC */
static s32 mpegAvcQueryYCbCrSizeInternal(SceMpeg *mpeg, s32 mode, s32 width, s32 height, s32 *size)
{
    u32 evenSize;
    u32 oddSize;
    s32 ret;

    *size = 0;
    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    if (mode == 2) {
        *size = 128;
    } else if (mode == 1) {
        ret = mpegAvcGetPlaneSizes(width, height, &evenSize, &oddSize);
        if (ret != 0)
            return ret;
        *size = (evenSize + oddSize) * 3 + 128;
    } else if (mode == 3) {
        *size = width * height * 3 / 2;
        if (((width / 16) & 7) == 7)
            *size += height * 24;
    } else {
        return SCE_MPEG_ERROR_INVALID_VALUE;
    }
    return 0;
}

/* Subroutine mpegAvcCscInternal - Address 0x000014FC */
static s32 mpegAvcCscInternal(SceMpeg *mpeg, SceMpegYCrCbBuffer *src, SceMpegCscRange *range, s32 frameWidth,
    void *dst)
{
    SceMpegBaseYCrCbBuffer buf;
    SceMpegBaseCscRange rangeMb;
    SceMpegAvcPicture *picture;
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    buf.height = src->height;
    buf.width = src->width;
    buf.unk8 = src->unk8;
    buf.unk12 = src->unk12;
    if (src->buffer[0] == (u8 *)2) {
        picture = &((SceMpegWork *)*mpeg)->avcPictures[src->frameIndex];
        buf.buffer[0] = picture->buffer[0] + g_cscOffsets[0];
        buf.buffer[1] = picture->buffer[1] + g_cscOffsets[1];
        buf.buffer[2] = picture->buffer[2] + g_cscOffsets[0];
        buf.buffer[3] = picture->buffer[3] + g_cscOffsets[1];
        buf.buffer[4] = picture->buffer[4] + g_cscOffsets[2];
        buf.buffer[5] = picture->buffer[5] + g_cscOffsets[3];
        buf.buffer[6] = picture->buffer[6] + g_cscOffsets[2];
        buf.buffer[7] = picture->buffer[7] + g_cscOffsets[3];
    } else {
        buf.buffer[0] = src->buffer[0] + g_cscOffsets[0];
        buf.buffer[1] = src->buffer[1] + g_cscOffsets[1];
        buf.buffer[2] = src->buffer[2] + g_cscOffsets[0];
        buf.buffer[3] = src->buffer[3] + g_cscOffsets[1];
        buf.buffer[4] = src->buffer[4] + g_cscOffsets[2];
        buf.buffer[5] = src->buffer[5] + g_cscOffsets[3];
        buf.buffer[6] = src->buffer[6] + g_cscOffsets[2];
        buf.buffer[7] = src->buffer[7] + g_cscOffsets[3];
    }

    if ((range->x & 0xF) || (range->y & 0xF) || (range->width & 0xF))
        return SCE_MPEG_ERROR_INVALID_VALUE;
    rangeMb.x = range->x >> 4;
    if (range->height & 0xF)
        return SCE_MPEG_ERROR_INVALID_VALUE;
    rangeMb.y = range->y >> 4;
    rangeMb.width = range->width >> 4;
    rangeMb.height = range->height >> 4;
    return sceMpegBaseCscAvcRange(dst, NULL, &rangeMb, frameWidth, &buf);
}

/* Subroutine mpegAvcCopyYCbCrInternal - Address 0x00001718 */
static s32 mpegAvcCopyYCbCrInternal(SceMpeg *mpeg, SceMpegYCrCbBuffer *dst, SceMpegYCrCbBuffer *src)
{
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;
    if (dst == NULL || src == NULL)
        return SCE_MPEG_ERROR_INVALID_VALUE;
    if (dst->buffer[0] == (u8 *)2)
        return SCE_MPEG_ERROR_INVALID_VALUE;

    return mpegAvcConvertYCbCr(mpeg, dst, src, -1);
}

/* Subroutine mpegAvcConvertToYuv420Internal - Address 0x000017A8 */
static s32 mpegAvcConvertToYuv420Internal(SceMpeg *mpeg, void *dst, SceMpegYCrCbBuffer *src, s32 flags)
{
    SceMpegBaseYCrCbBuffer buf;
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;
    if (dst == NULL || src == NULL)
        return SCE_MPEG_ERROR_INVALID_VALUE;

    buf.buffer[0] = (u8 *)3;
    buf.buffer[1] = dst;
    buf.unk12 = flags;
    return mpegAvcConvertYCbCr(mpeg, (SceMpegYCrCbBuffer *)&buf, src, -1);
}

/* Subroutine mpegAvcDecodeYCbCrInternal - Address 0x0000183C */
static s32 mpegAvcDecodeYCbCrInternal(SceMpeg *mpeg, SceMpegAu *au, SceMpegYCrCbBuffer **buffers, s32 *numPictures)
{
    SceVideocodecCodec *codec;
    u8 *es;
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    codec = ((SceMpegWork *)*mpeg)->videoCodec;
    es = mpegGetEsAddr(mpeg, au->esBuffer);
    codec->unk36 = (void *)((u32)es & 0x0FFFFFFF);
    codec->unk40 = au->auSize;
    ret = mpegVideocodecDecode(codec);
    au->auSize = 0;
    if (ret != 0)
        return ret;

    return mpegAvcCopyPictures(mpeg, buffers, numPictures);
}

/* Subroutine mpegAvcDecodeStopYCbCrInternal - Address 0x000018E0 */
static s32 mpegAvcDecodeStopYCbCrInternal(SceMpeg *mpeg, SceMpegYCrCbBuffer **buffers, s32 *numPictures)
{
    s32 ret;

    ret = mpegAvcDecodeFlushInternal(mpeg);
    if (ret != 0)
        return ret;

    return mpegAvcCopyPictures(mpeg, buffers, numPictures);
}

/* Subroutine mpegAvcGetPlaneSizes - Address 0x00001944 */
static s32 mpegAvcGetPlaneSizes(u32 width, u32 height, u32 *evenSize, u32 *oddSize)
{
    u32 widthMb = width >> 4;
    u32 heightMb = height >> 4;
    s32 rows;

    if ((width | height) & 0xF)
        return SCE_MPEG_ERROR_INVALID_VALUE;
    if (widthMb - 1 >= 30 || heightMb == 0 || heightMb > 17)
        return SCE_MPEG_ERROR_INVALID_VALUE;

    rows = heightMb * 8;
    if (widthMb & 1) {
        *evenSize = (((width & ~0x1F) + 32) >> 1) * rows;
        *oddSize = ((width & ~0x1F) >> 1) * rows;
    } else {
        u32 size = ((width & ~0x1F) >> 1) * rows;

        *evenSize = size;
        *oddSize = size;
    }
    return 0;
}

/* Subroutine mpegAvcConvertYCbCr - Address 0x000019E8 */
static s32 mpegAvcConvertYCbCr(SceMpeg *mpeg, SceMpegYCrCbBuffer *dst, SceMpegYCrCbBuffer *src, s32 index)
{
    SceMpegWork *work = *mpeg;
    SceMpegAvcInfo *info = work->avcInfo;
    u32 widthMb;
    u32 heightMb;
    u8 **planes;

    if (index == -1 && src->buffer[0] == (u8 *)2)
        index = src->frameIndex;

    if (index == -1) {
        planes = src->buffer;
        if (dst->buffer[0] == (u8 *)2)
            return SCE_MPEG_ERROR_INVALID_VALUE;
        heightMb = src->height;
        widthMb = src->width;
    } else {
        heightMb = info->height >> 4;
        widthMb = info->width >> 4;
        planes = work->avcPictures[index].buffer;
    }
    return mpegAvcConvertPicture(dst, index, widthMb, heightMb, planes);
}

/* Subroutine mpegAvcCopyPictures - Address 0x00001A98 */
static s32 mpegAvcCopyPictures(SceMpeg *mpeg, SceMpegYCrCbBuffer **buffers, s32 *numPictures)
{
    s32 ret = 0;
    s32 i;

    *numPictures = ((SceMpegWork *)*mpeg)->avcInfo->numPictures;
    for (i = 0; i < *numPictures; i++) {
        if (buffers[i] == NULL) {
            ret = SCE_MPEG_ERROR_INVALID_VALUE;
            goto end;
        }
        ret = mpegAvcConvertYCbCr(mpeg, buffers[i], NULL, i);
        if (ret != 0)
            break;
    }
end:
    return ret;
}

/* Subroutine mpegAvcConvertPicture - Address 0x00001B40 */
static s32 mpegAvcConvertPicture(SceMpegYCrCbBuffer *dst, s32 index, u32 widthMb, u32 heightMb, u8 **planes)
{
    if (dst->buffer[0] == (u8 *)3) {
        SceVideocodecD95C24D5Param param;
        u32 ySize;
        u32 cSize;
        s32 ret;
        s32 dim;

        param.width = widthMb * 16;
        param.height = heightMb * 16;
        ySize = param.width * param.height;
        param.unk8 = dst->unk12;
        param.unk12 = planes[0];
        param.unk16 = planes[2];
        param.unk20 = planes[4];
        param.unk24 = planes[6];
        param.unk28 = planes[1];
        param.unk32 = planes[3];
        param.unk36 = planes[5];
        param.unk40 = planes[7];
        dim = (widthMb << 20) | param.height;
        cSize = ySize >> 2;
        param.unk44 = dst->buffer[1];
        if (((param.width >> 4) & 7) == 7) {
            dim = ((param.width + 16) << 16) | param.height;
            cSize += (heightMb << 8) >> 2;
            ySize += heightMb << 8;
        }
        param.unk48 = dst->buffer[1] + ySize;
        param.unk52 = dst->buffer[1] + ySize + cSize;
        ret = sceVideocodec_D95C24D5(&param);
        return ret < 0 ? ret : dim;
    }

    dst->width = widthMb;
    dst->height = heightMb;
    dst->unk8 = 0;
    dst->unk12 = 0;
    if (dst->buffer[0] == (u8 *)2) {
        dst->frameIndex = index;
        return 0;
    } else {
        SceMpegBaseYCrCbBuffer src;

        src.buffer[0] = planes[0] + g_cscOffsets[0];
        src.buffer[1] = planes[1] + g_cscOffsets[1];
        src.buffer[2] = planes[2] + g_cscOffsets[0];
        src.buffer[3] = planes[3] + g_cscOffsets[1];
        src.buffer[4] = planes[4] + g_cscOffsets[2];
        src.buffer[5] = planes[5] + g_cscOffsets[3];
        src.buffer[6] = planes[6] + g_cscOffsets[2];
        src.buffer[7] = planes[7] + g_cscOffsets[3];
        src.width = widthMb * 16;
        src.height = heightMb * 16;
        src.unk8 = 0;
        src.unk12 = 0;
        return sceMpegBaseYCrCbCopy((SceMpegBaseYCrCbBuffer *)dst, &src, 3);
    }
}

/* Subroutine mpegAtracDecodeInternal - Address 0x00001D14 */
static s32 mpegAtracDecodeInternal(SceMpeg *mpeg, SceMpegAu *au, void *pcm, s32 init)
{
    SceMpegWork *work;
    SceAudiocodecCodec *codec;
    u8 *es;
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    work = *mpeg;
    codec = work->audioCodec;
    if (init == 1) {
        ret = mpegAudiocodecSetup(codec, work->atracEdramAddr, work->atracMemSize, (u8 *)au->esBuffer + 2,
            (u8 *)au->esBuffer + 4);
        if (ret != 0)
            return ret;
        es = (u8 *)au->esBuffer;
    } else {
        es = (u8 *)au->esBuffer;
    }
    codec->outBuf = pcm;
    codec->inBuf = es;
    return mpegAudiocodecDecode(codec);
}

/* Subroutine mpegQueryStreamOffsetInternal - Address 0x00001DBC */
static s32 mpegQueryStreamOffsetInternal(SceMpeg *mpeg, const u8 *header, u32 *offset)
{
    SceMpegWork *work = *mpeg;
    s32 version;
    s32 ret;

    if ((mpegGetInitFlags() & (SCE_MPEG_FLAG_INIT | SCE_MPEG_FLAG_CREATED))
        != (SCE_MPEG_FLAG_INIT | SCE_MPEG_FLAG_CREATED)) {
        ret = SCE_MPEG_ERROR_NOT_INITIALIZE;
    } else if (mpegStrcmp(work->magic, "LIBMPEG") != 0) {
        ret = SCE_MPEG_ERROR_INVALID_VALUE;
    } else if (mpegStrncmp(header, (const u8 *)"PSMF", 4) != 0) {
        ret = SCE_MPEG_ERROR_INVALID_VALUE;
    } else {
        version = mpegGetPsmfVersion(header);
        work->psmfVersion = version;
        if (version < 0) {
            ret = SCE_MPEG_ERROR_UNMATCHED_VERSION;
        } else {
            *offset = mpegReadBe32(header + 8);
            if ((*offset & 0x7FF) == 0 && *offset != 0)
                return 0;
            ret = SCE_MPEG_ERROR_INVALID_VALUE;
        }
    }
    *offset = 0;
    return ret;
}

/* Subroutine mpegCheckHandle - Address 0x00001EA4 */
static s32 mpegCheckHandle(SceMpeg *mpeg)
{
    SceMpegWork *work = *mpeg;

    if ((mpegGetInitFlags() & (SCE_MPEG_FLAG_INIT | SCE_MPEG_FLAG_CREATED))
        != (SCE_MPEG_FLAG_INIT | SCE_MPEG_FLAG_CREATED))
        return SCE_MPEG_ERROR_NOT_INITIALIZE;
    if (mpegStrcmp(work->magic, "LIBMPEG") != 0)
        return SCE_MPEG_ERROR_INVALID_VALUE;
    return 0;
}

/* Subroutine mpegQueryStreamSizeInternal - Address 0x00001F00 */
static s32 mpegQueryStreamSizeInternal(const u8 *header, u32 *size)
{
    u32 streamSize = mpegReadBe32(header + 12);
    s32 ret;

    *size = streamSize;
    ret = 0;
    if (streamSize & 0x7FF) {
        *size = 0;
        ret = SCE_MPEG_ERROR_INVALID_VALUE;
    }
    return ret;
}

/* Subroutine mpegGetPsmfVersion - Address 0x00001F44 */
static s32 mpegGetPsmfVersion(const u8 *header)
{
    const u8 *version = header + 4;

    if (mpegStrncmp(version, (const u8 *)"0012", 4) == 0)
        return 0;
    if (mpegStrncmp(version, (const u8 *)"0013", 4) == 0)
        return 1;
    if (mpegStrncmp(version, (const u8 *)"0014", 4) == 0)
        return 2;
    if (mpegStrncmp(version, (const u8 *)"0015", 4) == 0)
        return 3;
    return -1;
}

/* Subroutine mpegFindStreamEntry - Address 0x00001FEC */
static void *mpegFindStreamEntry(u32 id, SceMpegWork *work, s32 kind)
{
    u32 ch;

    if ((id & 0xFFFFE000) == 0xBF01E000) {
        ch = (id & 0x1FFF) >> 8;
        if (kind == 1)
            return &work->slots[ch];
        return &work->streams[ch];
    }
    if ((id & 0xE0000000) == 0xE0000000) {
        ch = (id & 0x1FFFFFFF) >> 24;
        if (kind == 1)
            return &work->slots[16 + ch];
        return &work->streams[16 + ch];
    }
    if ((id & 0xFFF00000) == 0xBD000000) {
        ch = (id >> 16) & 0x42FF;
        if (kind == 1)
            return &work->slots[32 + ch];
        return &work->streams[32 + ch];
    }
    if ((id & 0xFFE00000) == 0xBD800000) {
        ch = (id >> 16) & 0x427F;
        if (kind == 1)
            return &work->slots[64 + ch];
        return &work->streams[64 + ch];
    }
    if ((id & 0xFFF00000) == 0xBD100000) {
        ch = (id >> 16) & 0x42EF;
        if (kind == 1)
            return &work->slots[48 + ch];
        return &work->streams[48 + ch];
    }
    if ((id & 0xFFF00000) == 0xBD200000) {
        ch = (id >> 16) & 0x42DF;
        if (kind == 1)
            return &work->slots[96 + ch];
        return &work->streams[96 + ch];
    }
    return (void *)-1;
}

/* Subroutine mpegPeekPackets - Address 0x000021B8 */
static s32 mpegPeekPackets(SceMpegStreamSlot *slot, s32 skip, s32 maxCount, SceMpegPesInfo *pes, s32 *count)
{
    SceMpegPacket *packet = slot->head;
    s32 num;
    s32 i;

    *count = 0;
    if (packet == (void *)-1)
        return SCE_MPEG_ERROR_INVALID_VALUE;

    if (skip < slot->count) {
        for (i = 0; i < skip; i++)
            packet = packet->next;
        num = slot->count - skip;
        if (maxCount < num)
            num = maxCount;
        for (i = 0; i < num; i++) {
            sceKernelMemcpy(pes, &packet->pes, sizeof(SceMpegPesInfo));
            pes++;
            packet = packet->next;
        }
        *count = num;
    }
    return 0;
}

/* Subroutine mpegPopPackets - Address 0x00002278 */
static s32 mpegPopPackets(SceMpegStreamSlot *slot, s32 count, s32 *popped)
{
    SceMpegPacket *packet = slot->head;
    SceMpegPacket *next;
    s32 num;
    s32 i;

    *popped = 0;
    if (packet == (void *)-1)
        return SCE_MPEG_ERROR_INVALID_VALUE;

    num = slot->count;
    if (count < num)
        num = count;
    for (i = 0; i < num; i++) {
        next = packet->next;
        packet->next = (void *)-1;
        packet->prev = (void *)-1;
        slot->count--;
        packet = next;
    }
    *popped = num;
    slot->head = packet;
    if (slot->count == 0) {
        slot->head = (void *)-1;
        slot->tail = (void *)-1;
    }
    return 0;
}

/* Subroutine mpegDemux - Address 0x000022F8 */
static s32 mpegDemux(SceMpeg *mpeg, SceMpegRingbuffer *rb, s32 numPackets, u32 *numParsed)
{
    SceMpegWork *work = *mpeg;
    SceMpegBitstream bs;
    SceMpegPackHeader pack;
    SceMpegPesInfo pes;
    SceMpegStreamSlot *slot;
    SceMpegPacket *packet;
    s32 totalBits;
    s32 num;
    s32 offset;
    s32 count;
    s32 avail;
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    *numParsed = 0;
    if (rb->packetSize != SCE_MPEG_PACKET_SIZE)
        return SCE_MPEG_ERROR_INVALID_VALUE;

    avail = mpegRingbufferGetUsedSize(rb);
    if (avail < numPackets)
        numPackets = avail;
    if (numPackets * rb->packetSize == 0)
        return 0;
    totalBits = numPackets * rb->packetSize * 8;

    mpegLockLwMutex(&work->dataMutex);
    bs.bufStart = rb->data;
    bs.cache = 0;
    bs.bufSize = rb->packets * rb->packetSize;
    bs.start = bs.bufStart + rb->readPos * rb->packetSize;
    bs.bufEnd = bs.bufStart + bs.bufSize;
    bs.bits = 0;
    bs.bitPos = 0;
    bs.cur = bs.start;
    mpegBitstreamSkip(&bs, 0);

    if (bs.cache == 0x1BA)
        goto parsePack;

    for (;;) {
        offset = 0;
        count = 0;
        while ((bs.cache >> 8) == 1 && bs.cache != 0x1BA && bs.cache != 0x1B9 && (s32)bs.bitPos < totalBits) {
            if (mpegParsePesPacket(&bs, &pes) < 0)
                goto illegal;
            if ((s32)bs.bitPos <= totalBits) {
                slot = mpegFindStreamEntry(pes.streamId, work, 1);
                if (slot != (void *)-1 && slot->stream != (void *)-1) {
                    num = rb->readPos + (s32)(*numParsed * rb->packetSize) / rb->packetSize;
                    if (num >= rb->packets)
                        num -= rb->packets;
                    if (count > 1)
                        goto illegal;
                    packet = (SceMpegPacket *)(work->packets + num * 2 * sizeof(SceMpegPacket) + offset);
                    packet->next = (void *)-1;
                    packet->prev = slot->tail;
                    if (slot->tail != (void *)-1)
                        slot->tail->next = packet;
                    slot->tail = packet;
                    sceKernelMemcpy(&packet->pes, &pes, sizeof(SceMpegPesInfo));
                    if (slot->head == (void *)-1)
                        slot->head = slot->tail;
                    slot->count++;
                }
                *numParsed = (bs.bitPos >> 3) / (u32)rb->packetSize;
            }
            offset += sizeof(SceMpegPacket);
            count++;
        }
        if ((s32)bs.bitPos >= totalBits)
            break;
        if (bs.cache != 0x1BA) {
            mpegUnlockLwMutex(&work->dataMutex);
            if ((bs.bitPos >> 3) % (u32)rb->packetSize != 0)
                return SCE_MPEG_ERROR_ILLEGAL_STREAM;
            return 0;
        }
parsePack:
        mpegParsePackHeader(&bs, &pack);
    }

    if ((bs.bitPos >> 3) % (u32)rb->packetSize != 0)
        goto illegal;
    mpegUnlockLwMutex(&work->dataMutex);
    return 0;

illegal:
    mpegUnlockLwMutex(&work->dataMutex);
    return SCE_MPEG_ERROR_ILLEGAL_STREAM;
}

/* Subroutine mpegBitstreamSkip - Address 0x00002634 */
static void mpegBitstreamSkip(SceMpegBitstream *bs, u32 numBits)
{
    for (; numBits >= 25; numBits -= 24) {
        bs->cache <<= 24;
        bs->bits -= 24;
        while (bs->bits < 25) {
            u8 *next = bs->cur + 1;

            bs->cache |= *bs->cur << (24 - bs->bits);
            bs->cur = next;
            if (next >= bs->bufEnd)
                bs->cur = bs->bufStart;
            bs->bits += 8;
        }
        bs->bitPos += 24;
    }
    bs->cache <<= numBits;
    bs->bits -= numBits;
    while (bs->bits < 25) {
        u8 *next = bs->cur + 1;

        bs->cache |= *bs->cur << (24 - bs->bits);
        bs->cur = next;
        if (next >= bs->bufEnd)
            bs->cur = bs->bufStart;
        bs->bits += 8;
    }
    bs->bitPos += numBits;
}

/* Subroutine mpegParsePackHeader - Address 0x00002748 */
static s32 mpegParsePackHeader(SceMpegBitstream *bs, SceMpegPackHeader *pack)
{
    u32 high;
    u32 mid;
    u32 low;
    u32 ext;
    u32 stuffing;
    u32 i;

    mpegBitstreamSkip(bs, 34);
    high = bs->cache;
    mpegBitstreamSkip(bs, 3);
    mpegBitstreamSkip(bs, 1);
    mid = bs->cache;
    mpegBitstreamSkip(bs, 15);
    mpegBitstreamSkip(bs, 1);
    low = bs->cache;
    mpegBitstreamSkip(bs, 15);
    mpegBitstreamSkip(bs, 1);
    ext = bs->cache;
    mpegBitstreamSkip(bs, 9);
    pack->scrExt = ext >> 23;
    mpegBitstreamSkip(bs, 30);
    stuffing = bs->cache >> 29;
    mpegBitstreamSkip(bs, 3);
    pack->scr = ((high >> 29) << 30) | ((mid >> 17) << 15) | (low >> 17);
    pack->scrMsb = high >> 31;
    for (i = 0; i < stuffing; i++)
        mpegBitstreamSkip(bs, 8);

    if (bs->cache == 0x1BB) {
        pack->hasSystemHeader = 1;
        mpegBitstreamSkip(bs, 56);
        mpegBitstreamSkip(bs, 40);
        while ((bs->cache >> 31) == 1)
            mpegBitstreamSkip(bs, 24);
    } else {
        pack->hasSystemHeader = 0;
    }
    return 1;
}

/* Skips "numBytes" bytes without reading them. */
static inline void mpegBitstreamSeek(SceMpegBitstream *bs, u32 numBytes)
{
    u32 bitPos = bs->bitPos + numBytes * 8;
    u8 *cur = bs->start + (bitPos >> 3);

    bs->cache = 0;
    bs->bits = 0;
    bs->bitPos = bitPos;
    bs->cur = cur;
    if (cur >= bs->bufEnd)
        bs->cur = cur - bs->bufSize;
    mpegBitstreamSkip(bs, 0);
}

/* The address of the current position in the ring buffer. */
static inline u8 *mpegBitstreamGetAddr(SceMpegBitstream *bs)
{
    u8 *addr = bs->start + (bs->bitPos >> 3);

    if (addr >= bs->bufEnd)
        addr -= bs->bufSize;
    return addr;
}

/* Subroutine mpegParsePesPacket - Address 0x000028EC */
static s32 mpegParsePesPacket(SceMpegBitstream *bs, SceMpegPesInfo *pes)
{
    u32 id;
    u32 size;
    u32 scrambling;
    u32 ptsDtsFlags;
    u32 escrFlag;
    u32 fieldFlags;
    u32 extFlag;
    u32 headerSize;
    u32 headerStart;
    u32 high;
    u32 mid;
    u32 low;
    u32 value;
    s32 rem;
    u32 i;

    pes->start = mpegBitstreamGetAddr(bs);
    mpegBitstreamSkip(bs, 24);
    id = bs->cache >> 24;
    mpegBitstreamSkip(bs, 8);
    pes->streamId = id << 24;
    size = bs->cache >> 16;
    mpegBitstreamSkip(bs, 16);
    pes->length = size;
    id = pes->streamId;
    pes->pts = -1;
    pes->dtsMsb = -1;
    pes->ptsMsb = -1;
    pes->dts = -1;

    if (id == 0xBC000000 || id == 0xBE000000 || id == 0xBF000000 || id == 0xF0000000 || id == 0xF1000000
        || id == 0xFF000000 || id == 0xF2000000 || id == 0xF8000000) {
        if (id == 0xBC000000 || id == 0xBF000000 || id == 0xF0000000 || id == 0xF1000000 || id == 0xFF000000
            || id == 0xF2000000 || id == 0xF8000000) {
            size = pes->length;
            if (id == 0xBF000000) {
                u8 *addr = mpegBitstreamGetAddr(bs);

                pes->dataSize = size;
                value = bs->cache;
                pes->data = addr;
                size -= 3;
                mpegBitstreamSkip(bs, 24);
                pes->streamId |= value >> 8;
            }
            if (size != 0)
                mpegBitstreamSeek(bs, size);
        } else if (id == 0xBE000000) {
            if (pes->length != 0)
                mpegBitstreamSeek(bs, pes->length);
        }
    } else {
        mpegBitstreamSkip(bs, 2);
        scrambling = bs->cache;
        mpegBitstreamSkip(bs, 2);
        pes->scrambling = scrambling >> 30;
        mpegBitstreamSkip(bs, 4);
        ptsDtsFlags = bs->cache >> 30;
        mpegBitstreamSkip(bs, 2);
        escrFlag = bs->cache >> 31;
        mpegBitstreamSkip(bs, 1);
        fieldFlags = bs->cache >> 28;
        mpegBitstreamSkip(bs, 4);
        extFlag = bs->cache >> 31;
        mpegBitstreamSkip(bs, 1);
        headerSize = bs->cache >> 24;
        mpegBitstreamSkip(bs, 8);
        headerStart = bs->bitPos;

        if (ptsDtsFlags & 2) {
            mpegBitstreamSkip(bs, 4);
            high = bs->cache;
            mpegBitstreamSkip(bs, 3);
            mpegBitstreamSkip(bs, 1);
            mid = bs->cache;
            mpegBitstreamSkip(bs, 15);
            mpegBitstreamSkip(bs, 1);
            low = bs->cache;
            mpegBitstreamSkip(bs, 15);
            mpegBitstreamSkip(bs, 1);
            pes->pts = ((high >> 29) << 30) | ((mid >> 17) << 15) | (low >> 17);
            pes->ptsMsb = high >> 31;
        }
        if (ptsDtsFlags == 3) {
            mpegBitstreamSkip(bs, 4);
            high = bs->cache;
            mpegBitstreamSkip(bs, 3);
            mpegBitstreamSkip(bs, 1);
            mid = bs->cache;
            mpegBitstreamSkip(bs, 15);
            mpegBitstreamSkip(bs, 1);
            low = bs->cache;
            mpegBitstreamSkip(bs, 15);
            mpegBitstreamSkip(bs, 1);
            pes->dts = ((high >> 29) << 30) | ((mid >> 17) << 15) | (low >> 17);
            pes->dtsMsb = high >> 31;
        }
        if (escrFlag == 1)
            mpegBitstreamSkip(bs, 48);
        if (fieldFlags != 0)
            mpegBitstreamSkip(bs, g_pesFieldBits[fieldFlags]);
        if (extFlag == 1) {
            u32 privFlag;
            u32 packFlag;
            u32 seqFlag;
            u32 stdFlag;
            u32 ext2Flag;

            privFlag = bs->cache >> 31;
            mpegBitstreamSkip(bs, 1);
            packFlag = bs->cache >> 31;
            mpegBitstreamSkip(bs, 1);
            seqFlag = bs->cache >> 31;
            mpegBitstreamSkip(bs, 1);
            stdFlag = bs->cache >> 31;
            mpegBitstreamSkip(bs, 1);
            mpegBitstreamSkip(bs, 3);
            ext2Flag = bs->cache >> 31;
            mpegBitstreamSkip(bs, 1);
            if (privFlag == 1) {
                mpegBitstreamSkip(bs, 48);
                mpegBitstreamSkip(bs, 48);
                mpegBitstreamSkip(bs, 32);
            }
            if (packFlag == 1)
                return SCE_MPEG_ERROR_ILLEGAL_STREAM;
            if (seqFlag == 1)
                mpegBitstreamSkip(bs, 16);
            if (stdFlag == 1)
                mpegBitstreamSkip(bs, 16);
            if (ext2Flag == 1) {
                mpegBitstreamSkip(bs, 1);
                value = bs->cache;
                mpegBitstreamSkip(bs, 7);
                for (i = 0; i < (value >> 25); i++)
                    mpegBitstreamSkip(bs, 8);
            }
        }

        rem = headerSize - ((bs->bitPos - headerStart) >> 3);
        if (rem != 0)
            mpegBitstreamSeek(bs, rem);

        size = pes->length - headerSize;
        pes->dataSize = size - 3;
        pes->data = mpegBitstreamGetAddr(bs);
        size -= 3;
        if (pes->streamId == 0xBD000000) {
            value = bs->cache;
            mpegBitstreamSkip(bs, 24);
            size -= 3;
            pes->streamId |= value >> 8;
        }
        if (size != 0)
            mpegBitstreamSeek(bs, size);
    }
    return 1;
}

/* Subroutine mpegRingbufferPutInternal - Address 0x00002F6C */
static s32 mpegRingbufferPutInternal(SceMpegRingbuffer *rb, s32 numPackets, s32 available)
{
    u32 numParsed[4];
    s32 ret;
    s32 res;
    s32 consumed;

    ret = mpegRingbufferWritePackets(rb, numPackets, available);
    if (ret >= 0) {
        res = mpegDemux(rb->mpeg, rb, ret, numParsed);
        consumed = mpegRingbufferConsume(rb, ret);
        ret = res == 0 ? consumed : res;
    }
    return ret;
}

/* Subroutine mpegRingbufferWritePackets - Address 0x00002FD8 */
static s32 mpegRingbufferWritePackets(SceMpegRingbuffer *rb, s32 numPackets, s32 available)
{
    SceMpegWork *work = *rb->mpeg;
    SceMpegRingbufferCB callback;
    s32 total;
    s32 num;
    s32 got;
    s32 oldGp;
    s32 ret;

    ret = mpegCheckHandle(rb->mpeg);
    if (ret != 0)
        return ret;

    callback = rb->callback;
    numPackets = pspMin(numPackets, available);
    mpegLockLwMutex(&work->putMutex);
    mpegLockLwMutex(&work->dataMutex);
    total = 0;
    while (numPackets > 0) {
        num = numPackets;
        if (rb->packets < rb->writePos + numPackets)
            num = rb->packets - rb->writePos;
        if (callback == NULL) {
            mpegUnlockLwMutex(&work->dataMutex);
            mpegUnlockLwMutex(&work->putMutex);
            return SCE_MPEG_ERROR_INVALID_POINTER;
        }
        mpegUnlockLwMutex(&work->dataMutex);
        oldGp = pspSetGp(rb->gp);
        got = callback(rb->data + rb->writePos * rb->packetSize, num, rb->callbackArg);
        pspSetGp(oldGp);
        mpegLockLwMutex(&work->dataMutex);
        if (got < 0) {
            if (total <= 0) {
                mpegUnlockLwMutex(&work->dataMutex);
                mpegUnlockLwMutex(&work->putMutex);
                return got;
            }
            got = 0;
        }
        total += got;
        numPackets -= got;
        rb->writePos += got;
        if (rb->writePos == rb->packets)
            rb->writePos = 0;
        rb->usedPackets += got;
        if (got == 0)
            break;
    }
    mpegUnlockLwMutex(&work->dataMutex);
    mpegUnlockLwMutex(&work->putMutex);
    return total;
}

/* Subroutine mpegRingbufferAvailableSizeInternal - Address 0x00003190 */
static s32 mpegRingbufferAvailableSizeInternal(SceMpegRingbuffer *rb)
{
    SceMpegWork *work = *rb->mpeg;
    s32 oldest;
    s32 used;
    s32 avail;
    s32 ret;
    s32 i;

    ret = mpegCheckHandle(rb->mpeg);
    if (ret != 0)
        return ret;

    mpegLockLwMutex(&work->dataMutex);
    if (rb->usedPackets == rb->packets) {
        mpegUnlockLwMutex(&work->dataMutex);
        return 0;
    }

    oldest = rb->readPos;
    for (i = 0; i < SCE_MPEG_NUM_STREAMS; i++) {
        SceMpegStreamSlot *slot = &work->slots[i];

        if (slot->stream != (void *)-1 && slot->head != (void *)-1) {
            mpegRingbufferUpdateOldest(rb, &oldest, slot->head->pes.data);
            if (oldest == -1)
                break;
        }
    }

    if (oldest == -1) {
        used = rb->packets - rb->usedPackets;
    } else {
        if (rb->writePos >= rb->readPos && oldest > rb->readPos)
            used = rb->packets - oldest + rb->readPos;
        else
            used = rb->readPos - oldest;
    }
    avail = rb->packets - rb->usedPackets - used;
    mpegUnlockLwMutex(&work->dataMutex);
    return avail;
}

/* Subroutine mpegRingbufferQueryMemSizeInternal - Address 0x000032D8 */
static s32 mpegRingbufferQueryMemSizeInternal(s32 packets)
{
    return packets * SCE_MPEG_PACKET_SIZE + packets * (2 * sizeof(SceMpegPacket));
}

/* Subroutine mpegRingbufferQueryPackNumInternal - Address 0x000032F0 */
static s32 mpegRingbufferQueryPackNumInternal(u32 memSize)
{
    return memSize / (SCE_MPEG_PACKET_SIZE + 2 * sizeof(SceMpegPacket));
}

/* Subroutine mpegRingbufferConstructInternal - Address 0x0000330C */
static s32 mpegRingbufferConstructInternal(SceMpegRingbuffer *rb, s32 packets, void *data, s32 size,
    SceMpegRingbufferCB callback, void *callbackArg)
{
    if (size < (s32)(packets * SCE_MPEG_PACKET_SIZE + packets * (2 * sizeof(SceMpegPacket))))
        return SCE_MPEG_ERROR_OUT_OF_MEMORY;

    mpegLockLwMutex(&g_libMutex);
    rb->packetSize = SCE_MPEG_PACKET_SIZE;
    rb->data = data;
    rb->dataUpperBound = (u8 *)data + packets * SCE_MPEG_PACKET_SIZE;
    rb->packets = packets;
    rb->callback = callback;
    rb->callbackArg = callbackArg;
    rb->usedPackets = 0;
    rb->writePos = 0;
    rb->readPos = 0;
    rb->mpeg = NULL;
    rb->gp = pspGetGp();
    mpegUnlockLwMutex(&g_libMutex);
    return 0;
}

/* Subroutine mpegRingbufferDestructInternal - Address 0x000033E8 */
static s32 mpegRingbufferDestructInternal(SceMpegRingbuffer *rb __attribute__((unused)))
{
    return 0;
}

/* Subroutine mpegRingbufferGetUsedSize - Address 0x000033F0 */
static s32 mpegRingbufferGetUsedSize(SceMpegRingbuffer *rb)
{
    SceMpegWork *work = *rb->mpeg;
    s32 num;
    s32 ret;

    ret = mpegCheckHandle(rb->mpeg);
    if (ret != 0)
        return ret;

    mpegLockLwMutex(&work->dataMutex);
    num = rb->usedPackets;
    mpegUnlockLwMutex(&work->dataMutex);
    return num;
}

/* Subroutine mpegRingbufferConsume - Address 0x00003460 */
static s32 mpegRingbufferConsume(SceMpegRingbuffer *rb, s32 numPackets)
{
    SceMpegWork *work = *rb->mpeg;
    s32 used;
    s32 take;
    s32 rem;
    s32 num;
    s32 ret;

    ret = mpegCheckHandle(rb->mpeg);
    if (ret != 0)
        return ret;

    mpegLockLwMutex(&work->dataMutex);
    used = rb->usedPackets;
    take = numPackets;
    if (used < numPackets)
        take = used;
    for (rem = take; rem > 0; rem -= num) {
        num = rb->packets - rb->readPos;
        if (rb->readPos + rem <= rb->packets)
            num = rem;
        rb->readPos += num;
        if (rb->readPos == rb->packets)
            rb->readPos = 0;
    }
    rb->usedPackets = used - take;
    mpegUnlockLwMutex(&work->dataMutex);
    return take;
}

/* Subroutine mpegRingbufferUpdateOldest - Address 0x00003524 */
static void mpegRingbufferUpdateOldest(SceMpegRingbuffer *rb, s32 *oldest, u8 *data)
{
    s32 offset = data - rb->data;
    s32 pos = offset / rb->packetSize;

    if (pos == rb->writePos && offset > 0) {
        *oldest = -1;
        return;
    }
    if (rb->writePos >= rb->readPos) {
        if (pos <= rb->writePos) {
            if (rb->readPos >= *oldest && pos < rb->readPos && pos < *oldest)
                *oldest = pos;
        } else if (*oldest <= rb->readPos || pos < *oldest) {
            *oldest = pos;
        }
    } else {
        if (pos < *oldest)
            *oldest = pos;
    }
}

/* Subroutine mpegGetAu - Address 0x000035D4 */
static s32 mpegGetAu(SceMpeg *mpeg, SceMpegStream *stream, u32 type, SceMpegAu *au)
{
    SceMpegStreamSlot *slot;
    SceMpegBasePESpacket *descs;
    SceMpegBasePESpacket *desc;
    SceMpegPesInfo pes;
    u8 *es;
    u8 *dst;
    u8 *src;
    s32 status;
    s32 popped;
    s32 total;
    s32 remSize;
    s32 maxDescs;
    s32 index;
    s32 numPopped;
    s16 offset;
    u32 size;
    s32 ret;

    slot = mpegFindStreamEntry(stream->id, *mpeg, 1);
    if (slot == (void *)-1)
        return SCE_MPEG_ERROR_INVALID_VALUE;

    status = SCE_MPEG_ERROR_NOT_COMPLETED;
    do {
        total = 0;
        descs = mpegGetEsTable(mpeg)->desc;
        remSize = stream->remSize;
        maxDescs = pspMin(slot->count, SCE_MPEG_NUM_ES_DESCS - 1);
        es = mpegGetEsAddr(mpeg, au->esBuffer);
        index = 0;
        numPopped = 0;
        while (index < maxDescs && remSize > 0) {
            mpegPeekPackets(slot, index, 1, &pes, &popped);
            offset = stream->offset;
            size = pes.dataSize - (stream->headerSize + offset);
            src = pes.data + stream->headerSize;
            remSize -= size;
            dst = es + au->auSize + total;
            total += size;
            if (remSize <= 0) {
                if (remSize == 0) {
                    stream->offset = 0;
                    numPopped++;
                } else {
                    size -= mpegAbs(remSize);
                    stream->offset = size + offset;
                    total -= mpegAbs(remSize);
                }
                if (numPopped > 0 || stream->numPopped > 0 || stream->incomplete == 1) {
                    stream->incomplete = 0;
                    stream->needPts |= 1;
                }
            }
            desc = &descs[index];
            desc->src = src + offset;
            desc->next = desc + 1;
            desc->dst = dst;
            if (size >= 0x1000) {
                status = SCE_MPEG_ERROR_ILLEGAL_STREAM;
                desc->size = 0;
                goto pop;
            }
            desc->size = size;
            if (remSize <= 0) {
                index++;
                if (stream->alignment != 0 && total % stream->alignment != 0) {
                    u32 pad = stream->alignment - total % stream->alignment;

                    desc = &descs[index];
                    if (pad >= 0x1000)
                        pad = 0;
                    desc->size = pad;
                    index++;
                    desc->src = (void *)g_zeroPadding;
                    desc->dst = dst + size;
                    desc->next = desc + 1;
                    total += stream->alignment - total % stream->alignment;
                }
                status = 0;
                stream->auSize = 0;
                break;
            }
            index++;
            numPopped++;
            stream->offset = 0;
        }

        if (index >= maxDescs && remSize > 0) {
            stream->remSize = remSize;
            stream->auSize += total;
            stream->numPopped += numPopped;
        } else {
            stream->numPopped = 0;
        }
        descs[index - 1].next = NULL;

        if (type >= SCE_MPEG_STREAM_TYPES || g_maxAuSizes[type] < (s32)(au->auSize + total)) {
            status = SCE_MPEG_ERROR_ILLEGAL_STREAM;
        } else if ((stream->mode & (SCE_MPEG_AU_MODE_SKIP | SCE_MPEG_AU_MODE_RETRY)) == 0
            && ((stream->mode & SCE_MPEG_AU_MODE_NO_COPY) == 0 || (s32)stream->mode < 0)) {
            mpegEsDescFlushCache(descs);
            if (((u32)es & 0x1FFFFFFF) > 0x3FFFFF)
                sceKernelDcacheWritebackInvalidateRange(es, au->auSize + total);
            ret = sceMpegBasePESpacketCopy(descs);
            if (ret != 0)
                status = ret;
        }

pop:
        mpegPopPackets(slot, numPopped, &popped);
        mpegReleaseEsTable(mpeg);
        au->auSize += total;
    } while (index > SCE_MPEG_NUM_ES_DESCS - 2 && status == (s32)SCE_MPEG_ERROR_NOT_COMPLETED);

    return status;
}

/* Subroutine mpegGetPcmAuInternal - Address 0x00003A0C */
static s32 mpegGetPcmAuInternal(SceMpeg *mpeg, SceMpegStream *stream, SceMpegAu *au, u32 *attr)
{
    SceMpegWork *work = *mpeg;
    SceMpegStreamSlot *slot;
    SceMpegPesInfo pes;
    u8 *payload;
    s32 count;
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    mpegLockLwMutex(&work->dataMutex);
    slot = mpegFindStreamEntry(stream->id, *mpeg, 1);
    if (slot == (void *)-1) {
        mpegUnlockLwMutex(&work->dataMutex);
        return SCE_MPEG_ERROR_INVALID_VALUE;
    }
    mpegPeekPackets(slot, 0, 1, &pes, &count);
    if (count != 1)
        goto notCompleted;

    if (stream->auSize == 0) {
        au->auSize = 0;
        for (;;) {
            mpegPeekPackets(slot, 0, 1, &pes, &count);
            if (count != 1)
                goto notCompleted;
            payload = pes.data;
            if ((stream->needPts & 1) == 0) {
                au->pts = -1;
                au->dtsMsb = -1;
                au->ptsMsb = -1;
                au->dts = -1;
                break;
            }
            stream->offset = mpegReadBe16(payload + 2);
            if (stream->offset != -1) {
                au->pts = pes.pts;
                au->ptsMsb = pes.ptsMsb;
                au->dtsMsb = pes.dtsMsb;
                au->dts = pes.dts;
                stream->needPts = 0;
                break;
            }
            mpegPopPackets(slot, 1, &count);
        }
        stream->attr = payload[1];
        stream->remSize = (payload[1] & 0xF) * 160;
    }

    if (attr != NULL)
        *attr = stream->attr;
    ret = mpegGetAu(mpeg, stream, SCE_MPEG_STREAM_PCM, au);
    mpegUnlockLwMutex(&work->dataMutex);
    if ((stream->mode & SCE_MPEG_AU_MODE_RETRY) && ret == 0) {
        stream->mode &= ~SCE_MPEG_AU_MODE_RETRY;
        return mpegGetPcmAuInternal(mpeg, stream, au, attr);
    }
    return ret;

notCompleted:
    mpegUnlockLwMutex(&work->dataMutex);
    return SCE_MPEG_ERROR_NOT_COMPLETED;
}

/* Subroutine mpegGetUserdataAuInternal - Address 0x00003C38 */
static s32 mpegGetUserdataAuInternal(SceMpeg *mpeg, SceMpegStream *stream, u32 type, SceMpegAu *au, u8 *header)
{
    SceMpegWork *work = *mpeg;
    SceMpegStreamSlot *slot;
    SceMpegPesInfo pes;
    u8 buf[8];
    u8 *dst;
    u8 *next;
    s32 count;
    s32 need;
    s32 offset;
    s32 rem;
    s32 start;
    s32 copied;
    s32 num;
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    mpegLockLwMutex(&work->dataMutex);
    slot = mpegFindStreamEntry(stream->id, *mpeg, 1);
    if (slot == (void *)-1) {
        mpegUnlockLwMutex(&work->dataMutex);
        return SCE_MPEG_ERROR_INVALID_VALUE;
    }
    mpegPeekPackets(slot, 0, 1, &pes, &count);
    if (count != 1)
        goto notCompleted;

    if (stream->headerRem != 0 || (stream->auSize == 0 && stream->incomplete != 1)) {
        if (stream->auSize == 0) {
            au->auSize = 0;
            for (;;) {
                mpegPeekPackets(slot, 0, 1, &pes, &count);
                if (count != 1)
                    goto notCompleted;
                if (pes.ptsMsb != (u32)-1 || pes.pts != (u32)-1 || pes.dtsMsb != (u32)-1 || pes.dts != (u32)-1) {
                    if (stream->needPts & 1) {
                        stream->offset = 0;
                        au->ptsMsb = pes.ptsMsb;
                        au->pts = pes.pts;
                        au->dtsMsb = pes.dtsMsb;
                        au->dts = pes.dts;
                        stream->needPts = 0;
                    }
                    break;
                }
                mpegPopPackets(slot, 1, &count);
            }
        }

        mpegPeekPackets(slot, 0, 1, &pes, &count);
        if (count != 1)
            goto notCompleted;
        need = stream->headerRem;
        offset = stream->offset + 2;
        rem = pes.dataSize - offset;
        if (need == 0) {
            stream->headerRem = 8;
            need = 8;
        }
        start = 8 - need;
        dst = buf + start;
        while (rem < need) {
            next = dst + rem;
            sceKernelMemcpy(dst, pes.data + offset, rem);
            stream->headerRem -= rem;
            mpegPeekPackets(slot, 1, 1, &pes, &count);
            offset = 2;
            if (count != 1) {
                stream->incomplete = 1;
                goto copyHeader;
            }
            stream->auSize += rem;
            rem = pes.dataSize - 2;
            mpegPopPackets(slot, 1, &count);
            dst = next;
            need = stream->headerRem;
        }
        sceKernelMemcpy(dst, pes.data + offset, need);
        stream->offset += stream->headerRem;
        stream->auSize += stream->headerRem;
        stream->headerRem = 0;

copyHeader:
        copied = 8 - stream->headerRem;
        if (start < 4) {
            num = copied - start;
            if (copied > 4)
                num = 4 - start;
            sceKernelMemcpy(stream->header + start, buf + start, num);
        }
        if (copied > 4 && header != NULL) {
            start = pspMax(start, 4);
            sceKernelMemcpy(header + start, buf + start, copied - start);
        }
        if (stream->headerRem == 0) {
            stream->remSize = mpegReadBe32(stream->header) - 4;
            if (header != NULL) {
                sceKernelMemcpy(header, stream->header, 4);
                sceKernelMemcpy(header + 4, buf + 4, 4);
            }
        }
    }

    ret = mpegGetAu(mpeg, stream, type, au);
    mpegUnlockLwMutex(&work->dataMutex);
    if ((stream->mode & SCE_MPEG_AU_MODE_RETRY) && ret == 0) {
        stream->mode &= ~SCE_MPEG_AU_MODE_RETRY;
        return mpegGetUserdataAuInternal(mpeg, stream, type, au, header);
    }
    return ret;

notCompleted:
    mpegUnlockLwMutex(&work->dataMutex);
    return SCE_MPEG_ERROR_NOT_COMPLETED;
}

/* Subroutine mpegGetAtracAuInternal - Address 0x00004030 */
static s32 mpegGetAtracAuInternal(SceMpeg *mpeg, SceMpegStream *stream, SceMpegAu *au, void **es)
{
    SceMpegWork *work = *mpeg;
    SceMpegStreamSlot *slot;
    SceMpegPesInfo pes;
    u8 *dst;
    u8 *next;
    s32 count;
    s32 need;
    s32 offset;
    s32 rem;
    s32 skip;
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    mpegLockLwMutex(&work->dataMutex);
    slot = mpegFindStreamEntry(stream->id, *mpeg, 1);
    if (slot == (void *)-1) {
        mpegUnlockLwMutex(&work->dataMutex);
        return SCE_MPEG_ERROR_INVALID_VALUE;
    }
    mpegPeekPackets(slot, 0, 1, &pes, &count);
    if (count != 1)
        goto notCompleted;

    if (stream->auSize == 0)
        au->auSize = 0;
    else if (stream->headerRem == 0)
        goto getAu;

    for (;;) {
        mpegPeekPackets(slot, 0, 1, &pes, &count);
        if (count != 1)
            goto notCompleted;
        if ((stream->needPts & 1) == 0) {
            au->pts = -1;
            au->dtsMsb = -1;
            au->ptsMsb = -1;
            au->dts = -1;
            break;
        }
        stream->offset = mpegReadBe16(pes.data + 2);
        if (stream->offset != -1) {
            au->pts = pes.pts;
            au->ptsMsb = pes.ptsMsb;
            au->dtsMsb = pes.dtsMsb;
            au->dts = pes.dts;
            stream->needPts = 0;
            break;
        }
        mpegPopPackets(slot, 1, &count);
    }

    need = stream->headerRem;
    offset = stream->offset + 4;
    rem = pes.dataSize - offset;
    if (need == 0) {
        stream->headerRem = 4;
        need = 4;
    }
    skip = 1;
    dst = stream->header + 4 - need;
    while (rem < need) {
        next = dst + rem;
        sceKernelMemcpy(dst, pes.data + offset, rem);
        stream->headerRem -= rem;
        mpegPeekPackets(slot, skip, 1, &pes, &count);
        offset = 4;
        skip++;
        if (count != 1) {
            stream->remSize = 4;
            stream->incomplete = 1;
            goto getAu;
        }
        need = stream->headerRem;
        rem = pes.dataSize - 4;
        dst = next;
    }
    sceKernelMemcpy(dst, pes.data + offset, need);
    stream->headerRem = 0;
    stream->remSize = psmfGetUserdataSize(stream->header) - stream->auSize + 8;

getAu:
    ret = mpegGetAu(mpeg, stream, SCE_MPEG_STREAM_ATRAC, au);
    mpegUnlockLwMutex(&work->dataMutex);
    if (ret == 0 && es != NULL)
        *es = (u8 *)au->esBuffer + 8;
    if ((stream->mode & SCE_MPEG_AU_MODE_RETRY) && ret == 0) {
        stream->mode &= ~SCE_MPEG_AU_MODE_RETRY;
        return mpegGetAtracAuInternal(mpeg, stream, au, es);
    }
    return ret;

notCompleted:
    mpegUnlockLwMutex(&work->dataMutex);
    return SCE_MPEG_ERROR_NOT_COMPLETED;
}

/* Returns 1 if "a" was written before "b", 2 if they are equal, 3 otherwise. */
static inline s32 mpegCompareAddr(u8 *a, u8 *b)
{
    if (a < b)
        return 1;
    if (a == b)
        return 2;
    return 3;
}

/* Subroutine mpegRingbufferCompareData - Address 0x0000432C */
static s32 mpegRingbufferCompareData(SceMpegRingbuffer *rb, u8 *a, u8 *b)
{
    u8 *start = rb->data;
    u8 *end = start + rb->packetSize * rb->packets;
    u8 *read = start + rb->packetSize * rb->readPos;
    u8 *write = start + rb->packetSize * rb->writePos;

    if (a < start || a > end || b < start || b > end)
        return SCE_MPEG_ERROR_ILLEGAL_STREAM;

    if (write < read)
        return mpegCompareAddr(a, b);
    if (a >= start && a <= read && b >= start && b <= read)
        return mpegCompareAddr(a, b);
    if (a >= write && a <= end && b >= write && b <= end)
        return mpegCompareAddr(a, b);
    if (a < b)
        return 3;
    return 1;
}

/* Subroutine mpegGetAvcAuInternal - Address 0x00004430 */
static s32 mpegGetAvcAuInternal(SceMpeg *mpeg, SceMpegStream *stream, SceMpegAu *au, u32 *attr)
{
    SceMpegWork *work = *mpeg;
    SceMpegStreamSlot *slot;
    SceMpegStreamSlot *epSlot;
    SceMpegPesInfo pes;
    SceMpegPesInfo epPes;
    const u8 *entry;
    s32 count;
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;
    if (stream->epSlot == (void *)-1)
        return SCE_MPEG_ERROR_INVALID_VALUE;

    mpegLockLwMutex(&work->dataMutex);
    slot = mpegFindStreamEntry(stream->id, *mpeg, 1);
    if (slot == (void *)-1)
        goto notCompleted;

    for (;;) {
        mpegPeekPackets(slot, 0, 1, &pes, &count);
        if (count != 1)
            goto notCompleted;
        if (stream->auSize != 0)
            break;
        au->auSize = 0;
        if (stream->epIndex != SCE_MPEG_NO_ENTRY) {
            au->pts = -1;
            au->dtsMsb = -1;
            au->ptsMsb = -1;
            au->dts = -1;
            stream->remSize = psmfGetEpOffset(psmfGetEpEntry(psmfGetEpMap(stream->epBuf), stream->epIndex));
            break;
        }
        epSlot = stream->epSlot;
        au->pts = pes.pts;
        au->ptsMsb = pes.ptsMsb;
        au->dtsMsb = pes.dtsMsb;
        au->dts = pes.dts;
        mpegPeekPackets(epSlot, 0, 1, &epPes, &count);
        if (count != 1)
            goto notCompleted;
        if (mpegRingbufferCompareData(work->ringbuffer, pes.data, epPes.data) != 1) {
            mpegPopPackets(epSlot, 1, &count);
            if ((u32)epPes.dataSize > SCE_MPEG_PACKET_SIZE) {
                mpegUnlockLwMutex(&work->dataMutex);
                return SCE_MPEG_ERROR_ILLEGAL_STREAM;
            }
            sceKernelMemcpy(stream->epBuf, epPes.data, epPes.dataSize);
            stream->epIndex = 0;
            stream->offset = 0;
            stream->remSize = psmfGetEpOffset(psmfGetEpEntry(psmfGetEpMap(stream->epBuf), stream->epIndex));
            break;
        }
        mpegUnlockLwMutex(&work->dataMutex);
        ret = mpegNextAvcRpAuInternal(mpeg, stream);
        if (ret != 0) {
            return ret == (s32)SCE_MPEG_ERROR_NO_RAPI ? (s32)SCE_MPEG_ERROR_NOT_COMPLETED : ret;
        }
        mpegLockLwMutex(&work->dataMutex);
    }

    entry = psmfGetEpEntry(psmfGetEpMap(stream->epBuf), stream->epIndex);
    if (psmfGetEpMapFlag(entry) == 0
        || (work->psmfVersion == 0 && stream->epIndex == (s32)psmfGetEpCount(psmfGetEpMap(stream->epBuf)) - 1))
        stream->mode &= ~SCE_MPEG_AU_MODE_EP;
    else
        stream->mode |= SCE_MPEG_AU_MODE_EP;
    if (attr != NULL) {
        *attr = stream->mode >> 31;
        *attr |= psmfGetAudioStreamType(entry) << 1;
    }

    ret = mpegGetAu(mpeg, stream, SCE_MPEG_STREAM_AVC, au);
    if (ret == 0) {
        count = psmfGetEpCount(psmfGetEpMap(stream->epBuf));
        if (stream->epIndex >= count - 1)
            stream->epIndex = SCE_MPEG_NO_ENTRY;
        else
            stream->epIndex++;
    }
    mpegUnlockLwMutex(&work->dataMutex);
    if ((stream->mode & SCE_MPEG_AU_MODE_RETRY) && ret == 0) {
        stream->mode &= ~SCE_MPEG_AU_MODE_RETRY;
        return mpegGetAvcAuInternal(mpeg, stream, au, attr);
    }
    return ret;

notCompleted:
    mpegUnlockLwMutex(&work->dataMutex);
    return SCE_MPEG_ERROR_NOT_COMPLETED;
}

/* Subroutine mpegGetAvcEsAuInternal - Address 0x00004798 */
static s32 mpegGetAvcEsAuInternal(SceMpeg *mpeg, const void *es, s32 size, SceMpegAu *au)
{
    SceMpegEsCopy copy;
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    au->auSize = 0;
    copy.table = mpegGetEsTable(mpeg);
    copy.index = 0;
    copy.max = copy.table->count;
    ret = mpegEsCopyAppend(mpeg, &copy, es, size, 0, au);
    if (ret == 0) {
        ret = mpegEsCopyFlush(mpeg, &copy, au);
        if (ret == 0) {
            copy.index = 0;
            copy.max = copy.table->count;
        }
    }
    mpegReleaseEsTable(mpeg);
    return ret;
}

/* Subroutine mpegGetAvcNalAuInternal - Address 0x00004878 */
static s32 mpegGetAvcNalAuInternal(SceMpeg *mpeg, SceMpegAvcNal *nal, SceMpegAu *au)
{
    SceMpegEsCopy copy;
    const u8 *data;
    const u8 *unit;
    s32 addStartCode;
    s32 remSize;
    s32 unitSize;
    s32 skip;
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    au->auSize = 0;
    addStartCode = 0;
    if (nal->lengthSize == 0)
        return SCE_MPEG_ERROR_INVALID_VALUE;
    if (nal->lengthSize > 2) {
        if (nal->lengthSize != 4)
            return SCE_MPEG_ERROR_INVALID_VALUE;
    }

    copy.table = mpegGetEsTable(mpeg);
    copy.index = 0;
    copy.max = copy.table->count;

    if ((nal->flags & 1) && nal->sps != NULL) {
        ret = mpegEsCopyAppend(mpeg, &copy, g_startCode, 4, 0, au);
        if (ret != 0)
            goto end;
        ret = mpegEsCopyAppend(mpeg, &copy, nal->sps, nal->spsSize, 0, au);
        if (ret != 0)
            goto end;
        addStartCode = 1;
    }
    if ((nal->flags & 2) && nal->pps != NULL) {
        ret = mpegEsCopyAppend(mpeg, &copy, g_startCode, 4, 0, au);
        if (ret != 0)
            goto end;
        ret = mpegEsCopyAppend(mpeg, &copy, nal->pps, nal->ppsSize, 0, au);
        if (ret != 0)
            goto end;
        addStartCode = 1;
    }

    remSize = nal->nalDataSize;
    data = nal->nalData;
    while (remSize > 0) {
        unitSize = mpegReadBe(data, nal->lengthSize);
        remSize -= nal->lengthSize + unitSize;
        unit = data + nal->lengthSize;
        ret = SCE_MPEG_ERROR_ILLEGAL_STREAM;
        if (remSize < 0 || unitSize < 1)
            goto end;
        skip = 0;
        if (addStartCode) {
            skip = 1;
            if ((u32)((unit[0] & 0x1F) - 7) < 2)
                skip = 0;
        }
        ret = mpegEsCopyAppend(mpeg, &copy, g_startCode + skip, 4 - skip, 0, au);
        addStartCode = 1;
        data = unit + unitSize;
        if (ret != 0)
            goto end;
        ret = mpegEsCopyAppend(mpeg, &copy, unit, unitSize, 0, au);
        if (ret != 0)
            goto end;
    }

    ret = mpegEsCopyFlush(mpeg, &copy, au);
    if (ret == 0) {
        copy.index = 0;
        copy.max = copy.table->count;
    }

end:
    mpegReleaseEsTable(mpeg);
    return ret;
}

/* Subroutine mpegEsDescInit - Address 0x00004B14 */
static s32 mpegEsDescInit(SceMpegBasePESpacket *desc, const void *src, void *dst, SceMpegBasePESpacket *next, u32 size)
{
    desc->src = (void *)src;
    desc->dst = dst;
    desc->next = next;
    if (size >= 0x1000) {
        desc->size = 0;
        return SCE_MPEG_ERROR_INVALID_VALUE;
    }
    desc->size = size;
    return 0;
}

/* Subroutine mpegEsDescSetNext - Address 0x00004B48 */
static s32 mpegEsDescSetNext(SceMpegBasePESpacket *desc, SceMpegBasePESpacket *next)
{
    desc->next = next;
    return 0;
}

/* Subroutine mpegGetUserdataAuType3 - Address 0x00004B54 */
static s32 mpegGetUserdataAuType3(SceMpeg *mpeg, SceMpegStream *stream, SceMpegAu *au, u8 *header)
{
    return mpegGetUserdataAuInternal(mpeg, stream, SCE_MPEG_STREAM_USERDATA, au, header);
}

/* Subroutine mpegEsDescFlushCache - Address 0x00004B78 */
static void mpegEsDescFlushCache(SceMpegBasePESpacket *desc)
{
    s32 count = 0;

    do {
        count++;
        sceKernelDcacheWritebackInvalidateRange(desc->src, desc->size & 0xFFF);
        desc = desc->next;
        if (desc == NULL)
            break;
    } while (count < SCE_MPEG_NUM_ES_DESCS);
}

/* Subroutine mpegEsCopyFlush - Address 0x00004BD0 */
static s32 mpegEsCopyFlush(SceMpeg *mpeg, SceMpegEsCopy *copy, SceMpegAu *au)
{
    SceMpegBasePESpacket *descs = copy->table->desc;
    s32 ret = 0;
    u8 *es;

    if (copy->index != 0) {
        es = mpegGetEsAddr(mpeg, au->esBuffer);
        descs[copy->index - 1].next = NULL;
        mpegEsDescFlushCache(descs);
        if (((u32)es & 0x1FFFFFFF) > 0x3FFFFF)
            sceKernelDcacheWritebackInvalidateRange(es, au->auSize);
        ret = sceMpegBasePESpacketCopy(descs);
    }
    return ret;
}

/* Subroutine mpegEsCopyAppend - Address 0x00004C84 */
static s32 mpegEsCopyAppend(SceMpeg *mpeg, SceMpegEsCopy *copy, const void *src, s32 size, u32 type, SceMpegAu *au)
{
    u8 *es;
    u8 *dst;
    s32 done;
    s32 total;
    s32 ret;

    total = au->auSize + size;
    if (type >= SCE_MPEG_STREAM_TYPES || total > g_maxAuSizes[type])
        return SCE_MPEG_ERROR_ILLEGAL_STREAM;

    es = mpegGetEsAddr(mpeg, au->esBuffer);
    copy->src = src;
    copy->dst = es + au->auSize;
    copy->size = size;
    copy->done = 0;
    while ((ret = mpegEsCopyFillTable(copy)) == 0) {
        done = copy->done;
        dst = copy->dst;
        copy->size -= done;
        copy->src += done;
        au->auSize += done;
        copy->dst = dst + done;
        if (copy->index < copy->max)
            return 0;
        if (copy->size <= copy->done)
            return 0;
        ret = mpegEsCopyFlush(mpeg, copy, au);
        if (ret == 0) {
            copy->index = 0;
            copy->max = copy->table->count;
        }
        if (ret != 0)
            return ret;
    }
    return ret;
}

/* Subroutine mpegEsCopyFillTable - Address 0x00004DDC */
static s32 mpegEsCopyFillTable(SceMpegEsCopy *copy)
{
    SceMpegBasePESpacket *desc;
    const u8 *src;
    u8 *dst;
    SceMpegBasePESpacket *descs = copy->table->desc;
    s32 index = copy->index;
    u32 size;
    s32 ret;

    copy->done = 0;
    ret = 0;
    src = copy->src;
    dst = copy->dst;
    if (index < copy->max && copy->size > 0) {
        for (;;) {
            size = 0xFF0;
            if (copy->size - copy->done < 0xFF0)
                size = copy->size - copy->done;
            desc = &descs[index];
            desc->next = desc + 1;
            desc->src = (void *)src;
            src += 0xFF0;
            desc->dst = dst;
            if (size >= 0x1000) {
                ret = SCE_MPEG_ERROR_INVALID_VALUE;
                desc->size = 0;
                break;
            }
            desc->size = size;
            dst += 0xFF0;
            copy->done += size;
            index = copy->index + 1;
            copy->index = index;
            if (index >= copy->max)
                break;
            if (copy->done >= copy->size)
                break;
        }
    }
    return ret;
}

/* Subroutine mpegMallocAvcEsBufInternal - Address 0x00004EA8 */
static s32 mpegMallocAvcEsBufInternal(SceMpeg *mpeg)
{
    SceMpegWork *work = *mpeg;
    s32 esBuf;
    s32 i;

    esBuf = 0;
    if (mpegCheckHandle(mpeg) == 0) {
        mpegLockLwMutex(&work->dataMutex);
        for (i = 0; i < work->numEsBufs; i++) {
            if (work->esBufUsed[i] == 0) {
                work->esBufUsed[i] = 1;
                esBuf = i + 1;
                break;
            }
        }
        mpegUnlockLwMutex(&work->dataMutex);
    }
    return esBuf;
}

/* Subroutine mpegFreeAvcEsBufInternal - Address 0x00004F44 */
static s32 mpegFreeAvcEsBufInternal(SceMpeg *mpeg, s32 esBuf)
{
    SceMpegWork *work = *mpeg;
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret == 0) {
        mpegLockLwMutex(&work->dataMutex);
        if (esBuf >= 1 && esBuf <= work->numEsBufs)
            work->esBufUsed[esBuf - 1] = 0;
        else
            ret = SCE_MPEG_ERROR_INVALID_VALUE;
        mpegUnlockLwMutex(&work->dataMutex);
    }
    return ret;
}

/* Subroutine mpegGetEsAddr - Address 0x00004FD0 */
static u8 *mpegGetEsAddr(SceMpeg *mpeg, s32 esBuf)
{
    SceMpegWork *work = *mpeg;

    if (esBuf > 0 && esBuf <= work->numEsBufs && work->esBufUsed[esBuf - 1] == 1)
        return (u8 *)work->esBuf[esBuf - 1];
    return (u8 *)esBuf;
}

/* Subroutine mpegQueryAtracEsSizeInternal - Address 0x0000500C */
static s32 mpegQueryAtracEsSizeInternal(SceMpeg *mpeg, u32 *esSize, u32 *outSize)
{
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    *esSize = 0x840;
    *outSize = 0x2000;
    return 0;
}

/* Subroutine mpegQueryPcmEsSizeInternal - Address 0x0000505C */
static s32 mpegQueryPcmEsSizeInternal(SceMpeg *mpeg, u32 *esSize, u32 *outSize)
{
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    *esSize = 0x140;
    *outSize = 0x140;
    return 0;
}

/* Subroutine mpegQueryUserdataEsSizeInternal - Address 0x000050A8 */
static s32 mpegQueryUserdataEsSizeInternal(SceMpeg *mpeg, u32 *esSize, u32 *outSize)
{
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    *esSize = 0xA0000;
    *outSize = 0xA0000;
    return 0;
}

/* Subroutine psmfGetUserdataSize - Address 0x000050F4 */
static s32 psmfGetUserdataSize(const u8 *data)
{
    return (mpegReadBe16(data + 2) & 0x3FF) * 8 + 8;
}

/* Subroutine psmfGetAudioStreamType - Address 0x0000511C */
static u32 psmfGetAudioStreamType(const u8 *entry)
{
    return entry[0] & 0xF;
}

/* Subroutine psmfGetEpMapFlag - Address 0x00005128 */
static u32 psmfGetEpMapFlag(const u8 *entry)
{
    return (u32)mpegReadBe24(entry + 1) >> 23;
}

/* Subroutine psmfGetEpOffset - Address 0x00005148 */
static u32 psmfGetEpOffset(const u8 *entry)
{
    return mpegReadBe24(entry + 1) & 0x1FFFFF;
}

/* Subroutine psmfGetEpCount - Address 0x00005168 */
static u32 psmfGetEpCount(const u8 *map)
{
    return map[3];
}

/* Subroutine psmfGetEpEntry - Address 0x00005170 */
static const u8 *psmfGetEpEntry(const u8 *map, s32 index)
{
    if (index < map[3])
        return map + index * 4 + 4;
    return NULL;
}

/* Subroutine psmfGetEpMap - Address 0x00005194 */
static const u8 *psmfGetEpMap(const u8 *data)
{
    return data + 14;
}

/* Subroutine mpegGetEsTable - Address 0x0000519C */
static SceMpegEsTable *mpegGetEsTable(SceMpeg *mpeg)
{
    SceMpegWork *work = *mpeg;

    return &work->esTable[work->esTableIndex];
}

/* Subroutine mpegReleaseEsTable - Address 0x000051BC */
static s32 mpegReleaseEsTable(SceMpeg *mpeg __attribute__((unused)))
{
    return 0;
}

/* Subroutine mpegNextAvcRpAuInternal - Address 0x000051C4 */
static s32 mpegNextAvcRpAuInternal(SceMpeg *mpeg, SceMpegStream *stream)
{
    SceMpegWork *work = *mpeg;
    SceMpegStreamSlot *slot;
    SceMpegPesInfo pes;
    u8 *epData;
    s32 count;
    s32 total;
    s32 ret;
    s32 i;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;
    if (stream->epSlot == (void *)-1)
        return SCE_MPEG_ERROR_INVALID_VALUE;

    mpegLockLwMutex(&work->dataMutex);
    slot = mpegFindStreamEntry(stream->id, *mpeg, 1);
    if (slot == (void *)-1) {
        mpegUnlockLwMutex(&work->dataMutex);
        return SCE_MPEG_ERROR_INVALID_VALUE;
    }
    mpegPeekPackets(stream->epSlot, 0, 1, &pes, &count);
    epData = pes.data;
    if (count != 1) {
        epData = (u8 *)-0x10000;
        ret = SCE_MPEG_ERROR_NO_RAPI;
    }
    total = slot->count;
    for (i = 0; i < total; i++) {
        mpegPeekPackets(slot, 0, 1, &pes, &count);
        if (epData != (u8 *)-0x10000 && mpegRingbufferCompareData(work->ringbuffer, epData, pes.data) == 1)
            break;
        mpegPopPackets(slot, 1, &count);
    }
    stream->epIndex = SCE_MPEG_NO_ENTRY;
    stream->mode &= ~SCE_MPEG_AU_MODE_RETRY;
    stream->auSize = 0;
    mpegUnlockLwMutex(&work->dataMutex);
    return ret;
}

/* Subroutine mpegChangeGetAvcAuModeInternal - Address 0x00005354 */
static s32 mpegChangeGetAvcAuModeInternal(SceMpeg *mpeg, SceMpegStream *stream, s32 mode)
{
    SceMpegWork *work = *mpeg;
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    mpegLockLwMutex(&work->dataMutex);
    if (mpegFindStreamEntry(stream->id, *mpeg, 1) == (void *)-1) {
        mpegUnlockLwMutex(&work->dataMutex);
        return SCE_MPEG_ERROR_INVALID_VALUE;
    }
    if (stream->epSlot == (void *)-1) {
        mpegUnlockLwMutex(&work->dataMutex);
        return SCE_MPEG_ERROR_INVALID_VALUE;
    }
    if (mode != 0) {
        if (mode == 2)
            stream->mode |= SCE_MPEG_AU_MODE_NO_COPY;
        else
            ret = SCE_MPEG_ERROR_INVALID_VALUE;
    } else {
        stream->mode &= ~SCE_MPEG_AU_MODE_NO_COPY;
    }
    mpegUnlockLwMutex(&work->dataMutex);
    return ret;
}

/* Subroutine mpegChangeGetAuModeInternal - Address 0x00005434 */
static s32 mpegChangeGetAuModeInternal(SceMpeg *mpeg, SceMpegStream *stream, s32 mode)
{
    SceMpegWork *work = *mpeg;
    s32 ret;

    ret = mpegCheckHandle(mpeg);
    if (ret != 0)
        return ret;

    mpegLockLwMutex(&work->dataMutex);
    if (mpegFindStreamEntry(stream->id, *mpeg, 1) == (void *)-1) {
        mpegUnlockLwMutex(&work->dataMutex);
        return SCE_MPEG_ERROR_INVALID_VALUE;
    }
    if (mode == 0)
        stream->mode &= ~SCE_MPEG_AU_MODE_SKIP;
    else if (mode == 1)
        stream->mode |= SCE_MPEG_AU_MODE_SKIP;
    else
        ret = SCE_MPEG_ERROR_INVALID_VALUE;
    mpegUnlockLwMutex(&work->dataMutex);
    return ret;
}

/* Subroutine sceMpegQueryStreamOffset - Address 0x00005508 */
s32 sceMpegQueryStreamOffset(SceMpeg *mpeg, const void *header, u32 *offset)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegQueryStreamOffsetInternal(mpeg, header, offset);
}

/* Subroutine sceMpegQueryStreamSize - Address 0x00005570 */
s32 sceMpegQueryStreamSize(const void *header, u32 *size)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegQueryStreamSizeInternal(header, size);
}

/* Subroutine sceMpegInit - Address 0x000055C8 */
s32 sceMpegInit(void)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegInitInternal();
}

/* Subroutine sceMpegFinish - Address 0x00005604 */
s32 sceMpegFinish(void)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegFinishInternal();
}

/* Subroutine sceMpegQueryMemSize - Address 0x00005640 */
s32 sceMpegQueryMemSize(s32 mode)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    if (mode != SCE_MPEG_MODE_AVC_ONLY)
        mode = 0;
    return mpegQueryMemSizeInternal(mode);
}

/* Subroutine sceMpegQueryMemSizeEx - Address 0x00005690 */
s32 sceMpegQueryMemSizeEx(s32 mode)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegQueryMemSizeInternal(mode);
}

/* Subroutine sceMpegCreate - Address 0x000056D8 */
s32 sceMpegCreate(SceMpeg *mpeg, void *data, s32 size, SceMpegRingbuffer *ringbuffer, s32 frameWidth, s32 mode,
    void *ddrTop)
{
    CHECK_STACK(0x3E0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    if (mode != SCE_MPEG_MODE_AVC_ONLY)
        mode = 0;
    return mpegCreateInternal(mpeg, data, size, ringbuffer, frameWidth, mode, ddrTop);
}

/* Subroutine sceMpegCreateEx - Address 0x00005788 */
s32 sceMpegCreateEx(SceMpeg *mpeg, void *data, s32 size, SceMpegRingbuffer *ringbuffer, s32 frameWidth, s32 mode,
    void *ddrTop)
{
    CHECK_STACK(0x3E0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegCreateInternal(mpeg, data, size, ringbuffer, frameWidth, mode, ddrTop);
}

/* Subroutine sceMpegDelete - Address 0x00005830 */
s32 sceMpegDelete(SceMpeg *mpeg)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegDeleteInternal(mpeg);
}

/* Subroutine sceMpegRegistStream - Address 0x00005878 */
SceMpegStream *sceMpegRegistStream(SceMpeg *mpeg, s32 type, s32 channel)
{
    CHECK_STACK(0x3F0, NULL);
    return mpegRegistStreamInternal(mpeg, type, channel);
}

/* Subroutine sceMpegUnRegistStream - Address 0x000058DC */
s32 sceMpegUnRegistStream(SceMpeg *mpeg, SceMpegStream *stream)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegUnRegistStreamInternal(mpeg, stream);
}

/* Subroutine sceMpegMallocAvcEsBuf - Address 0x00005934 */
s32 sceMpegMallocAvcEsBuf(SceMpeg *mpeg)
{
    CHECK_STACK(0x3F0, 0);
    return mpegMallocAvcEsBufInternal(mpeg);
}

/* Subroutine sceMpegFreeAvcEsBuf - Address 0x00005978 */
s32 sceMpegFreeAvcEsBuf(SceMpeg *mpeg, s32 esBuf)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegFreeAvcEsBufInternal(mpeg, esBuf);
}

/* Subroutine sceMpegQueryAtracEsSize - Address 0x000059D0 */
s32 sceMpegQueryAtracEsSize(SceMpeg *mpeg, u32 *esSize, u32 *outSize)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegQueryAtracEsSizeInternal(mpeg, esSize, outSize);
}

/* Subroutine sceMpegQueryPcmEsSize - Address 0x00005A38 */
s32 sceMpegQueryPcmEsSize(SceMpeg *mpeg, u32 *esSize, u32 *outSize)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegQueryPcmEsSizeInternal(mpeg, esSize, outSize);
}

/* Subroutine sceMpegInitAu - Address 0x00005AA0 */
s32 sceMpegInitAu(SceMpeg *mpeg, s32 esBuf, SceMpegAu *au)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegInitAuInternal(mpeg, esBuf, au);
}

/* Subroutine sceMpegChangeGetAvcAuMode - Address 0x00005B08 */
s32 sceMpegChangeGetAvcAuMode(SceMpeg *mpeg, SceMpegStream *stream, s32 mode)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegChangeGetAvcAuModeInternal(mpeg, stream, mode);
}

/* Subroutine sceMpegChangeGetAuMode - Address 0x00005B70 */
s32 sceMpegChangeGetAuMode(SceMpeg *mpeg, SceMpegStream *stream, s32 mode)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegChangeGetAuModeInternal(mpeg, stream, mode);
}

/* Subroutine sceMpegNextAvcRpAu - Address 0x00005BD8 */
s32 sceMpegNextAvcRpAu(SceMpeg *mpeg, SceMpegStream *stream)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegNextAvcRpAuInternal(mpeg, stream);
}

/* Subroutine sceMpegGetAvcAu - Address 0x00005C30 */
s32 sceMpegGetAvcAu(SceMpeg *mpeg, SceMpegStream *stream, SceMpegAu *au, u32 *attr)
{
    CHECK_STACK(0x3E0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegGetAvcAuInternal(mpeg, stream, au, attr);
}

/* Subroutine sceMpegGetPcmAu - Address 0x00005CA8 */
s32 sceMpegGetPcmAu(SceMpeg *mpeg, SceMpegStream *stream, SceMpegAu *au, u32 *attr)
{
    CHECK_STACK(0x3E0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegGetPcmAuInternal(mpeg, stream, au, attr);
}

/* Subroutine sceMpegGetAtracAu - Address 0x00005D20 */
s32 sceMpegGetAtracAu(SceMpeg *mpeg, SceMpegStream *stream, SceMpegAu *au, void **es)
{
    CHECK_STACK(0x3E0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegGetAtracAuInternal(mpeg, stream, au, es);
}

/* Subroutine sceMpegFlushStream - Address 0x00005D98 */
s32 sceMpegFlushStream(SceMpeg *mpeg, SceMpegStream *stream)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegFlushStreamInternal(mpeg, stream);
}

/* Subroutine sceMpegFlushAllStream - Address 0x00005DF0 */
s32 sceMpegFlushAllStream(SceMpeg *mpeg)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegFlushAllStreamInternal(mpeg);
}

/* Subroutine sceMpegAvcDecode - Address 0x00005E38 */
s32 sceMpegAvcDecode(SceMpeg *mpeg, SceMpegAu *au, s32 frameWidth, void **buffers, s32 *numPictures)
{
    CHECK_STACK(0x3E0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegAvcDecodeInternal(mpeg, au, frameWidth, buffers, numPictures);
}

/* Subroutine sceMpegAvcDecodeDetail - Address 0x00005EC0 */
s32 sceMpegAvcDecodeDetail(SceMpeg *mpeg, SceMpegAvcDetail *detail)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegAvcDecodeDetailInternal(mpeg, detail);
}

/* Subroutine sceMpegAvcDecodeDetailIndex - Address 0x00005F18 */
s32 sceMpegAvcDecodeDetailIndex(SceMpeg *mpeg, s32 index, SceMpegAvcDetail *detail)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegAvcDecodeDetailIndexInternal(mpeg, index, detail);
}

/* Subroutine sceMpegAvcDecodeMode - Address 0x00005F80 */
s32 sceMpegAvcDecodeMode(SceMpeg *mpeg, SceMpegAvcMode *mode)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegAvcDecodeModeInternal(mpeg, mode);
}

/* Subroutine sceMpegAvcDecodeStop - Address 0x00005FD8 */
s32 sceMpegAvcDecodeStop(SceMpeg *mpeg, s32 frameWidth, void **buffers, s32 *numPictures)
{
    CHECK_STACK(0x3E0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegAvcDecodeStopInternal(mpeg, frameWidth, buffers, numPictures);
}

/* Subroutine sceMpegAvcDecodeFlush - Address 0x00006050 */
s32 sceMpegAvcDecodeFlush(SceMpeg *mpeg)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegAvcDecodeFlushInternal(mpeg);
}

/* Subroutine sceMpegAvcQueryYCbCrSize - Address 0x00006098 */
s32 sceMpegAvcQueryYCbCrSize(SceMpeg *mpeg, s32 mode, s32 width, s32 height, s32 *size)
{
    CHECK_STACK(0x3E0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegAvcQueryYCbCrSizeInternal(mpeg, mode, width, height, size);
}

/* Subroutine sceMpegAvcInitYCbCr - Address 0x00006120 */
s32 sceMpegAvcInitYCbCr(SceMpeg *mpeg, s32 mode, s32 width, s32 height, void *ycbcr)
{
    CHECK_STACK(0x3E0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegAvcInitYCbCrInternal(mpeg, mode, width, height, ycbcr);
}

/* Subroutine sceMpegAvcDecodeYCbCr - Address 0x000061A8 */
s32 sceMpegAvcDecodeYCbCr(SceMpeg *mpeg, SceMpegAu *au, SceMpegYCrCbBuffer **buffers, s32 *numPictures)
{
    CHECK_STACK(0x3E0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegAvcDecodeYCbCrInternal(mpeg, au, buffers, numPictures);
}

/* Subroutine sceMpegAvcDecodeStopYCbCr - Address 0x00006220 */
s32 sceMpegAvcDecodeStopYCbCr(SceMpeg *mpeg, SceMpegYCrCbBuffer **buffers, s32 *numPictures)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegAvcDecodeStopYCbCrInternal(mpeg, buffers, numPictures);
}

/* Subroutine sceMpegAvcCsc - Address 0x00006288 */
s32 sceMpegAvcCsc(SceMpeg *mpeg, SceMpegYCrCbBuffer *src, SceMpegCscRange *range, s32 frameWidth, void *dst)
{
    CHECK_STACK(0x3E0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegAvcCscInternal(mpeg, src, range, frameWidth, dst);
}

/* Subroutine sceMpegAvcCopyYCbCr - Address 0x00006310 */
s32 sceMpegAvcCopyYCbCr(SceMpeg *mpeg, SceMpegYCrCbBuffer *dst, SceMpegYCrCbBuffer *src)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegAvcCopyYCbCrInternal(mpeg, dst, src);
}

/* Subroutine sceMpegAvcConvertToYuv420 - Address 0x00006378 */
s32 sceMpegAvcConvertToYuv420(SceMpeg *mpeg, void *dst, SceMpegYCrCbBuffer *src, s32 flags)
{
    CHECK_STACK(0x3E0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegAvcConvertToYuv420Internal(mpeg, dst, src, flags);
}

/* Subroutine sceMpegAtracDecode - Address 0x000063F0 */
s32 sceMpegAtracDecode(SceMpeg *mpeg, SceMpegAu *au, void *pcm, s32 init)
{
    CHECK_STACK(0x3E0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    if (((SceMpegWork *)*mpeg)->mode == SCE_MPEG_MODE_AVC_ONLY)
        return SCE_MPEG_ERROR_INVALID_VALUE;
    return mpegAtracDecodeInternal(mpeg, au, pcm, init);
}

/* Subroutine sceMpegAvcResourceGetAvcEsBuf - Address 0x00006480 */
void *sceMpegAvcResourceGetAvcEsBuf(void)
{
    CHECK_STACK(0x3F0, NULL);
    return mpegAvcResourceGetEsBuf();
}

/* Subroutine sceMpegAvcResourceGetAvcDecTopAddr - Address 0x000064B8 */
void *sceMpegAvcResourceGetAvcDecTopAddr(void)
{
    CHECK_STACK(0x3F0, NULL);
    return mpegAvcResourceGetTopAddr();
}

/* Subroutine sceMpegAvcResourceInit - Address 0x000064F0 */
s32 sceMpegAvcResourceInit(s32 flags)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    if (flags != 1)
        return SCE_MPEG_ERROR_INVALID_VALUE;
    return mpegAvcResourceInit();
}

/* Subroutine sceMpegAvcResourceFinish - Address 0x00006544 */
s32 sceMpegAvcResourceFinish(void)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegAvcResourceTerm();
}

/* Subroutine sceMpegQueryUserdataEsSize - Address 0x00006580 */
s32 sceMpegQueryUserdataEsSize(SceMpeg *mpeg, u32 *esSize, u32 *outSize)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegQueryUserdataEsSizeInternal(mpeg, esSize, outSize);
}

/* Subroutine sceMpegGetUserdataAu - Address 0x000065E8 */
s32 sceMpegGetUserdataAu(SceMpeg *mpeg, SceMpegStream *stream, SceMpegAu *au, void *header)
{
    CHECK_STACK(0x3E0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegGetUserdataAuType3(mpeg, stream, au, header);
}

/* Subroutine sceMpegGetAvcEsAu - Address 0x00006660 */
s32 sceMpegGetAvcEsAu(SceMpeg *mpeg, const void *es, s32 size, SceMpegAu *au)
{
    CHECK_STACK(0x3E0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegGetAvcEsAuInternal(mpeg, es, size, au);
}

/* Subroutine sceMpegGetAvcNalAu - Address 0x000066D8 */
s32 sceMpegGetAvcNalAu(SceMpeg *mpeg, SceMpegAvcNal *nal, SceMpegAu *au)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegGetAvcNalAuInternal(mpeg, nal, au);
}

/* Subroutine sceMpegRingbufferQueryMemSize - Address 0x00006740 */
s32 sceMpegRingbufferQueryMemSize(s32 packets)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegRingbufferQueryMemSizeInternal(packets);
}

/* Subroutine sceMpegRingbufferQueryPackNum - Address 0x00006788 */
s32 sceMpegRingbufferQueryPackNum(u32 memSize)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegRingbufferQueryPackNumInternal(memSize);
}

/* Subroutine sceMpegRingbufferConstruct - Address 0x000067D0 */
s32 sceMpegRingbufferConstruct(SceMpegRingbuffer *ringbuffer, s32 packets, void *data, s32 size,
    SceMpegRingbufferCB callback, void *callbackArg)
{
    CHECK_STACK(0x3E0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegRingbufferConstructInternal(ringbuffer, packets, data, size, callback, callbackArg);
}

/* Subroutine sceMpegRingbufferDestruct - Address 0x00006868 */
s32 sceMpegRingbufferDestruct(SceMpegRingbuffer *ringbuffer)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegRingbufferDestructInternal(ringbuffer);
}

/* Subroutine sceMpegRingbufferPut - Address 0x000068B0 */
s32 sceMpegRingbufferPut(SceMpegRingbuffer *ringbuffer, s32 numPackets, s32 available)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegRingbufferPutInternal(ringbuffer, numPackets, available);
}

/* Subroutine sceMpegRingbufferAvailableSize - Address 0x00006918 */
s32 sceMpegRingbufferAvailableSize(SceMpegRingbuffer *ringbuffer)
{
    CHECK_STACK(0x3F0, SCE_MPEG_ERROR_INSUFFICIENT_STACKSIZE);
    return mpegRingbufferAvailableSizeInternal(ringbuffer);
}

/* Subroutine mpegCreateLwMutex - Address 0x00006960 */
static s32 mpegCreateLwMutex(s32 count, const char *name, SceLwMutex *mutex)
{
    return sceKernelCreateLwMutex(mutex, name, 0x300, count, NULL);
}

/* Subroutine mpegDeleteLwMutex - Address 0x00006988 */
static s32 mpegDeleteLwMutex(SceLwMutex *mutex)
{
    return sceKernelDeleteLwMutex(mutex);
}

/* Subroutine mpegLockLwMutex - Address 0x000069A4 */
static s32 mpegLockLwMutex(SceLwMutex *mutex)
{
    return sceKernelLockLwMutex(mutex, 1, NULL);
}

/* Subroutine mpegUnlockLwMutex - Address 0x000069C4 */
static s32 mpegUnlockLwMutex(SceLwMutex *mutex)
{
    return sceKernelUnlockLwMutex(mutex, 1);
}

/* Subroutine mpegCheckThreadStack - Address 0x000069E0 */
static s32 mpegCheckThreadStack(void)
{
    return _sceKernelCheckThreadStack();
}

/* Subroutine mpegAvcResourceInit - Address 0x000069FC */
static s32 mpegAvcResourceInit(void)
{
    SceMpegAvcResource *resource = mpegGetAvcResource();
    SceKernelFplOptParam opt;
    void *block;
    s32 ret;
    s32 pl;

    opt.size = sizeof(opt);
    opt.alignment = 0x20000;
    mpegLockLwMutex(&g_libMutex);
    ret = SCE_MPEG_ERROR_ALREADY_USED;
    if ((mpegGetInitFlags() & SCE_MPEG_FLAG_AVC_RESOURCE) == 0) {
        pl = sceKernelCreateFpl("SceMpegAvcResource", 2, 0, 0x20000, 1, &opt);
        ret = pl;
        if (pl >= 0) {
            ret = sceKernelAllocateFpl(pl, &block, NULL);
            if (ret < 0) {
                sceKernelDeleteFpl(pl);
            } else {
                resource->pl = pl;
                resource->block = block;
                mpegSetInitFlags(mpegGetInitFlags() | SCE_MPEG_FLAG_AVC_RESOURCE);
            }
        }
    }
    mpegUnlockLwMutex(&g_libMutex);
    return ret;
}

/* Subroutine mpegAvcResourceGetEsBuf - Address 0x00006AF4 */
static void *mpegAvcResourceGetEsBuf(void)
{
    SceMpegAvcResource *resource = mpegGetAvcResource();
    void *addr;

    mpegLockLwMutex(&g_libMutex);
    addr = NULL;
    if (mpegGetInitFlags() & SCE_MPEG_FLAG_AVC_RESOURCE)
        addr = resource->block;
    mpegUnlockLwMutex(&g_libMutex);
    return addr;
}

/* Subroutine mpegAvcResourceGetTopAddr - Address 0x00006B58 */
static void *mpegAvcResourceGetTopAddr(void)
{
    SceMpegAvcResource *resource = mpegGetAvcResource();
    void *addr;

    mpegLockLwMutex(&g_libMutex);
    addr = NULL;
    if (mpegGetInitFlags() & SCE_MPEG_FLAG_AVC_RESOURCE)
        addr = (void *)((u32)resource->block & 0xFFC00000);
    mpegUnlockLwMutex(&g_libMutex);
    return addr;
}

/* Subroutine mpegAvcResourceTerm - Address 0x00006BC0 */
static s32 mpegAvcResourceTerm(void)
{
    SceMpegAvcResource *resource = mpegGetAvcResource();
    s32 ret;

    mpegLockLwMutex(&g_libMutex);
    ret = SCE_MPEG_ERROR_NOT_INITIALIZE;
    if (mpegGetInitFlags() & SCE_MPEG_FLAG_AVC_RESOURCE) {
        sceKernelFreeFpl(resource->pl, resource->block);
        ret = sceKernelDeleteFpl(resource->pl);
        resource->block = NULL;
        resource->pl = 0;
        mpegSetInitFlags(mpegGetInitFlags() & ~SCE_MPEG_FLAG_AVC_RESOURCE);
    }
    /* The mutex is locked again instead of unlocked. */
    mpegLockLwMutex(&g_libMutex);
    return ret;
}

/* Subroutine mpegVideocodecCreate - Address 0x00006C54 */
static s32 mpegVideocodecCreate(void)
{
    u32 edramSize[4];
    s32 ret;

    g_videoCodec = &g_videoCodecBuf;
    sceKernelMemset(&g_videoCodecBuf, 0, sizeof(g_videoCodecBuf));
    g_videoInfo = g_videoInfoBuf;
    sceKernelMemset(g_videoInfoBuf, 0, sizeof(g_videoInfoBuf));
    g_videoCodec->unk16 = g_videoInfo;
    ret = mpegVideocodecOpenGlobal(edramSize);
    if (ret == 0) {
        ret = sceVideocodecGetEDRAM(g_videoCodec);
        if (ret != 0)
            g_videoCodec->edramAddr = NULL;
    }
    return ret;
}

/* Subroutine mpegVideocodecOpenGlobal - Address 0x00006CFC */
static s32 mpegVideocodecOpenGlobal(u32 *edramSize)
{
    s32 ret = sceVideocodecOpen(g_videoCodec, 0);

    *edramSize = g_videoCodec->edramSize;
    return ret;
}

/* Subroutine mpegVideocodecSetup - Address 0x00006D40 */
static s32 mpegVideocodecSetup(SceVideocodecCodec *codec, SceMpegAvcInfo *info, SceMpegAvcPicture *pictures,
    void *sei, s32 codecFlags, void **edramAddr, void *ddrTop, s32 width, s32 height, s32 numFrames, s32 extraParam)
{
    s32 ret;

    mpegLockLwMutex(&g_avcMutex);
    sceKernelMemset(info, 0, sizeof(SceMpegAvcInfo));
    sceKernelMemset(pictures, 0, 4 * sizeof(SceMpegAvcPicture));
    sceKernelMemset(sei, 0, 100);
    codec->unk44 = pictures;
    codec->unk16 = info;
    codec->unk48 = sei;
    codec->unk60 = 4;
    codec->unk56 = (void *)codecFlags;
    ret = sceVideocodecOpen(codec, 0);
    if (ret == 0) {
        codec->unk28 = ddrTop;
        codec->edramAddr = *edramAddr;
        ret = sceVideocodecInit(codec, 0);
        if (ret == 0) {
            ret = sceVideocodecGetVersion(codec, 0);
            if (ret == 0) {
                codec->unk64 = width;
                codec->unk68 = height;
                codec->unk72 = numFrames;
                codec->unk76 = extraParam;
                ret = sceVideocodecSetMemory(codec, 0);
                if (ret == 0) {
                    mpegUnlockLwMutex(&g_avcMutex);
                    return 0;
                }
            }
        }
    }
    mpegUnlockLwMutex(&g_avcMutex);
    return ret;
}

/* Subroutine mpegVideocodecReleaseEdram - Address 0x00006EB8 */
static s32 mpegVideocodecReleaseEdram(void)
{
    return sceVideocodecReleaseEDRAM(g_videoCodec);
}

/* Subroutine mpegVideocodecGetEdramAddr - Address 0x00006EDC */
static void *mpegVideocodecGetEdramAddr(void)
{
    return g_videoCodec->edramAddr;
}

/* Subroutine mpegVideocodecDecode - Address 0x00006EEC */
static s32 mpegVideocodecDecode(SceVideocodecCodec *codec)
{
    s32 ret;

    mpegLockLwMutex(&g_avcMutex);
    ret = sceVideocodecDecode(codec, 0);
    mpegUnlockLwMutex(&g_avcMutex);
    return ret;
}

/* Subroutine mpegVideocodecStop - Address 0x00006F40 */
static s32 mpegVideocodecStop(SceVideocodecCodec *codec)
{
    s32 ret;

    mpegLockLwMutex(&g_avcMutex);
    ret = sceVideocodecStop(codec, 0);
    mpegUnlockLwMutex(&g_avcMutex);
    return ret;
}

/* Subroutine mpegVideocodecDelete - Address 0x00006F94 */
static s32 mpegVideocodecDelete(SceVideocodecCodec *codec)
{
    s32 ret;

    mpegLockLwMutex(&g_avcMutex);
    ret = sceVideocodecDelete(codec, 0);
    if (ret != 0) {
        mpegUnlockLwMutex(&g_avcMutex);
        return ret;
    }
    mpegUnlockLwMutex(&g_avcMutex);
    return 0;
}

/* Subroutine mpegVideocodecSetOption - Address 0x00007000 */
static s32 mpegVideocodecSetOption(SceVideocodecCodec *codec, s32 option)
{
    s32 ret;

    mpegLockLwMutex(&g_avcMutex);
    codec->unk88 = option;
    ret = sceVideocodecSetMultiSeiMode(codec, 0);
    mpegUnlockLwMutex(&g_avcMutex);
    return ret;
}

/* Subroutine mpegAudiocodecCreate - Address 0x00007064 */
static s32 mpegAudiocodecCreate(s32 mode)
{
    u32 neededMem[4];
    s32 ret;

    g_audioCodec = &g_audioCodecBuf;
    sceKernelMemset(&g_audioCodecBuf, 0, sizeof(g_audioCodecBuf));
    ret = mpegAudiocodecCheckNeedMem(neededMem, mode, &g_audioIsMode3);
    if (ret == 0) {
        ret = sceAudiocodecGetEDRAM(g_audioCodec, 0x1000);
        if (ret != 0)
            g_audioCodec->edramAddr = NULL;
    }
    return ret;
}

/* Subroutine mpegAudiocodecCheckNeedMem - Address 0x000070F0 */
static s32 mpegAudiocodecCheckNeedMem(u32 *neededMem, s32 mode, u32 *isMode3)
{
    SceAudiocodecCodec *codec = g_audioCodec;
    u32 index = mode == 3;
    s32 ret;

    if (isMode3 != NULL)
        *isMode3 = index;
    codec->unk48 = 1;
    sceKernelMemcpy(&g_audioCodec->unk40, g_audioParam40[index], 2);
    sceKernelMemcpy(&g_audioCodec->unk44, g_audioParam44[index], 4);
    codec = g_audioCodec;
    codec->unk20 = 1;
    ret = sceAudiocodecCheckNeedMem(codec, 0x1000);
    *neededMem = g_audioCodec->neededMem;
    return ret;
}

/* Subroutine mpegAudiocodecSetup - Address 0x000071AC */
static s32 mpegAudiocodecSetup(SceAudiocodecCodec *codec, void *edramAddr, u32 memSize, const u8 *param40,
    const u8 *param44)
{
    s32 ret;

    mpegLockLwMutex(&g_atracMutex);
    codec->edramAddr = edramAddr;
    codec->unk48 = 1;
    sceKernelMemcpy(&codec->unk40, param40, 2);
    sceKernelMemcpy(&codec->unk44, param44, 4);
    codec->unk20 = 1;
    ret = sceAudiocodecCheckNeedMem(codec, 0x1000);
    if (ret == 0) {
        if (memSize < (u32)codec->neededMem) {
            mpegUnlockLwMutex(&g_atracMutex);
            return SCE_MPEG_ERROR_AUDIO_INVALID_VALUE;
        }
        ret = sceAudiocodecInit(codec, 0x1000);
        if (ret == 0) {
            mpegUnlockLwMutex(&g_atracMutex);
            return 0;
        }
    }
    mpegUnlockLwMutex(&g_atracMutex);
    return ret;
}

/* Subroutine mpegAudiocodecReleaseEdram - Address 0x000072BC */
static void mpegAudiocodecReleaseEdram(void)
{
    if (g_audioCodec->edramAddr != NULL)
        sceAudiocodecReleaseEDRAM(g_audioCodec);
}

/* Subroutine mpegAudiocodecQueryMem - Address 0x000072F4 */
static s32 mpegAudiocodecQueryMem(u32 *neededMem, s32 mode)
{
    s32 ret;

    mpegLockLwMutex(&g_atracMutex);
    ret = mpegAudiocodecCheckNeedMem(neededMem, mode, NULL);
    mpegUnlockLwMutex(&g_atracMutex);
    return ret;
}

/* Subroutine mpegAudiocodecGetEdramAddr - Address 0x00007358 */
static void *mpegAudiocodecGetEdramAddr(u32 *isMode3)
{
    SceAudiocodecCodec *codec = g_audioCodec;

    if (isMode3 != NULL)
        *isMode3 = g_audioIsMode3;
    return codec->edramAddr;
}

/* Subroutine mpegAudiocodecDecode - Address 0x00007378 */
static s32 mpegAudiocodecDecode(SceAudiocodecCodec *codec)
{
    s32 ret;

    mpegLockLwMutex(&g_atracMutex);
    ret = sceAudiocodecDecode(codec, 0x1000);
    if (ret != 0) {
        mpegUnlockLwMutex(&g_atracMutex);
        return ret;
    }
    mpegUnlockLwMutex(&g_atracMutex);
    return 0;
}

/* Subroutine mpegStrncmp - Address 0x000073E4 */
static s32 mpegStrncmp(const u8 *s1, const u8 *s2, s32 n)
{
    while (n > 0) {
        u8 c1 = *s1++;
        u8 c2 = *s2++;

        n--;
        if (c1 != c2)
            return c1 < c2 ? -1 : 1;
    }
    return 0;
}

/* Subroutine mpegStrcmp - Address 0x0000742C */
static s32 mpegStrcmp(const char *s1, const char *s2)
{
    s32 c1;
    s32 c2;

    if (s1 == NULL || s2 == NULL) {
        if (s1 == s2)
            return 0;
        return s1 != NULL ? 1 : -1;
    }
    c1 = (s8)*s1;
    c2 = (s8)*s2++;
    if (c1 != c2)
        return c1 - (s8)s2[-1];
    for (;;) {
        s1++;
        if (c1 == 0)
            return 0;
        c1 = (s8)*s1;
        c2 = (s8)*s2++;
        if (c1 != c2)
            return c1 - (s8)s2[-1];
    }
}

/* Subroutine mpegAbs - Address 0x000074AC */
static s32 mpegAbs(s32 value)
{
    return pspMax(value, -value);
}

/* Subroutine mpegMakeStreamId - Address 0x000074BC */
static u32 mpegMakeStreamId(s32 type, s32 ch)
{
    s32 shift = 0;

    if (type >= 19)
        return SCE_MPEG_ERROR_INVALID_VALUE;

    switch (g_streamIds[type].mask) {
    case 0xFFFF0000:
        shift = 16;
        break;
    case 0xFF000000:
        shift = 24;
        break;
    case 0xFFFFFF00:
        shift = 8;
        break;
    case 0xFFFFFFFF:
        break;
    default:
        return 0;
    }
    return g_streamIds[type].id | (ch << shift);
}

/* Subroutine mpegParseStreamId - Address 0x00007550 */
static s32 mpegParseStreamId(s32 *type, u32 *ch, u32 id)
{
    s32 found = 0;
    u32 base = 0;
    u32 chMask = 0;
    s32 i;

    for (i = 0; i < 19 && !found; i++) {
        switch (g_streamIds[i].mask) {
        case 0xFFFF0000:
            switch (g_streamIds[i].id) {
            case 0xBD000000:
            case 0xBD100000:
            case 0xBD200000:
            case 0xBD300000:
            case 0xBD400000:
                base = id & 0xFFF00000;
                chMask = 0xF;
                break;
            case 0xBD800000:
                base = id & 0xFFE00000;
                chMask = 0x1F;
                break;
            case 0xBD880000:
            case 0xBD900000:
            case 0xBDA00000:
                base = id & 0xFFF80000;
                chMask = 7;
                break;
            default:
                base = id & 0xFFFF0000;
                chMask = 0;
                break;
            }
            if (base == g_streamIds[i].id) {
                found = 1;
                *type = i;
                *ch = (id >> 16) & chMask;
            }
            break;
        case 0xFF000000:
            switch (g_streamIds[i].id) {
            case 0xE0000000:
                base = id & 0xF0000000;
                chMask = 0xF;
                break;
            case 0xC0000000:
                base = id & 0xE0000000;
                chMask = 0x1F;
                break;
            default:
                base = id & 0xFF000000;
                chMask = 0;
                break;
            }
            if (base == g_streamIds[i].id) {
                found = 1;
                *type = i;
                *ch = (id >> 24) & chMask;
            }
            break;
        case 0xFFFFFF00:
            if (g_streamIds[i].id == 0xBF01E000) {
                base = id & 0xFFFFE000;
                chMask = 0x1F;
            }
            if (base == g_streamIds[i].id) {
                found = 1;
                *type = i;
                *ch = (id >> 8) & chMask;
            }
            break;
        case 0xFFFFFFFF:
            base = id & 0xFFFFFF00;
            if (base == g_streamIds[i].id) {
                found = 1;
                *type = i;
                *ch = id & 0xFFFF;
            }
            break;
        }
    }
    return found;
}

/* Subroutine mpegGetStreamIdMask - Address 0x0000779C */
static u32 mpegGetStreamIdMask(s32 type)
{
    if (type >= 19)
        return SCE_MPEG_ERROR_INVALID_VALUE;
    return g_streamIds[type].mask;
}

/* Subroutine mpegReadBe16 - Address 0x000077C8 */
static u16 mpegReadBe16(const u8 *data)
{
    return data[1] + (data[0] << 8);
}

/* Subroutine mpegReadBe24 - Address 0x000077E0 */
static s32 mpegReadBe24(const u8 *data)
{
    return (data[0] << 16) + (data[1] << 8) + data[2];
}

/* Subroutine mpegReadBe32 - Address 0x00007800 */
static s32 mpegReadBe32(const u8 *data)
{
    return (data[0] << 24) + (data[1] << 16) + (data[2] << 8) + data[3];
}

/* Subroutine mpegReadBe - Address 0x0000782C */
static u32 mpegReadBe(const u8 *data, s32 size)
{
    switch (size) {
    case 1:
        return data[0];
    case 2:
        return (u16)(data[1] + (data[0] << 8));
    case 3:
        return (data[0] << 16) + (data[1] << 8) + data[2];
    case 4:
        return (data[0] << 24) + (data[1] << 16) + (data[2] << 8) + data[3];
    }
    return 0;
}
