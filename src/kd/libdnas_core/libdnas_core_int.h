/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef LIBDNAS_CORE_INT_H
#define LIBDNAS_CORE_INT_H

#include <common_imp.h>

/* Imports without a header. */
s32 sceMcctrl_3EF531DB(void);
s32 sceMcctrl_877CD3A5(void);
s32 sceMcctrl_1EDFD6BB(u8 *privOut, u8 *pubOut);
s32 sceMcctrl_7CAC25B2(u8 *priv, u8 *peer, u8 *data1, u8 *data2, u8 *data3, u8 *out);
s32 sceMcctrl_9618EE57(u8 *state, u8 *header, u32 bufSize);
s32 sceMcctrl_61550814(u8 *state, u8 *data, u32 size, u8 *out, u32 outSize);
s32 sceRtc_driver_66054C2A(u64 *tick);

/* 4 bytes with alignment 1 (passed by value in a register, stored with swl/swr). */
typedef struct {
    u8 unk0[3];
    u8 type;
} SceDnasWord;

typedef struct {
    u8 b[32];
} SceDnasHash;

/* Header of every message of the exchange; the message itself may be unaligned. */
typedef struct {
    u32 magic; // 0x0, SCE_DNAS_MESSAGE_MAGIC
    u8 unk4; // 0x4
    u8 unk5; // 0x5, must be 0
    u16 unk6; // 0x6, must be 0
    u8 unk8[3]; // 0x8
    u8 type; // 0xB, SCE_DNAS_MESSAGE_...
    u8 hash[0x20]; // 0xC
    u32 size; // 0x2C, size of the data following the header
} SceDnasMessage; // size = 0x30

#define SCE_DNAS_MESSAGE_MAGIC          0xEDDEFFFA

#define SCE_DNAS_MESSAGE_CONNECT        0
#define SCE_DNAS_MESSAGE_RESPONSE       1
#define SCE_DNAS_MESSAGE_ERROR          4
#define SCE_DNAS_MESSAGE_CHALLENGE      5
#define SCE_DNAS_MESSAGE_RESULT         6

typedef struct {
    s32 contentLength; // 0x0
    char cookie[0x400]; // 0x4
    char location[0x80]; // 0x404
} SceDnasHttpResponse; // size = 0x484

/* Third to fifth argument of sceMcctrl_7CAC25B2: the 32, 64 and 16 bytes of data it signs. */
typedef struct {
    u8 unk0[0x1C]; // 0x0
    SceDnasWord region; // 0x1C
} SceDnasData1; // size = 0x20

typedef struct {
    u8 unk0[0x20]; // 0x0
    u8 umdData[16]; // 0x20
    u8 productString[16]; // 0x30
} SceDnasData2; // size = 0x40

typedef struct {
    u8 unk0[8]; // 0x0
    char qtgp2[8]; // 0x8
} SceDnasData3; // size = 0x10

typedef struct {
    s32 type; // 0x0, selects the server and User-Agent (0 or 1)
    char hostname[0x80]; // 0x4
    char path[0x80]; // 0x84
    u8 hash[0x20]; // 0x104, from the challenge
    u8 unk124[0x10]; // 0x124
    SceDnasHttpResponse http; // 0x134
    u8 answer[0x130]; // 0x5B8, out of sceMcctrl_7CAC25B2
    u8 mcState[0x120]; // 0x6E8, sceMcctrl state
    s32 decryptedSize; // 0x808, out of sceMcctrl_9618EE57
    SceDnasData1 data1; // 0x80C
    SceDnasData2 data2; // 0x82C
    SceDnasData3 data3; // 0x86C
    SceUID chkregId; // 0x87C
} SceDnasContext; // size = 0x880

/* g_state */
#define DNAS_STATE_NONE             0
#define DNAS_STATE_ERROR            1
#define DNAS_STATE_INIT             2
#define DNAS_STATE_CONNECT_MADE     3
#define DNAS_STATE_CONNECT_READ     4
#define DNAS_STATE_CONNECT_DONE     5
#define DNAS_STATE_CHALLENGE_WRITE  6
#define DNAS_STATE_CHALLENGE_DONE   7
#define DNAS_STATE_CHALLENGE_OK     8
#define DNAS_STATE_RESPONSE_MADE    9
#define DNAS_STATE_RESPONSE_READ    10
#define DNAS_STATE_RESPONSE_DONE    11
#define DNAS_STATE_RESULT_WRITE     12
#define DNAS_STATE_RESULT_DONE      13

/* As pspK1DynBufOk(), but with unsigned arithmetic like the original. */
static inline s32 dnasK1BufOk(const void *buf, SceSize size)
{
    return (pspGetK1() & (s32)(((u32)buf + size) | (u32)buf | size)) >= 0;
}

/* message.c */
s32 dnasCheckResultReply(s32 state, SceDnasContext *ctx, u8 *buf, SceSize size);
s32 dnasBuildProxyRequest(SceDnasContext *ctx, char *buf, SceSize size);
s32 dnasCheckProxyReply(SceDnasContext *ctx, char *buf, SceSize size);
s32 dnasBuildConnectRequest(SceDnasContext *ctx, u8 *buf, SceSize size);
s32 dnasCheckChallengeReply(s32 state, SceDnasContext *ctx, u8 *buf, SceSize size);
s32 dnasBuildResponseRequest(SceDnasContext *ctx, u8 *buf, SceSize size);

#endif // LIBDNAS_CORE_INT_H
