/* Copyright (C) 2011 - 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * uOFW/trunk/src/kd/pspnet_adhoc_discover/pspnet_adhoc_discover.c
 *
 * sceNetAdhocDiscover_Library (pspnet_adhoc_discover.prx): a user-mode state machine on top of adhocctl that looks
 * for a peer of an ad hoc group. It first waits in a "discover" state of adhocctl (mode 0 or 1 of the parameters)
 * and, once woken up, alternately scans for the group (joining the group with the lowest BSSID when found) and
 * creates it, waiting a random time of up to 20 seconds in each role, until a peer is connected, the timeout of
 * the parameters runs out or sceNetAdhocDiscoverStop() is called. Adhocctl events reach it through an internal
 * handler that only sets flags; everything else runs in sceNetAdhocDiscoverUpdate(), which the caller polls.
 */

#include <common_imp.h>

#include <threadman_kernel.h>
#include <usersystemlib_kernel.h>

#include <net/psp_net_error.h>
#include <net/pspnet.h>
#include <net/pspnet_adhocctl.h>
#include <net/pspnet_adhoc_discover.h>
#include <utility/utility_sysparam.h>

SCE_MODULE_INFO("sceNetAdhocDiscover_Library", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START,
                1, 2);
SCE_SDK_VERSION(SDK_VERSION);

/* Returned when the calling thread has too little stack left. Its SCE name is unknown (0x8041xxxx are net errors). */
#define ADHOC_DISCOVER_ERROR_STACK      0x80410005

/* Minimum stack space (in bytes) the exports want left before running. */
#define ADHOC_DISCOVER_INIT_STACK       4064
#define ADHOC_DISCOVER_STACK            4080

/* The states of the discovery (g_state). */
enum {
    DISCOVER_STATE_NONE = 0,
    DISCOVER_STATE_CREATE,              /* Create the group. */
    DISCOVER_STATE_JOIN,                /* Join the group found by the scan. */
    DISCOVER_STATE_WAIT_CONNECT,
    DISCOVER_STATE_CONNECTED,           /* Wait for a peer. */
    DISCOVER_STATE_DISCONNECT,
    DISCOVER_STATE_WAIT_DISCONNECT,
    DISCOVER_STATE_NEXT,                /* Scan or create next, depending on g_type. */
    DISCOVER_STATE_SCAN,
    DISCOVER_STATE_WAIT_SCAN,
    DISCOVER_STATE_SCANNED,             /* Pick a group from the scan result. */
    DISCOVER_STATE_MODE0_START,         /* sceNetAdhocctlHostDiscoverStart(). */
    DISCOVER_STATE_MODE0_WAIT_START,
    DISCOVER_STATE_MODE0_WAIT_WOL,
    DISCOVER_STATE_MODE0_WOL,
    DISCOVER_STATE_MODE1_START,         /* sceNetAdhocctlWoLSuspendStart(). */
    DISCOVER_STATE_MODE1_WAIT_START,
    DISCOVER_STATE_MODE1_WAIT_WOL,
    DISCOVER_STATE_MODE1_WOL,
    DISCOVER_STATE_DONE,                /* The result is in g_param->result. */
    DISCOVER_STATE_COUNT
};

/* What the discovery does in DISCOVER_STATE_NEXT (g_type). */
#define DISCOVER_TYPE_START             0 /* Start the timeout, then scan. */
#define DISCOVER_TYPE_SCAN              1
#define DISCOVER_TYPE_CREATE            2
#define DISCOVER_TYPE_MODE0             3 /* Still in the discover state of mode 0: no timer. */
#define DISCOVER_TYPE_MODE1             4 /* Still in the discover state of mode 1: no timer. */

/* The adhocctl events seen by the handler (g_flags). */
#define DISCOVER_FLAG_ERROR             0x001
#define DISCOVER_FLAG_CONNECT           0x002
#define DISCOVER_FLAG_DISCONNECT        0x004
#define DISCOVER_FLAG_SCAN              0x008
#define DISCOVER_FLAG_GAME              0x010
#define DISCOVER_FLAG_STOP              0x020 /* Set by sceNetAdhocDiscoverStop(). */
#define DISCOVER_FLAG_WOL               0x040
#define DISCOVER_FLAG_WOL_INTERRUPT     0x080
#define DISCOVER_FLAG_EVENT_8           0x100
#define DISCOVER_FLAG_DISCOVER          0x200

/* How long to stay in a joined group (as DISCOVER_TYPE_CREATE) waiting for a peer, in microseconds. */
#define DISCOVER_JOIN_WAIT              10000000

/* The adhoc channel that is accepted when the channel system parameter is automatic. */
#define DISCOVER_AUTO_CHANNEL           11

/* 0x000010A0 */
static s32 g_handlerId = -1;
/* 0x000010B0 */
static s32 g_state;
/* 0x000010B4 */
static s32 g_type;
/* 0x000010B8: when to change g_type next. */
static u64 g_nextTime;
/* 0x000010C0: when the discovery times out. */
static u64 g_deadline;
/* 0x000010C8 */
static u32 g_flags;
/* 0x000010CC: the error of the last SCE_NET_ADHOCCTL_EVENT_ERROR. */
static s32 g_lastError;
/* 0x000010D0: the SCE_UTILITY_SYSTEMPARAM_ID_INT_ADHOC_CHANNEL system parameter. */
static s32 g_channel;
/* 0x000010D4: set by SCE_NET_ADHOCCTL_EVENT_WOL_INTERRUPT, allows sceNetAdhocDiscoverRequestSuspend(). */
static s32 g_suspendPending;
/* 0x000010D8 */
static SceNetAdhocDiscoverParam *g_param;
/* 0x000010DC: the group to join. */
static SceNetAdhocctlScanInfo g_joinTarget;

static void adhocctlHandler(s32 event, s32 error, void *arg);
static s32 discoverNext(void);
static s32 discoverConnected(void);
static s32 discoverScanned(void);
static s32 discoverMode0WaitWol(void);

/* Subroutine sceNetAdhocDiscoverInitStart - Address 0x00000000 */
s32 sceNetAdhocDiscoverInitStart(SceNetAdhocDiscoverParam *param)
{
    s32 ret;
    s32 type;

    if (_sceKernelCheckThreadStack() < ADHOC_DISCOVER_INIT_STACK)
        return ADHOC_DISCOVER_ERROR_STACK;

    if (g_state != DISCOVER_STATE_NONE)
        return SCE_NET_ADHOC_DISCOVER_ERROR_BUSY;

    g_flags = 0;
    g_lastError = 0;

    ret = sceNetAdhocctlAddInternalHandler(adhocctlHandler, NULL);
    if (ret < 0)
        return ret;

    g_handlerId = ret;
    g_suspendPending = 0;
    g_param = param;

    if (param->mode == SCE_NET_ADHOC_DISCOVER_MODE_0) {
        g_state = DISCOVER_STATE_MODE0_START;
        type = DISCOVER_TYPE_MODE0;
    } else if (param->mode == SCE_NET_ADHOC_DISCOVER_MODE_1) {
        g_state = DISCOVER_STATE_MODE1_START;
        type = DISCOVER_TYPE_MODE1;
    } else {
        ret = SCE_NET_ADHOC_DISCOVER_ERROR_INVALID_PARAM;
        goto error;
    }
    g_type = type;

    /* Note: on this error g_state stays set, so InitStart and Term then fail with ERROR_BUSY. */
    if (g_param->timeout == 0) {
        ret = SCE_NET_ADHOC_DISCOVER_ERROR_INVALID_PARAM;
        goto error;
    }

    g_nextTime = 0;
    g_deadline = 0;

    ret = sceUtilityGetSystemParamInt(SCE_UTILITY_SYSTEMPARAM_ID_INT_ADHOC_CHANNEL, &g_channel);
    if (ret >= 0)
        return SCE_ERROR_OK;

error:
    if (g_handlerId >= 0) {
        sceNetAdhocctlDelInternalHandler(g_handlerId);
        g_handlerId = -1;
    }
    return ret;
}

/* Subroutine sceNetAdhocDiscoverUpdate - Address 0x0000015C */
s32 sceNetAdhocDiscoverUpdate(void)
{
    s32 ret;
    u32 delay = 0;

    if (_sceKernelCheckThreadStack() < ADHOC_DISCOVER_STACK)
        return ADHOC_DISCOVER_ERROR_STACK;

    if ((u32)g_state >= DISCOVER_STATE_DONE)
        return SCE_ERROR_OK;

    switch (g_state) {
    case DISCOVER_STATE_NONE:
        return SCE_ERROR_OK;

    case DISCOVER_STATE_CREATE:
        ret = sceNetAdhocctlCreate(&g_param->groupName);
        if (ret < 0) {
            g_param->result = ret;
            g_state = DISCOVER_STATE_DONE;
        } else
            g_state = DISCOVER_STATE_WAIT_CONNECT;
        break;

    case DISCOVER_STATE_JOIN:
        ret = sceNetAdhocctlJoin(&g_joinTarget);
        if (ret < 0) {
            g_param->result = ret;
            g_state = DISCOVER_STATE_DONE;
        } else
            g_state = DISCOVER_STATE_WAIT_CONNECT;
        break;

    case DISCOVER_STATE_WAIT_CONNECT:
        if (g_flags & DISCOVER_FLAG_CONNECT) {
            g_flags &= ~DISCOVER_FLAG_CONNECT;
            g_state = DISCOVER_STATE_CONNECTED;
        } else if (g_flags & DISCOVER_FLAG_ERROR)
            goto error_event;
        break;

    case DISCOVER_STATE_CONNECTED:
        discoverConnected();
        break;

    case DISCOVER_STATE_DISCONNECT:
        ret = sceNetAdhocctlDisconnect();
        if (ret < 0) {
            g_param->result = ret;
            g_state = DISCOVER_STATE_DONE;
        } else
            g_state = DISCOVER_STATE_WAIT_DISCONNECT;
        break;

    case DISCOVER_STATE_WAIT_DISCONNECT:
        if (g_flags & DISCOVER_FLAG_DISCONNECT) {
            g_flags &= ~DISCOVER_FLAG_DISCONNECT;
            g_state = DISCOVER_STATE_NEXT;
        }
        break;

    case DISCOVER_STATE_NEXT:
        discoverNext();
        break;

    case DISCOVER_STATE_SCAN:
        ret = sceNetAdhocctlScan();
        if (ret < 0) {
            g_param->result = ret;
            g_state = DISCOVER_STATE_DONE;
        } else
            g_state = DISCOVER_STATE_WAIT_SCAN;
        break;

    case DISCOVER_STATE_WAIT_SCAN:
        if (g_flags & DISCOVER_FLAG_SCAN) {
            g_flags &= ~DISCOVER_FLAG_SCAN;
            g_state = DISCOVER_STATE_SCANNED;
        } else if (g_flags & DISCOVER_FLAG_ERROR)
            goto error_event;
        break;

    case DISCOVER_STATE_SCANNED:
        discoverScanned();
        break;

    case DISCOVER_STATE_MODE0_START:
        ret = sceNetAdhocctlHostDiscoverStart(&g_param->groupName);
        if (ret < 0) {
            g_param->result = ret;
            g_state = DISCOVER_STATE_DONE;
        } else
            g_state = DISCOVER_STATE_MODE0_WAIT_START;
        break;

    case DISCOVER_STATE_MODE0_WAIT_START:
        if (g_flags & DISCOVER_FLAG_ERROR)
            goto error_event;
        if (g_flags & DISCOVER_FLAG_DISCOVER) {
            g_flags &= ~DISCOVER_FLAG_DISCOVER;
            g_state = DISCOVER_STATE_MODE0_WAIT_WOL;
        }
        break;

    case DISCOVER_STATE_MODE0_WAIT_WOL:
        discoverMode0WaitWol();
        break;

    case DISCOVER_STATE_MODE0_WOL:
        if (g_type == DISCOVER_TYPE_MODE0) {
            g_state = DISCOVER_STATE_NEXT;
            g_type = DISCOVER_TYPE_START;
        }
        break;

    case DISCOVER_STATE_MODE1_START:
        ret = sceNetAdhocctlWoLSuspendStart(&g_param->groupName);
        if (ret < 0) {
            g_param->result = ret;
            g_state = DISCOVER_STATE_DONE;
        } else
            g_state = DISCOVER_STATE_MODE1_WAIT_START;
        break;

    case DISCOVER_STATE_MODE1_WAIT_START:
        if (g_flags & DISCOVER_FLAG_ERROR)
            goto error_event;
        if (g_flags & DISCOVER_FLAG_DISCOVER) {
            g_flags &= ~DISCOVER_FLAG_DISCOVER;
            g_state = DISCOVER_STATE_MODE1_WAIT_WOL;
        }
        break;

    case DISCOVER_STATE_MODE1_WAIT_WOL:
        if (g_flags & DISCOVER_FLAG_ERROR)
            goto error_event;
        if (g_flags & DISCOVER_FLAG_WOL_INTERRUPT) {
            g_flags &= ~DISCOVER_FLAG_WOL_INTERRUPT;
            g_state = DISCOVER_STATE_MODE1_WOL;
        } else if (g_flags & DISCOVER_FLAG_EVENT_8) {
            g_flags &= ~DISCOVER_FLAG_EVENT_8;
            g_param->result = SCE_NET_ADHOC_DISCOVER_RESULT_EVENT_8;
            g_state = DISCOVER_STATE_DONE;
        }
        break;

    case DISCOVER_STATE_MODE1_WOL:
        if (g_type == DISCOVER_TYPE_MODE1) {
            g_state = DISCOVER_STATE_NEXT;
            g_type = DISCOVER_TYPE_START;
        }
        break;

    error_event:
        g_flags &= ~DISCOVER_FLAG_ERROR;
        g_param->result = g_lastError;
        g_state = DISCOVER_STATE_DONE;
        g_lastError = 0;
        break;
    }

    /* While waiting in a discover state, there is no timer. */
    if ((u32)(g_type - DISCOVER_TYPE_MODE0) < 2)
        return SCE_ERROR_OK;

    if ((u64)sceKernelGetSystemTimeWide() <= g_nextTime)
        return SCE_ERROR_OK;

    /* Switch between scanning and creating the group after a random time of 1 us to 20 s. */
    switch (g_type) {
    case DISCOVER_TYPE_START:
        g_type = DISCOVER_TYPE_SCAN;
        delay = sceNetRand() / 215 + 1;
        g_deadline = sceKernelGetSystemTimeWide() + (u32)(g_param->timeout * 1000000);
        break;

    case DISCOVER_TYPE_SCAN:
        g_type = DISCOVER_TYPE_CREATE;
        delay = sceNetRand() / 215 + 1;
        break;

    case DISCOVER_TYPE_CREATE:
        g_type = DISCOVER_TYPE_SCAN;
        delay = sceNetRand() / 215 + 1;
        break;
    }

    g_nextTime = sceKernelGetSystemTimeWide() + delay;
    if (g_deadline < g_nextTime)
        g_nextTime = g_deadline;

    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDiscoverGetStatus - Address 0x00000630 */
s32 sceNetAdhocDiscoverGetStatus(void)
{
    s32 status;

    if (_sceKernelCheckThreadStack() < ADHOC_DISCOVER_STACK)
        return ADHOC_DISCOVER_ERROR_STACK;

    status = SCE_NET_ADHOC_DISCOVER_STATUS_NONE;
    if (g_state > DISCOVER_STATE_NONE) {
        if (g_state < DISCOVER_STATE_DONE)
            status = SCE_NET_ADHOC_DISCOVER_STATUS_IN_PROGRESS;
        else if (g_state == DISCOVER_STATE_DONE)
            status = SCE_NET_ADHOC_DISCOVER_STATUS_COMPLETED;
    }
    return status;
}

/* Subroutine sceNetAdhocDiscoverStop - Address 0x0000068C */
s32 sceNetAdhocDiscoverStop(void)
{
    if (_sceKernelCheckThreadStack() < ADHOC_DISCOVER_STACK)
        return ADHOC_DISCOVER_ERROR_STACK;

    if (g_state != DISCOVER_STATE_NONE && g_state != DISCOVER_STATE_DONE) {
        g_suspendPending = 0;
        g_flags |= DISCOVER_FLAG_STOP;
    }
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDiscoverTerm - Address 0x000006F4 */
s32 sceNetAdhocDiscoverTerm(void)
{
    if (_sceKernelCheckThreadStack() < ADHOC_DISCOVER_STACK)
        return ADHOC_DISCOVER_ERROR_STACK;

    if (g_state != DISCOVER_STATE_NONE && g_state != DISCOVER_STATE_DONE)
        return SCE_NET_ADHOC_DISCOVER_ERROR_BUSY;

    if (g_handlerId >= 0) {
        sceNetAdhocctlDelInternalHandler(g_handlerId);
        g_handlerId = -1;
    }
    g_state = DISCOVER_STATE_NONE;
    g_param = NULL;
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDiscoverRequestSuspend - Address 0x00000784 */
s32 sceNetAdhocDiscoverRequestSuspend(void)
{
    s32 ret;

    if (_sceKernelCheckThreadStack() < ADHOC_DISCOVER_STACK) {
        ret = ADHOC_DISCOVER_ERROR_STACK;
        goto end;
    }

    if (g_suspendPending != 0 && g_state == DISCOVER_STATE_NONE) {
        ret = sceNetAdhocctlRequestSuspend();
        if (ret >= 0)
            g_suspendPending = 0;
    } else {
        ret = SCE_NET_ADHOC_DISCOVER_ERROR_NO_SUSPEND;
    }
    return ret;

end:
    return ret;
}

/* Subroutine sub_000007F8 - Address 0x000007F8 */
static void adhocctlHandler(s32 event, s32 error, void *arg)
{
    (void)arg;

    if (event == SCE_NET_ADHOCCTL_EVENT_ERROR) {
        g_lastError = error;
        g_flags |= DISCOVER_FLAG_ERROR;
        return;
    }

    switch (event) {
    case SCE_NET_ADHOCCTL_EVENT_CONNECT:
        g_lastError = 0;
        g_flags |= DISCOVER_FLAG_CONNECT;
        break;

    case SCE_NET_ADHOCCTL_EVENT_DISCONNECT:
        g_lastError = 0;
        g_flags |= DISCOVER_FLAG_DISCONNECT;
        break;

    case SCE_NET_ADHOCCTL_EVENT_SCAN:
        g_lastError = 0;
        g_flags |= DISCOVER_FLAG_SCAN;
        break;

    case SCE_NET_ADHOCCTL_EVENT_GAME:
        g_lastError = 0;
        g_flags |= DISCOVER_FLAG_GAME;
        break;

    case SCE_NET_ADHOCCTL_EVENT_DISCOVER:
        /* Only the DISCOVER event with error 1 counts. */
        if (error == 1) {
            g_lastError = 0;
            g_flags |= DISCOVER_FLAG_DISCOVER;
        }
        break;

    case SCE_NET_ADHOCCTL_EVENT_WOL:
        g_lastError = 0;
        g_flags |= DISCOVER_FLAG_WOL;
        break;

    case SCE_NET_ADHOCCTL_EVENT_WOL_INTERRUPT:
        g_flags |= DISCOVER_FLAG_WOL_INTERRUPT;
        g_suspendPending = 1;
        g_lastError = 0;
        break;

    case SCE_NET_ADHOCCTL_EVENT_8:
        g_lastError = 0;
        g_flags |= DISCOVER_FLAG_EVENT_8;
        break;
    }
}

/* Subroutine sub_00000938 - Address 0x00000938 */
static s32 discoverNext(void)
{
    if (g_flags & DISCOVER_FLAG_STOP) {
        g_flags &= ~DISCOVER_FLAG_STOP;
        g_param->result = SCE_NET_ADHOC_DISCOVER_RESULT_STOPPED;
        g_state = DISCOVER_STATE_DONE;
        return SCE_ERROR_OK;
    }

    if ((u64)sceKernelGetSystemTimeWide() >= g_deadline) {
        g_param->result = SCE_NET_ADHOC_DISCOVER_RESULT_TIMEOUT;
        g_state = DISCOVER_STATE_DONE;
    } else {
        switch (g_type) {
        case DISCOVER_TYPE_CREATE:
            g_state = DISCOVER_STATE_CREATE;
            break;

        case DISCOVER_TYPE_SCAN:
            g_state = DISCOVER_STATE_SCAN;
            break;

        case DISCOVER_TYPE_MODE0:
            g_state = DISCOVER_STATE_MODE0_START;
            break;
        }
    }
    return SCE_ERROR_OK;
}

/* Subroutine sub_00000A30 - Address 0x00000A30 */
static s32 discoverConnected(void)
{
    s32 ret = SCE_ERROR_OK;
    s32 len = 0;

    /* DISCOVER_FLAG_STOP is cleared by discoverNext(), after the disconnection. */
    if (g_flags & DISCOVER_FLAG_STOP) {
        g_state = DISCOVER_STATE_DISCONNECT;
        return ret;
    }

    if (g_flags & DISCOVER_FLAG_ERROR) {
        /* Unlike the other error paths, g_lastError is not cleared. */
        g_flags &= ~DISCOVER_FLAG_ERROR;
        g_param->result = g_lastError;
        g_state = DISCOVER_STATE_DONE;
        return ret;
    }

    /* A joined group without a peer is left at once, a created (or just joined) one only when g_type changes. */
    if ((u32)g_type < DISCOVER_TYPE_CREATE)
        g_state = DISCOVER_STATE_DISCONNECT;

    ret = sceNetAdhocctlGetPeerList(&len, NULL);
    if (ret >= 0 && len != 0) {
        g_param->result = SCE_NET_ADHOC_DISCOVER_RESULT_PEER_FOUND;
        g_state = DISCOVER_STATE_DONE;
    }
    return ret;
}

/* Subroutine sub_00000AF4 - Address 0x00000AF4 */
static s32 discoverScanned(void)
{
    s32 ret;
    s32 len;
    s32 i;
    SceNetAdhocctlScanInfo *buf;
    SceNetAdhocctlScanInfo *entry;
    SceNetAdhocctlScanInfo *best = NULL;

    len = 0;
    ret = sceNetAdhocctlGetScanInfo(&len, NULL);
    if (ret < 0 || len == 0) {
        g_state = DISCOVER_STATE_NEXT;
        return ret;
    }

    buf = sceNetMallocInternal(len);
    if (buf != NULL) {
        ret = sceNetAdhocctlGetScanInfo(&len, buf);
        if (ret >= 0 && len != 0) {
            /* Pick the group with our name and the lowest BSSID; with an automatic channel, only on channel 11. */
            for (entry = buf; entry != NULL; entry = entry->next) {
                if (sceNetMemcmp(&entry->groupName, &g_param->groupName, sizeof(SceNetAdhocctlGroupName)) != 0)
                    continue;
                if (g_channel == 0 && entry->channel != DISCOVER_AUTO_CHANNEL)
                    continue;

                if (best == NULL) {
                    best = entry;
                    continue;
                }
                for (i = 0; i < SCE_NET_ADHOCCTL_BSSID_LEN; i++) {
                    if (best->bssid[i] < entry->bssid[i])
                        break;
                    if (entry->bssid[i] < best->bssid[i]) {
                        best = entry;
                        break;
                    }
                }
            }
        }
        sceNetFreeInternal(buf);
    }

    if (best == NULL) {
        g_state = DISCOVER_STATE_NEXT;
        return ret;
    }

    /* Note: like the original, this copies the entry out of the buffer after freeing it. */
    sceKernelMemcpy(&g_joinTarget, best, sizeof(SceNetAdhocctlScanInfo));
    g_type = DISCOVER_TYPE_CREATE;
    g_state = DISCOVER_STATE_JOIN;
    g_nextTime = sceKernelGetSystemTimeWide() + DISCOVER_JOIN_WAIT;
    return ret;
}

/* Subroutine sub_00000CBC - Address 0x00000CBC */
static s32 discoverMode0WaitWol(void)
{
    s32 ret = SCE_ERROR_OK;

    if (g_flags & DISCOVER_FLAG_STOP) {
        ret = sceNetAdhocctlDisconnect();
        if (ret >= 0)
            g_state = DISCOVER_STATE_WAIT_DISCONNECT;
        else {
            g_param->result = ret;
            g_state = DISCOVER_STATE_DONE;
        }
        return ret;
    }

    if (g_flags & DISCOVER_FLAG_ERROR) {
        g_flags &= ~DISCOVER_FLAG_ERROR;
        g_param->result = g_lastError;
        g_state = DISCOVER_STATE_DONE;
        g_lastError = 0;
    } else if (g_flags & DISCOVER_FLAG_WOL) {
        g_flags &= ~DISCOVER_FLAG_WOL;
        g_state = DISCOVER_STATE_MODE0_WOL;
    }
    return ret;
}
