/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNpCommerce2: triple DES and the authorization token built with it.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/np_commerce2), checked against and corrected for the 6.60 module.
 */

#include "np_commerce2_int.h"

/* DES S-box & PC2 tables (from firmware .rodata 0xA7F4..0xA924) */
static const u8 g_desSbox[256] = {
    0xef, 0xa7, 0x2c, 0x4d, 0x03, 0xdd, 0xea, 0xd1, 0x41, 0x0d, 0xc1, 0xb2, 0xfd, 0x78, 0xbf, 0x0f,
    0xd8, 0x9e, 0x4a, 0x28, 0x74, 0x0b, 0x24, 0xbd, 0x1e, 0xe3, 0x1f, 0xe4, 0x47, 0x95, 0xc2, 0x78,
    0x26, 0x60, 0x79, 0xf6, 0xef, 0x36, 0x47, 0x4a, 0xfb, 0x36, 0xa2, 0x0f, 0x22, 0x4f, 0x7c, 0x93,
    0xb3, 0xf9, 0xb6, 0x8b, 0xd8, 0x60, 0xd9, 0x17, 0x84, 0x5a, 0x68, 0xd1, 0x1e, 0xa3, 0x15, 0xa4,
    0x39, 0x11, 0x80, 0x3a, 0xac, 0x24, 0x56, 0xec, 0xa7, 0xd2, 0x5d, 0xc9, 0x60, 0x87, 0x01, 0x35,
    0x62, 0xc8, 0x33, 0x93, 0xc1, 0x52, 0xfd, 0x56, 0xcd, 0x75, 0xf4, 0x7e, 0xba, 0xec, 0xae, 0xcb,
    0x5c, 0xbb, 0xde, 0x55, 0x96, 0xc1, 0x30, 0x20, 0x90, 0x4c, 0x07, 0xa0, 0x59, 0xba, 0x9b, 0xfe,
    0x05, 0x24, 0xe5, 0x6c, 0x3b, 0xfe, 0x83, 0x89, 0x7a, 0x8f, 0x9b, 0x17, 0x85, 0x19, 0x68, 0x62,
    0x40, 0xda, 0x49, 0x17, 0xfd, 0x13, 0xb4, 0x62, 0x1e, 0x66, 0x2e, 0x4b, 0xc8, 0xaf, 0x83, 0xb1,
    0xe7, 0x49, 0x1f, 0xb4, 0x8a, 0xd0, 0xc2, 0xde, 0x8b, 0x90, 0xb5, 0xd1, 0x21, 0x06, 0x7c, 0x87,
    0xda, 0x8c, 0xa2, 0xc9, 0x43, 0x6a, 0x19, 0x14, 0x64, 0xfb, 0xd8, 0x3c, 0x9f, 0x91, 0xe5, 0x4a,
    0x2d, 0x37, 0x7c, 0x7e, 0x14, 0x8d, 0x2f, 0xa8, 0xb1, 0x0d, 0x83, 0xe2, 0x72, 0x78, 0xda, 0x7d,
    0xf5, 0xbf, 0xf7, 0xa0, 0x5b, 0x49, 0x6b, 0x9f, 0xc8, 0x11, 0x90, 0xf6, 0xb6, 0xf4, 0xfe, 0x5c,
    0x9c, 0x23, 0xc4, 0x6a, 0x37, 0xe5, 0x01, 0x09, 0x76, 0xce, 0x5a, 0x8d, 0xec, 0x3b, 0x97, 0xf0,
    0x39, 0x55, 0x61, 0x0f, 0xa0, 0xbc, 0xa6, 0xe3, 0xa3, 0xa2, 0x3d, 0x53, 0x05, 0x57, 0x40, 0x25,
    0x52, 0xe8, 0x0b, 0x95, 0x6e, 0x22, 0x58, 0x36, 0x0f, 0x74, 0xe6, 0x28, 0xd9, 0xce, 0x3d, 0xcb,
};

static const u16 g_desPc2[24] = {
    0x0301, 0x000c, 0x0713, 0x151a, 0x0d06, 0x110f, 0x1807, 0x0519,
    0x1b03, 0x0a0b, 0x1412, 0x0f16, 0x1309, 0x0414, 0x1005, 0x160e,
    0x0b1b, 0x0102, 0x1a04, 0x1200, 0x0817, 0x020a, 0x1710, 0x0c0d,
};

/* 3DES keys + zero IV (from firmware .data 0xAD00..0xAD20) */
static u64 g_tripleDesKeys[3] = {
    0xcdf8451a91fda7e0ULL,
    0xf4d56d929e34012cULL,
    0xfd9b80f14994516dULL,
};
static u8 g_tripleDesIv[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };


static u64 desEncryptBlock(const u32 *roundKeys, u64 block);
static s32 desKeySchedule(u32 *roundKeys, u64 key);

static __inline__ __attribute__((always_inline)) u8 hexNibble(char ch) {
    if ((u8)(ch - 'a') < 6u) return (u8)(ch - 'a' + 10);
    if ((u8)(ch - 'A') < 6u) return (u8)(ch - 'A' + 10);
    return (u8)(ch - '0');
}

static __inline__ __attribute__((always_inline)) void desCbcEncrypt32(
    DesContext *desCtx, u64 key, const u8 iv[8], const u8 in[32], u8 out[32]) {
    s32 ret = desKeySchedule(desCtx->roundKeys, key);
    if (ret >= 0) {
        u32 idx;
        for (idx = 0; idx < 8; idx++)
            desCtx->iv[idx] = iv[idx];
        ret = 0;
    }
    if (ret >= 0) {
        u32 blkOff;
        for (blkOff = 0; blkOff < 32; blkOff += 8) {
            union { u8 b[8]; u64 d; } swapped;
            u32 byteIdx;
            for (byteIdx = 0; byteIdx < 8; byteIdx++)
                swapped.b[7 - byteIdx] = in[blkOff + byteIdx] ^ desCtx->iv[byteIdx];
            swapped.d = desEncryptBlock(desCtx->roundKeys, swapped.d);
            for (byteIdx = 0; byteIdx < 8; byteIdx++) {
                u8 cipherByte = swapped.b[7 - byteIdx];
                desCtx->iv[byteIdx] = cipherByte;
                out[blkOff + byteIdx] = cipherByte;
            }
        }
    }
}

/* Subroutine desInitialPerm - Address 0x00000000 */
static u64 desInitialPerm(u32 loWord, u32 hiWord)
{
    u32 mix, left, right;
    mix = ((hiWord >> 4) ^ loWord) & 0x0F0F0F0Fu;
    loWord ^= mix;
    hiWord ^= (mix << 4);

    left = (hiWord & 0xFFFFu) | ((loWord & 0xFFFFu) << 16);
    right = (loWord & 0xFFFF0000u) | (hiWord >> 16);

    mix = ((right >> 2) ^ left) & 0x33333333u;
    left ^= mix;
    right ^= (mix << 2);

    mix = ((right >> 8) ^ left) & 0x00FF00FFu;
    left ^= mix;
    right ^= (mix << 8);

    mix = ((left >> 1) ^ right) & 0x55555555u;
    right ^= mix;
    left ^= (mix << 1);

    return ((u64)left << 32) | right;
}

/* Subroutine desFinalPerm - Address 0x0000008C */
static u64 desFinalPerm(u32 loWord, u32 hiWord)
{
    u32 mix, left, right;
    mix = ((hiWord >> 1) ^ loWord) & 0x55555555u;
    loWord ^= mix;
    hiWord ^= (mix << 1);

    mix = ((loWord >> 8) ^ hiWord) & 0x00FF00FFu;
    loWord ^= (mix << 8);
    hiWord ^= mix;

    mix = ((loWord >> 2) ^ hiWord) & 0x33333333u;
    loWord ^= (mix << 2);
    hiWord ^= mix;

    left = (loWord & 0xFFFF0000u) | (hiWord >> 16);
    right = (hiWord & 0xFFFFu) | ((loWord & 0xFFFFu) << 16);

    mix = ((right >> 4) ^ left) & 0x0F0F0F0Fu;
    left ^= mix;
    right ^= (mix << 4);

    return ((u64)right << 32) | left;
}

/* Subroutine desFeistel - Address 0x00000118 */
static u32 desFeistel(u32 halfBlock, const u32 *roundKey)
{
    u32 expLo = (rotr32(halfBlock, 31) & 0xFF00003Fu) |
                ((((halfBlock >> 3) & 0x3FFFu) << 10) & 0x00FC003Fu) |
                ((((halfBlock >> 3) & 0x03FFu) <<  8) & 0x0003F03Fu) |
                (((halfBlock >> 3) & 0x003Fu) << 6);
    u32 expHi = (rotr32(halfBlock, 9) & 0xFFFC0000u) |
                ((((halfBlock >> 15) & 0x3FFFu) << 4) & 0x0003F000u) |
                ((((halfBlock >> 15) & 0x03FFu) << 2) & 0x00000FC0u) |
                ((halfBlock >> 15) & 0x003Fu);
    u32 xorLo = expLo ^ roundKey[0];
    u32 xorHi = expHi ^ roundKey[1];

    u32 sboxLoA = g_desSbox[4 * ((xorLo >>  6) & 0x3F) + 3];
    u32 sboxHiA = g_desSbox[4 * ((xorHi >>  6) & 0x3F) + 0];
    u32 sboxHiB = g_desSbox[4 * ((xorHi >>  6) & 0x3F) + 1];
    u32 sboxHiC = g_desSbox[4 * ((xorHi >> 18) & 0x3F) + 0];
    u32 packed = (sboxLoA & 0xFFu) |
                 ((sboxHiA & 0xFFu) << 8) |
                 ((sboxHiB & 0xFFu) << 16) |
                 ((sboxHiC & 0xFFu) << 24);

    u8 sboxLoB = g_desSbox[4 * ((xorLo >> 12) & 0x3F) + 2];
    u8 sboxHiD = g_desSbox[4 * ((xorHi >>  0) & 0x3F) + 1];
    u8 sboxHiE = g_desSbox[4 * ((xorHi >> 12) & 0x3F) + 0];

    u32 subst = (packed & 0xF0F000F0u) |
                (((u32)g_desSbox[4 * ((xorLo >> 18) & 0x3F) + 2] << 8) & 0x0000F0FFu) |
                (g_desSbox[4 * (xorLo & 0x3F) + 3] & 0x0Fu) |
                (((u32)(sboxLoB & 0x0Fu)) << 8) |
                (((u32)(sboxHiD & 0x0Fu)) << 16) |
                (((u32)(sboxHiE & 0x0Fu)) << 24);

    return (rotr32(subst, 27) & 0x40402402u) |
           ((u32)sboxHiD << 31) |
           ((((subst >> 10) & 7u) << 27) & 0x30402402u) |
           (((subst & 0xFu) << 24) & 0x08402402u) |
           ((((subst >> 18) & 7u) << 24) & 0x04402402u) |
           ((((subst >>  3) & 3u) << 24) & 0x02402402u) |
           ((((u32)(u16)subst >> 14) << 23) & 0x01402402u) |
           ((subst >> 31) << 23) |
           (((u32)(sboxLoB & 3u) << 20) & 0x00202402u) |
           ((((subst >>  3) & 0xFu) << 17) & 0x00102402u) |
           (((u32)(sboxHiE & 0xFu) << 16) & 0x00082402u) |
           (((subst >> 14) & 1u) << 18) |
           (((subst & 3u) << 16) & 0x00022402u) |
           ((((subst >> 20) & 7u) << 14) & 0x00012402u) |
           ((((subst >> 29) & 3u) << 14) & 0x0000A402u) |
           (((u32)(sboxHiE & 1u)) << 14) |
           (((subst >> 18) & 1u) << 12) |
           ((subst & 1u) << 11) |
           (((subst >> 29) & 1u) << 9) |
           ((32u * ((subst >> 20) & 0xFu)) & 0x102u) |
           ((16u * ((subst >> 10) & 0xFu)) & 0x082u) |
           ((32u * ((subst >> 18) & 3u)) & 0x042u) |
           ((8u * (subst & 7u)) & 0x022u) |
           ((4u * (sboxHiE & 7u)) & 0x012u) |
           (((subst >> 10) & 1u) << 3) |
           (((subst >> 21) & 1u) << 2) |
           ((subst >> 7) & 1u);
}

/* Subroutine desKeySchedule - Address 0x00000254 */
static s32 desKeySchedule(u32 *roundKeys, u64 key)
{
    u32 keyLo = (u32)key;
    u32 keyHi = (u32)(key >> 32);
    u32 leftPerm = 0, rightPerm = 0;
    u32 bitPos = 57;

    do {
        u32 rotRight = rotr32(rightPerm, 31);
        leftPerm = ((leftPerm << 1) & 0xFFFFFFEFu) | ((rotRight & 1u) << 4);
        u32 keyBit = (bitPos & 0x20u) ? (keyHi >> (bitPos & 0x1Fu)) : (keyLo >> (bitPos & 0x1Fu));
        bitPos = (bitPos - 8 + (((bitPos - 8) & 0x40u) ? 1 : 0)) & 0x3Fu;
        rightPerm = (rotRight & 0xFFFFFFEFu) | ((keyBit & 1u) << 4);
    } while (bitPos != 0);

    u32 swappedLeft = bswap32(leftPerm);
    u32 leftHalf = ((swappedLeft & 0xF000000Fu) | ((swappedLeft & 0x00FFFFFFu) << 4)) >> 4;
    u32 rightHalf = rightPerm >> 4;

    u32 shifts = 0x6AA9AAA5u;
    /* Not cleared per round: the unused top 8 bits of a round key keep bits of the previous one. */
    u32 subkeyLo = keyLo, subkeyHi = keyHi;
    while (shifts != 0) {
        u32 rotAmt = shifts & 3u;
        leftHalf = rotr32((leftHalf & 0x0FFFFFFFu) | ((leftHalf & 0xFFu) << 28), rotAmt);
        rightHalf = rotr32((rightHalf & 0x0FFFFFFFu) | ((rightHalf & 0xFFu) << 28), rotAmt);
        s32 pcIdx = 24;
        while (pcIdx > 0) {
            pcIdx--;
            u16 pair = g_desPc2[pcIdx];
            subkeyLo = (subkeyLo << 1) | ((leftHalf >> (pair >> 8)) & 1u);
            subkeyHi = (subkeyHi << 1) | ((rightHalf >> (pair & 0xFFu)) & 1u);
        }
        roundKeys[0] = subkeyLo;
        roundKeys[1] = subkeyHi;
        roundKeys += 2;
        shifts >>= 2;
    }
    return 0;
}

/* Subroutine sceNpCommerce2_EE7255FE - Address 0x00008220 */
s32 sceNpCommerce2_EE7255FE(s32 unused, u8 *outToken)
{
    union { u8 b[32]; u32 w[8]; } plain;
    u8 intermediate[32];
    char consoleIdStr[80];
    DesContext desCtxFirst, desCtxSecond, desCtxThird;
    u64 tick, accountId;
    s32 ret;
    u32 idx;
    (void)unused;

    for (idx = 0; idx < 8; idx++)
        plain.w[idx] = 0;
    ret = sceRtcGetCurrentTick(&tick);
    if (ret < 0)
        return ret;

    u64 epochMs = (tick - SCE_NP_COMMERCE2_EPOCH_TICK_OFFSET) / 1000ULL;
    plain.w[0] = bswap32((u32)(epochMs >> 32));
    plain.w[1] = bswap32((u32)epochMs);

    if (sceNp_B819A0C8(NULL, NULL, &accountId) < 0)
        accountId = 0;
    plain.w[2] = bswap32((u32)(accountId >> 32));
    plain.w[3] = bswap32((u32)accountId);

    ret = sceNpCore_E7AED5A3(consoleIdStr, 65);
    if (ret < 0)
        return SCE_NP_COMMERCE2_ERROR_CONSOLE_ID;

    for (idx = 0; idx < 16; idx++) {
        u8 hiNib = hexNibble(consoleIdStr[2 * idx]);
        u8 loNib = hexNibble(consoleIdStr[2 * idx + 1]);
        plain.b[16 + idx] = (u8)((hiNib << 4) | loNib);
    }

    desCbcEncrypt32(&desCtxFirst, g_tripleDesKeys[0], g_tripleDesIv, plain.b, outToken);
    desCbcEncrypt32(&desCtxSecond, g_tripleDesKeys[1], g_tripleDesIv, outToken, intermediate);
    desCbcEncrypt32(&desCtxThird, g_tripleDesKeys[2], g_tripleDesIv, intermediate, outToken);

    return ret;
}

/* Subroutine sceNpCommerce2_22CEC5E2 - Address 0x00008750 */
s32 sceNpCommerce2_22CEC5E2(char *out, s32 outSize, u64 val, s32 isDecimal)
{
    (void)outSize;
    if (isDecimal != 1) {
        u32 lo = (u32)val;
        u32 hi = (u32)(val >> 32);
        return sceNetSprintf(
            out, "%02x%02x%02x%02x%02x%02x%02x%02x",
            (hi >> 24) & 0xFFu, (hi >> 16) & 0xFFu, (hi >> 8) & 0xFFu, hi & 0xFFu,
            (lo >> 24) & 0xFFu, (lo >> 16) & 0xFFu, (lo >> 8) & 0xFFu, lo & 0xFFu);
    }

    u64 divisor = 1;
    s32 powIdx;
    for (powIdx = 19; powIdx > 0; powIdx--)
        divisor *= 10ULL;

    s32 started = 0;
    s32 digits = 19;
    u32 acc = 0;
    char *cur = out;

    do {
        u32 quotient = (u32)(val / divisor);
        u32 digit = quotient - acc;
        if (started || digit != 0) {
            *cur++ = (char)(digit + '0');
            started = 1;
        }
        divisor /= 10ULL;
        acc = 10u * (acc + digit);
        digits--;
    } while (digits >= 0);
    *cur = '\0';
    return 0;
}

/* Subroutine desEncryptBlock - Address 0x00009568 */
static u64 desEncryptBlock(const u32 *roundKeys, u64 block)
{
    const u32 *end = roundKeys + 32;
    u64 ip = desInitialPerm((u32)block, (u32)(block >> 32));
    u32 right = (u32)ip;
    u32 left = (u32)(ip >> 32);
    do {
        left ^= desFeistel(right, roundKeys);
        right ^= desFeistel(left, roundKeys + 2);
        roundKeys += 4;
    } while (roundKeys != end);
    return desFinalPerm(left, right);
}
