/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* The HTTP transactions: detection of the gateway, login and logoff. */

#include <common_imp.h>
#include <usersystemlib_kernel.h>
#include <net/lib_http.h>
#include <net/psp_net_error.h>
#include <net/pspnet.h>

#include "pspnet_wispr_int.h"

/* A network errno is returned as an error of the errno facility. */
#define WISPR_ERRNO_ERROR_BASE  0x80010000

/* sceHttp request methods. */
#define WISPR_HTTP_GET          0
#define WISPR_HTTP_POST         1

static s32 g_templateId; // 0x3A10
static s32 g_connectionId; // 0x3A14
static s32 g_requestId; // 0x3A18
static char g_readBuf[256]; // 0x3A1C
static char g_logoffUrls[4][256]; // 0x3B1C, indexed by provider

static s32 wisprHttpReadReply(WisprContext *ctx, s32 requestId, void *buf, SceSize size);

/* Subroutine wisprHttpDetect - Address 0x00000AA0 */
s32 wisprHttpDetect(WisprContext *ctx, s32 *result)
{
    char *url = NULL;
    s32 errorNum;
    u32 detail;
    s32 status = 0;
    char *loginUrl = NULL;
    char *location = NULL;
    u32 locationLen;
    WisprProvider *provider = &g_wisprProviders[ctx->provider];
    s32 ret;

    ret = provider->setupRequest(ctx, g_templateId);
    if (ret < 0)
        goto done;

    ret = provider->getUrl(ctx, &url);
    if (ret < 0)
        goto done;

    ret = sceHttpCreateConnectionWithURL(g_templateId, url, 1);
    if (ret < 0)
        goto done;
    g_connectionId = ret;

    ret = sceHttpCreateRequestWithURL(g_connectionId, WISPR_HTTP_GET, url, 0);
    if (ret < 0)
        goto done;
    g_requestId = ret;

    ret = sceHttpSendRequest(g_requestId, NULL, 0);
    if (ret < 0) {
        if (ret == (s32)SCE_HTTP_ERROR_NETWORK) {
            if (sceHttpGetNetworkErrno(g_requestId, &errorNum) >= 0)
                ret = WISPR_ERRNO_ERROR_BASE | (errorNum & 0xFF);
        } else if (ret == (s32)SCE_HTTP_ERROR_SSL) {
            ret = sceHttpsGetSslError(g_requestId, &errorNum, &detail);
            if (ret >= 0)
                ret = errorNum;
        }
        goto done;
    }

    ret = sceHttpGetStatusCode(g_requestId, &status);
    if (ret < 0)
        goto done;

    ret = provider->checkRedirectStatus(ctx, status, result);
    if (ret < 0)
        goto done;

    if (*result == WISPR_RESULT_CONNECTED) {
        ret = 0;
        goto done;
    }

    ret = wisprHttpReadReply(ctx, g_requestId, g_readBuf, sizeof(g_readBuf));
    if (ret < 0)
        goto done;

    ret = provider->parseRedirect(ctx, g_requestId, result, &loginUrl, &location, &locationLen);
    if (ret < 0)
        goto done;

    if (*result != WISPR_RESULT_CONNECTED) {
        sceNetStrncpy(ctx->info.url, loginUrl, sizeof(ctx->info.url));
        ctx->info.url[sizeof(ctx->info.url) - 1] = '\0';
    } else {
        ret = 0;
        if (location != NULL) {
            if (locationLen > sizeof(ctx->info.url) - 1)
                locationLen = sizeof(ctx->info.url) - 1;
            sceNetStrncpy(ctx->info.url, location, locationLen);
            ctx->info.url[locationLen] = '\0';
        } else {
            sceKernelMemset(ctx->info.url, 0, sizeof(ctx->info.url));
        }
    }

done:
    if (g_requestId > 0) {
        sceHttpDeleteRequest(g_requestId);
        g_requestId = 0;
    }
    if (g_connectionId > 0) {
        sceHttpDeleteConnection(g_connectionId);
        g_connectionId = 0;
    }
    return ret;
}

/* Subroutine wisprHttpLogin - Address 0x00000D40 */
s32 wisprHttpLogin(WisprContext *ctx, s32 *result)
{
    s32 errorNum;
    u32 detail;
    s32 status = 0;
    char *replyMessage = NULL;
    char *url = NULL;
    u32 len;
    char *logoffUrl = NULL;
    s32 providerId = ctx->provider;
    WisprProvider *provider;
    s32 ret;

    ret = SCE_NET_WISPR_ERROR_REQUEST_TOO_LARGE;
    /* The size of the request body; the NULL argument is in the original. */
    if (sceNetStrlen("UserName") + sceNetStrlen("Password") + sceNetStrlen("button") + sceNetStrlen("Login")
        + sceNetStrlen("FNAME") + sceNetStrlen(NULL) + sceNetStrlen("OriginatingServer") + 0x209 > sizeof(ctx->buf))
        goto done;

    provider = &g_wisprProviders[providerId];
    ret = provider->buildLogin(ctx, (char *)ctx->buf, sizeof(ctx->buf));
    if (ret < 0)
        goto done;
    len = ret;

    ret = sceHttpCreateConnectionWithURL(g_templateId, ctx->info.url, 1);
    if (ret < 0)
        goto done;
    g_connectionId = ret;

    ret = sceHttpCreateRequestWithURL(g_connectionId, WISPR_HTTP_POST, ctx->info.url, len);
    if (ret < 0)
        goto done;
    g_requestId = ret;

    ret = sceHttpAddExtraHeader(g_requestId, "Content-Type", "application/x-www-form-urlencoded", 0);
    if (ret < 0)
        goto done;

    ret = sceHttpSendRequest(g_requestId, ctx->buf, len);
    if (ret < 0) {
        if (ret == (s32)SCE_HTTP_ERROR_NETWORK) {
            if (sceHttpGetNetworkErrno(g_requestId, &errorNum) >= 0)
                ret = WISPR_ERRNO_ERROR_BASE | (errorNum & 0xFF);
        } else if (ret == (s32)SCE_HTTP_ERROR_SSL) {
            ret = sceHttpsGetSslError(g_requestId, &errorNum, &detail);
            if (ret >= 0)
                ret = errorNum;
        }
        goto done;
    }

    ret = sceHttpGetStatusCode(g_requestId, &status);
    if (ret < 0)
        goto done;

    ret = provider->checkLoginStatus(ctx, status, result);
    if (ret < 0)
        goto done;

    if (*result == WISPR_RESULT_CONNECTED) {
        ret = 0;
        goto done;
    }

    ret = wisprHttpReadReply(ctx, g_requestId, g_readBuf, sizeof(g_readBuf));
    if (ret < 0)
        goto done;

    ret = provider->parseLoginReply(ctx, g_requestId, result, &ctx->info.responseCode, &replyMessage, &url, &len,
                                    &logoffUrl);
    if (ret < 0)
        goto done;

    if (replyMessage != NULL) {
        sceNetStrncpy(ctx->info.replyMessage, replyMessage, sizeof(ctx->info.replyMessage));
        ctx->info.replyMessage[sizeof(ctx->info.replyMessage) - 1] = '\0';
    } else if (*result == WISPR_RESULT_AUTH_FAILED) {
        sceNetStrncpy(ctx->info.replyMessage, "Authentication Failure.", sizeof(ctx->info.replyMessage));
        ctx->info.replyMessage[sizeof(ctx->info.replyMessage) - 1] = '\0';
    } else {
        sceKernelMemset(ctx->info.replyMessage, 0, sizeof(ctx->info.replyMessage));
    }

    if (url != NULL) {
        if (len > sizeof(ctx->info.url) - 1)
            len = sizeof(ctx->info.url) - 1;
        sceNetStrncpy(ctx->info.url, url, len);
        ctx->info.url[len] = '\0';
    } else {
        sceKernelMemset(ctx->info.url, 0, sizeof(ctx->info.url));
    }

    if (logoffUrl != NULL) {
        sceNetStrncpy(ctx->info.logoffUrl, logoffUrl, sizeof(ctx->info.logoffUrl));
        ctx->info.logoffUrl[sizeof(ctx->info.logoffUrl) - 1] = '\0';
    } else {
        sceKernelMemset(ctx->info.logoffUrl, 0, sizeof(ctx->info.logoffUrl));
    }

done:
    if (g_requestId > 0) {
        sceHttpDeleteRequest(g_requestId);
        g_requestId = 0;
    }
    if (g_connectionId > 0) {
        sceHttpDeleteConnection(g_connectionId);
        g_connectionId = 0;
    }
    return ret;
}

/* Subroutine wisprHttpLogoff - Address 0x000010D8 */
s32 wisprHttpLogoff(WisprContext *ctx, s32 *result __attribute__((unused)))
{
    s32 errorNum;
    u32 detail;
    s32 status = 0;
    s32 providerId = ctx->provider;
    char *url = g_logoffUrls[providerId];
    s32 ret;

    if (sceNetStrlen(url) == 0) {
        ret = SCE_NET_WISPR_ERROR_NO_LOGOFF_URL;
        goto done;
    }

    ret = g_wisprProviders[providerId].setupRequest(ctx, g_templateId);
    if (ret < 0)
        goto done;

    ret = sceHttpCreateConnectionWithURL(g_templateId, url, 1);
    if (ret < 0)
        goto done;
    g_connectionId = ret;

    ret = sceHttpCreateRequestWithURL(g_connectionId, WISPR_HTTP_GET, url, 0);
    if (ret < 0)
        goto done;
    g_requestId = ret;

    ret = sceHttpSendRequest(g_requestId, NULL, 0);
    if (ret < 0) {
        if (ret == (s32)SCE_HTTP_ERROR_NETWORK) {
            if (sceHttpGetNetworkErrno(g_requestId, &errorNum) >= 0)
                ret = WISPR_ERRNO_ERROR_BASE | (errorNum & 0xFF);
        } else if (ret == (s32)SCE_HTTP_ERROR_SSL) {
            ret = sceHttpsGetSslError(g_requestId, &errorNum, &detail);
            if (ret >= 0)
                ret = errorNum;
        }
        goto done;
    }

    ret = sceHttpGetStatusCode(g_requestId, &status);
    if (ret < 0)
        goto done;

    ret = wisprHttpReadReply(ctx, g_requestId, g_readBuf, sizeof(g_readBuf));

done:
    if (g_requestId > 0) {
        sceHttpDeleteRequest(g_requestId);
        g_requestId = 0;
    }
    if (g_connectionId > 0) {
        sceHttpDeleteConnection(g_connectionId);
        g_connectionId = 0;
    }
    return ret;
}

/* Subroutine wisprHttpInit - Address 0x000012A0 */
s32 wisprHttpInit(WisprContext *ctx __attribute__((unused)))
{
    s32 ret;

    sceKernelMemset(g_logoffUrls, 0, sizeof(g_logoffUrls));
    ret = sceHttpCreateTemplate("WISPr/0.1 (PSP (PlayStation Portable); 3.00)", 0, 0);
    if (ret >= 0) {
        g_templateId = ret;
        ret = sceHttpsDisableOption(0x3A);
    }
    return ret;
}

/* Subroutine wisprHttpTerm - Address 0x000012FC */
void wisprHttpTerm(WisprContext *ctx __attribute__((unused)))
{
    if (g_templateId > 0) {
        sceHttpDeleteTemplate(g_templateId);
        g_templateId = 0;
    }
}

/* Subroutine wisprHttpAbort - Address 0x00001334 */
s32 wisprHttpAbort(WisprContext *ctx __attribute__((unused)))
{
    if (g_requestId > 0)
        sceHttpAbortRequest(g_requestId);
    return 0;
}

/* Subroutine wisprHttpReadReply - Address 0x00001364 */
static s32 wisprHttpReadReply(WisprContext *ctx, s32 requestId, void *buf, SceSize size)
{
    s32 errorNum;
    u32 detail;
    s32 isEnd = 0;
    s32 ret;

    ret = wisprXmlInit(ctx->buf, sizeof(ctx->buf));
    if (ret < 0)
        return ret;

    for (;;) {
        ret = sceHttpReadData(requestId, buf, size);
        if (ret == 0)
            isEnd = 1;
        if (ret < 0)
            break;
        /* The parser also gets the final, empty read. */
        ret = wisprXmlParse(buf, ret);
        if (ret < 0)
            return ret;
        if (isEnd == 1)
            return ret;
    }

    if (ret == (s32)SCE_HTTP_ERROR_NETWORK) {
        if (sceHttpGetNetworkErrno(requestId, &errorNum) >= 0)
            ret = WISPR_ERRNO_ERROR_BASE | (errorNum & 0xFF);
    } else if (ret == (s32)SCE_HTTP_ERROR_SSL) {
        ret = sceHttpsGetSslError(requestId, &errorNum, &detail);
        if (ret >= 0)
            ret = errorNum;
    }
    return ret;
}
