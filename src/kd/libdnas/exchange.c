/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* The messages of the exchange: libdnas_core builds and checks them, this file sends and receives them. */

#include "libdnas_int.h"

/* 0x00004074 */
u8 g_dnasBuf[0x400];

/* Subroutine dnasProxyConnect - Address 0x00002DE0 */
s32 dnasProxyConnect(SceDnasLibContext *ctx)
{
    s32 ret;
    s32 total;
    char window[4]; /* the last received bytes, newest first */

    ret = 0;
    total = 0;
    ret = sceDNASCoreMakeProxyRequest();
    if (ret < 0)
        goto out;
    for (;;) {
        ret = sceDNASCoreGetProxyRequest(g_dnasBuf, sizeof(g_dnasBuf));
        if (ret == 0)
            break;
        if (ret < 0)
            goto out;
        ret = sceNetInetSend(ctx->sock, g_dnasBuf, ret, 0);
        if (ret < 0) {
            ret = sceNetInetGetPspError();
            goto out;
        }
    }
    sceKernelMemset(window, 0, sizeof(window));
    /* Read the reply byte by byte, up to the empty line. */
    do {
        ret = sceNetInetRecv(ctx->sock, g_dnasBuf, 1, 0);
        if (ret < 0) {
            ret = sceNetInetGetPspError();
            goto out;
        }
        total += ret;
        ret = sceDNASCoreSetProxyResponse(g_dnasBuf, ret);
        if (ret == 0)
            break;
        if (ret < 0)
            goto out;
        if (window[2] == '\r' && window[1] == '\n' && window[0] == '\r' && (char)g_dnasBuf[0] == '\n') {
            ret = sceDNASCoreSetProxyResponse(NULL, 0);
            if (ret < 0)
                goto out;
            break;
        }
        window[3] = window[2];
        window[2] = window[1];
        window[1] = window[0];
        window[0] = (char)g_dnasBuf[0];
    } while (total < 0x80);
    ret = sceDNASCoreCheckProxyResponse();
    if (ret < 0 && ret == (s32)SCE_DNAS_CORE_ERROR_PROXY_STATUS)
        ret = SCE_DNAS_CORE_ERROR_PROXY_OVERFLOW;
out:
    return ret;
}

/* Subroutine dnasSendConnect - Address 0x00003028 */
s32 dnasSendConnect(SceDnasLibContext *ctx)
{
    s32 ret;

    ret = 0;
    ret = sceDNASCoreMakeConnect();
    if (ret < 0)
        goto error;
    ret = dnasOpenConnection(ctx);
    if (ret < 0)
        goto error;
    for (;;) {
        ret = sceDNASCoreGetConnect(g_dnasBuf, sizeof(g_dnasBuf));
        if (ret == 0)
            break;
        if (ret < 0)
            goto error;
        ret = dnasSslWrite(ctx, g_dnasBuf, ret);
        if (ret < 0)
            goto error;
    }
    return ret;
error:
    dnasCloseSocket(ctx);
    return ret;
}

/* Subroutine dnasRecvChallenge - Address 0x00003118 */
s32 dnasRecvChallenge(SceDnasLibContext *ctx, s32 *redirect)
{
    s32 ret;
    char hostname[0x80];

    ret = 0;
    for (;;) {
        ret = dnasSslRead(ctx, g_dnasBuf, sizeof(g_dnasBuf));
        if (ret < 0)
            goto out;
        ret = sceDNASCoreSetChallenge(g_dnasBuf, ret);
        if (ret == 0)
            break;
        if (ret < 0)
            goto out;
    }
    sceKernelMemset(hostname, 0, sizeof(hostname));
    ret = sceDNASCoreCheckChallenge(hostname);
    /* A host name means the server redirects us, which is accepted once. */
    if (ret >= 0 && hostname[0] != '\0') {
        if (ctx->redirectCount > 0) {
            ret = SCE_DNAS_LIB_ERROR_REDIRECT_TWICE;
        } else {
            *redirect = 1;
            ctx->redirectCount++;
            ctx->isResolved = 0;
            sceKernelMemcpy(ctx->hostname, hostname, sizeof(ctx->hostname));
        }
    }
out:
    dnasCloseSocket(ctx);
    return ret;
}

/* Subroutine dnasSendResponse - Address 0x00003270 */
s32 dnasSendResponse(SceDnasLibContext *ctx)
{
    s32 ret;

    ret = 0;
    ret = sceDNASCoreMakeResponse();
    if (ret < 0)
        goto error;
    ret = dnasOpenConnection(ctx);
    if (ret < 0)
        goto error;
    for (;;) {
        ret = sceDNASCoreGetResponse(g_dnasBuf, sizeof(g_dnasBuf));
        if (ret == 0)
            break;
        if (ret < 0)
            goto error;
        ret = dnasSslWrite(ctx, g_dnasBuf, ret);
        if (ret < 0)
            goto error;
    }
    return ret;
error:
    dnasCloseSocket(ctx);
    return ret;
}

/* Subroutine dnasRecvResult - Address 0x00003360 */
s32 dnasRecvResult(SceDnasLibContext *ctx)
{
    s32 ret;

    ret = 0;
    for (;;) {
        ret = dnasSslRead(ctx, g_dnasBuf, sizeof(g_dnasBuf));
        if (ret < 0)
            goto out;
        ret = sceDNASCoreSetResult(g_dnasBuf, ret);
        if (ret == 0)
            break;
        if (ret < 0)
            goto out;
    }
    ret = sceDNASCoreCheckResult();
out:
    dnasCloseSocket(ctx);
    return ret;
}
