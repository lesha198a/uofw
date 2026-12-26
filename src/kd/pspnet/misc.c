/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * The memory pool, random numbers, time, HMAC-SHA1 and Ethernet address strings.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet), checked against and corrected for the 6.60 module.
 */

#include "pspnet_int.h"

#define PRNG_SIZE           521

static u32 g_prngState[PRNG_SIZE];
static s32 g_prngIdx;

/* One round of the generator. */
static inline void prng_round(void)
{
    s32 i;

    for (i = 0; i < 32; i++)
        g_prngState[i] ^= g_prngState[i + PRNG_SIZE - 32];
    for (i = 32; i < PRNG_SIZE; i++)
        g_prngState[i] ^= g_prngState[i - 32];
}

static inline s32 hex_value(char c)
{
    if ((u8)(c - '0') < 10)
        return c - '0';
    if ((u8)(c - 'A') < 26)
        return c - 'A' + 10;
    if ((u8)(c - 'a') < 26)
        return c - 'a' + 10;
    return 9999999;
}

/* Subroutine net_ifhandle_init - Address 0x00008680 */
s32 net_ifhandle_init(SceUID partId, SceSize poolSize)
{
    s32 ret = sceNetIfhandle_lib_0C391E9F(partId, poolSize);
    if (ret < 0) {
        sceNetIfhandle_lib_29ED84C5();
        return ret;
    }
    return 0;
}

/* Subroutine net_ifhandle_term - Address 0x000086C0 */
s32 net_ifhandle_term(void)
{
    sceNetIfhandle_lib_29ED84C5();
    return 0;
}

/* Subroutine net_prng_seed - Address 0x000086E0 */
void net_prng_seed(u32 seed)
{
    s32 idx, bit;
    u32 word = 0;
    for (idx = 0; idx < 17; idx++) {
        for (bit = 0; bit < 32; bit++) {
            seed = seed * 1566083941u + 1;
            word = (word >> 1) | (seed & 0x80000000u);
        }
        g_prngState[idx] = word;
    }
    g_prngState[16] = (g_prngState[16] << 23) ^ (g_prngState[0] >> 9) ^ g_prngState[15];
    for (idx = 17; idx < 521; idx++)
        g_prngState[idx] = (g_prngState[idx - 17] << 23) ^ (g_prngState[idx - 16] >> 9) ^ g_prngState[idx - 1];
    prng_round();
    prng_round();
    prng_round();
    g_prngIdx = 520;
}

/* Subroutine sceNetRand - Address 0x0000889C */
u32 sceNetRand(void)
{
    if (++g_prngIdx >= 521) {
        prng_round();
        g_prngIdx = 0;
    }
    return g_prngState[g_prngIdx];
}

/* Subroutine sceNetGetSystemClockSec - Address 0x00008924 */
u32 sceNetGetSystemClockSec(void)
{
    SceKernelSysClock clock;
    unsigned int sec, usec;

    sceKernelGetSystemTime(&clock);
    sceKernelSysClock2USec(&clock, &sec, &usec);
    return sec;
}

/* Subroutine sceNetHmacSha1Init - Address 0x00008954 */
s32 sceNetHmacSha1Init(void *ctxPtr, const u8 *key, s32 key_len)
{
    u8 *ctx = ctxPtr;
    u8 k_ipad[65];
    u8 tk[20];
    u8 sha_buf[96];
    s32 idx;

    if (key_len > 64) {
        sceKernelUtilsSha1BlockInit(sha_buf);
        sceKernelUtilsSha1BlockUpdate(sha_buf, key, (u32)key_len);
        sceKernelUtilsSha1BlockResult(sha_buf, tk);
        key = tk;
        key_len = 20;
    }
    sceKernelMemset(k_ipad, 0, 65);
    sceKernelMemset(ctx + 96, 0, 65);
    sceKernelMemcpy(k_ipad, key, (u32)key_len);
    sceKernelMemcpy(ctx + 96, key, (u32)key_len);
    for (idx = 0; idx < 64; idx++) {
        k_ipad[idx] ^= 0x36;
        ctx[96 + idx] ^= 0x5C;
    }
    sceKernelUtilsSha1BlockInit(ctx);
    return sceKernelUtilsSha1BlockUpdate(ctx, k_ipad, 64);
}

/* Subroutine sceNetHmacSha1Transform - Address 0x00008A60 */
s32 sceNetHmacSha1Transform(void *ctx, const void *buf, u32 len)
{
    return sceKernelUtilsSha1BlockUpdate(ctx, buf, len);
}

/* Subroutine sceNetHmacSha1Final - Address 0x00008A7C */
s32 sceNetHmacSha1Final(u8 *digest, void *ctxPtr)
{
    u8 *ctx = ctxPtr;
    u8 inner[20];
    sceKernelUtilsSha1BlockResult(ctx, inner);
    sceKernelUtilsSha1BlockInit(ctx);
    sceKernelUtilsSha1BlockUpdate(ctx, ctx + 96, 64);
    sceKernelUtilsSha1BlockUpdate(ctx, inner, 20);
    return sceKernelUtilsSha1BlockResult(ctx, digest);
}

/* Subroutine sceNetHmacSha1 - Address 0x00008AE8 */
s32 sceNetHmacSha1(const void *buf, u32 buf_len, const u8 *key, s32 key_len, u8 *digest)
{
    u8 ctx[96];
    u8 k_opad[65];
    u8 k_ipad[65];
    u8 tk[20];
    u8 sha_buf[96];
    u8 inner[20];
    s32 idx;

    if (key_len > 64) {
        sceKernelUtilsSha1BlockInit(sha_buf);
        sceKernelUtilsSha1BlockUpdate(sha_buf, key, (u32)key_len);
        sceKernelUtilsSha1BlockResult(sha_buf, tk);
        key = tk;
        key_len = 20;
    }
    sceKernelMemset(k_ipad, 0, 65);
    sceKernelMemset(k_opad, 0, 65);
    sceKernelMemcpy(k_ipad, key, (u32)key_len);
    sceKernelMemcpy(k_opad, key, (u32)key_len);
    for (idx = 0; idx < 64; idx++) {
        k_ipad[idx] ^= 0x36;
        k_opad[idx] ^= 0x5C;
    }
    sceKernelUtilsSha1BlockInit(ctx);
    sceKernelUtilsSha1BlockUpdate(ctx, k_ipad, 64);
    sceKernelUtilsSha1BlockUpdate(ctx, buf, buf_len);
    sceKernelUtilsSha1BlockResult(ctx, inner);
    sceKernelUtilsSha1BlockInit(ctx);
    sceKernelUtilsSha1BlockUpdate(ctx, k_opad, 64);
    sceKernelUtilsSha1BlockUpdate(ctx, inner, 20);
    return sceKernelUtilsSha1BlockResult(ctx, digest);
}

/* Subroutine sceNetEtherNtostr - Address 0x00008C78 */
void sceNetEtherNtostr(const u8 *mac, char *str)
{
    if (mac != NULL && str != NULL) {
        sceNetSprintf(str, "%02x:%02x:%02x:%02x:%02x:%02x",
                            mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    }
}

/* Subroutine sceNetEtherStrton - Address 0x00008CD4 */
void sceNetEtherStrton(const char *str, u8 *mac)
{
    char pair[3];
    s32 idx;
    if (str == NULL || mac == NULL)
        return;
    for (idx = 0; idx < 6; idx++) {
        sceKernelMemcpy(pair, str, 2);
        pair[2] = '\0';
        mac[idx] = (u8)(hex_value(str[0]) * 16 + hex_value(str[1]));
        str += 3;
    }
}

/* Subroutine sceNetGetMallocStat - Address 0x00008DD8 */
s32 sceNetGetMallocStat(SceNetIfMallocStat *stat)
{
    if (_sceKernelCheckThreadStack() < 1008)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    return sceNetGetMallocStatInternal(stat);
}
