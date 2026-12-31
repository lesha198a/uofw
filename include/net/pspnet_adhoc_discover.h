/* Copyright (C) 2011 - 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/net/pspnet_adhoc_discover.h
 *
 * sceNetAdhocDiscover_Library (pspnet_adhoc_discover.prx): finds or waits for a peer of an ad hoc group, alternately
 * scanning for the group (joining it when found) and creating it, until a peer shows up, the timeout runs out or the
 * caller stops it. The caller drives it by calling sceNetAdhocDiscoverUpdate() regularly.
 */

#ifndef PSPNET_ADHOC_DISCOVER_H
#define PSPNET_ADHOC_DISCOVER_H

#include <common/types.h>

#include <net/pspnet_adhocctl.h>

/* The modes of SceNetAdhocDiscoverParam (uOFW names). */
#define SCE_NET_ADHOC_DISCOVER_MODE_0       0 /* Starts with sceNetAdhocctlHostDiscoverStart(). */
#define SCE_NET_ADHOC_DISCOVER_MODE_1       1 /* Starts with sceNetAdhocctlWoLSuspendStart(). */

/* What sceNetAdhocDiscoverGetStatus() returns. */
#define SCE_NET_ADHOC_DISCOVER_STATUS_NONE          0 /* Not started. */
#define SCE_NET_ADHOC_DISCOVER_STATUS_IN_PROGRESS   1
#define SCE_NET_ADHOC_DISCOVER_STATUS_COMPLETED     2 /* The result is in SceNetAdhocDiscoverParam.result. */

/* The results of a completed discovery (uOFW names); anything < 0 is an error code. */
#define SCE_NET_ADHOC_DISCOVER_RESULT_PEER_FOUND    0 /* Connected to a group that has a peer. */
#define SCE_NET_ADHOC_DISCOVER_RESULT_STOPPED       1 /* sceNetAdhocDiscoverStop() was called. */
#define SCE_NET_ADHOC_DISCOVER_RESULT_TIMEOUT       2
#define SCE_NET_ADHOC_DISCOVER_RESULT_EVENT_8       3 /* Adhocctl event 8 came in mode 1. */

/** The discovery parameters, kept by the library until sceNetAdhocDiscoverTerm(). */
typedef struct {
    /** One of SCE_NET_ADHOC_DISCOVER_MODE_*. */
    s32 mode;
    /** The group to find or create. */
    SceNetAdhocctlGroupName groupName;
    /** How long to look for a peer, in seconds. Must not be 0. */
    u32 timeout;
    /** Receives the result: one of SCE_NET_ADHOC_DISCOVER_RESULT_*, or an error code. */
    s32 result;
} SceNetAdhocDiscoverParam; /* Size of SceNetAdhocDiscoverParam: 20 */

/**
 * Starts a discovery.
 *
 * @param param The parameters. The library keeps the pointer and writes the result into it.
 *
 * @return 0 on success, otherwise < 0.
 */
s32 sceNetAdhocDiscoverInitStart(SceNetAdhocDiscoverParam *param);

/**
 * Runs the discovery one step further. Call it regularly until sceNetAdhocDiscoverGetStatus() returns
 * SCE_NET_ADHOC_DISCOVER_STATUS_COMPLETED.
 *
 * @return 0, or < 0 if the stack is too small.
 */
s32 sceNetAdhocDiscoverUpdate(void);

/**
 * Gets the state of the discovery.
 *
 * @return One of SCE_NET_ADHOC_DISCOVER_STATUS_*, or < 0 if the stack is too small.
 */
s32 sceNetAdhocDiscoverGetStatus(void);

/**
 * Asks a running discovery to stop: it completes with SCE_NET_ADHOC_DISCOVER_RESULT_STOPPED.
 *
 * @return 0, or < 0 if the stack is too small.
 */
s32 sceNetAdhocDiscoverStop(void);

/**
 * Ends a discovery that is completed or not started, so that a new one can start.
 *
 * @return 0 on success, otherwise < 0.
 */
s32 sceNetAdhocDiscoverTerm(void);

/**
 * Suspends the system through adhocctl after a WOL interrupt event, once the discovery is terminated.
 *
 * @return 0 on success, otherwise < 0.
 */
s32 sceNetAdhocDiscoverRequestSuspend(void);

#endif /* PSPNET_ADHOC_DISCOVER_H */
