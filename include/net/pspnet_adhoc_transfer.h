/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/net/pspnet_adhoc_transfer.h
 *
 * sceNetAdhocTransInt (pspnet_adhoc_transfer_int.prx): sends a block of data over ad hoc. A "parent" (the sender
 * or receiver that waits) and a "child" (which chooses a parent) pair up through adhoc matching and then transfer
 * over a PTP socket. The names of the error codes and of the types are ours.
 */

#ifndef PSPNET_ADHOC_TRANSFER_H
#define PSPNET_ADHOC_TRANSFER_H

#include <common/types.h>
#include <threadman_kernel.h>

#define SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED    0x80411101
#define SCE_NET_ADHOC_TRANSFER_ERROR_ALREADY_INIT       0x80411102
#define SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_ARG        0x80411103
#define SCE_NET_ADHOC_TRANSFER_ERROR_BUSY               0x80411104 /* Still created. */
#define SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED        0x80411105
#define SCE_NET_ADHOC_TRANSFER_ERROR_NO_MEMORY          0x80411106
#define SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE      0x80411107
#define SCE_NET_ADHOC_TRANSFER_ERROR_NOT_ESTABLISHED    0x80411108 /* The reply did not lead to a session. */
#define SCE_NET_ADHOC_TRANSFER_ERROR_REJECTED           0x80411109 /* The request did not lead to a session. */
#define SCE_NET_ADHOC_TRANSFER_ERROR_ABORTED            0x8041110A
#define SCE_NET_ADHOC_TRANSFER_ERROR_SEND_CALLBACK      0x8041110B
#define SCE_NET_ADHOC_TRANSFER_ERROR_RECV_CALLBACK      0x8041110C

/* A requesting child or an advertising parent. The optional data follows the structure when copied out. */
typedef struct SceNetAdhocTransferPeerInfo {
    struct SceNetAdhocTransferPeerInfo *next; // 0
    s32 optLen; // 4
    void *opt; // 8
    u8 addr[6]; // 12
    u8 pad[2]; // 18
} SceNetAdhocTransferPeerInfo;

/* Gives the next block of the data to send: sets *data and *len. */
typedef s32 (*SceNetAdhocTransferSendCallback)(void *arg, void **data, u32 *len);
/* Takes a received block of the data; total is the size of the whole transfer. */
typedef s32 (*SceNetAdhocTransferRecvCallback)(void *arg, u32 total, void *data, s32 len);

s32 sceNetAdhocTransferInitParent(SceSize poolSize);
s32 sceNetAdhocTransferTermParent(void);
s32 sceNetAdhocTransferCreateParent(SceSize optLen, void *opt);
s32 sceNetAdhocTransferDeleteParent(void);
s32 sceNetAdhocTransferStartParent(s32 eventPriority, s32 inputPriority);
s32 sceNetAdhocTransferStopParent(void);
s32 sceNetAdhocTransferGetChildRequest(SceNetAdhocTransferPeerInfo *info);
s32 sceNetAdhocTransferReplySession(u8 *addr, s32 reply);
s32 sceNetAdhocTransferAbortReplySession(void);
s32 sceNetAdhocTransferSendParent(u32 size, void *arg, SceNetAdhocTransferSendCallback callback);
s32 sceNetAdhocTransferRecvParent(void *buf, s32 bufSize, void *arg, SceNetAdhocTransferRecvCallback callback);
s32 sceNetAdhocTransferSocketAbortParent(void);
s32 sceNetAdhocTransferGetMallocStatParent(SceKernelVplInfo *info);

s32 sceNetAdhocTransferInitChild(SceSize poolSize);
s32 sceNetAdhocTransferTermChild(void);
s32 sceNetAdhocTransferCreateChild(SceSize optLen, void *opt);
s32 sceNetAdhocTransferDeleteChild(void);
s32 sceNetAdhocTransferStartChild(s32 eventPriority, s32 inputPriority);
s32 sceNetAdhocTransferStopChild(void);
s32 sceNetAdhocTransferGetParentList(s32 *bufLen, void *buf);
s32 sceNetAdhocTransferRequestSession(u8 *addr);
s32 sceNetAdhocTransferAbortRequestSession(void);
s32 sceNetAdhocTransferSendChild(u32 size, void *arg, SceNetAdhocTransferSendCallback callback);
s32 sceNetAdhocTransferRecvChild(void *buf, s32 bufSize, void *arg, SceNetAdhocTransferRecvCallback callback);
s32 sceNetAdhocTransferSocketAbortChild(void);
s32 sceNetAdhocTransferGetMallocStatChild(SceKernelVplInfo *info);

#endif /* PSPNET_ADHOC_TRANSFER_H */
