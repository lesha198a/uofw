/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceAudiocodec_Driver (audiocodec_260.prx): thin kernel front end to the Media Engine audio decoders of
 * me_wrapper (sceMeAudio_driver). Every call checks the codec context and its buffers against the caller's
 * privilege, writes back / invalidates the data cache over the buffers the ME reads or writes, then forwards
 * the request to the ME and maps its result to an error code.
 */

#include <common_imp.h>

#include <avcodec_audiocodec.h>
#include <sysmem_common.h>
#include <sysmem_utils_kernel.h>

SCE_MODULE_INFO("sceAudiocodec_Driver", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_START
    | SCE_MODULE_ATTR_EXCLUSIVE_LOAD, 1, 3);
SCE_SDK_VERSION(SDK_VERSION);

/* Codec types, the second argument of every export (0x1004 and 0x1005 are not identified yet). */
#define AUDIOCODEC_AT3PLUS      0x1000
#define AUDIOCODEC_AT3          0x1001
#define AUDIOCODEC_MP3          0x1002
#define AUDIOCODEC_AAC          0x1003
#define AUDIOCODEC_1004         0x1004
#define AUDIOCODEC_1005         0x1005
#define AUDIOCODEC_IS_VALID(codec) ((u32)((codec) - AUDIOCODEC_AT3PLUS) < 6)

/* Errors of the codec facility (names chosen by uOFW; see SCE_MPEG_ERROR_AUDIO_* in video/lib_mpeg.h). */
#define AUDIOCODEC_ERROR_UNKNOWN        0x807F0001
#define AUDIOCODEC_ERROR_INVALID_ADDR   0x807F0002 /* codec context not in RAM */
#define AUDIOCODEC_ERROR_EDRAM_ALLOC    0x807F0003 /* sceMeMalloc() failed or gave memory outside EDRAM */
#define AUDIOCODEC_ERROR_EDRAM_FREE     0x807F0004 /* no EDRAM allocated by sceAudiocodecGetEDRAM() */
#define AUDIOCODEC_ERROR_FATAL          0x807F00FC
#define AUDIOCODEC_ERROR_ERROR          0x807F00FD
#define AUDIOCODEC_ERROR_INVALID_VALUE  0x807F00FF

/* Written to info->unk0 before the context is passed to the ME. */
#define AUDIOCODEC_MAGIC        0x05100601

/* Size the original checks for the codec context (sceAudiocodecGetEDRAM/ReleaseEDRAM: 108, which covers allocMem). */
#define AUDIOCODEC_INFO_SIZE        104
#define AUDIOCODEC_INFO_SIZE_EDRAM  108

/* sceMeAudio_driver / sceMeMemory_driver (me_wrapper) */
s32 sceMeAudio_driver_6AD33F60(u32 codec, SceAudiocodecCodec *info);
s32 sceMeAudio_driver_81956A0B(u32 codec, SceAudiocodecCodec *info);
s32 sceMeAudio_driver_9A9E21EE(u32 codec, SceAudiocodecCodec *info);
s32 sceMeAudio_driver_B57F033A(u32 codec, SceAudiocodecCodec *info);
s32 sceMeAudio_driver_C300D466(u32 codec, u32 arg1, SceAudiocodecCodec *info);
void *sceMeMalloc(s32 size);
void sceMeFree(void *ptr);

static s32 audiocodecGetInputSize(SceAudiocodecCodec *info, s32 codec);
static s32 audiocodecGetOutputSize(SceAudiocodecCodec *info, s32 codec);
static s32 audiocodecGetMpegFrameSize(u32 version, s32 layer, s32 bitrateIndex, s32 freqIndex, s32 *size);

/* Results -4..-1 of the ME functions, followed by the error used for any other non-zero result. */
static const s32 g_meErrors[] = {
    AUDIOCODEC_ERROR_FATAL, AUDIOCODEC_ERROR_ERROR, 0x80000002, AUDIOCODEC_ERROR_INVALID_VALUE,
    AUDIOCODEC_ERROR_UNKNOWN
};

/* Bitrates in units of 8 kbps by bitrate index, for MPEG-2/2.5 (row 0) and MPEG-1 (row 1) layer III. */
static const u8 g_mpegBitrates[2][15] = {
    { 0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 14, 16, 18, 20 },
    { 0, 4, 5, 6, 7, 8, 10, 12, 14, 16, 20, 24, 28, 32, 40 }
};

/* Sampling frequencies by MPEG version (0: MPEG-2, 1: MPEG-1, 2: MPEG-2.5) and frequency index. */
static const u16 g_mpegFreqs[3][4] = {
    { 22050, 24000, 16000, 0 },
    { 44100, 48000, 32000, 0 },
    { 11025, 12000, 8000, 0 }
};

static inline s32 audiocodecMeError(s32 ret)
{
    if (ret == 0)
        return 0;
    if ((u32)ret < (u32)-4)
        ret = 0;
    return g_meErrors[ret + 4];
}

/* Subroutine sceAudiocodecCheckNeedMem - Address 0x00000000 */
s32 sceAudiocodecCheckNeedMem(SceAudiocodecCodec *info, s32 codec)
{
    s32 oldK1;
    s32 ret;

    if (!ADDR_IS_RAM((u32)info))
        return AUDIOCODEC_ERROR_INVALID_ADDR;
    if (!AUDIOCODEC_IS_VALID(codec))
        return SCE_ERROR_NOT_SUPPORTED;

    oldK1 = pspShiftK1();
    ret = SCE_ERROR_PRIV_REQUIRED;
    if (pspK1StaBufOk(info, AUDIOCODEC_INFO_SIZE)) {
        info->unk0 = AUDIOCODEC_MAGIC;
        ret = audiocodecMeError(sceMeAudio_driver_81956A0B(codec, info));
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceAudiocodecInit - Address 0x000000CC */
s32 sceAudiocodecInit(SceAudiocodecCodec *info, s32 codec)
{
    s32 oldK1;
    s32 ret;

    if (!ADDR_IS_RAM((u32)info))
        return AUDIOCODEC_ERROR_INVALID_ADDR;
    if (!AUDIOCODEC_IS_VALID(codec))
        return SCE_ERROR_NOT_SUPPORTED;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(info, AUDIOCODEC_INFO_SIZE) || !pspK1DynBufOk(info->edramAddr, info->neededMem)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    /* MP3: the stream parameters are not known yet, see audiocodecGetInputSize() */
    if (codec == AUDIOCODEC_MP3)
        info->unk56 = 9999;
    if (ADDR_IS_RAM((u32)info->edramAddr))
        sceKernelDcacheWritebackInvalidateRange(info->edramAddr, info->neededMem);
    info->unk0 = AUDIOCODEC_MAGIC;
    ret = audiocodecMeError(sceMeAudio_driver_6AD33F60(codec, info));
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceAudiocodecInitMonoOut - Address 0x000001FC */
s32 sceAudiocodecInitMonoOut(SceAudiocodecCodec *info, s32 codec)
{
    s32 oldK1;
    s32 ret;

    if (!ADDR_IS_RAM((u32)info))
        return AUDIOCODEC_ERROR_INVALID_ADDR;
    if (!AUDIOCODEC_IS_VALID(codec))
        return SCE_ERROR_NOT_SUPPORTED;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(info, AUDIOCODEC_INFO_SIZE) || !pspK1DynBufOk(info->edramAddr, info->neededMem)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (codec == AUDIOCODEC_MP3)
        info->unk56 = 9999;
    if (ADDR_IS_RAM((u32)info->edramAddr))
        sceKernelDcacheWritebackInvalidateRange(info->edramAddr, info->neededMem);
    info->unk0 = AUDIOCODEC_MAGIC;
    ret = audiocodecMeError(sceMeAudio_driver_B57F033A(codec, info));
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceAudiocodecDecode - Address 0x0000032C */
s32 sceAudiocodecDecode(SceAudiocodecCodec *info, s32 codec)
{
    s32 oldK1;
    s32 size;
    s32 ret;

    if (!ADDR_IS_RAM((u32)info))
        return AUDIOCODEC_ERROR_INVALID_ADDR;
    if (!AUDIOCODEC_IS_VALID(codec))
        return SCE_ERROR_NOT_SUPPORTED;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(info, AUDIOCODEC_INFO_SIZE) || !pspK1DynBufOk(info->edramAddr, info->neededMem)
        || !pspK1StaBufOk(info->inBuf, 0x10000) || !pspK1StaBufOk(info->outBuf, 0x10000)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (codec == AUDIOCODEC_MP3 || codec == AUDIOCODEC_1004) {
        /* the frame size computed by the last sceAudiocodecGetInfo() */
        size = info->unk40.v32;
    } else {
        size = audiocodecGetInputSize(info, codec);
        if (size < 0) {
            pspSetK1(oldK1);
            return size;
        }
    }
    sceKernelDcacheWritebackRange(info->inBuf, size);

    size = audiocodecGetOutputSize(info, codec);
    if (size < 0) {
        pspSetK1(oldK1);
        return size;
    }
    sceKernelDcacheWritebackInvalidateRange(info->outBuf, size);

    ret = audiocodecMeError(sceMeAudio_driver_9A9E21EE(codec, info));
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceAudiocodecGetInfo - Address 0x000004A0 */
s32 sceAudiocodecGetInfo(SceAudiocodecCodec *info, s32 codec)
{
    s32 oldK1;
    u32 arg;
    s32 ret;

    if (!ADDR_IS_RAM((u32)info))
        return AUDIOCODEC_ERROR_INVALID_ADDR;
    if (!AUDIOCODEC_IS_VALID(codec))
        return SCE_ERROR_NOT_SUPPORTED;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(info, AUDIOCODEC_INFO_SIZE) || !pspK1DynBufOk(info->edramAddr, info->neededMem)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if ((codec == AUDIOCODEC_MP3 || codec == AUDIOCODEC_1004) && !pspK1DynBufOk(info->inBuf, info->unk40.v32)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    switch (codec) {
    case AUDIOCODEC_AT3PLUS:
        arg = 4;
        break;
    case AUDIOCODEC_MP3:
    case AUDIOCODEC_1004:
        arg = 2;
        break;
    default:
        /* nothing to query for the other codecs */
        pspSetK1(oldK1);
        return 0;
    }
    info->unk0 = AUDIOCODEC_MAGIC;
    ret = audiocodecMeError(sceMeAudio_driver_C300D466(codec, arg, info));
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceAudiocodecAlcExtendParameter - Address 0x00000608 */
s32 sceAudiocodecAlcExtendParameter(SceAudiocodecCodec *info, s32 codec, s32 *sizeOut)
{
    s32 oldK1;
    s32 size;

    if (!ADDR_IS_RAM((u32)info))
        return AUDIOCODEC_ERROR_INVALID_ADDR;
    if (!AUDIOCODEC_IS_VALID(codec))
        return SCE_ERROR_NOT_SUPPORTED;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(info, AUDIOCODEC_INFO_SIZE) || !pspK1StaBufOk(sizeOut, sizeof(*sizeOut))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    size = audiocodecGetOutputSize(info, codec);
    if (size < 0) {
        pspSetK1(oldK1);
        return size;
    }
    *sizeOut = size;
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceAudiocodecGetEDRAM - Address 0x000006C4 */
s32 sceAudiocodecGetEDRAM(SceAudiocodecCodec *info, s32 codec)
{
    s32 oldK1;
    s32 ret;
    void *mem;

    if (!ADDR_IS_RAM((u32)info))
        return AUDIOCODEC_ERROR_INVALID_ADDR;
    if (!AUDIOCODEC_IS_VALID(codec))
        return SCE_ERROR_NOT_SUPPORTED;

    oldK1 = pspShiftK1();
    ret = 0;
    if (!pspK1StaBufOk(info, AUDIOCODEC_INFO_SIZE_EDRAM)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    /* room to align the buffer on 64 bytes */
    mem = sceMeMalloc((info->neededMem + 63) | 63);
    info->allocMem = mem;
    if (mem != NULL && ((u32)mem & 0x1FFFFFFF) < 0x400000) {
        info->edramAddr = (void *)(((u32)mem + 63) & ~63);
    } else {
        /* sceMeFree() is called even when sceMeMalloc() returned NULL */
        ret = AUDIOCODEC_ERROR_EDRAM_ALLOC;
        sceMeFree(info->allocMem);
        info->allocMem = NULL;
        info->edramAddr = NULL;
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceAudiocodecReleaseEDRAM - Address 0x000007C0 */
s32 sceAudiocodecReleaseEDRAM(SceAudiocodecCodec *info)
{
    s32 oldK1;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(info, AUDIOCODEC_INFO_SIZE_EDRAM) || !pspK1DynBufOk(info->edramAddr, info->neededMem)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (info->allocMem == NULL || ((u32)info->allocMem & 0x1FFFFFFF) >= 0x400000) {
        pspSetK1(oldK1);
        return AUDIOCODEC_ERROR_EDRAM_FREE;
    }
    sceMeFree(info->allocMem);
    info->allocMem = NULL;
    info->edramAddr = NULL;
    pspSetK1(oldK1);
    return 0;
}

/*
 * Subroutine sub_00000878 - Address 0x00000878
 * Size of the input the ME reads for one frame, used to write back the data cache over info->inBuf.
 */
static s32 audiocodecGetInputSize(SceAudiocodecCodec *info, s32 codec)
{
    s32 ret;

    switch (codec) {
    case AUDIOCODEC_AT3PLUS:
        if (info->unk48 != 0)
            return 0x100A;
        return info->unk64 + 2;
    case AUDIOCODEC_AT3:
        return info->unk48 * 2 + 1;
    case AUDIOCODEC_MP3:
        if (info->unk56 == 9999) {
            /* set by sceAudiocodecInit(): fetch the stream parameters first */
            ret = sceAudiocodecGetInfo(info, AUDIOCODEC_MP3);
            if (ret < 0)
                return ret;
        }
        return audiocodecGetMpegFrameSize(info->unk56, info->unk60, info->unk68, info->unk72, &info->unk40.v32);
    case AUDIOCODEC_AAC:
        if (info->unk44.v8.u44 == 0)
            return 0x600;
        return 0x609;
    case AUDIOCODEC_1004:
        return audiocodecGetMpegFrameSize(info->unk48, info->unk52, info->unk60, info->unk64, &info->unk40.v32);
    case AUDIOCODEC_1005:
        return 0x420D;
    default:
        return SCE_ERROR_NOT_SUPPORTED;
    }
}

/*
 * Subroutine sub_00000968 - Address 0x00000968
 * Size of the output the ME writes for one frame, used to invalidate the data cache over info->outBuf.
 */
static s32 audiocodecGetOutputSize(SceAudiocodecCodec *info, s32 codec)
{
    s32 ret;

    switch (codec) {
    case AUDIOCODEC_AT3PLUS:
        if (info->unk56 == 1 && info->unk72 != 1)
            return 0x2000;
        return info->unk72 << 12;
    case AUDIOCODEC_AT3:
        return 0x1000;
    case AUDIOCODEC_MP3:
        if (info->unk56 == 9999) {
            ret = sceAudiocodecGetInfo(info, AUDIOCODEC_MP3);
            if (ret < 0)
                return ret;
        }
        if (info->unk56 == 1)
            return 0x1200;
        return 0x900;
    case AUDIOCODEC_AAC:
        if (info->unk44.v8.u45 == 0)
            return 0x1000;
        return 0x2000;
    case AUDIOCODEC_1004:
        return 0x1200;
    case AUDIOCODEC_1005:
        return 0x2F00;
    default:
        return 0x1000;
    }
}

/*
 * Subroutine sub_00000A40 - Address 0x00000A40
 * Frame size of an MPEG audio stream, also stored to *size: (bitrate * 144) / frequency + 1, capped at 0x7C9 and
 * only computed for layer 1 or 2, halved for MPEG-2 and MPEG-2.5. The bitrate is in kbps and the frequency in Hz,
 * so this is not the frame size in bytes; kept as the original computes it.
 */
static s32 audiocodecGetMpegFrameSize(u32 version, s32 layer, s32 bitrateIndex, s32 freqIndex, s32 *size)
{
    u32 bitrate;
    u32 freq;
    s32 frameSize;
    s32 halfSize;

    bitrate = 0;
    if (version < 3 && bitrateIndex >= 0 && bitrateIndex < 15)
        bitrate = g_mpegBitrates[version & 1][bitrateIndex] * 8;
    freq = 0;
    frameSize = 0x7C9;
    if (version < 3 && freqIndex >= 0 && freqIndex < 4)
        freq = g_mpegFreqs[version][freqIndex];
    if (bitrate == 0 || freq == 0) {
        halfSize = 0x7C9 >> 1;
    } else {
        if ((u32)(layer - 1) < 2) {
            frameSize = bitrate * 144 / freq + 1;
            if (frameSize > 0x7C9)
                frameSize = 0x7C9;
        }
        halfSize = frameSize >> 1;
    }
    if (version != 1)
        frameSize = halfSize;
    *size = frameSize;
    return frameSize;
}
