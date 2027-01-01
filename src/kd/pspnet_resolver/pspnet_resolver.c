/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * DNS resolver library (user mode): resolves host names to IPv4 addresses and back by querying the DNS servers
 * over UDP, synchronously or asynchronously.
 */

#include <common_imp.h>
#include <threadman_kernel.h>
#include <usersystemlib_kernel.h>
#include <net/psp_net_error.h>
#include <net/pspnet.h>
#include <net/pspnet_inet.h>
#include <net/pspnet_resolver.h>

#include "pspnet_resolver_int.h"

SCE_MODULE_INFO("sceNetResolver_Library", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 2);
SCE_SDK_VERSION(SDK_VERSION);

static s32 g_initialized; // 0x2AC0
static s32 g_lastId; // 0x2AC4
static SceNetResolverCtx *g_ctxList; // 0x2AC8
static u16 g_queryId; // 0x2ACC

static s32 resolverGetAsyncResult(s32 rid, s32 *result, s32 wait);
static s32 resolverCreateCtx(void *buf, SceSize bufLen, s32 *rid);
static s32 resolverDeleteCtx(s32 rid);
static s32 resolverInit(void);
static s32 resolverTerm(void);
static SceNetResolverCtx *resolverFindCtx(s32 rid, SceNetResolverCtx **prev);
static s32 resolverResolve(SceNetResolverCtx *ctx, s32 type, char *name, SceSize nameLen, SceNetInAddr *addr,
                           u32 timeout, s32 retry);
static s32 resolverQueryIdInit(void);
static s32 resolverQueryIdTerm(void);
static s32 dnsBuildQuery(s32 type, const char *name, char *buf, SceSize *size, u16 *id);
static s32 dnsExchange(SceNetResolverCtx *ctx, char *msg, SceSize queryLen, char *name, char *nameEnd, u32 *server,
                       SceNetInAddr *addr, char *host, SceSize hostLen, u32 timeout, u16 id, s32 *done);
static s32 dnsWriteHeader(s32 type, char **cur, char *end, u16 *id);
static s32 dnsWriteName(char **cur, char *end, const char *name);
static s32 dnsSendQuery(SceNetResolverCtx *ctx, const char *msg, SceSize len, u32 *server, u32 timeout);
static s32 dnsRecvReply(SceNetResolverCtx *ctx, char *buf, SceSize *len);
static s32 dnsParseHeader(char **cur, char *end, u16 id, u16 *qdCount, u16 *anCount, s32 *done);
static s32 dnsParseQuestions(char **cur, char *end, char *msg, char *name, char *nameEnd, u16 qdCount);
static s32 dnsParseAnswers(SceNetResolverCtx *ctx, char **cur, char *end, char *msg, char *name, char *nameEnd,
                           SceNetInAddr *addr, char *host, SceSize hostLen, u16 anCount);
static s32 dnsExpandName(char *src, char *srcEnd, char *dst, char **dstEnd, char *msg, char *msgEnd);
static s32 dnsMatchName(char **cur, char *end, char *msg, char *msgEnd, char *name, char *nameEnd, s32 *match);

/* Subroutine sceNetResolverStartNtoA - Address 0x00000000 */
s32 sceNetResolverStartNtoA(s32 rid, const char *hostname, SceNetInAddr *addr, u32 timeout, s32 retry)
{
    SceNetResolverCtx *ctx;
    s32 intr;

    if (_sceKernelCheckThreadStack() < 0x13E0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (rid < 0)
        return SCE_NET_RESOLVER_ERROR_INVALID_ID;
    if (hostname == NULL || addr == NULL)
        return SCE_NET_RESOLVER_ERROR_INVALID_PARAM;
    if (sceNetStrlen(hostname) == 0 || sceNetStrlen(hostname) > 0xFF)
        return SCE_NET_RESOLVER_ERROR_INVALID_HOSTNAME;

    intr = sceKernelCpuSuspendIntr();
    ctx = resolverFindCtx(rid, NULL);
    if (ctx == NULL) {
        sceKernelCpuResumeIntr(intr);
        return SCE_NET_RESOLVER_ERROR_ID_NOT_FOUND;
    }
    if (ctx->flags & RESOLVER_FLAG_BUSY) {
        sceKernelCpuResumeIntr(intr);
        return SCE_NET_RESOLVER_ERROR_BUSY;
    }
    ctx->flags = (ctx->flags | RESOLVER_FLAG_BUSY) & ~RESOLVER_FLAG_ASYNC;
    if (ctx->async != NULL) {
        if (ctx->async->name != NULL)
            sceNetFreeInternal(ctx->async->name);
        sceNetFreeInternal(ctx->async);
        ctx->async = NULL;
    }
    sceKernelCpuResumeIntr(intr);

    return resolverResolve(ctx, RESOLVER_TYPE_NTOA, (char *)hostname, 0, addr, timeout, retry);
}

/* Subroutine sceNetResolverStartNtoAAsync - Address 0x00000180 */
s32 sceNetResolverStartNtoAAsync(s32 rid, const char *hostname, SceNetInAddr *addr, u32 timeout, s32 retry)
{
    SceNetResolverCtx *ctx;
    s32 intr;
    s32 ret = 0;

    if (_sceKernelCheckThreadStack() < 0x13E0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (rid < 0)
        return SCE_NET_RESOLVER_ERROR_INVALID_ID;
    if (hostname == NULL || addr == NULL)
        return SCE_NET_RESOLVER_ERROR_INVALID_PARAM;
    if (sceNetStrlen(hostname) == 0 || sceNetStrlen(hostname) > 0xFF)
        return SCE_NET_RESOLVER_ERROR_INVALID_HOSTNAME;

    intr = sceKernelCpuSuspendIntr();
    ctx = resolverFindCtx(rid, NULL);
    if (ctx == NULL) {
        sceKernelCpuResumeIntr(intr);
        ret = SCE_NET_RESOLVER_ERROR_ID_NOT_FOUND;
    } else if (ctx->flags & RESOLVER_FLAG_BUSY) {
        sceKernelCpuResumeIntr(intr);
        ret = SCE_NET_RESOLVER_ERROR_BUSY;
    } else {
        ctx->flags |= RESOLVER_FLAG_BUSY | RESOLVER_FLAG_ASYNC;
        if (ctx->async == NULL) {
            ctx->async = sceNetMallocInternal(sizeof(SceNetResolverAsync));
            if (ctx->async == NULL) {
                ret = SCE_NET_RESOLVER_ERROR_NO_MEMORY;
                goto end;
            }
        } else if (ctx->async->name != NULL) {
            sceNetFreeInternal(ctx->async->name);
            ctx->async->name = NULL;
        }
        sceKernelMemset(ctx->async, 0, sizeof(SceNetResolverAsync));
        ctx->async->addr.out = addr;
        ctx->async->timeout = timeout;
        ctx->async->retry = retry;
        ctx->async->type = RESOLVER_TYPE_NTOA;
        ctx->async->name = sceNetMallocInternal(sceNetStrlen(hostname) + 1);
        if (ctx->async->name == NULL) {
            sceNetFreeInternal(ctx->async);
            ret = SCE_NET_RESOLVER_ERROR_NO_MEMORY;
            ctx->async = NULL;
        } else
            sceNetStrcpy(ctx->async->name, hostname);
    }

end:
    /* The not found and busy paths resume the interrupts a second time. */
    sceKernelCpuResumeIntr(intr);
    return ret;
}

/* Subroutine sceNetResolverStartAtoN - Address 0x0000036C */
s32 sceNetResolverStartAtoN(s32 rid, const SceNetInAddr *addr, char *hostname, SceSize hostnameLen, u32 timeout,
                            s32 retry)
{
    SceNetResolverCtx *ctx;
    s32 intr;

    if (_sceKernelCheckThreadStack() < 0x13E0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (rid < 0)
        return SCE_NET_RESOLVER_ERROR_INVALID_ID;
    if (hostname == NULL || addr == NULL)
        return SCE_NET_RESOLVER_ERROR_INVALID_PARAM;

    intr = sceKernelCpuSuspendIntr();
    ctx = resolverFindCtx(rid, NULL);
    if (ctx == NULL) {
        sceKernelCpuResumeIntr(intr);
        return SCE_NET_RESOLVER_ERROR_ID_NOT_FOUND;
    }
    if (ctx->flags & RESOLVER_FLAG_BUSY) {
        sceKernelCpuResumeIntr(intr);
        return SCE_NET_RESOLVER_ERROR_BUSY;
    }
    ctx->flags = (ctx->flags | RESOLVER_FLAG_BUSY) & ~RESOLVER_FLAG_ASYNC;
    if (ctx->async != NULL) {
        if (ctx->async->name != NULL)
            sceNetFreeInternal(ctx->async->name);
        sceNetFreeInternal(ctx->async);
        ctx->async = NULL;
    }
    sceKernelCpuResumeIntr(intr);

    return resolverResolve(ctx, RESOLVER_TYPE_ATON, hostname, hostnameLen, (SceNetInAddr *)addr, timeout, retry);
}

/* Subroutine sceNetResolverStartAtoNAsync - Address 0x000004C8 */
s32 sceNetResolverStartAtoNAsync(s32 rid, const SceNetInAddr *addr, char *hostname, SceSize hostnameLen, u32 timeout,
                                 s32 retry)
{
    SceNetResolverCtx *ctx;
    s32 intr;
    s32 ret = 0;

    if (_sceKernelCheckThreadStack() < 0x13E0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (rid < 0)
        return SCE_NET_RESOLVER_ERROR_INVALID_ID;
    if (hostname == NULL || addr == NULL)
        return SCE_NET_RESOLVER_ERROR_INVALID_PARAM;

    intr = sceKernelCpuSuspendIntr();
    ctx = resolverFindCtx(rid, NULL);
    if (ctx == NULL) {
        sceKernelCpuResumeIntr(intr);
        ret = SCE_NET_RESOLVER_ERROR_ID_NOT_FOUND;
    } else if (ctx->flags & RESOLVER_FLAG_BUSY) {
        sceKernelCpuResumeIntr(intr);
        ret = SCE_NET_RESOLVER_ERROR_BUSY;
    } else {
        ctx->flags |= RESOLVER_FLAG_BUSY | RESOLVER_FLAG_ASYNC;
        if (ctx->async == NULL) {
            ctx->async = sceNetMallocInternal(sizeof(SceNetResolverAsync));
            if (ctx->async == NULL) {
                ret = SCE_NET_RESOLVER_ERROR_NO_MEMORY;
                goto end;
            }
        } else if (ctx->async->name != NULL) {
            sceNetFreeInternal(ctx->async->name);
            ctx->async->name = NULL;
        }
        sceKernelMemset(ctx->async, 0, sizeof(SceNetResolverAsync));
        ctx->async->type = RESOLVER_TYPE_ATON;
        ctx->async->timeout = timeout;
        ctx->async->retry = retry;
        sceKernelMemcpy(&ctx->async->addr.in, addr, sizeof(SceNetInAddr));
        ctx->async->host = hostname;
        ctx->async->hostLen = hostnameLen;
    }

end:
    /* The not found and busy paths resume the interrupts a second time. */
    sceKernelCpuResumeIntr(intr);
    return ret;
}

/* Subroutine sceNetResolverStop - Address 0x00000664 */
s32 sceNetResolverStop(s32 rid)
{
    SceNetResolverCtx *ctx;
    s32 intr;
    s32 ret = 0;

    if (_sceKernelCheckThreadStack() < 0x13F0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;

    if (rid < 0)
        ret = SCE_NET_RESOLVER_ERROR_INVALID_ID;
    else {
        intr = sceKernelCpuSuspendIntr();
        ctx = resolverFindCtx(rid, NULL);
        if (ctx == NULL) {
            sceKernelCpuResumeIntr(intr);
            ret = SCE_NET_RESOLVER_ERROR_ID_NOT_FOUND;
        } else if (!(ctx->flags & RESOLVER_FLAG_BUSY)) {
            sceKernelCpuResumeIntr(intr);
            ret = SCE_NET_RESOLVER_ERROR_ALREADY_STOPPED;
        } else {
            ctx->flags |= RESOLVER_FLAG_STOP;
            sceKernelCpuResumeIntr(intr);
            if (ctx->sock >= 0)
                sceNetInetSocketAbort(ctx->sock);
        }
    }
    return ret;
}

/* Subroutine sceNetResolverInit - Address 0x00000740 */
s32 sceNetResolverInit(void)
{
    s32 ret;

    if (_sceKernelCheckThreadStack() < 0x13F0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;

    ret = SCE_ERROR_ALREADY;
    if (g_initialized <= 0) {
        ret = resolverInit();
        if (ret >= 0) {
            g_initialized = 1;
            return 0;
        }
    }
    resolverTerm();
    return ret;
}

/* Subroutine sceNetResolverTerm - Address 0x000007BC */
s32 sceNetResolverTerm(void)
{
    if (_sceKernelCheckThreadStack() < 0x13F0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;

    if (g_initialized != 0) {
        resolverTerm();
        g_initialized = 0;
    }
    return 0;
}

/* Subroutine sceNetResolverCreate - Address 0x00000814 */
s32 sceNetResolverCreate(s32 *rid, void *buf, SceSize bufLen)
{
    if (_sceKernelCheckThreadStack() < 0x13F0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (rid == NULL || buf == NULL)
        return SCE_NET_RESOLVER_ERROR_INVALID_PARAM;
    if (bufLen == 0)
        return SCE_NET_RESOLVER_ERROR_INVALID_BUFLEN;
    return resolverCreateCtx(buf, bufLen, rid);
}

/* Subroutine sceNetResolverDelete - Address 0x000008A4 */
s32 sceNetResolverDelete(s32 rid)
{
    if (_sceKernelCheckThreadStack() < 0x13F0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (rid < 0)
        return SCE_NET_RESOLVER_ERROR_INVALID_ID;
    return resolverDeleteCtx(rid);
}

/* Subroutine sceNetResolverPollAsync - Address 0x000008FC */
s32 sceNetResolverPollAsync(s32 rid, s32 *result)
{
    if (_sceKernelCheckThreadStack() < 0x13E0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (rid < 0)
        return SCE_NET_RESOLVER_ERROR_INVALID_ID;
    return resolverGetAsyncResult(rid, result, 0);
}

/* Subroutine sceNetResolverWaitAsync - Address 0x00000964 */
s32 sceNetResolverWaitAsync(s32 rid, s32 *result)
{
    if (_sceKernelCheckThreadStack() < 0x13E0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (rid < 0)
        return SCE_NET_RESOLVER_ERROR_INVALID_ID;
    return resolverGetAsyncResult(rid, result, 1);
}

/* Subroutine resolverGetAsyncResult - Address 0x000009CC */
static s32 resolverGetAsyncResult(s32 rid, s32 *result, s32 wait)
{
    SceNetResolverCtx *ctx;
    SceNetResolverAsync *async;
    s32 intr;
    s32 ret;
    u32 nonBlock;

    (void)result;

    intr = sceKernelCpuSuspendIntr();
    ctx = resolverFindCtx(rid, NULL);
    if (ctx == NULL) {
        sceKernelCpuResumeIntr(intr);
        return SCE_NET_RESOLVER_ERROR_ID_NOT_FOUND;
    }
    if (!(ctx->flags & RESOLVER_FLAG_ASYNC) || ctx->async == NULL) {
        sceKernelCpuResumeIntr(intr);
        return SCE_NET_RESOLVER_ERROR_NOT_ASYNC;
    }
    if (!(ctx->flags & RESOLVER_FLAG_BUSY)) {
        sceKernelCpuResumeIntr(intr);
        return SCE_NET_RESOLVER_ERROR_NOT_STARTED;
    }
    sceKernelCpuResumeIntr(intr);

    if (wait == 1) {
        if (ctx->sock > 0) {
            nonBlock = 0;
            if (sceNetInetSetsockopt(ctx->sock, 0xFFFF, 0x1009, &nonBlock, sizeof(nonBlock)) < 0)
                return SCE_NET_RESOLVER_ERROR_SOCKET;
            ctx->flags &= ~RESOLVER_FLAG_NONBLOCK;
        } else
            ctx->flags &= ~RESOLVER_FLAG_ASYNC;
    }

    async = ctx->async;
    switch (async->type) {
    case RESOLVER_TYPE_NTOA:
        ret = resolverResolve(ctx, RESOLVER_TYPE_NTOA, async->name, 0, async->addr.out, async->timeout,
                              async->retry);
        break;
    case RESOLVER_TYPE_ATON:
        ret = resolverResolve(ctx, RESOLVER_TYPE_ATON, async->host, async->hostLen, &async->addr.in, async->timeout,
                              async->retry);
        break;
    default:
        ret = SCE_NET_RESOLVER_ERROR_NOT_ASYNC;
        break;
    }

    if (ret > 0)
        ret = 0;
    else if (ret == (s32)SCE_NET_RESOLVER_ERROR_IN_PROGRESS)
        ret = 1;
    return ret;
}

/* Looks a resolver up by id, also returning its predecessor in the list. Inlined in the original. */
static inline SceNetResolverCtx *resolverSearchCtx(s32 rid, SceNetResolverCtx **prev)
{
    SceNetResolverCtx *ctx = g_ctxList;
    SceNetResolverCtx *last = NULL;

    while (ctx != NULL) {
        if (ctx->id == rid)
            break;
        last = ctx;
        ctx = ctx->next;
    }
    if (prev != NULL)
        *prev = last;
    return ctx;
}

/* Gets the next unused resolver id (1 to 32). Inlined in the original. */
static inline s32 resolverAllocId(void)
{
    s32 id;

    id = (g_lastId == 0x20) ? 1 : g_lastId + 1;
    while (id != g_lastId) {
        if (resolverSearchCtx(id, NULL) == NULL) {
            g_lastId = id;
            return id;
        }
        id = (id != 0x20) ? id + 1 : 1;
    }
    return SCE_NET_RESOLVER_ERROR_NO_MORE_ID;
}

/* Subroutine resolverCreateCtx - Address 0x00000B60 */
static s32 resolverCreateCtx(void *buf, SceSize bufLen, s32 *rid)
{
    SceNetResolverCtx *ctx;
    s32 intr;
    s32 id;
    s32 ret = 0;

    ctx = sceNetMallocInternal(sizeof(SceNetResolverCtx));
    if (ctx == NULL)
        return SCE_NET_RESOLVER_ERROR_NO_MEMORY;
    sceKernelMemset(ctx, 0, sizeof(SceNetResolverCtx));

    intr = sceKernelCpuSuspendIntr();
    id = resolverAllocId();
    if (id < 0)
        ret = id;
    else {
        ctx->bufLen = bufLen;
        ctx->next = g_ctxList;
        ctx->id = id;
        ctx->buf = buf;
        g_ctxList = ctx;
        *rid = id;
    }
    sceKernelCpuResumeIntr(intr);

    if (ret < 0)
        sceNetFreeInternal(ctx);
    return ret;
}

/* Subroutine resolverDeleteCtx - Address 0x00000CB4 */
static s32 resolverDeleteCtx(s32 rid)
{
    SceNetResolverCtx *ctx;
    SceNetResolverCtx *prev = NULL;
    s32 intr;
    s32 ret = 0;

    intr = sceKernelCpuSuspendIntr();
    ctx = resolverSearchCtx(rid, &prev);
    if (ctx == NULL)
        ret = SCE_NET_RESOLVER_ERROR_ID_NOT_FOUND;
    else if ((ctx->flags & (RESOLVER_FLAG_BUSY | RESOLVER_FLAG_ASYNC)) == RESOLVER_FLAG_BUSY)
        ret = SCE_NET_RESOLVER_ERROR_BUSY;
    else {
        if (prev == NULL)
            g_ctxList = g_ctxList->next;
        else
            prev->next = ctx->next;
        if (ctx->async != NULL) {
            if (ctx->async->name != NULL)
                sceNetFreeInternal(ctx->async->name);
            sceNetFreeInternal(ctx->async);
        }
        sceNetFreeInternal(ctx);
    }
    sceKernelCpuResumeIntr(intr);
    return ret;
}

/* Subroutine resolverInit - Address 0x00000DC4 */
static s32 resolverInit(void)
{
    s32 ret;

    ret = resolverQueryIdInit();
    if (ret >= 0) {
        g_ctxList = NULL;
        g_lastId = 0;
        return 0;
    }
    resolverQueryIdTerm();
    return ret;
}

/* Subroutine resolverTerm - Address 0x00000E18 */
static s32 resolverTerm(void)
{
    resolverQueryIdTerm();
    return 0;
}

/* Subroutine resolverFindCtx - Address 0x00000E38 */
static SceNetResolverCtx *resolverFindCtx(s32 rid, SceNetResolverCtx **prev)
{
    return resolverSearchCtx(rid, prev);
}

/* Converts an upper case letter to lower case. Inlined in the original. */
static inline s8 resolverToLower(s8 c)
{
    if (sceNetLook_ctype_table(c) & 1)
        return (s8)(c + 0x20);
    return c;
}

/* Subroutine resolverStrncasecmp - Address 0x00000E74 */
static s32 resolverStrncasecmp(const char *s1, const char *s2, SceSize n)
{
    SceSize i = 0;
    s32 ret = 0;

    if (n != 0) {
        do {
            i++;
            if (resolverToLower(*s1) != resolverToLower(*s2++)) {
                ret = 1;
                break;
            }
            if (*s1++ == '\0')
                return 0;
        } while (i < n);
        if (ret > 0)
            ret = (u8)resolverToLower(*s1) - (u8)resolverToLower(s2[-1]);
    }
    return ret;
}

/* Writes a number (0 to 255) in decimal, returns the number of digits. Inlined in the original. */
static inline s32 resolverWriteDecimal(char *dst, u8 value)
{
    s32 len = 0;
    u8 div = 100;
    u32 i;
    u8 digit;

    for (i = 0; i < 3; i++) {
        digit = value / div;
        value %= div;
        if (len != 0 || digit != 0)
            dst[len++] = digit + '0';
        div /= 10;
    }
    if (len == 0) {
        dst[0] = '0';
        len = 1;
    }
    dst[len] = '\0';
    return len;
}

/* Subroutine resolverResolve - Address 0x00000F9C */
static s32 resolverResolve(SceNetResolverCtx *ctx, s32 type, char *name, SceSize nameLen, SceNetInAddr *addr,
                           u32 timeout, s32 retry)
{
    u16 id;
    u32 servers[2];
    SceSize querySize;
    s32 done = 0;
    s32 server = 0;
    SceSize bufLen = ctx->bufLen;
    char *query;    /* the domain name to query */
    char *queryEnd;
    char *msg;      /* the DNS message buffer */
    char *p;
    const u8 *octets;
    u8 octet0, octet1, octet2, octet3;
    SceSize len;
    SceSize offset;
    s32 i;
    s32 ret;
    s32 intr;

    ret = sceNetConfigGetDNS(&servers[0], &servers[1]);
    if (ret < 0)
        goto end;
    if (servers[0] == 0xFFFFFFFF || servers[0] == 0) {
        ret = SCE_NET_RESOLVER_ERROR_NO_DNS_SERVER;
        goto end;
    }

    switch (type) {
    case RESOLVER_TYPE_NTOA:
        len = sceNetStrlen(name);
        if (name[len - 1] == '.') {
            if (len >= bufLen) {
                ret = SCE_NET_RESOLVER_ERROR_NO_SPACE;
                goto end;
            }
            query = ctx->buf;
            sceNetStrncpy(query, name, len - 1);
            msg = query + len;
            bufLen -= len;
            msg[-1] = '\0';
            queryEnd = msg;
        } else {
            msg = ctx->buf;
            queryEnd = name + len + 1;
            query = name;
        }
        break;

    case RESOLVER_TYPE_ATON:
        if (bufLen < 0x1E) {
            ret = SCE_NET_RESOLVER_ERROR_NO_SPACE;
            goto end;
        }
        /* Build "d.c.b.a.in-addr.arpa". */
        p = ctx->buf;
        octets = (const u8 *)addr;
        octet0 = octets[0];
        octet1 = octets[1];
        octet2 = octets[2];
        octet3 = octets[3];

        len = resolverWriteDecimal(p, octet3);
        p += len;
        *p++ = '.';
        offset = len + 1;

        len = resolverWriteDecimal(p, octet2);
        p += len;
        *p++ = '.';
        offset += len + 1;

        len = resolverWriteDecimal(p, octet1);
        p += len;
        *p++ = '.';
        offset += len + 1;

        len = resolverWriteDecimal(p, octet0);
        p += len;
        *p++ = '.';
        offset += len + 1;

        len = sceNetStrlen("in-addr.arpa");
        sceNetStrncpy(p, "in-addr.arpa", len + 1);
        offset += len + 1;

        msg = (char *)ctx->buf + offset;
        bufLen -= offset;
        query = ctx->buf;
        queryEnd = msg;
        break;

    default:
        ret = SCE_NET_RESOLVER_ERROR_INVALID_TYPE;
        goto end;
    }

    i = 0;
    if ((ctx->flags & RESOLVER_FLAG_ASYNC) && ctx->async != NULL) {
        server = ctx->async->curServer;
        i = ctx->async->curRetry;
    }

    for (; i < retry; i++) {
        if ((ctx->flags & RESOLVER_FLAG_ASYNC) && ctx->async != NULL) {
            if (ctx->async->curRetry != i) {
                server = 0;
                ctx->async->state = RESOLVER_STATE_NONE;
                ctx->async->curRetry = i;
                ctx->async->curServer = 0;
            }
        } else
            server = 0;

        while (server < 2 && servers[server] != 0) {
            if ((ctx->flags & RESOLVER_FLAG_ASYNC) && ctx->async != NULL && ctx->async->curServer != server) {
                ctx->async->state = RESOLVER_STATE_NONE;
                ctx->async->curServer = server;
            }
            querySize = bufLen;
            ret = dnsBuildQuery(type, query, msg, &querySize, &id);
            if (ret < 0)
                goto end;
            done = 0;
            ret = dnsExchange(ctx, msg, querySize, query, queryEnd, &servers[server], addr, name, nameLen, timeout,
                              id, &done);
            server++;
            if (done <= 0)
                goto end;
        }
    }

end:
    intr = sceKernelCpuSuspendIntr();
    if (!((ctx->flags & RESOLVER_FLAG_ASYNC) && ctx->async != NULL
          && ret == (s32)SCE_NET_RESOLVER_ERROR_IN_PROGRESS)) {
        ctx->flags &= ~(RESOLVER_FLAG_STOP | RESOLVER_FLAG_BUSY | RESOLVER_FLAG_NONBLOCK);
        if (ctx->async != NULL) {
            if (ctx->async->name != NULL)
                sceNetFreeInternal(ctx->async->name);
            sceKernelMemset(ctx->async, 0, sizeof(SceNetResolverAsync));
        }
    }
    sceKernelCpuResumeIntr(intr);
    return ret;
}

/* Subroutine resolverQueryIdInit - Address 0x000015F4 */
static s32 resolverQueryIdInit(void)
{
    SceKernelSysClock clock;

    sceKernelGetSystemTime(&clock);
    g_queryId = (u16)clock.low ^ (u16)clock.hi ^ sceKernelGetThreadId();
    return 0;
}

/* Subroutine resolverQueryIdTerm - Address 0x00001638 */
static s32 resolverQueryIdTerm(void)
{
    return 0;
}

/* Subroutine dnsBuildQuery - Address 0x00001640 */
static s32 dnsBuildQuery(s32 type, const char *name, char *buf, SceSize *size, u16 *id)
{
    char *cur = buf;
    char *end = buf + *size;
    u16 value;
    s32 ret;

    ret = dnsWriteHeader(type, &cur, end, id);
    if (ret < 0)
        return ret;
    ret = dnsWriteName(&cur, end, name);
    if (ret < 0)
        return ret;
    if (cur + 4 > end)
        return SCE_NET_RESOLVER_ERROR_NO_SPACE;

    switch (type) {
    case RESOLVER_TYPE_NTOA:
        value = pspWsbh(1); /* QTYPE: A */
        break;
    case RESOLVER_TYPE_ATON:
        value = pspWsbh(12); /* QTYPE: PTR */
        break;
    }
    sceKernelMemcpy(cur, &value, sizeof(value));
    cur += sizeof(value);
    value = pspWsbh(1); /* QCLASS: IN */
    sceKernelMemcpy(cur, &value, sizeof(value));
    cur += sizeof(value);
    *size = cur - buf;
    return ret;
}

/* Subroutine dnsExchange - Address 0x00001758 */
static s32 dnsExchange(SceNetResolverCtx *ctx, char *msg, SceSize queryLen, char *name, char *nameEnd, u32 *server,
                       SceNetInAddr *addr, char *host, SceSize hostLen, u32 timeout, u16 id, s32 *done)
{
    char *cur;
    char *end;
    u16 qdCount;
    u16 anCount;
    s32 ret;

    if (!((ctx->flags & RESOLVER_FLAG_ASYNC) && ctx->async != NULL
          && (ctx->async->state == RESOLVER_STATE_SENT || ctx->async->state == RESOLVER_STATE_WAITING))) {
        ret = dnsSendQuery(ctx, msg, queryLen, server, timeout);
        if (ret < 0)
            goto error;
        if ((ctx->flags & RESOLVER_FLAG_ASYNC) && ctx->async != NULL) {
            ctx->async->state = RESOLVER_STATE_SENT;
            ctx->async->queryId = id;
        }
    }
    if ((ctx->flags & RESOLVER_FLAG_ASYNC) && ctx->async != NULL)
        id = ctx->async->queryId;

    /* The reply is received over the query, in the rest of the buffer. */
    queryLen = ctx->bufLen - (msg - (char *)ctx->buf);
    ret = dnsRecvReply(ctx, msg, &queryLen);
    if (ret < 0)
        goto error;

    end = msg + queryLen;
    cur = msg;
    ret = dnsParseHeader(&cur, end, id, &qdCount, &anCount, done);
    if (ret >= 0) {
        ret = dnsParseQuestions(&cur, end, msg, name, nameEnd, qdCount);
        if (ret >= 0)
            ret = dnsParseAnswers(ctx, &cur, end, msg, name, nameEnd, addr, host, hostLen, anCount);
    }
    if (ret == (s32)SCE_NET_RESOLVER_ERROR_INVALID_RESPONSE && cur >= (char *)ctx->buf + ctx->bufLen)
        ret = SCE_NET_RESOLVER_ERROR_NO_SPACE;
    goto close;

error:
    if (ret != (s32)SCE_NET_RESOLVER_ERROR_STOPPED && ret != (s32)SCE_NET_RESOLVER_ERROR_IN_PROGRESS)
        *done = 1;

close:
    if ((ctx->flags & RESOLVER_FLAG_ASYNC) && ctx->async != NULL && !(ctx->flags & RESOLVER_FLAG_NONBLOCK)) {
        ctx->flags &= ~RESOLVER_FLAG_ASYNC;
        if (ctx->async->name != NULL)
            sceNetFreeInternal(ctx->async->name);
        sceNetFreeInternal(ctx->async);
        ctx->async = NULL;
    }
    if (ctx->sock >= 0) {
        if (!((ctx->flags & RESOLVER_FLAG_ASYNC) && ctx->async != NULL
              && ret == (s32)SCE_NET_RESOLVER_ERROR_IN_PROGRESS)) {
            sceNetInetClose(ctx->sock);
            ctx->sock = 0;
        }
    }
    return ret;
}

/* Subroutine dnsWriteHeader - Address 0x00001A28 */
static s32 dnsWriteHeader(s32 type, char **cur, char *end, u16 *id)
{
    SceNetResolverDnsHeader header;
    char *buf = *cur;
    char *next = buf + sizeof(header);
    s32 intr;
    s32 ret = 0;

    (void)type;

    if (next > end)
        ret = SCE_NET_RESOLVER_ERROR_NO_SPACE;
    else {
        sceKernelMemset(&header, 0, sizeof(header));

        intr = sceKernelCpuSuspendIntr();
        *id = g_queryId;
        header.id = g_queryId;
        g_queryId++;
        sceKernelCpuResumeIntr(intr);

        header.qr = 0;
        header.opcode = 0;
        header.aa = 0;
        header.tc = 0;
        header.rd = 1;
        header.ra = 0;
        header.qdCount = pspWsbh(1);
        sceKernelMemcpy(buf, &header, sizeof(header));
        *cur = next;
    }
    return ret;
}

/* Subroutine dnsWriteName - Address 0x00001B10 */
static s32 dnsWriteName(char **cur, char *end, const char *name)
{
    char *p = *cur;
    char *dot;
    s32 last = 0;
    s32 ret = 0;
    u8 len;

    do {
        dot = sceNetStrchr(name, '.');
        if (dot == NULL) {
            last = 1;
            dot = sceNetStrchr(name, '\0');
        }
        len = dot - name;
        if (p + len + 1 > end)
            return SCE_NET_RESOLVER_ERROR_NO_SPACE;
        sceKernelMemcpy(p, &len, 1);
        p++;
        sceKernelMemcpy(p, name, len);
        p += len;
        name += len + 1;
    } while (!last);

    if (p + 1 > end)
        return SCE_NET_RESOLVER_ERROR_NO_SPACE;
    *p = '\0';
    *cur = p + 1;
    return ret;
}

/* Subroutine dnsSendQuery - Address 0x00001C14 */
static s32 dnsSendQuery(SceNetResolverCtx *ctx, const char *msg, SceSize len, u32 *server, u32 timeout)
{
    struct {
        u8 len;
        u8 family;
        u16 port;
        u32 addr;
        u8 zero[8];
    } sockAddr;
    u32 nonBlock;
    s32 sock;
    s32 ret;

    if (ctx->flags & RESOLVER_FLAG_STOP) {
        ret = SCE_NET_RESOLVER_ERROR_STOPPED;
        goto close;
    }

    sock = sceNetInetSocket(2, 2, 0); /* AF_INET, SOCK_DGRAM */
    if (sock < 0)
        goto error;
    ctx->sock = sock;

    if ((ctx->flags & RESOLVER_FLAG_ASYNC) && ctx->async != NULL) {
        nonBlock = 1;
        /* SOL_SOCKET, SO_NONBLOCK */
        if (sceNetInetSetsockopt(sock, 0xFFFF, 0x1009, &nonBlock, sizeof(nonBlock)) < 0)
            goto error;
        ctx->flags |= RESOLVER_FLAG_NONBLOCK;
    } else
        ctx->flags &= ~RESOLVER_FLAG_NONBLOCK;

    /* SOL_SOCKET, SO_RCVTIMEO */
    if (sceNetInetSetsockopt(ctx->sock, 0xFFFF, 0x1006, &timeout, sizeof(timeout)) < 0)
        goto error;

    sceKernelMemset(&sockAddr, 0, sizeof(sockAddr));
    sockAddr.addr = *server;
    sockAddr.family = 2; /* AF_INET */
    sockAddr.port = pspWsbh(53);
    sockAddr.len = sizeof(sockAddr);
    ret = sceNetInetSendto(ctx->sock, msg, len, 0, &sockAddr, sizeof(sockAddr));
    if (ret >= 0)
        return ret;

error:
    ret = SCE_NET_RESOLVER_ERROR_SOCKET;

close:
    if (ctx->sock >= 0) {
        if (!((ctx->flags & RESOLVER_FLAG_ASYNC) && ctx->async != NULL
              && ret == (s32)SCE_NET_RESOLVER_ERROR_IN_PROGRESS)) {
            sceNetInetClose(ctx->sock);
            ctx->sock = 0;
        }
    }
    return ret;
}

/* Subroutine dnsRecvReply - Address 0x00001DB8 */
static s32 dnsRecvReply(SceNetResolverCtx *ctx, char *buf, SceSize *len)
{
    u8 from[16];
    u32 time; /* the elapsed, then the remaining time */
    u32 fromLen;
    u32 now;
    s32 err;
    s32 ret = SCE_NET_RESOLVER_ERROR_STOPPED;

    if (ctx->flags & RESOLVER_FLAG_STOP)
        goto end;

    if ((ctx->flags & RESOLVER_FLAG_ASYNC) && ctx->async != NULL && ctx->async->state == RESOLVER_STATE_WAITING) {
        now = sceKernelGetSystemTimeLow();
        if (now > ctx->async->startTime)
            time = now - ctx->async->startTime;
        else
            time = now - ctx->async->startTime - 1;
        if (time > ctx->async->timeout) {
            ret = SCE_NET_RESOLVER_ERROR_TIMEOUT;
            goto end;
        }
    }

    /* As in the original, the elapsed time is not set here if the state is not WAITING. */
    if ((ctx->flags & RESOLVER_FLAG_ASYNC) && ctx->async != NULL && !(ctx->flags & RESOLVER_FLAG_NONBLOCK)) {
        time = ctx->async->timeout - time;
        sceNetInetSetsockopt(ctx->sock, 0xFFFF, 0x1006, &time, sizeof(time));
    }

    ret = sceNetInetRecvfrom(ctx->sock, buf, *len, 0, from, &fromLen);
    if (ret < 0) {
        err = sceNetInetGetErrno();
        if (err == 4) { /* EINTR */
            ret = SCE_NET_RESOLVER_ERROR_STOPPED;
        } else {
            ret = SCE_NET_RESOLVER_ERROR_SOCKET;
            if (err == 11) { /* EAGAIN */
                if ((ctx->flags & RESOLVER_FLAG_ASYNC) && ctx->async != NULL
                    && (ctx->flags & RESOLVER_FLAG_NONBLOCK)) {
                    ret = SCE_NET_RESOLVER_ERROR_IN_PROGRESS;
                    if (ctx->async->state == RESOLVER_STATE_SENT) {
                        ctx->async->state = RESOLVER_STATE_WAITING;
                        ctx->async->startTime = sceKernelGetSystemTimeLow();
                    }
                } else {
                    ret = SCE_NET_RESOLVER_ERROR_TIMEOUT;
                }
            }
        }
    } else {
        *len = ret;
    }
end:
    return ret;
}

/* Subroutine dnsParseHeader - Address 0x00001F74 */
static s32 dnsParseHeader(char **cur, char *end, u16 id, u16 *qdCount, u16 *anCount, s32 *done)
{
    SceNetResolverDnsHeader header;
    char *buf = *cur;
    char *next = buf + sizeof(header);
    s32 ret = 0;

    if (next > end)
        ret = SCE_NET_RESOLVER_ERROR_INVALID_RESPONSE;
    else {
        sceKernelMemcpy(&header, buf, sizeof(header));
        if (header.id != id) {
            ret = SCE_NET_RESOLVER_ERROR_TIMEOUT;
            *done = 1;
        } else if (header.qr != 1 || header.opcode != 0 || (u16)pspWsbh(header.qdCount) != 1)
            ret = SCE_NET_RESOLVER_ERROR_INVALID_RESPONSE;
        else if (header.rcode == 0) {
            *qdCount = 1;
            *anCount = pspWsbh(header.anCount);
        } else {
            switch (header.rcode) {
            case 1:
                ret = SCE_NET_RESOLVER_ERROR_FORMAT;
                break;
            case 2:
                ret = SCE_NET_RESOLVER_ERROR_SERVER_FAILURE;
                *done = 1;
                break;
            case 3:
                ret = SCE_NET_RESOLVER_ERROR_NO_HOST;
                break;
            case 4:
                ret = SCE_NET_RESOLVER_ERROR_NOT_IMPLEMENTED;
                break;
            case 5:
                ret = SCE_NET_RESOLVER_ERROR_REFUSED;
                break;
            case 0:
            default:
                ret = SCE_NET_RESOLVER_ERROR_INVALID_RESPONSE;
                break;
            }
        }
    }
    *cur = next;
    return ret;
}

/* Subroutine dnsParseQuestions - Address 0x000020D0 */
static s32 dnsParseQuestions(char **cur, char *end, char *msg, char *name, char *nameEnd, u16 qdCount)
{
    char *p = *cur;
    s32 match; /* as in the original, not set when qdCount is 0 */
    s32 i;
    s32 ret = 0;

    for (i = 0; i < qdCount; i++) {
        ret = dnsMatchName(&p, end, msg, end, name, nameEnd, &match);
        if (ret < 0)
            goto out;
        p += 4; /* QTYPE, QCLASS */
        if (p > end) {
            ret = SCE_NET_RESOLVER_ERROR_INVALID_RESPONSE;
            goto out;
        }
    }
    if (!match)
        ret = SCE_NET_RESOLVER_ERROR_INVALID_RESPONSE;

out:
    *cur = p;
    return ret;
}

/* Subroutine dnsParseAnswers - Address 0x000021C0 */
static s32 dnsParseAnswers(SceNetResolverCtx *ctx, char **cur, char *end, char *msg, char *name, char *nameEnd,
                           SceNetInAddr *addr, char *host, SceSize hostLen, u16 anCount)
{
    char *next = *cur;
    char *p = *cur;
    char *expandEnd;
    char *hostEnd;
    s32 match = 0;
    s32 found = 0;
    s32 i;
    s32 ret;
    u16 value;
    u16 type;
    u16 class;
    u16 length;

    for (i = 0; i < anCount; i++) {
        p = next;
        ret = dnsMatchName(&p, end, msg, end, name, nameEnd, &match);
        if (ret < 0)
            goto out;
        next = p + 10; /* TYPE, CLASS, TTL, RDLENGTH */
        if (next > end) {
            ret = SCE_NET_RESOLVER_ERROR_INVALID_RESPONSE;
            goto out;
        }
        sceKernelMemcpy(&value, p, sizeof(value));
        p += 2;
        type = pspWsbh(value);
        sceKernelMemcpy(&value, p, sizeof(value));
        p += 6;
        class = pspWsbh(value);
        sceKernelMemcpy(&value, p, sizeof(value));
        length = pspWsbh(value);
        p += 2;
        next = p + length;
        if (next > end) {
            ret = SCE_NET_RESOLVER_ERROR_INVALID_RESPONSE;
            goto out;
        }

        if (match && class == 1) { /* IN */
            if (type == 5) { /* CNAME: go on with the canonical name, expanded after the message */
                expandEnd = (char *)ctx->buf + ctx->bufLen;
                ret = dnsExpandName(p, end, end, &expandEnd, msg, end);
                if (ret < 0)
                    goto out;
                name = end;
                nameEnd = expandEnd;
            } else if (type == 1) { /* A */
                if (length != 4) {
                    ret = SCE_NET_RESOLVER_ERROR_INVALID_RESPONSE;
                    goto out;
                }
                sceKernelMemcpy(addr, p, sizeof(SceNetInAddr));
                found = 1;
                break;
            } else if (type == 12) { /* PTR */
                hostEnd = host + hostLen;
                ret = dnsExpandName(p, end, host, &hostEnd, msg, end);
                found = 1;
                break;
            }
        }
    }
    if (!found)
        ret = SCE_NET_RESOLVER_ERROR_NO_RECORD;

out:
    *cur = next;
    return ret;
}

/* Subroutine dnsExpandName - Address 0x00002418 */
static s32 dnsExpandName(char *src, char *srcEnd, char *dst, char **dstEnd, char *msg, char *msgEnd)
{
    s32 count = 0; /* bytes read, to stop compression pointer loops */
    s32 ret = 0;
    char *next;
    char *newDst;
    u8 c;

    for (;;) {
        next = src + 1;
        if (next > srcEnd)
            return SCE_NET_RESOLVER_ERROR_INVALID_RESPONSE;
        sceKernelMemcpy(&c, src, 1);

        switch (c & 0xC0) {
        case 0xC0: /* compression pointer */
            if (src + 2 > srcEnd)
                return SCE_NET_RESOLVER_ERROR_INVALID_RESPONSE;
            count += 2;
            src = msg + (((src[0] & 0x3F) << 8) | (u8)src[1]);
            if (count >= msgEnd - msg)
                return SCE_NET_RESOLVER_ERROR_INVALID_RESPONSE;
            break;

        /* Probably meant to be binary 10 and 01: these values can't happen after the mask. */
        case 0x10:
        case 0x01:
            return SCE_NET_RESOLVER_ERROR_INVALID_RESPONSE;

        default: /* label */
            if (c == 0) {
                dst[-1] = '\0';
                *dstEnd = dst;
                return ret;
            }
            src = next;
            next += c;
            if (next > srcEnd)
                return SCE_NET_RESOLVER_ERROR_INVALID_RESPONSE;
            count++;
            newDst = dst + c + 1;
            if (newDst > *dstEnd)
                return SCE_NET_RESOLVER_ERROR_NO_SPACE;
            sceKernelMemcpy(dst, src, c);
            dst[c] = '.';
            count += next - src;
            src = next;
            dst = newDst;
            break;
        }
    }
}

/* Subroutine dnsMatchName - Address 0x000025A4 */
static s32 dnsMatchName(char **cur, char *end, char *msg, char *msgEnd, char *name, char *nameEnd, s32 *match)
{
    char *saved = NULL; /* where to go on in the message, after the first compression pointer */
    s32 count = 0;
    s32 ret = 0;
    char *p;
    char *next;
    char *nameNext;
    u8 c;

    *match = 1;
    p = *cur;

    for (;;) {
        next = p + 1;
        if (next > end)
            goto invalid;
        sceKernelMemcpy(&c, p, 1);

        switch (c & 0xC0) {
        case 0xC0: /* compression pointer */
            if (p + 2 > end)
                goto invalid;
            count += 2;
            if (count >= msgEnd - msg)
                goto invalid;
            if (saved == NULL)
                saved = p + 2;
            p = msg + (((p[0] & 0x3F) << 8) | (u8)p[1]);
            break;

        /* Probably meant to be binary 10 and 01: these values can't happen after the mask. */
        case 0x10:
        case 0x01:
            goto invalid;

        default: /* label */
            if (c == 0) {
                p = next;
                if (name[-1] != '\0')
                    *match = 0;
                goto out;
            }
            p = next;
            next += c;
            if (next > end)
                goto invalid;
            count++;
            if (*match == 1) {
                nameNext = name + c + 1;
                if (nameNext > nameEnd)
                    *match = 0;
                else if (resolverStrncasecmp(name, p, c) != 0)
                    *match = 0;
                else if (name[c] == '.' || name[c] == '\0')
                    name = nameNext;
                else
                    *match = 0;
            }
            count += next - p;
            p = next;
            break;
        }
    }

invalid:
    ret = SCE_NET_RESOLVER_ERROR_INVALID_RESPONSE;

out:
    *cur = (saved != NULL) ? saved : next;
    return ret;
}
