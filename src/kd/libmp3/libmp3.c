/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* sceMp3: user library which streams and decodes MP3 data through sceAudiocodec, for up to two handles. */

#include <common_imp.h>
#include <avcodec_audiocodec.h>
#include <interruptman.h>
#include <libmp3.h>
#include <sysmem_kernel.h>
#include <threadman_kernel.h>
#include <usersystemlib_kernel.h>

#include "libmp3_int.h"

SCE_MODULE_INFO("sceMp3_Library", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 6);
SCE_MODULE_START_THREAD_PARAMETER(3, 0x20, 0x400, 0);
SCE_MODULE_STOP_THREAD_PARAMETER(3, 0x20, 0x400, 0);
SCE_MODULE_BOOTSTART("sceMp3StartEntry");
SCE_MODULE_STOP("sceMp3EndEntry");
SCE_SDK_VERSION(SDK_VERSION);

/* 0x2BC4, not referenced, no terminating NUL */
const char g_mp3Version[24] = {
    'L', 'i', 'b', '-', 'P', 'S', 'P', ' ', 'l', 'i', 'b', 'm', 'p', '3', ' ', ' ', ' ', ' ', ' ', ' ', '.', '.', '.', '.'
};

/* 0x2D04: offset of the Xing header behind the frame header, [(mpegVersion & 1) * 2 + channelNum - 1] */
static const s32 g_mp3XingOffset[4] = { 9, 17, 17, 32 };

/* 0x2D14: [codec version][sampling rate index] */
static const s32 g_mp3SamplingRate[3][3] = {
    { 22050, 24000, 16000 },
    { 44100, 48000, 32000 },
    { 11025, 12000, 8000 }
};

/* 0x2D38: [codec version][bit rate index], in kbps */
static const s32 g_mp3BitRate[3][16] = {
    { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0 },
    { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 },
    { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0 }
};

s32 g_mp3StartHalf = 1; // 0x2E40
void *g_mp3EdramAddr; // 0x2E50
s32 g_mp3EdramSize; // 0x2E54
SceMp3Handle g_mp3Handles[SCE_MP3_HANDLE_NUM] __attribute__((aligned(64))); // 0x2E80

static s32 mp3AllocEdram(void);
static void mp3UpdateBuffer(s32 id);
static void mp3MoveStreamData(s32 id);
static s32 mp3InitHandles(s32 num);
static s32 mp3ReserveHandle(SceMp3InitArg *args);
static s32 mp3CheckFormat(s32 id);
static s32 mp3SkipToNextFrame(s32 id);
static void mp3UpdateStream(s32 id);
static s32 mp3InitStreamInfo(s32 id);
static s32 mp3FreeVbriToc(s32 id);
static s32 mp3ParseXingHeader(s32 id);
static s32 mp3ParseVbriHeader(s32 id);
static s64 mp3GetFramePos(s32 id, u32 frame);
static s64 mp3GetFramePosXing(s32 id, u32 frame);
static s64 mp3GetFramePosVbri(s32 id, u32 frame);
static s64 mp3GetFramePosCbr(s32 id, u32 frame);
static s32 mp3LowLevelSetup(s32 id);
static s32 mp3Compare(const char *str1, const char *str2, s32 len);
static const u8 *mp3ReadBytes(void *dst, const u8 *src, u32 len, s32 bigEndian);
static s32 mp3SetupInfo(s32 id);

/* 0x00000000 is libgcc's __divdi3 (see the Makefile): use a plain s64 / s64, don't write it. */

/* Subroutine mp3AllocEdram - Address 0x000005D4 */
static s32 mp3AllocEdram(void)
{
    SceAudiocodecCodec *codec = &g_mp3Handles[0].codec;
    s32 ret;

    ret = sceAudiocodecCheckNeedMem(codec, SCE_MP3_CODEC_TYPE);
    if (ret < 0)
        return ret;

    g_mp3EdramSize = (codec->neededMem + 63) & ~63;
    codec->neededMem = g_mp3EdramSize << 1;
    ret = sceAudiocodecGetEDRAM(codec, SCE_MP3_CODEC_TYPE);
    if (ret < 0)
        return ret;

    g_mp3EdramAddr = codec->edramAddr;
    return 0;
}

/* Subroutine mp3UpdateBuffer - Address 0x00000650 */
static void mp3UpdateBuffer(s32 id)
{
    SceMp3Stream *stream = &g_mp3Handles[id].stream;
    SceAudiocodecCodec *codec = &g_mp3Handles[id].codec;
    u8 *halfEnd = stream->mp3Buf + stream->mp3HalfSize * (stream->mp3Half + 1) + SCE_MP3_BUF_RESERVED;

    if (stream->mp3Buf + stream->mp3HalfSize * 2 - (u8 *)codec->inBuf + SCE_MP3_BUF_RESERVED < SCE_MP3_MAX_FRAME_SIZE)
        mp3MoveStreamData(id);

    if (stream->bufLeft <= stream->mp3HalfSize && stream->writePtr == halfEnd) {
        stream->mp3Half ^= 1;
        stream->writePtr = stream->mp3Buf + stream->mp3HalfSize * stream->mp3Half + SCE_MP3_BUF_RESERVED;
    }
}

/* Subroutine mp3MoveStreamData - Address 0x00000720 */
static void mp3MoveStreamData(s32 id)
{
    SceMp3Stream *stream = &g_mp3Handles[id].stream;
    SceAudiocodecCodec *codec = &g_mp3Handles[id].codec;
    s32 left = stream->mp3Buf + stream->mp3HalfSize * 2 - (u8 *)codec->inBuf;
    u8 *dst = stream->mp3Buf - left;

    sceKernelMemcpy(dst, codec->inBuf, left + SCE_MP3_BUF_RESERVED);
    codec->inBuf = dst;
}

/* Subroutine sceMp3StartEntry - Address 0x00000790 */
s32 sceMp3StartEntry(SceSize args, void *argp)
{
    s32 startHalf = 1;
    s32 i;

    if (args == 4 && argp != NULL)
        startHalf = *(s32 *)argp;
    g_mp3StartHalf = startHalf;

    for (i = 0; i < SCE_MP3_HANDLE_NUM; i++)
        g_mp3Handles[i].info.fplId = -1;
    return 0;
}

/* Subroutine sceMp3TermResource - Address 0x000007E0 */
s32 sceMp3TermResource(void)
{
    s32 ret;
    s32 i;

    for (i = 0; i < SCE_MP3_HANDLE_NUM; i++) {
        ret = sceMp3ReleaseMp3Handle(i);
        if (ret < 0)
            return ret;
    }
    ret = mp3InitHandles(0);
    return pspMin(ret, 0);
}

/* Subroutine sceMp3ReserveMp3Handle - Address 0x0000082C */
s32 sceMp3ReserveMp3Handle(SceMp3InitArg *args)
{
    if (args != NULL) {
        if (args->mp3Buf == NULL || args->pcmBuf == NULL)
            return SCE_ERROR_MP3_INVALID_ADDRESS;
        if (args->mp3StreamStart < 0 || args->mp3StreamStart >= args->mp3StreamEnd || args->mp3BufSize < 0x2000
          || args->pcmBufSize < 0x2400)
            return SCE_ERROR_MP3_INVALID_SIZE;
    }
    return mp3ReserveHandle(args);
}

/* Subroutine sceMp3ReleaseMp3Handle - Address 0x000008D8 */
s32 sceMp3ReleaseMp3Handle(s32 id)
{
    s32 ret;
    s32 intr;

    if ((u32)id >= SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;

    ret = mp3FreeVbriToc(id);
    if (ret < 0)
        return ret;

    intr = sceKernelCpuSuspendIntr();
    if (g_mp3Handles[id].state > SCE_MP3_STATE_FREE) {
        g_mp3Handles[id].state = SCE_MP3_STATE_FREE;
        g_mp3Handles[id].llState = SCE_MP3_STATE_FREE;
    }
    sceKernelCpuResumeIntr(intr);
    return 0;
}

/* Subroutine sceMp3Init - Address 0x00000960 */
s32 sceMp3Init(s32 id)
{
    SceAudiocodecCodec *codec = &g_mp3Handles[id].codec;
    s32 ret;

    if ((u32)id >= SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;
    if (g_mp3Handles[id].state < SCE_MP3_STATE_RESERVED)
        return SCE_ERROR_MP3_NOT_RESERVED;

    ret = sceAudiocodecInit(codec, SCE_MP3_CODEC_TYPE);
    if (ret < 0)
        return ret;
    ret = sceAudiocodecGetInfo(codec, SCE_MP3_CODEC_TYPE);
    if (ret < 0)
        return ret;
    ret = mp3CheckFormat(id);
    if (ret < 0)
        return ret;
    ret = mp3InitStreamInfo(id);
    if (ret < 0)
        return ret;

    g_mp3Handles[id].state = SCE_MP3_STATE_INITIALIZED;
    return 0;
}

/* Subroutine sceMp3Decode - Address 0x00000A34 */
s32 sceMp3Decode(s32 id, u8 **pcm)
{
    SceAudiocodecCodec *codec = &g_mp3Handles[id].codec;
    SceMp3Info *info = &g_mp3Handles[id].info;
    SceMp3Stream *stream = &g_mp3Handles[id].stream;
    s32 ret;

    if ((u32)id >= SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;
    if (g_mp3Handles[id].state < SCE_MP3_STATE_INITIALIZED)
        return SCE_ERROR_MP3_NOT_INITIALIZED;

    if (pcm != NULL)
        *pcm = codec->outBuf;

    if (stream->isEnd != 0) {
        sceKernelMemset(codec->outBuf, 0, stream->pcmHalfSize);
        stream->pcmHalf ^= 1;
        codec->outBuf = stream->pcmBuf + stream->pcmHalfSize * stream->pcmHalf;
        return 0;
    }

    if ((info->streamPos == info->streamEnd && info->streamLeft <= 0)
      || (info->streamPos != info->streamEnd && stream->bufLeft < SCE_MP3_MAX_FRAME_SIZE)) {
        /* Not enough data: output a block of silence. */
        sceKernelMemset(codec->outBuf, 0, stream->pcmHalfSize);
        stream->pcmHalf ^= 1;
        codec->outBuf = stream->pcmBuf + stream->pcmHalfSize * stream->pcmHalf;
        return stream->pcmHalfSize;
    }

    ret = sceAudiocodecDecode(codec, SCE_MP3_CODEC_TYPE);
    if (ret < 0) {
        if (mp3SkipToNextFrame(id) != 0) {
            mp3UpdateStream(id);
            return SCE_ERROR_MP3_BAD_STREAM;
        }
        return ret;
    }

    if (codec->decodedSample == 0)
        return SCE_ERROR_MP3_NO_OUTPUT;

    stream->bufLeft -= codec->readSample;
    codec->inBuf = (u8 *)codec->inBuf + codec->readSample;
    info->streamLeft -= codec->readSample;
    stream->pcmHalf ^= 1;
    stream->sumDecodedBytes += codec->decodedSample;
    codec->outBuf = stream->pcmBuf + stream->pcmHalfSize * stream->pcmHalf;
    mp3UpdateStream(id);
    return codec->decodedSample;
}

/* Subroutine sceMp3GetInfoToAddStreamData - Address 0x00000C34 */
s32 sceMp3GetInfoToAddStreamData(s32 id, u8 **dst, s32 *toWrite, s32 *srcPos)
{
    SceMp3Info *info = &g_mp3Handles[id].info;
    SceMp3Stream *stream = &g_mp3Handles[id].stream;
    u8 *halfEnd = stream->mp3Buf + stream->mp3HalfSize * (stream->mp3Half + 1) + SCE_MP3_BUF_RESERVED;

    if ((u32)id >= SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;
    if (g_mp3Handles[id].state < SCE_MP3_STATE_RESERVED)
        return SCE_ERROR_MP3_NOT_RESERVED;

    if (info->streamPos != info->streamEnd && stream->writePtr < halfEnd) {
        if (srcPos != NULL)
            *srcPos = info->streamPos;
        if (dst != NULL)
            *dst = stream->writePtr;
        if (toWrite != NULL)
            *toWrite = halfEnd - stream->writePtr;
    } else {
        if (srcPos != NULL)
            *srcPos = 0;
        if (dst != NULL)
            *dst = NULL;
        if (toWrite != NULL)
            *toWrite = 0;
    }
    return 0;
}

/* Subroutine sceMp3NotifyAddStreamData - Address 0x00000D14 */
s32 sceMp3NotifyAddStreamData(s32 id, s32 size)
{
    SceMp3Info *info = &g_mp3Handles[id].info;
    SceMp3Stream *stream = &g_mp3Handles[id].stream;
    s32 space = stream->mp3Buf + stream->mp3HalfSize * (stream->mp3Half + 1) + SCE_MP3_BUF_RESERVED - stream->writePtr;
    s32 left = info->streamEnd - info->streamPos;

    if ((u32)id >= SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;
    if (g_mp3Handles[id].state < SCE_MP3_STATE_RESERVED)
        return SCE_ERROR_MP3_NOT_RESERVED;
    /* The original only rejects a negative size which is also larger than the free space. */
    if (size < 0 && size > space)
        return SCE_ERROR_MP3_INVALID_SIZE;

    if (size > left) {
        info->streamPos = info->streamEnd;
        stream->writePtr += left;
        stream->bufLeft += left;
    } else {
        info->streamPos += size;
        stream->writePtr += size;
        stream->bufLeft += size;
    }
    mp3UpdateBuffer(id);
    return 0;
}

/* Subroutine sceMp3ResetPlayPositionByFrame - Address 0x00000E0C */
s32 sceMp3ResetPlayPositionByFrame(s32 id, u32 frame)
{
    SceAudiocodecCodec *codec = &g_mp3Handles[id].codec;
    SceMp3Info *info = &g_mp3Handles[id].info;
    SceMp3Stream *stream = &g_mp3Handles[id].stream;
    s64 pos;

    if ((u32)id >= SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;
    if (g_mp3Handles[id].state < SCE_MP3_STATE_INITIALIZED)
        return SCE_ERROR_MP3_NOT_INITIALIZED;

    pos = mp3GetFramePos(id, frame);
    if (pos < 0)
        return pos;
    if (pos >= info->streamEnd)
        return SCE_ERROR_MP3_INVALID_POSITION;

    info->streamPos = pos;
    stream->mp3Half = g_mp3StartHalf != 0;
    stream->bufLeft = 0;
    codec->inBuf = stream->mp3Buf + SCE_MP3_BUF_RESERVED;
    info->streamLeft = info->streamEnd - (s32)pos;
    stream->writePtr = stream->mp3Buf + SCE_MP3_BUF_RESERVED;
    stream->sumDecodedBytes = frame * info->maxOutputSample * 4;
    stream->isEnd = 0;
    return 0;
}

/* Subroutine sceMp3ResetPlayPosition - Address 0x00000F2C */
s32 sceMp3ResetPlayPosition(s32 id)
{
    return sceMp3ResetPlayPositionByFrame(id, 0);
}

/* Subroutine sceMp3SetLoopNum - Address 0x00000F48 */
s32 sceMp3SetLoopNum(s32 id, s32 loopNum)
{
    SceMp3Stream *stream = &g_mp3Handles[id].stream;

    if ((u32)id >= SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;
    if (g_mp3Handles[id].state < SCE_MP3_STATE_RESERVED)
        return SCE_ERROR_MP3_NOT_RESERVED;

    if (loopNum < 0)
        loopNum = -1;
    stream->loopNum = loopNum;
    return 0;
}

/* Subroutine sceMp3LowLevelInit - Address 0x00000FA0 */
s32 sceMp3LowLevelInit(s32 id, u8 *src)
{
    SceAudiocodecCodec *codec = &g_mp3Handles[id].codec;
    s32 ret;

    if ((u32)id >= SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;
    if (g_mp3Handles[id].llState < SCE_MP3_STATE_RESERVED)
        return SCE_ERROR_MP3_NOT_RESERVED;

    if (sceAudiocodecInit(codec, SCE_MP3_CODEC_TYPE) != 0)
        return SCE_ERROR_MP3_CODEC;

    if (src != NULL) {
        codec->inBuf = src;
        if (sceAudiocodecGetInfo(codec, SCE_MP3_CODEC_TYPE) != 0)
            return SCE_ERROR_MP3_CODEC;
        ret = mp3LowLevelSetup(id);
        if (ret < 0)
            return ret;
    }

    g_mp3Handles[id].llState = SCE_MP3_STATE_INITIALIZED;
    return 0;
}

/* Subroutine sceMp3LowLevelDecode - Address 0x00001090 */
s32 sceMp3LowLevelDecode(s32 id, u8 *src, s32 *srcUsed, u8 *pcm, s32 *pcmSize)
{
    SceAudiocodecCodec *codec = &g_mp3Handles[id].codec;

    if ((u32)id >= SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;
    if (g_mp3Handles[id].llState < SCE_MP3_STATE_INITIALIZED)
        return SCE_ERROR_MP3_NOT_INITIALIZED;
    if (src == NULL || pcm == NULL)
        return SCE_ERROR_MP3_INVALID_ADDRESS;
    if ((u32)pcm & 1)
        return SCE_ERROR_MP3_UNALIGNED_ADDRESS;

    codec->outBuf = pcm;
    codec->inBuf = src;
    if (sceAudiocodecDecode(codec, SCE_MP3_CODEC_TYPE) != 0)
        return SCE_ERROR_MP3_CODEC;

    if (srcUsed != NULL)
        *srcUsed = codec->readSample;
    if (pcmSize != NULL)
        *pcmSize = codec->decodedSample;
    return 0;
}

/* Subroutine sceMp3EndEntry - Address 0x00001170 */
s32 sceMp3EndEntry(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    s32 ret = sceMp3TermResource();

    return pspMin(ret, 0);
}

/* Subroutine sceMp3InitResource - Address 0x00001194 */
s32 sceMp3InitResource(void)
{
    s32 ret = mp3InitHandles(SCE_MP3_HANDLE_NUM);

    return pspMin(ret, 0);
}

/* Subroutine sceMp3CheckStreamDataNeeded - Address 0x000011B8 */
s32 sceMp3CheckStreamDataNeeded(s32 id)
{
    SceMp3Info *info = &g_mp3Handles[id].info;
    SceMp3Stream *stream = &g_mp3Handles[id].stream;
    u8 *halfEnd = stream->mp3Buf + stream->mp3HalfSize * (stream->mp3Half + 1) + SCE_MP3_BUF_RESERVED;

    if ((u32)id >= SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;
    if (g_mp3Handles[id].state < SCE_MP3_STATE_RESERVED)
        return SCE_ERROR_MP3_NOT_RESERVED;

    if (info->streamPos == info->streamEnd)
        return 0;
    return stream->writePtr < halfEnd;
}

/* Subroutine sceMp3GetFrameNum - Address 0x00001248 */
s32 sceMp3GetFrameNum(s32 id)
{
    SceMp3Info *info = &g_mp3Handles[id].info;

    if ((u32)id >= SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;
    if (g_mp3Handles[id].state < SCE_MP3_STATE_INITIALIZED)
        return SCE_ERROR_MP3_NOT_INITIALIZED;
    return info->frameNum;
}

/* Subroutine sceMp3GetLoopNum - Address 0x00001294 */
s32 sceMp3GetLoopNum(s32 id)
{
    SceMp3Stream *stream = &g_mp3Handles[id].stream;

    if ((u32)id >= SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;
    if (g_mp3Handles[id].state < SCE_MP3_STATE_RESERVED)
        return SCE_ERROR_MP3_NOT_RESERVED;
    return stream->loopNum;
}

/* Subroutine sceMp3GetMaxOutputSample - Address 0x000012E0 */
s32 sceMp3GetMaxOutputSample(s32 id)
{
    SceMp3Info *info = &g_mp3Handles[id].info;

    if ((u32)id >= SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;
    if (g_mp3Handles[id].state < SCE_MP3_STATE_INITIALIZED && g_mp3Handles[id].llState < SCE_MP3_STATE_INITIALIZED)
        return SCE_ERROR_MP3_NOT_INITIALIZED;
    return info->maxOutputSample;
}

/* Subroutine sceMp3GetSumDecodedSample - Address 0x00001340 */
s32 sceMp3GetSumDecodedSample(s32 id)
{
    SceMp3Stream *stream = &g_mp3Handles[id].stream;

    if ((u32)id >= SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;
    if (g_mp3Handles[id].state < SCE_MP3_STATE_RESERVED)
        return SCE_ERROR_MP3_NOT_RESERVED;
    return stream->sumDecodedBytes >> 2;
}

/* Subroutine sceMp3GetMPEGVersion - Address 0x00001390 */
s32 sceMp3GetMPEGVersion(s32 id)
{
    SceMp3Info *info = &g_mp3Handles[id].info;

    if ((u32)id >= SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;
    if (g_mp3Handles[id].state < SCE_MP3_STATE_INITIALIZED && g_mp3Handles[id].llState < SCE_MP3_STATE_INITIALIZED)
        return SCE_ERROR_MP3_NOT_RESERVED;
    return info->mpegVersion;
}

/* Subroutine sceMp3GetSamplingRate - Address 0x000013F0 */
s32 sceMp3GetSamplingRate(s32 id)
{
    SceMp3Info *info = &g_mp3Handles[id].info;

    if ((u32)id >= SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;
    if (g_mp3Handles[id].state < SCE_MP3_STATE_INITIALIZED && g_mp3Handles[id].llState < SCE_MP3_STATE_INITIALIZED)
        return SCE_ERROR_MP3_NOT_INITIALIZED;
    return info->samplingRate;
}

/* Subroutine sceMp3GetBitRate - Address 0x00001450 */
s32 sceMp3GetBitRate(s32 id)
{
    SceMp3Info *info = &g_mp3Handles[id].info;

    if ((u32)id >= SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;
    if (g_mp3Handles[id].state < SCE_MP3_STATE_INITIALIZED && g_mp3Handles[id].llState < SCE_MP3_STATE_INITIALIZED)
        return SCE_ERROR_MP3_NOT_INITIALIZED;
    return info->bitRate;
}

/* Subroutine sceMp3GetMp3ChannelNum - Address 0x000014B0 */
s32 sceMp3GetMp3ChannelNum(s32 id)
{
    SceMp3Info *info = &g_mp3Handles[id].info;

    if ((u32)id >= SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;
    if (g_mp3Handles[id].state < SCE_MP3_STATE_INITIALIZED && g_mp3Handles[id].llState < SCE_MP3_STATE_INITIALIZED)
        return SCE_ERROR_MP3_NOT_INITIALIZED;
    return info->channelNum;
}

/* Subroutine mp3InitHandles - Address 0x00001510 */
static s32 mp3InitHandles(s32 num)
{
    s32 intr;
    s32 ret;
    s32 i;

    if (num > SCE_MP3_HANDLE_NUM)
        return SCE_ERROR_MP3_INVALID_ID;

    intr = sceKernelCpuSuspendIntr();
    for (i = 0; i < SCE_MP3_HANDLE_NUM; i++) {
        if (g_mp3Handles[i].state > SCE_MP3_STATE_FREE) {
            sceKernelCpuResumeIntr(intr);
            return SCE_ERROR_MP3_RESOURCE_IN_USE;
        }
    }
    for (i = 0; i < SCE_MP3_HANDLE_NUM; i++) {
        g_mp3Handles[i].state = SCE_MP3_STATE_NO_RESOURCE;
        g_mp3Handles[i].llState = SCE_MP3_STATE_NO_RESOURCE;
    }
    sceKernelCpuResumeIntr(intr);

    if (num == 0) {
        if (g_mp3EdramAddr != NULL) {
            g_mp3EdramAddr = NULL;
            g_mp3EdramSize = 0;
            ret = sceAudiocodecReleaseEDRAM(&g_mp3Handles[0].codec);
            if (ret < 0)
                return ret;
        }
    } else {
        if (g_mp3EdramAddr == NULL) {
            ret = mp3AllocEdram();
            if (ret < 0)
                return ret;
        }
        for (i = 0; i < num; i++) {
            g_mp3Handles[i].codec.unk20 = 1;
            g_mp3Handles[i].state = SCE_MP3_STATE_FREE;
            g_mp3Handles[i].codec.edramAddr = (u8 *)g_mp3EdramAddr + g_mp3EdramSize * i;
            g_mp3Handles[i].llState = SCE_MP3_STATE_FREE;
            sceKernelMemset(&g_mp3Handles[i].info, 0, sizeof(SceMp3Info));
            sceKernelMemset(&g_mp3Handles[i].stream, 0, sizeof(SceMp3Stream));
            g_mp3Handles[i].info.fplId = -1;
        }
    }
    return 0;
}

/* Subroutine mp3ReserveHandle - Address 0x000016F0 */
static s32 mp3ReserveHandle(SceMp3InitArg *args)
{
    SceAudiocodecCodec *codec;
    SceMp3Info *info;
    SceMp3Stream *stream;
    s32 intr;
    s32 id = -1;
    s32 i;

    intr = sceKernelCpuSuspendIntr();
    for (i = 0; i < SCE_MP3_HANDLE_NUM; i++) {
        if (g_mp3Handles[i].state == SCE_MP3_STATE_FREE) {
            g_mp3Handles[i].state = g_mp3Handles[i].llState = SCE_MP3_STATE_ALLOCATED;
            id = i;
            break;
        }
    }
    sceKernelCpuResumeIntr(intr);

    if (id < 0)
        return SCE_ERROR_MP3_NO_FREE_HANDLE;

    codec = &g_mp3Handles[id].codec;
    info = &g_mp3Handles[id].info;
    stream = &g_mp3Handles[id].stream;

    if (args != NULL) {
        sceKernelMemset(info, 0, sizeof(SceMp3Info));
        info->fplId = -1;
        info->streamLeft = (s32)args->mp3StreamEnd - (s32)args->mp3StreamStart;
        info->streamStart = args->mp3StreamStart;
        info->streamPos = args->mp3StreamStart;
        info->streamEnd = args->mp3StreamEnd;
        info->flags = 0;
        stream->loopNum = -1;
        stream->isEnd = 0;
        stream->mp3Buf = args->mp3Buf;
        stream->writePtr = args->mp3Buf + SCE_MP3_BUF_RESERVED;
        stream->mp3HalfSize = (args->mp3BufSize - SCE_MP3_BUF_RESERVED) / 2;
        stream->mp3Half = g_mp3StartHalf != 0;
        stream->bufLeft = 0;
        stream->pcmBuf = args->pcmBuf;
        codec->inBuf = args->mp3Buf + SCE_MP3_BUF_RESERVED;
        stream->pcmHalf = 0;
        stream->pcmHalfSize = args->pcmBufSize / 2;
        stream->sumDecodedBytes = 0;
        codec->outBuf = stream->pcmBuf;
        g_mp3Handles[id].state = SCE_MP3_STATE_RESERVED;
    } else {
        sceKernelMemset(info, 0, sizeof(SceMp3Info));
        sceKernelMemset(stream, 0, sizeof(SceMp3Stream));
        info->fplId = -1;
        g_mp3Handles[id].llState = SCE_MP3_STATE_RESERVED;
    }
    codec->unk40.v32 = SCE_MP3_MAX_FRAME_SIZE;
    return id;
}

/* Subroutine mp3CheckFormat - Address 0x000018B8 */
static s32 mp3CheckFormat(s32 id)
{
    SceAudiocodecCodec *codec = &g_mp3Handles[id].codec;
    u32 version = codec->unk56;
    u32 rateIndex = codec->unk72;

    if (codec->unk60 != 3)
        return SCE_ERROR_MP3_UNSUPPORTED_FORMAT;

    if ((s32)sceKernelGetCompiledSdkVersion() < 0x06000000) {
        if (version != 1)
            return SCE_ERROR_MP3_UNSUPPORTED_FORMAT;
    } else if (version >= 3) {
        return SCE_ERROR_MP3_UNSUPPORTED_FORMAT;
    }

    if ((s32)sceKernelGetCompiledSdkVersion() < 0x03090500) {
        if (rateIndex != 0)
            return SCE_ERROR_MP3_UNSUPPORTED_SAMPLING_RATE;
    } else if (rateIndex >= 3) {
        return SCE_ERROR_MP3_UNSUPPORTED_SAMPLING_RATE;
    }
    return 0;
}

/* Subroutine mp3SkipToNextFrame - Address 0x00001994 */
static s32 mp3SkipToNextFrame(s32 id)
{
    SceAudiocodecCodec *codec = &g_mp3Handles[id].codec;
    SceMp3Info *info = &g_mp3Handles[id].info;
    SceMp3Stream *stream = &g_mp3Handles[id].stream;
    u8 *buf = codec->inBuf;
    s32 found = 0;
    s32 i;

    for (i = 1; i <= SCE_MP3_MAX_FRAME_SIZE; i++) {
        u32 header = (buf[i] << 24) | (buf[i + 1] << 16) | (buf[i + 2] << 8) | buf[i + 3];

        if ((header & 0xFFFE0C00) == info->headerMask) {
            found = 1;
            break;
        }
    }

    codec->inBuf = buf + i;
    stream->bufLeft -= i;
    info->streamLeft -= i;
    return found;
}

/* Subroutine mp3UpdateStream - Address 0x00001A44 */
static void mp3UpdateStream(s32 id)
{
    SceMp3Info *info = &g_mp3Handles[id].info;
    SceMp3Stream *stream = &g_mp3Handles[id].stream;

    if (info->streamPos == info->streamEnd && info->streamLeft <= 0) {
        if (stream->loopNum == 0) {
            stream->isEnd = 1;
        } else {
            stream->loopNum -= stream->loopNum > 0;
            sceMp3ResetPlayPosition(id);
        }
    } else {
        mp3UpdateBuffer(id);
    }
}

/* Subroutine mp3InitStreamInfo - Address 0x00001AC8 */
static s32 mp3InitStreamInfo(s32 id)
{
    SceMp3Info *info = &g_mp3Handles[id].info;
    s32 ret;

    ret = mp3SetupInfo(id);
    if (ret < 0)
        return ret;

    if ((s32)sceKernelGetCompiledSdkVersion() >= 0x06000000) {
        ret = mp3ParseXingHeader(id);
        if (ret < 0)
            return ret;
        ret = mp3ParseVbriHeader(id);
        if (ret < 0)
            return ret;
    }

    if (info->flags == 0)
        info->frameNum = (s64)(info->streamEnd - info->streamStart) * info->samplingRate * 8
                         / ((s64)info->bitRate * info->maxOutputSample * 1000);
    return 0;
}

/* Subroutine mp3FreeVbriToc - Address 0x00001BD0 */
static s32 mp3FreeVbriToc(s32 id)
{
    SceMp3Info *info = &g_mp3Handles[id].info;
    s32 ret = 0;
    s32 res;

    if (info->vbriToc != NULL) {
        ret = sceKernelFreeFpl(info->fplId, info->vbriToc);
        info->vbriToc = NULL;
        if (ret >= 0)
            ret = 0;
    }
    if (info->fplId >= 0) {
        res = sceKernelDeleteFpl(info->fplId);
        info->fplId = -1;
        if (res < 0)
            ret = res;
    }
    return ret;
}

/* Subroutine mp3ParseXingHeader - Address 0x00001C60 */
static s32 mp3ParseXingHeader(s32 id)
{
    SceAudiocodecCodec *codec = &g_mp3Handles[id].codec;
    SceMp3Info *info = &g_mp3Handles[id].info;
    SceMp3Stream *stream = &g_mp3Handles[id].stream;
    const u8 *src;
    u32 index;
    s32 offset;

    index = (info->mpegVersion & 1) * 2 + info->channelNum - 1;
    if (index >= 4)
        return SCE_ERROR_INVALID_VALUE;

    offset = g_mp3XingOffset[index];
    if (stream->bufLeft < offset + 0x7C)
        return SCE_ERROR_INVALID_VALUE;

    src = mp3ReadBytes(info->xing.tag, (u8 *)codec->inBuf + offset + 4, 4, 0);
    if (mp3Compare(info->xing.tag, "Xing", 4) != 0 && mp3Compare(info->xing.tag, "Info", 4) != 0)
        return 0;

    src = mp3ReadBytes(&info->xing.flags, src, 4, 1);
    if (info->xing.flags & 0x1)
        src = mp3ReadBytes(&info->xing.frames, src, 4, 1);
    if (info->xing.flags & 0x2)
        src = mp3ReadBytes(&info->xing.bytes, src, 4, 1);
    if (info->xing.flags & 0x4)
        src = mp3ReadBytes(info->xing.toc, src, 100, 0);
    if (info->xing.flags & 0x8)
        mp3ReadBytes(&info->xing.quality, src, 4, 1);

    /* An "Info" header (constant bit rate) is read but not used. */
    if (mp3Compare(info->xing.tag, "Xing", 4) == 0) {
        info->frameNum = info->xing.frames;
        info->flags |= 0x1;
    }
    return 0;
}

/* Subroutine mp3ParseVbriHeader - Address 0x00001E5C */
static s32 mp3ParseVbriHeader(s32 id)
{
    SceAudiocodecCodec *codec = &g_mp3Handles[id].codec;
    SceMp3Info *info = &g_mp3Handles[id].info;
    SceMp3Stream *stream = &g_mp3Handles[id].stream;
    const u8 *src;
    u32 index;
    s32 offset;
    s32 size;
    s32 ret;
    s32 res;
    s32 i;

    index = (info->mpegVersion & 1) * 2 + info->channelNum - 1;
    if (index >= 4)
        return SCE_ERROR_INVALID_VALUE;

    offset = g_mp3XingOffset[index];
    if (stream->bufLeft < offset + 30)
        return SCE_ERROR_INVALID_VALUE;
    offset += 4;

    src = mp3ReadBytes(info->vbri.tag, (u8 *)codec->inBuf + offset, 4, 0);
    if (mp3Compare(info->vbri.tag, "VBRI", 4) != 0)
        return 0;

    src = mp3ReadBytes(&info->vbri.version, src, 2, 1);
    src = mp3ReadBytes(&info->vbri.delay, src, 2, 1);
    src = mp3ReadBytes(&info->vbri.quality, src, 2, 0);
    src = mp3ReadBytes(&info->vbri.bytes, src, 4, 1);
    src = mp3ReadBytes(&info->vbri.frames, src, 4, 1);
    src = mp3ReadBytes(&info->vbri.tocEntries, src, 2, 1);
    src = mp3ReadBytes(&info->vbri.tocScale, src, 2, 1);
    src = mp3ReadBytes(&info->vbri.tocEntrySize, src, 2, 1);
    src = mp3ReadBytes(&info->vbri.tocFramesPerEntry, src, 2, 1);

    if ((u16)(info->vbri.tocEntrySize - 1) < 4) {
        if (stream->bufLeft < offset + (info->vbri.tocEntries + 1) * info->vbri.tocEntrySize + 26)
            return SCE_ERROR_INVALID_VALUE;

        ret = mp3FreeVbriToc(id);
        if (ret < 0)
            return ret;

        size = info->vbri.tocEntries * 4 + 4;
        ret = sceKernelCreateFpl("SceLibmp3Fpl", 2, 0, size, 1, NULL);
        info->fplId = ret;
        if (ret >= 0)
            ret = sceKernelAllocateFpl(ret, (void **)&info->vbriToc, NULL);
        if (ret < 0) {
            res = mp3FreeVbriToc(id);
            if (res < 0)
                return res;
            return ret;
        }

        sceKernelMemset(info->vbriToc, 0, size);
        for (i = 0; i < info->vbri.tocEntries + 1; i++) {
            src = mp3ReadBytes(&info->vbriToc[i], src, info->vbri.tocEntrySize, 1);
            info->vbriToc[i] *= info->vbri.tocScale;
        }
    }

    info->frameNum = info->vbri.frames;
    info->flags |= 0x100;
    return 0;
}

/* Subroutine mp3GetFramePos - Address 0x00002168 */
static s64 mp3GetFramePos(s32 id, u32 frame)
{
    SceMp3Info *info = &g_mp3Handles[id].info;
    /* The unsigned constant is zero extended, so this error is positive as an s64 (as in the original). */
    s64 ret = SCE_ERROR_MP3_INVALID_SIZE;

    if (frame < info->frameNum) {
        if (info->flags & 0x1)
            ret = mp3GetFramePosXing(id, frame);
        else if (info->flags & 0x100)
            ret = mp3GetFramePosVbri(id, frame);
        else
            ret = mp3GetFramePosCbr(id, frame);

        if (ret >= 0)
            ret += info->streamStart;
    }
    return ret;
}

/* Subroutine mp3GetFramePosXing - Address 0x00002224 */
static s64 mp3GetFramePosXing(s32 id, u32 frame)
{
    SceMp3Info *info = &g_mp3Handles[id].info;
    s64 ret = SCE_ERROR_INVALID_VALUE;
    s32 percent;
    s32 base;
    s32 step = 0;
    u32 pos;

    if (info->frameNum != 0) {
        percent = frame * 100 / info->frameNum;
        base = info->xing.toc[percent];
        if (percent < 99)
            step = info->xing.toc[percent + 1] - base;
        pos = base * info->frameNum + step * (frame * 100 - percent * info->frameNum);
        ret = (s64)(info->streamEnd - info->streamStart) * pos / (s64)((u64)info->frameNum * 256);
    }
    return ret;
}

/* Subroutine mp3GetFramePosVbri - Address 0x00002308 */
static s64 mp3GetFramePosVbri(s32 id, u32 frame)
{
    SceMp3Info *info = &g_mp3Handles[id].info;
    s64 ret = SCE_ERROR_INVALID_VALUE;
    s64 sum = 0;
    u32 frames = 0;
    u16 framesPerEntry = info->vbri.tocFramesPerEntry;
    u32 i;

    if (framesPerEntry != 0) {
        ret = SCE_ERROR_INVALID_POINTER;
        if (info->vbriToc != NULL) {
            for (i = 0; i < (u32)info->vbri.tocEntries + 1; i++) {
                frames += framesPerEntry;
                sum += info->vbriToc[i];
                if (frame <= frames)
                    break;
            }
            /* If the frame is past the table, i is tocEntries + 1 here: the original reads one entry too far as well. */
            ret = (s64)info->vbriToc[i] * (frame - (frames - framesPerEntry)) / framesPerEntry
                  + (sum - info->vbriToc[i]);
        }
    }
    return ret;
}

/* Subroutine mp3GetFramePosCbr - Address 0x00002434 */
static s64 mp3GetFramePosCbr(s32 id, u32 frame)
{
    SceMp3Info *info = &g_mp3Handles[id].info;
    s64 ret = SCE_ERROR_INVALID_VALUE;

    if (info->samplingRate != 0) {
        ret = (s64)frame * info->maxOutputSample * info->bitRate * 1000 / ((s64)info->samplingRate * 8);
        if (ret > 0)
            ret--;
    }
    return ret;
}

/* Subroutine mp3LowLevelSetup - Address 0x00002540 */
static s32 mp3LowLevelSetup(s32 id)
{
    return mp3SetupInfo(id);
}

/* Subroutine mp3Compare - Address 0x0000255C */
static s32 mp3Compare(const char *str1, const char *str2, s32 len)
{
    s32 i;

    if ((u32)(len - 1) >= 0x80)
        return SCE_ERROR_MP3_INVALID_SIZE;

    for (i = 0; i < len; i++) {
        if (str1[i] != str2[i])
            break;
    }
    if (i < len)
        return -1;
    return 0;
}

/* Subroutine mp3ReadBytes - Address 0x000025CC */
static const u8 *mp3ReadBytes(void *dst, const u8 *src, u32 len, s32 bigEndian)
{
    u8 *out = dst;

    switch (len) {
    case 1:
        out[0] = src[0];
        break;
    case 2:
        if (bigEndian == 1) {
            out[0] = src[1];
            out[1] = src[0];
        } else {
            out[0] = src[0];
            out[1] = src[1];
        }
        break;
    case 3:
        if (bigEndian == 1) {
            /* The original reads src[3]..src[1] here, not src[2]..src[0]. */
            out[0] = src[3];
            out[1] = src[2];
            out[2] = src[1];
        } else {
            out[0] = src[0];
            out[1] = src[1];
            out[2] = src[2];
        }
        break;
    case 4:
        if (bigEndian == 1) {
            out[0] = src[3];
            out[1] = src[2];
            out[2] = src[1];
            out[3] = src[0];
        } else {
            out[0] = src[0];
            out[1] = src[1];
            out[2] = src[2];
            out[3] = src[3];
        }
        break;
    default:
        if (bigEndian != 1)
            sceKernelMemcpy(dst, src, len);
        break;
    }
    return src + len;
}

/* Subroutine mp3SetupInfo - Address 0x000026FC */
static s32 mp3SetupInfo(s32 id)
{
    SceAudiocodecCodec *codec = &g_mp3Handles[id].codec;
    SceMp3Info *info = &g_mp3Handles[id].info;
    s32 version;
    s32 size;
    s32 ret;

    info->headerMask = 0xFFE20000;
    switch (codec->unk56) {
    case 0:
        version = 2;
        break;
    case 1:
        version = 3;
        break;
    case 2:
        version = 0;
        break;
    default:
        version = SCE_ERROR_MP3_UNSUPPORTED_FORMAT;
        break;
    }
    info->mpegVersion = version;
    info->headerMask |= version << 19;
    if (version < 0)
        return version;

    ret = sceAudiocodecAlcExtendParameter(codec, SCE_MP3_CODEC_TYPE, &size);
    if (ret >= 0)
        ret = (u32)size >> 2;
    info->maxOutputSample = ret;
    if (ret <= 0)
        return ret;

    info->headerMask |= codec->unk72 << 10;
    ret = g_mp3SamplingRate[codec->unk56][codec->unk72];
    info->samplingRate = ret;
    if (ret <= 0)
        return ret;

    ret = g_mp3BitRate[codec->unk56][codec->unk68];
    info->bitRate = ret;
    if (ret <= 0)
        return ret;

    info->channelNum = codec->unk84 != 3 ? 2 : 1;
    return pspMin(info->channelNum, 0);
}
