/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/net/pspnet_adhoc_matching.h
 *
 * pspnet_adhoc_matching.prx (sceNetAdhocMatching), only what uOFW modules use so far.
 */

#ifndef PSPNET_ADHOC_MATCHING_H
#define PSPNET_ADHOC_MATCHING_H

#include <common/types.h>

/* Error codes (only those uOFW modules test for so far). */
#define SCE_NET_ADHOC_MATCHING_ERROR_UNKNOWN_TARGET     0x8041080C
#define SCE_NET_ADHOC_MATCHING_ERROR_TARGET_NOT_READY   0x8041080D

#define SCE_NET_ADHOC_MATCHING_MODE_PARENT          1
#define SCE_NET_ADHOC_MATCHING_MODE_CHILD           2

/* Events passed to the handler. */
#define SCE_NET_ADHOC_MATCHING_EVENT_HELLO          1
#define SCE_NET_ADHOC_MATCHING_EVENT_REQUEST        2
#define SCE_NET_ADHOC_MATCHING_EVENT_LEAVE          3
#define SCE_NET_ADHOC_MATCHING_EVENT_DENY           4
#define SCE_NET_ADHOC_MATCHING_EVENT_CANCEL         5
#define SCE_NET_ADHOC_MATCHING_EVENT_ACCEPT         6
#define SCE_NET_ADHOC_MATCHING_EVENT_ESTABLISHED    7
#define SCE_NET_ADHOC_MATCHING_EVENT_TIMEOUT        8
#define SCE_NET_ADHOC_MATCHING_EVENT_ERROR          9
#define SCE_NET_ADHOC_MATCHING_EVENT_BYE            10

typedef void (*SceNetAdhocMatchingHandler)(s32 id, s32 event, u8 *addr, s32 optLen, void *opt);

/* Returns the matching ID. */
s32 sceNetAdhocMatchingCreate(s32 mode, s32 maxNum, u16 port, s32 rxBufSize, u32 helloInterval,
                              u32 keepAliveInterval, s32 initCount, u32 rexmtInterval,
                              SceNetAdhocMatchingHandler handler);
s32 sceNetAdhocMatchingDelete(s32 id);
s32 sceNetAdhocMatchingStart(s32 id, s32 eventPriority, s32 eventStackSize, s32 inputPriority, s32 inputStackSize,
                             s32 optLen, void *opt);
s32 sceNetAdhocMatchingStop(s32 id);
s32 sceNetAdhocMatchingSelectTarget(s32 id, u8 *addr, s32 optLen, void *opt);
s32 sceNetAdhocMatchingCancelTarget(s32 id, u8 *addr);
/* Replaces the optional data sent with the "hello" packets. */
s32 sceNetAdhocMatchingSetHelloOpt(s32 id, s32 optLen, void *opt);
/* sceNetAdhocMatchingStart() which also takes the memory partitions of the two threads' stacks. */
s32 sceNetAdhocMatchingStartInternal(s32 id, s32 eventPriority, s32 eventStackSize, s32 eventPartition,
                                     s32 inputPriority, s32 inputStackSize, s32 inputPartition, s32 optLen, void *opt);

#endif /* PSPNET_ADHOC_MATCHING_H */
