/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#include <common_header.h>
#include <avcodec_audiocodec.h>

#define SCE_MP3_HANDLE_NUM      2
#define SCE_MP3_CODEC_TYPE      0x1002
/* Largest frame size + 1; also the amount of data required before decoding. */
#define SCE_MP3_MAX_FRAME_SIZE  0x5A1
/* Room kept in front of the stream buffer for the left over data. */
#define SCE_MP3_BUF_RESERVED    0x5C0

/* state / llState values */
#define SCE_MP3_STATE_NO_RESOURCE   (-1)
#define SCE_MP3_STATE_FREE          0
#define SCE_MP3_STATE_ALLOCATED     1
#define SCE_MP3_STATE_RESERVED      2
#define SCE_MP3_STATE_INITIALIZED   3

/* Xing / Info header, size 0x78 */
typedef struct {
    char tag[4]; // 0x00
    u32 flags; // 0x04
    u32 frames; // 0x08
    u32 bytes; // 0x0C
    u8 toc[100]; // 0x10
    u32 quality; // 0x74
} SceMp3XingHeader;

/* VBRI header, size 0x1C */
typedef struct {
    char tag[4]; // 0x00
    u16 version; // 0x04
    u16 delay; // 0x06
    u16 quality; // 0x08
    u32 bytes; // 0x0C
    u32 frames; // 0x10
    u16 tocEntries; // 0x14
    u16 tocScale; // 0x16
    u16 tocEntrySize; // 0x18
    u16 tocFramesPerEntry; // 0x1A
} SceMp3VbriHeader;

/* Stream information, size 0xCC */
typedef struct {
    s32 streamStart; // 0x00
    s32 streamEnd; // 0x04
    s32 streamPos; // 0x08
    s32 streamLeft; // 0x0C
    u32 headerMask; // 0x10
    s32 mpegVersion; // 0x14
    s32 samplingRate; // 0x18
    s32 bitRate; // 0x1C
    s32 maxOutputSample; // 0x20
    u32 frameNum; // 0x24
    s32 channelNum; // 0x28
    u32 flags; // 0x2C, 0x1: Xing header, 0x100: VBRI header
    SceMp3XingHeader xing; // 0x30
    SceMp3VbriHeader vbri; // 0xA8
    u32 *vbriToc; // 0xC4
    SceUID fplId; // 0xC8
} SceMp3Info;

/* Buffering state, size 0x2C */
typedef struct {
    s32 loopNum; // 0x00
    s32 isEnd; // 0x04
    u8 *mp3Buf; // 0x08
    s32 mp3HalfSize; // 0x0C
    s32 mp3Half; // 0x10
    u8 *writePtr; // 0x14
    s32 bufLeft; // 0x18
    u8 *pcmBuf; // 0x1C
    s32 pcmHalfSize; // 0x20
    s32 pcmHalf; // 0x24
    u32 sumDecodedBytes; // 0x28
} SceMp3Stream;

/* One handle, size 0x1C0 */
typedef struct {
    SceAudiocodecCodec codec; // 0x000
    u8 pad0[0x80 - sizeof(SceAudiocodecCodec)];
    SceMp3Info info; // 0x080
    u8 pad1[0x180 - 0x14C];
    SceMp3Stream stream; // 0x180
    s32 state; // 0x1AC
    s32 llState; // 0x1B0
    u8 pad2[0x1C0 - 0x1B4];
} SceMp3Handle;
