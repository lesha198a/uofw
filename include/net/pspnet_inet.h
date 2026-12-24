/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/net/pspnet_inet.h
 *
 * Functions of pspnet_inet.prx (sceNetInet, sceNetInet_lib), only those uOFW modules use so far.
 */

#ifndef PSPNET_INET_H
#define PSPNET_INET_H

#include <common/types.h>

/* sceNetInet */

s32 sceNetInetSocket(s32 domain, s32 type, s32 protocol);
s32 sceNetInetClose(s32 s);
s32 sceNetInetSocketAbort(s32 s);
s32 sceNetInetSetsockopt(s32 s, s32 level, s32 optName, const void *optVal, u32 optLen);
s32 sceNetInetSendto(s32 s, const void *buf, SceSize len, s32 flags, const void *to, u32 toLen);
s32 sceNetInetRecvfrom(s32 s, void *buf, SceSize len, s32 flags, void *from, u32 *fromLen);
s32 sceNetInetGetErrno(void);

/* sceNetInet_lib */

/**
 * Gets the addresses of the two DNS servers (unknown name). Either pointer may be NULL.
 *
 * @return Always 0.
 */
s32 sceNetInet_lib_AC9D90A5(u32 *primary, u32 *secondary);

#endif /* PSPNET_INET_H */
