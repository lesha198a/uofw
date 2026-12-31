/* Copyright (C) 2011 - 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/net/pspnet_adhocctl.h
 *
 * The ad hoc control library of pspnet_adhocctl.prx (sceNetAdhocctl, sceNetAdhocctl_lib), only what uOFW modules
 * use so far.
 */

#ifndef PSPNET_ADHOCCTL_H
#define PSPNET_ADHOCCTL_H

#include <common/types.h>

/* The events passed to an adhocctl handler. */
#define SCE_NET_ADHOCCTL_EVENT_ERROR            0
#define SCE_NET_ADHOCCTL_EVENT_CONNECT          1
#define SCE_NET_ADHOCCTL_EVENT_DISCONNECT       2
#define SCE_NET_ADHOCCTL_EVENT_SCAN             3
#define SCE_NET_ADHOCCTL_EVENT_GAME             4
#define SCE_NET_ADHOCCTL_EVENT_DISCOVER         5
#define SCE_NET_ADHOCCTL_EVENT_WOL              6
#define SCE_NET_ADHOCCTL_EVENT_WOL_INTERRUPT    7
#define SCE_NET_ADHOCCTL_EVENT_8                8 /* Name unknown; ends the discovery started in mode 1. */

#define SCE_NET_ADHOCCTL_GROUPNAME_LEN          8
#define SCE_NET_ADHOCCTL_BSSID_LEN              6

/** An adhocctl event handler. */
typedef void (*SceNetAdhocctlHandler)(s32 event, s32 error, void *arg);

/** The name of an ad hoc group (not NUL-terminated). */
typedef struct {
    char data[SCE_NET_ADHOCCTL_GROUPNAME_LEN];
} SceNetAdhocctlGroupName;

/** An entry of the list sceNetAdhocctlGetScanInfo() returns. */
typedef struct SceNetAdhocctlScanInfo {
    /** The next entry, or NULL. */
    struct SceNetAdhocctlScanInfo *next;
    /** The channel of the group. */
    s32 channel;
    /** The name of the group. */
    SceNetAdhocctlGroupName groupName;
    /** The BSSID of the group. */
    u8 bssid[SCE_NET_ADHOCCTL_BSSID_LEN];
    u8 unk22[2];
    s32 unk24;
} SceNetAdhocctlScanInfo; /* Size of SceNetAdhocctlScanInfo: 28 */

/* sceNetAdhocctl */

s32 sceNetAdhocctlScan(void);
s32 sceNetAdhocctlDisconnect(void);
s32 sceNetAdhocctlJoin(const SceNetAdhocctlScanInfo *scanInfo);
/**
 * Gets the result of the last scan.
 *
 * @param bufLen The size of buf; receives the size the list needs.
 * @param buf Receives the list (an array of SceNetAdhocctlScanInfo linked by their next field), or NULL to only
 *            get its size.
 */
s32 sceNetAdhocctlGetScanInfo(s32 *bufLen, SceNetAdhocctlScanInfo *buf);
/**
 * Gets the peers of the current group.
 *
 * @param bufLen The size of buf; receives the size the list needs.
 * @param buf Receives the list, or NULL to only get its size.
 */
s32 sceNetAdhocctlGetPeerList(s32 *bufLen, void *buf);
s32 sceNetAdhocctlCreate(const SceNetAdhocctlGroupName *groupName);

/*
 * sceNetAdhocctl_lib. The names of AddInternalHandler, DelInternalHandler, RequestSuspend and HostDiscoverStart are
 * not documented anywhere: they were found by matching the NIDs (first 4 bytes of the SHA-1 of the name). The 5.00
 * libdoc name of 0x1C679240, "LinkDiscoverSkip", hashes to the same NID but does not fit what the function does.
 */

/**
 * Adds a handler called on adhocctl events.
 *
 * @return The handler's ID (>= 0), or < 0 on error.
 */
s32 sceNetAdhocctlAddInternalHandler(SceNetAdhocctlHandler handler, void *arg);
/** Removes a handler added by sceNetAdhocctlAddInternalHandler(). */
s32 sceNetAdhocctlDelInternalHandler(s32 id);
/** Called by sceNetAdhocDiscoverRequestSuspend() after a WOL interrupt event. */
s32 sceNetAdhocctlRequestSuspend(void);
/** Starts a discovery for the given group (mode 0 of sceNetAdhocDiscoverInitStart()). */
s32 sceNetAdhocctlHostDiscoverStart(const SceNetAdhocctlGroupName *groupName);
/** Name unknown. Starts a discovery for the given group (mode 1 of sceNetAdhocDiscoverInitStart()). */
s32 sceNetAdhocctlWoLSuspendStart(const SceNetAdhocctlGroupName *groupName);

#endif /* PSPNET_ADHOCCTL_H */
