/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/net/pspnet_adhoc.h
 *
 * PTP sockets of pspnet_adhoc.prx (sceNetAdhoc), only those uOFW modules use so far.
 */

#ifndef PSPNET_ADHOC_H
#define PSPNET_ADHOC_H

#include <common/types.h>

/* Opens a socket which connects to destAddr:destPort. Returns the socket ID. */
s32 sceNetAdhocPtpOpen(u8 *srcAddr, u16 srcPort, u8 *destAddr, u16 destPort, u32 bufSize, u32 retryDelay,
                       s32 retryCount, s32 flag);
s32 sceNetAdhocPtpConnect(s32 id, u32 timeout, s32 flag);
/* Opens a listening socket. Returns the socket ID. */
s32 sceNetAdhocPtpListen(u8 *srcAddr, u16 srcPort, u32 bufSize, u32 retryDelay, s32 retryCount, s32 backlog,
                         s32 flag);
/* Returns the ID of the accepted socket; addr and port receive the peer's. */
s32 sceNetAdhocPtpAccept(s32 id, u8 *addr, u16 *port, u32 timeout, s32 flag);
s32 sceNetAdhocPtpSend(s32 id, const void *data, s32 *len, u32 timeout, s32 flag);
s32 sceNetAdhocPtpRecv(s32 id, void *data, s32 *len, u32 timeout, s32 flag);
s32 sceNetAdhocPtpFlush(s32 id, u32 timeout, s32 flag);
s32 sceNetAdhocPtpClose(s32 id, s32 flag);
s32 sceNetAdhocSetSocketAlert(s32 id, s32 flag);

#endif /* PSPNET_ADHOC_H */
