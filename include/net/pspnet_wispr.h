/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/net/pspnet_wispr.h
 *
 * sceNetWispr_Library (pspnet_wispr.prx): automatic login to WISPr (Wireless ISP roaming) hotspots.
 */

#ifndef PSPNET_WISPR_H
#define PSPNET_WISPR_H

#include <common/types.h>

/* States, the second argument of the callback after the previous state. */
#define SCE_NET_WISPR_STATE_IDLE            0
#define SCE_NET_WISPR_STATE_DETECT          1
#define SCE_NET_WISPR_STATE_LOGIN           2
#define SCE_NET_WISPR_STATE_LOGOFF          3

/* Events, the reason of a state change. */
#define SCE_NET_WISPR_EVENT_LOGIN_START     0
#define SCE_NET_WISPR_EVENT_LOGIN_REQUIRED  1
#define SCE_NET_WISPR_EVENT_CONNECTED       2
#define SCE_NET_WISPR_EVENT_ABORTED         3
#define SCE_NET_WISPR_EVENT_ERROR           4
#define SCE_NET_WISPR_EVENT_LOGOFF_START    5
#define SCE_NET_WISPR_EVENT_LOGGED_OFF      6

typedef struct {
    s32 responseCode;       // 0
    char replyMessage[256]; // 4
    char url[256];          // 260
    char logoffUrl[256];    // 516
} SceNetWisprInfo;          // size: 772

typedef void (*SceNetWisprCallback)(s32 prevState, s32 state, s32 event, s32 error, SceNetWisprInfo *info, void *arg);

/* Creates the library's thread; stackMpid, stackSize and priority are those of the thread. */
s32 sceNetWisprInit(SceNetWisprCallback callback, SceUID stackMpid, SceSize stackSize, s32 priority, void *arg);
void sceNetWisprTerm(void);
/* Starts logging in with the network configuration netConfId. */
s32 sceNetWisprStart(s32 netConfId);
/* Aborts the running operation. */
s32 sceNetWisprStop(void);
/* Starts logging off. */
s32 sceNetWisprLogoffStart(s32 netConfId);

#endif /* PSPNET_WISPR_H */
