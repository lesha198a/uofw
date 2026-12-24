/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/net/pspnet_resolver.h
 *
 * DNS resolver library (pspnet_resolver.prx, library sceNetResolver).
 */

#ifndef PSPNET_RESOLVER_H
#define PSPNET_RESOLVER_H

#include <common/types.h>

/* An IPv4 address in network byte order. */
typedef struct {
    u32 addr;
} SceNetInAddr;

s32 sceNetResolverInit(void);
s32 sceNetResolverTerm(void);
s32 sceNetResolverCreate(s32 *rid, void *buf, SceSize bufLen);
s32 sceNetResolverDelete(s32 rid);
s32 sceNetResolverStop(s32 rid);
s32 sceNetResolverStartNtoA(s32 rid, const char *hostname, SceNetInAddr *addr, u32 timeout, s32 retry);
s32 sceNetResolverStartNtoAAsync(s32 rid, const char *hostname, SceNetInAddr *addr, u32 timeout, s32 retry);
s32 sceNetResolverStartAtoN(s32 rid, const SceNetInAddr *addr, char *hostname, SceSize hostnameLen, u32 timeout,
                            s32 retry);
s32 sceNetResolverStartAtoNAsync(s32 rid, const SceNetInAddr *addr, char *hostname, SceSize hostnameLen, u32 timeout,
                                 s32 retry);

/**
 * Checks an asynchronous request, without blocking (Poll) or until it is done (Wait).
 *
 * @param rid The resolver id.
 * @param result Not used by the 6.60 module (never written).
 *
 * @return 0 if the request is done, 1 if it is still running, otherwise < 0.
 */
s32 sceNetResolverPollAsync(s32 rid, s32 *result);
s32 sceNetResolverWaitAsync(s32 rid, s32 *result);

#endif /* PSPNET_RESOLVER_H */
