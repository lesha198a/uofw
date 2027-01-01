/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Proxy settings, TCP connection and SSL session. */

#include "libdnas_int.h"

/* sceNetApctlGetInfo() codes */
#define DNAS_APCTL_INFO_USE_PROXY       13
#define DNAS_APCTL_INFO_PROXY_URL       14
#define DNAS_APCTL_INFO_PROXY_PORT      15

/* sceNetInetGetPspError() value of errno 111 (connection refused), not named in common/errors.h */
#define DNAS_ERRNO_CONNECTION_REFUSED   0x8001006F

/* 0x00003D5C */
u8 g_dnasResolverBuf[0x300];

/* Subroutine dnasGetProxyConfig - Address 0x000011B4 */
s32 dnasGetProxyConfig(SceDnasLibContext *ctx)
{
    s32 ret = 0;
    union {
        u32 useProxy;
        char url[0x80];
        u16 port;
    } info;

    ret = sceNetApctlGetInfo(DNAS_APCTL_INFO_USE_PROXY, &info);
    if (ret < 0)
        return ret;

    if (info.useProxy == 0) {
        ctx->useProxy = 0;
        return 0;
    }

    ret = sceNetApctlGetInfo(DNAS_APCTL_INFO_PROXY_URL, &info);
    if (ret < 0)
        return ret;

    sceKernelMemcpy(ctx->hostname, info.url, 0x80);

    ret = sceNetApctlGetInfo(DNAS_APCTL_INFO_PROXY_PORT, &info);
    if (ret < 0)
        return ret;

    ctx->port = info.port;
    ctx->useProxy = 1;
    return 1;
}

/* Subroutine dnasConnect - Address 0x000012E4 */
s32 dnasConnect(SceDnasLibContext *ctx)
{
    s32 ret = 0;
    s32 i;
    u32 addr;
    s32 request;

    if (ctx->sock > 0) {
        ret = SCE_DNAS_LIB_ERROR_ALREADY_CONNECTED;
        goto end;
    }

    if (ctx->isResolved == 0) {
        addr = sceNetInetInetAddr(ctx->hostname);
        if (addr != 0xFFFFFFFF) {
            ctx->addr.addr = addr;
        } else {
            ret = sceNetResolverCreate(&ctx->resolverId, g_dnasResolverBuf, sizeof(g_dnasResolverBuf));
            if (ret < 0)
                goto end;

            ret = dnasPollStop(ctx, &request, 0);
            if (ret < 0) {
                sceNetResolverDelete(ctx->resolverId);
                ctx->resolverId = -1;
                goto end;
            }
            if (request == DNAS_LIB_CMD_TERM || request == DNAS_LIB_CMD_STOP) {
                ret = SCE_DNAS_LIB_ERROR_STOPPED;
                sceNetResolverDelete(ctx->resolverId);
                ctx->resolverId = -1;
                goto end;
            }

            /* 0xB2 is ctx->addr.addr, which is not aligned. */
            ret = sceNetResolverStartNtoA(ctx->resolverId, ctx->hostname, (SceNetInAddr *)((u32)ctx + 0xB2),
                                          3000000, 5);
            if (ret < 0) {
                sceNetResolverDelete(ctx->resolverId);
                ctx->resolverId = -1;
                goto end;
            }
            sceNetResolverDelete(ctx->resolverId);
            ctx->resolverId = -1;
        }
        ctx->addr.family = 2;
        ctx->addr.port = dnasHtons(ctx->port);
        ctx->isResolved = 1;
    }

    for (i = 0; i < 5; i++) {
        ctx->sock = sceNetInetSocket(2, 1, 0);
        if (ctx->sock <= 0) {
            ret = ctx->sock;
            break;
        }

        ret = dnasPollStop(ctx, &request, 0);
        if (ret < 0) {
            dnasCloseSocket(ctx);
            break;
        }
        if (request == DNAS_LIB_CMD_TERM || request == DNAS_LIB_CMD_STOP) {
            ret = SCE_DNAS_LIB_ERROR_STOPPED;
            dnasCloseSocket(ctx);
            break;
        }

        ret = sceNetInetConnect(ctx->sock, (const struct sockaddr *)&ctx->addr, sizeof(ctx->addr));
        if (ret == 0)
            return 0;

        ret = sceNetInetGetPspError();
        if (ret != (s32)DNAS_ERRNO_CONNECTION_REFUSED) {
            dnasCloseSocket(ctx);
            break;
        }
        dnasCloseSocket(ctx);
    }

end:
    ctx->isResolved = 0;
    return ret;
}

/* Subroutine dnasHtons - Address 0x000016CC */
u16 dnasHtons(u16 value)
{
    return __builtin_allegrex_wsbh(value);
}

/* Subroutine dnasSslWrite - Address 0x00001700 */
s32 dnasSslWrite(SceDnasLibContext *ctx, const void *buf, SceSize len)
{
    s32 ret = 0;
    s32 err;

    ctx->sslError = 0;
    ret = SSL_write(ctx->ssl, buf, len);
    err = SSL_get_error(ctx->ssl, ret);
    switch (err) {
    case 1: /* SSL_ERROR_SSL */
        if (ctx->sslError != 0)
            ret = ctx->sslError;
        else
            ret = SCE_DNAS_LIB_ERROR_SSL;
        break;
    case 2: /* SSL_ERROR_WANT_READ */
    case 3: /* SSL_ERROR_WANT_WRITE */
        break;
    case 5: /* SSL_ERROR_SYSCALL */
        if (ctx->sslError != 0)
            ret = ctx->sslError;
        else
            ret = SCE_DNAS_LIB_ERROR_SSL_SYSCALL;
        break;
    }
    return ret;
}

/* Subroutine dnasSslRead - Address 0x00001844 */
s32 dnasSslRead(SceDnasLibContext *ctx, void *buf, SceSize len)
{
    s32 ret = 0;
    s32 err;

    ctx->sslError = 0;
    ret = SSL_read(ctx->ssl, buf, len);
    err = SSL_get_error(ctx->ssl, ret);
    switch (err) {
    case 1: /* SSL_ERROR_SSL */
        if (ctx->sslError != 0)
            ret = ctx->sslError;
        else
            ret = SCE_DNAS_LIB_ERROR_SSL;
        break;
    }
    return ret;
}

/* Subroutine dnasSslClose - Address 0x00001910 */
s32 dnasSslClose(SceDnasLibContext *ctx)
{
    if (ctx->ssl != NULL) {
        SSL_shutdown(ctx->ssl);
        SSL_clear(ctx->ssl);
        SSL_set_session(ctx->ssl, NULL);
        SSL_set_bio(ctx->ssl, NULL, NULL);
        SSL_free(ctx->ssl);
        ctx->ssl = NULL;
    }
    if (ctx->sslSession != NULL) {
        SSL_SESSION_free(ctx->sslSession);
        ctx->sslSession = NULL;
    }
    return 0;
}

/* Subroutine dnasSslSaveSession - Address 0x000019F4 */
void dnasSslSaveSession(SceDnasLibContext *ctx)
{
    if (ctx->ssl != NULL) {
        if (ctx->sslSession != NULL) {
            SSL_SESSION_free(ctx->sslSession);
            ctx->sslSession = NULL;
        }
        ctx->sslSession = SSL_get_session(ctx->ssl);
        if (ctx->sslSession != NULL)
            SSL_SESSION_reference_inc(ctx->sslSession);
    }
}

/* Subroutine dnasSslAttach - Address 0x00001AA0 */
s32 dnasSslAttach(SceDnasLibContext *ctx)
{
    s32 ret = 0;
    void *bio;

    if (ctx->ssl != NULL && ctx->sslSession != NULL) {
        ret = SSL_set_session(ctx->ssl, ctx->sslSession);
        if (ret != 1) {
            dnasSslClose(ctx);
            ctx->ssl = SSL_new(ctx->sslCtx);
            if (ctx->ssl == NULL) {
                ret = SCE_DNAS_LIB_ERROR_OUT_OF_MEMORY;
                goto error;
            }
        }
    } else {
        dnasSslClose(ctx);
        ctx->ssl = SSL_new(ctx->sslCtx);
        if (ctx->ssl == NULL) {
            ret = SCE_DNAS_LIB_ERROR_OUT_OF_MEMORY;
            goto error;
        }
    }

    bio = BIO_new_socket(ctx->sock, 0);
    if (bio == NULL) {
        ret = SCE_DNAS_LIB_ERROR_OUT_OF_MEMORY;
        goto error;
    }
    SSL_set_bio(ctx->ssl, bio, bio);
    SSL_set_connect_state(ctx->ssl);
    return ret;

error:
    if (ctx->ssl != NULL)
        dnasSslClose(ctx);
    return ret;
}

/* Subroutine dnasOpenConnection - Address 0x00001C68 */
s32 dnasOpenConnection(SceDnasLibContext *ctx)
{
    s32 ret;

    ret = dnasGetProxyConfig(ctx);
    if (ret < 0)
        goto error;

    if (ctx->useProxy == 0) {
        ctx->port = 443;
        ret = sceDNASCoreGetHostname(ctx->hostname);
        if (ret < 0)
            goto error;
    }

    ret = dnasConnect(ctx);
    if (ret < 0)
        goto error;

    if (ctx->useProxy != 0) {
        ret = dnasProxyConnect(ctx);
        if (ret < 0)
            goto error;
    }

    ret = dnasSslAttach(ctx);
    if (ret < 0)
        goto error;
    return ret;

error:
    dnasCloseSocket(ctx);
    return ret;
}

/* Subroutine dnasCloseSocket - Address 0x00001D7C */
s32 dnasCloseSocket(SceDnasLibContext *ctx)
{
    s32 ret = 0;

    if (ctx->sock >= 0) {
        ret = sceNetInetClose(ctx->sock);
        ctx->sock = -1;
    }
    return ret;
}
