/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNetAdhocTransInt_Library (pspnet_adhoc_transfer_int.prx): a user-mode library that sends a block of data
 * between a "parent" and a "child" PSP. The two find each other with adhoc matching and transfer over a PTP socket.
 */

#include <common_imp.h>

#include <threadman_kernel.h>
#include <usersystemlib_kernel.h>

#include <net/pspnet.h>
#include <net/pspnet_adhoc.h>
#include <net/pspnet_adhoc_matching.h>
#include <net/pspnet_adhoc_transfer.h>

SCE_MODULE_INFO("sceNetAdhocTransInt_Library", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 1);
SCE_SDK_VERSION(SDK_VERSION);

/* Error codes of pspnet_adhoc and pspnet_adhoc_matching which are checked here (names unconfirmed). */
#define ADHOC_ERROR_SOCKET_ALERTED          0x80410708
#define ADHOC_ERROR_CONNECTION_REFUSED      0x80410718
#define MATCHING_ERROR_UNKNOWN_TARGET       0x8041080C
#define MATCHING_ERROR_TARGET_NOT_READY     0x8041080D

/* Port of both the matching and the PTP sockets. */
#define ADHOC_TRANSFER_PORT                 21

/* The states of a parent or child context. */
enum {
    TRANSFER_STATE_STOPPED = 0,     /* Created, matching not running. */
    TRANSFER_STATE_STARTED = 1,     /* Matching running. */
    TRANSFER_STATE_NEGOTIATING = 2, /* Waiting for the session to be established. */
    TRANSFER_STATE_CONNECTED = 3,   /* Ready to transfer. */
    TRANSFER_STATE_DONE = 4
};

/* Size 0x28. */
typedef struct {
    s32 state; // 0
    s32 optLen; // 4
    void *opt; // 8
    s32 matchingId; // 12
    SceUID eventFlag; // 16
    s32 ptpId; // 20
    u8 peerAddr[6]; // 24
    u8 pad[2]; // 30
    SceNetAdhocTransferPeerInfo *requestHead; // 32
    SceNetAdhocTransferPeerInfo *requestTail; // 36
} SceNetAdhocTransferParent;

/* Size 0x20. */
typedef struct {
    s32 state; // 0
    s32 optLen; // 4
    void *opt; // 8
    s32 matchingId; // 12
    SceUID eventFlag; // 16
    s32 ptpId; // 20
    u8 peerAddr[6]; // 24
    u8 pad[2]; // 30
} SceNetAdhocTransferChild;

/* The declaration order gives the original .data/.bss layout. */
static SceUID g_poolId = -1; // 0x2420
static s32 g_poolMaxUsed; // 0x2430
static s32 g_socketAbort; // 0x2434
static s32 g_parentInit; // 0x2438
static s32 g_childInit; // 0x243C
static SceNetAdhocTransferParent *g_parent; // 0x2440
static SceNetAdhocTransferParent g_parentBuf; // 0x2444
static SceNetAdhocTransferChild *g_child; // 0x246C
static SceNetAdhocTransferPeerInfo *g_peerList; // 0x2470
static SceNetAdhocTransferChild g_childBuf; // 0x2474
static union {
    SceLwMutex mutex;
    u8 workArea[32];
} g_peerMutex; // 0x2494

static void adhocTransferParentHandler(s32 id, s32 event, u8 *addr, s32 optLen, void *opt);
static void adhocTransferRequestPush(SceNetAdhocTransferParent *parent, SceNetAdhocTransferPeerInfo *req);
static SceNetAdhocTransferPeerInfo *adhocTransferRequestPop(SceNetAdhocTransferParent *parent);
static SceNetAdhocTransferPeerInfo *adhocTransferRequestFront(SceNetAdhocTransferParent *parent);
static SceNetAdhocTransferPeerInfo *adhocTransferRequestFind(SceNetAdhocTransferParent *parent, u8 *addr);
static void adhocTransferRequestRemove(SceNetAdhocTransferParent *parent, SceNetAdhocTransferPeerInfo *req);
static void adhocTransferChildHandler(s32 id, s32 event, u8 *addr, s32 optLen, void *opt);
static s32 adhocTransferPeerSet(SceNetAdhocTransferPeerInfo *peer, u8 *addr, s32 optLen, void *opt);
static SceNetAdhocTransferPeerInfo *adhocTransferPeerFind(u8 *addr);
static void adhocTransferPeerAppend(SceNetAdhocTransferPeerInfo *peer);
static void adhocTransferPeerRemove(SceNetAdhocTransferPeerInfo *peer);

/* Subroutine adhocTransferPtpSend - Address 0x00000000 */
static s32 adhocTransferPtpSend(s32 *ptpId, u8 *peerAddr, u32 size, void *arg,
                                SceNetAdhocTransferSendCallback callback)
{
    u8 addr[6];
    u32 header;
    s32 len;
    void *data;
    u32 dataLen;
    s32 id;
    s32 ret;
    s32 retry = 20;
    s32 remaining;
    u32 i;

    ret = sceNetGetLocalEtherAddr(addr);
    if (ret < 0)
        return ret;

    for (;;) {
        id = sceNetAdhocPtpOpen(addr, ADHOC_TRANSFER_PORT, peerAddr, ADHOC_TRANSFER_PORT, 0x2D20, 200000, 50, 0);
        ret = id;
        if (id < 0)
            goto error;
        *ptpId = id;

        ret = sceNetAdhocPtpConnect(id, 5000000, 0);
        if (ret >= 0)
            break;
        if (ret != (s32)ADHOC_ERROR_CONNECTION_REFUSED)
            goto error;
        if (retry <= 0)
            goto error;
        retry--;

        sceNetAdhocPtpClose(id, 0);
        sceKernelDelayThread(500000);
    }

    header = pspWsbw(size);
    len = 4;
    ret = sceNetAdhocPtpSend(id, &header, &len, 0, 0);
    if (ret < 0)
        goto error;
    ret = sceNetAdhocPtpFlush(id, 0, 0);
    if (ret < 0)
        goto error;

    for (remaining = size; remaining > 0; remaining -= dataLen) {
        if (callback(arg, &data, &dataLen) < 0) {
            ret = SCE_NET_ADHOC_TRANSFER_ERROR_SEND_CALLBACK;
            goto error;
        }
        for (i = 0; i < dataLen; i += 1444) {
            len = (dataLen - i > 1444) ? 1444 : dataLen - i;
            ret = sceNetAdhocPtpSend(id, (u8 *)data + i, &len, 0, 0);
            if (ret < 0)
                goto error;
        }
    }
    ret = sceNetAdhocPtpFlush(id, 0, 0);

error:
    *ptpId = -1;
    if (id >= 0)
        sceNetAdhocPtpClose(id, 0);
    return ret;
}

/* Subroutine adhocTransferPtpRecv - Address 0x00000218 */
static s32 adhocTransferPtpRecv(s32 *ptpId, u8 *peerAddr, void *buf, s32 bufSize, void *arg,
                                SceNetAdhocTransferRecvCallback callback)
{
    u8 addr[6];
    u16 port;
    u32 total;
    s32 len;
    s32 dataLen;
    s32 id;
    s32 acceptId;
    s32 ret;
    u32 offset;

    ret = sceNetGetLocalEtherAddr(addr);
    if (ret < 0)
        return ret;

    id = sceNetAdhocPtpListen(addr, ADHOC_TRANSFER_PORT, 0xB480, 200000, 50, 1, 0);
    ret = id;
    if (id < 0)
        goto error;
    *ptpId = id;

    for (;;) {
        if (g_socketAbort > 0) {
            ret = SCE_NET_ADHOC_TRANSFER_ERROR_ABORTED;
            goto error;
        }
        acceptId = sceNetAdhocPtpAccept(id, addr, &port, 5000000, 0);
        ret = acceptId;
        if (acceptId < 0)
            goto error;
        if (sceNetMemcmp(addr, peerAddr, 6) == 0 && port == ADHOC_TRANSFER_PORT)
            break;
        sceNetAdhocPtpClose(acceptId, 0);
    }

    *ptpId = acceptId;
    sceNetAdhocPtpClose(id, 0);
    id = acceptId;
    if (g_socketAbort > 0) {
        ret = SCE_NET_ADHOC_TRANSFER_ERROR_ABORTED;
        goto error;
    }

    len = 4;
    ret = sceNetAdhocPtpRecv(id, &total, &len, 5000000, 0);
    if (ret < 0)
        goto error;
    total = pspWsbw(total);

    for (offset = 0; offset < total; offset += dataLen) {
        dataLen = bufSize;
        ret = sceNetAdhocPtpRecv(id, buf, &dataLen, 5000000, 0);
        if (ret < 0)
            goto error;
        if (callback(arg, total, buf, dataLen) < 0) {
            ret = SCE_NET_ADHOC_TRANSFER_ERROR_RECV_CALLBACK;
            goto error;
        }
    }

error:
    *ptpId = -1;
    if (id >= 0)
        sceNetAdhocPtpClose(id, 0);
    g_socketAbort = 0;
    return ret;
}

/* Subroutine adhocTransferSocketAbort - Address 0x0000043C */
static void adhocTransferSocketAbort(s32 ptpId)
{
    g_socketAbort = 1;
    sceNetAdhocSetSocketAlert(ptpId, 0x3F0);
}

/* Subroutine adhocTransferCreatePool - Address 0x00000464 */
static s32 adhocTransferCreatePool(SceSize size)
{
    g_poolId = sceKernelCreateVpl("SceNetAdhocTransferMemoryPool", 2, 0, size, NULL);
    return pspMin(g_poolId, 0);
}

/* Subroutine adhocTransferDeletePool - Address 0x000004A8 */
static void adhocTransferDeletePool(void)
{
    if (g_poolId >= 0) {
        sceKernelDeleteVpl(g_poolId);
        g_poolId = -1;
    }
}

/* Subroutine adhocTransferAlloc - Address 0x000004E4 */
static void *adhocTransferAlloc(SceSize size)
{
    SceKernelVplInfo info;
    void *data;

    if (sceKernelTryAllocateVpl(g_poolId, size, &data) < 0)
        return NULL;

    info.size = sizeof(info);
    if (sceKernelReferVplStatus(g_poolId, &info) == 0)
        g_poolMaxUsed = pspMax(g_poolMaxUsed, info.poolSize - info.freeSize);

    return data;
}

/* Subroutine adhocTransferFree - Address 0x00000558 */
static void adhocTransferFree(void *ptr)
{
    sceKernelFreeVpl(g_poolId, ptr);
}

/* Subroutine adhocTransferGetPoolStatus - Address 0x00000580 */
static s32 adhocTransferGetPoolStatus(SceKernelVplInfo *info)
{
    info->size = sizeof(*info);
    return pspMin(sceKernelReferVplStatus(g_poolId, info), 0);
}

/* Subroutine sceNetAdhocTransferCreateParent - Address 0x000005B8 */
s32 sceNetAdhocTransferCreateParent(SceSize optLen, void *opt)
{
    s32 ret;

    if (!g_parentInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_parent != NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_BUSY;

    sceKernelMemset(&g_parentBuf, 0, sizeof(g_parentBuf));
    g_parentBuf.state = TRANSFER_STATE_STOPPED;
    g_parent = &g_parentBuf;
    g_parent->optLen = optLen;
    g_parent->opt = NULL;
    if (optLen != 0) {
        g_parent->opt = adhocTransferAlloc(optLen);
        if (g_parent->opt == NULL) {
            g_parent = NULL;
            return SCE_NET_ADHOC_TRANSFER_ERROR_NO_MEMORY;
        }
        sceKernelMemcpy(g_parent->opt, opt, g_parent->optLen);
    }
    sceKernelMemset(g_parent->peerAddr, 0, 6);

    ret = sceNetAdhocMatchingCreate(SCE_NET_ADHOC_MATCHING_MODE_PARENT, 2, ADHOC_TRANSFER_PORT, 0x800, 1000000,
                                    30000000, 3, 1000000, adhocTransferParentHandler);
    if (ret < 0) {
        adhocTransferFree(g_parent->opt);
        g_parent = NULL;
        return ret;
    }
    g_parent->matchingId = ret;
    return 0;
}

/* Subroutine sceNetAdhocTransferGetChildRequest - Address 0x00000708 */
s32 sceNetAdhocTransferGetChildRequest(SceNetAdhocTransferPeerInfo *info)
{
    SceNetAdhocTransferPeerInfo *req;
    s32 intr;
    s32 ret = 0;

    if (!g_parentInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_parent == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED;
    if (g_parent->state != TRANSFER_STATE_STARTED)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE;

    intr = sceKernelCpuSuspendIntr();
    req = adhocTransferRequestFront(g_parent);
    if (req != NULL) {
        if (info == NULL) {
            ret = ((req->optLen + 3) & ~3) + sizeof(SceNetAdhocTransferPeerInfo);
        } else {
            ret = 1;
            req = adhocTransferRequestPop(g_parent);
            info->next = NULL;
            info->optLen = req->optLen;
            sceKernelMemcpy(info->addr, req->addr, 6);
            info->opt = info + 1;
            sceKernelMemcpy(info->opt, req->opt, info->optLen);
        }
    }
    sceKernelCpuResumeIntr(intr);
    return ret;
}

/* Subroutine sceNetAdhocTransferReplySession - Address 0x0000080C */
s32 sceNetAdhocTransferReplySession(u8 *addr, s32 reply)
{
    u32 bits;
    s32 ret = 0;

    if (!g_parentInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_parent == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED;
    if (g_parent->state != TRANSFER_STATE_STARTED)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE;
    if (addr == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_ARG;

    switch (reply) {
    case 1:
        ret = sceKernelCreateEventFlag("SceNetAdhocTransferReplySession", 0, 0, NULL);
        if (ret >= 0) {
            g_parent->eventFlag = ret;
            g_parent->state = TRANSFER_STATE_NEGOTIATING;
            ret = sceNetAdhocMatchingSelectTarget(g_parent->matchingId, addr, 0, NULL);
            if (ret < 0) {
                g_parent->state = TRANSFER_STATE_DONE;
                if (ret >= (s32)MATCHING_ERROR_UNKNOWN_TARGET && ret <= (s32)MATCHING_ERROR_TARGET_NOT_READY)
                    ret = SCE_NET_ADHOC_TRANSFER_ERROR_NOT_ESTABLISHED;
                sceKernelDeleteEventFlag(g_parent->eventFlag);
            } else {
                sceKernelWaitEventFlag(g_parent->eventFlag, 3, 0x11, &bits, NULL);
                sceKernelDeleteEventFlag(g_parent->eventFlag);
                if (bits & 2) {
                    ret = SCE_NET_ADHOC_TRANSFER_ERROR_ABORTED;
                } else {
                    if (g_parent->state != TRANSFER_STATE_CONNECTED)
                        ret = SCE_NET_ADHOC_TRANSFER_ERROR_NOT_ESTABLISHED;
                    sceKernelMemcpy(g_parent->peerAddr, addr, 6);
                }
            }
        }
        break;
    case 0:
        ret = sceNetAdhocMatchingCancelTarget(g_parent->matchingId, addr);
        if (ret == (s32)MATCHING_ERROR_UNKNOWN_TARGET)
            ret = 0;
        break;
    case 2:
        sceNetAdhocMatchingStop(g_parent->matchingId);
        g_parent->state = TRANSFER_STATE_DONE;
        break;
    default:
        ret = SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_ARG;
        break;
    }
    return ret;
}

/* Subroutine sceNetAdhocTransferSendParent - Address 0x000009D8 */
s32 sceNetAdhocTransferSendParent(u32 size, void *arg, SceNetAdhocTransferSendCallback callback)
{
    s32 ret;

    if (!g_parentInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_parent == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED;
    if (callback == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE;
    if (g_parent->state != TRANSFER_STATE_CONNECTED)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE;

    ret = adhocTransferPtpSend(&g_parent->ptpId, g_parent->peerAddr, size, arg, callback);
    g_parent->state = TRANSFER_STATE_DONE;
    if (ret == (s32)ADHOC_ERROR_SOCKET_ALERTED)
        ret = SCE_NET_ADHOC_TRANSFER_ERROR_ABORTED;
    return ret;
}

/* Subroutine sceNetAdhocTransferRecvParent - Address 0x00000A80 */
s32 sceNetAdhocTransferRecvParent(void *buf, s32 bufSize, void *arg, SceNetAdhocTransferRecvCallback callback)
{
    s32 ret;

    if (!g_parentInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_parent == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED;
    if (callback == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_ARG;
    if (g_parent->state != TRANSFER_STATE_CONNECTED)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE;

    ret = adhocTransferPtpRecv(&g_parent->ptpId, g_parent->peerAddr, buf, bufSize, arg, callback);
    g_parent->state = TRANSFER_STATE_DONE;
    if (ret == (s32)ADHOC_ERROR_SOCKET_ALERTED)
        ret = SCE_NET_ADHOC_TRANSFER_ERROR_ABORTED;
    return ret;
}

/* Subroutine adhocTransferParentHandler - Address 0x00000B30 */
static void adhocTransferParentHandler(s32 id, s32 event, u8 *addr, s32 optLen, void *opt)
{
    SceNetAdhocTransferPeerInfo *req;
    s32 intr;

    if (id != g_parent->matchingId)
        return;

    switch (event) {
    case SCE_NET_ADHOC_MATCHING_EVENT_REQUEST:
        intr = sceKernelCpuSuspendIntr();
        if (g_parent->state == TRANSFER_STATE_STARTED) {
            req = adhocTransferAlloc(sizeof(SceNetAdhocTransferPeerInfo));
            if (req != NULL) {
                req->optLen = optLen;
                req->opt = NULL;
                if (optLen != 0) {
                    req->opt = adhocTransferAlloc(optLen);
                    if (req->opt == NULL) {
                        adhocTransferFree(req);
                        sceKernelCpuResumeIntr(intr);
                        break;
                    }
                    sceKernelMemcpy(req->opt, opt, optLen);
                }
                sceKernelMemcpy(req->addr, addr, 6);
                adhocTransferRequestPush(g_parent, req);
            }
        }
        sceKernelCpuResumeIntr(intr);
        break;
    case SCE_NET_ADHOC_MATCHING_EVENT_ESTABLISHED:
        intr = sceKernelCpuSuspendIntr();
        if (g_parent->state == TRANSFER_STATE_NEGOTIATING) {
            g_parent->state = TRANSFER_STATE_CONNECTED;
            sceKernelSetEventFlag(g_parent->eventFlag, 1);
        }
        sceKernelCpuResumeIntr(intr);
        break;
    case SCE_NET_ADHOC_MATCHING_EVENT_CANCEL:
    case SCE_NET_ADHOC_MATCHING_EVENT_TIMEOUT:
    case SCE_NET_ADHOC_MATCHING_EVENT_ERROR:
    case SCE_NET_ADHOC_MATCHING_EVENT_BYE:
        intr = sceKernelCpuSuspendIntr();
        if (g_parent->state == TRANSFER_STATE_NEGOTIATING && sceNetMemcmp(g_parent->peerAddr, addr, 6) == 0) {
            g_parent->state = TRANSFER_STATE_DONE;
            sceKernelSetEventFlag(g_parent->eventFlag, 1);
        } else if (g_parent->state == TRANSFER_STATE_STARTED) {
            req = adhocTransferRequestFind(g_parent, addr);
            if (req != NULL) {
                adhocTransferRequestRemove(g_parent, req);
                adhocTransferFree(req);
            }
        }
        sceKernelCpuResumeIntr(intr);
        break;
    }
}

/* Subroutine adhocTransferRequestPush - Address 0x00000D14 */
static void adhocTransferRequestPush(SceNetAdhocTransferParent *parent, SceNetAdhocTransferPeerInfo *req)
{
    req->next = NULL;
    if (parent->requestTail == NULL)
        parent->requestHead = req;
    else
        parent->requestTail->next = req;
    parent->requestTail = req;
}

/* Subroutine adhocTransferRequestPop - Address 0x00000D30 */
static SceNetAdhocTransferPeerInfo *adhocTransferRequestPop(SceNetAdhocTransferParent *parent)
{
    SceNetAdhocTransferPeerInfo *req = parent->requestHead;

    if (req != NULL) {
        parent->requestHead = req->next;
        if (parent->requestHead == NULL)
            parent->requestTail = NULL;
        req->next = NULL;
    }
    return req;
}

/* Subroutine adhocTransferRequestFront - Address 0x00000D58 */
static SceNetAdhocTransferPeerInfo *adhocTransferRequestFront(SceNetAdhocTransferParent *parent)
{
    return parent->requestHead;
}

/* Subroutine adhocTransferRequestFind - Address 0x00000D60 */
static SceNetAdhocTransferPeerInfo *adhocTransferRequestFind(SceNetAdhocTransferParent *parent, u8 *addr)
{
    SceNetAdhocTransferPeerInfo *req;

    for (req = parent->requestHead; req != NULL; req = req->next) {
        if (sceNetMemcmp(req->addr, addr, 6) == 0)
            break;
    }
    return req;
}

/* Subroutine adhocTransferRequestRemove - Address 0x00000DB8 */
static void adhocTransferRequestRemove(SceNetAdhocTransferParent *parent, SceNetAdhocTransferPeerInfo *req)
{
    SceNetAdhocTransferPeerInfo *cur;
    SceNetAdhocTransferPeerInfo *prev = NULL;

    for (cur = parent->requestHead; cur != NULL; prev = cur, cur = cur->next) {
        if (cur == req) {
            if (prev != NULL)
                prev->next = req->next;
            else
                parent->requestHead = req->next;
            break;
        }
    }
    if (req == parent->requestTail)
        parent->requestTail = prev;
    req->next = NULL;
}

/* Subroutine sceNetAdhocTransferInitParent - Address 0x00000E08 */
s32 sceNetAdhocTransferInitParent(SceSize poolSize)
{
    s32 ret;

    if (g_parentInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_ALREADY_INIT;

    ret = adhocTransferCreatePool(poolSize);
    if (ret < 0)
        return ret;
    g_parentInit = 1;
    return 0;
}

/* Subroutine sceNetAdhocTransferStartParent - Address 0x00000E58 */
s32 sceNetAdhocTransferStartParent(s32 eventPriority, s32 inputPriority)
{
    s32 ret;

    if (!g_parentInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_parent == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED;
    if (g_parent->state != TRANSFER_STATE_STOPPED)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE;

    g_parent->state = TRANSFER_STATE_STARTED;
    ret = sceNetAdhocMatchingStart(g_parent->matchingId, eventPriority, 0x1C00, inputPriority, 0, g_parent->optLen,
                                   g_parent->opt);
    if (ret < 0) {
        g_parent->state = TRANSFER_STATE_STOPPED;
        return ret;
    }
    return 0;
}

/* Subroutine sceNetAdhocTransferAbortReplySession - Address 0x00000EF0 */
s32 sceNetAdhocTransferAbortReplySession(void)
{
    s32 intr;

    if (!g_parentInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_parent == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED;

    intr = sceKernelCpuSuspendIntr();
    if (g_parent->state != TRANSFER_STATE_NEGOTIATING) {
        sceKernelCpuResumeIntr(intr);
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE;
    }
    g_parent->state = TRANSFER_STATE_DONE;
    sceKernelSetEventFlag(g_parent->eventFlag, 2);
    sceKernelCpuResumeIntr(intr);
    return 0;
}

/* Subroutine sceNetAdhocTransferSocketAbortParent - Address 0x00000F94 */
s32 sceNetAdhocTransferSocketAbortParent(void)
{
    if (!g_parentInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_parent == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED;
    if (g_parent->state != TRANSFER_STATE_CONNECTED || g_parent->ptpId <= 0)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE;

    adhocTransferSocketAbort(g_parent->ptpId);
    return 0;
}

/* Subroutine sceNetAdhocTransferStopParent - Address 0x00001000 */
s32 sceNetAdhocTransferStopParent(void)
{
    SceNetAdhocTransferPeerInfo *req;

    if (!g_parentInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_parent == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED;

    sceNetAdhocMatchingStop(g_parent->matchingId);
    g_parent->state = TRANSFER_STATE_STOPPED;
    sceKernelMemset(g_parent->peerAddr, 0, 6);
    while ((req = adhocTransferRequestPop(g_parent)) != NULL)
        adhocTransferFree(req);
    return 0;
}

/* Subroutine sceNetAdhocTransferDeleteParent - Address 0x00001088 */
s32 sceNetAdhocTransferDeleteParent(void)
{
    if (!g_parentInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_parent == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED;
    if (g_parent->state != TRANSFER_STATE_STOPPED)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE;

    sceNetAdhocMatchingDelete(g_parent->matchingId);
    adhocTransferFree(g_parent->opt);
    g_parent = NULL;
    return 0;
}

/* Subroutine sceNetAdhocTransferTermParent - Address 0x000010FC */
s32 sceNetAdhocTransferTermParent(void)
{
    if (!g_parentInit)
        return 0;
    if (g_parent != NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_BUSY;

    adhocTransferDeletePool();
    g_parentInit = 0;
    return 0;
}

/* Subroutine sceNetAdhocTransferGetMallocStatParent - Address 0x00001150 */
s32 sceNetAdhocTransferGetMallocStatParent(SceKernelVplInfo *info)
{
    if (!g_parentInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (info == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_ARG;
    return adhocTransferGetPoolStatus(info);
}

/* Subroutine sceNetAdhocTransferCreateChild - Address 0x0000118C */
s32 sceNetAdhocTransferCreateChild(SceSize optLen, void *opt)
{
    s32 ret;

    if (!g_childInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_child != NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_BUSY;

    sceKernelMemset(&g_childBuf, 0, sizeof(g_childBuf));
    g_childBuf.state = TRANSFER_STATE_STOPPED;
    g_child = &g_childBuf;
    g_child->optLen = optLen;
    g_child->opt = NULL;
    if (optLen != 0) {
        g_child->opt = adhocTransferAlloc(optLen);
        if (g_child->opt == NULL) {
            g_child = NULL;
            return SCE_NET_ADHOC_TRANSFER_ERROR_NO_MEMORY;
        }
        sceKernelMemcpy(g_child->opt, opt, g_child->optLen);
    }
    sceKernelMemset(g_child->peerAddr, 0, 6);

    ret = sceNetAdhocMatchingCreate(SCE_NET_ADHOC_MATCHING_MODE_CHILD, 2, ADHOC_TRANSFER_PORT, 0x800, 1000000,
                                    30000000, 3, 1000000, adhocTransferChildHandler);
    if (ret < 0) {
        adhocTransferFree(g_child->opt);
        g_child = NULL;
        return ret;
    }
    g_child->matchingId = ret;
    return 0;
}

/* Subroutine sceNetAdhocTransferGetParentList - Address 0x000012DC */
s32 sceNetAdhocTransferGetParentList(s32 *bufLen, void *buf)
{
    SceNetAdhocTransferPeerInfo *peer;
    SceNetAdhocTransferPeerInfo *next;
    SceNetAdhocTransferPeerInfo *entry;
    SceNetAdhocTransferPeerInfo *prev = NULL;
    s32 used = 0;
    s32 need;

    if (!g_childInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_child == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED;
    if (g_child->state != TRANSFER_STATE_STARTED)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE;

    sceKernelLockLwMutex(&g_peerMutex.mutex, 1, NULL);
    for (peer = g_peerList; peer != NULL; peer = next) {
        entry = (SceNetAdhocTransferPeerInfo *)((u8 *)buf + used);
        next = peer->next;
        need = used + ((peer->optLen + 3) & ~3) + sizeof(SceNetAdhocTransferPeerInfo);
        if (buf != NULL) {
            if (*bufLen < need)
                break;
            sceKernelMemcpy(entry->addr, peer->addr, 6);
            entry->optLen = peer->optLen;
            entry->opt = entry + 1;
            sceKernelMemcpy(entry->opt, peer->opt, peer->optLen);
            entry->next = NULL;
            if (prev != NULL)
                prev->next = entry;
            prev = entry;
            g_peerList = peer->next;
            adhocTransferFree(peer->opt);
            adhocTransferFree(peer);
        }
        used = need;
    }
    sceKernelUnlockLwMutex(&g_peerMutex.mutex, 1);
    *bufLen = used;
    return 0;
}

/* Subroutine sceNetAdhocTransferRequestSession - Address 0x00001460 */
s32 sceNetAdhocTransferRequestSession(u8 *addr)
{
    u32 bits;
    s32 ret;

    if (!g_childInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_child == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED;
    if (g_child->state != TRANSFER_STATE_STARTED)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE;
    if (addr == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_ARG;

    ret = sceKernelCreateEventFlag("SceNetAdhocTransferRequestSession", 0, 0, NULL);
    if (ret < 0)
        return ret;

    g_child->eventFlag = ret;
    sceKernelMemcpy(g_child->peerAddr, addr, 6);
    g_child->state = TRANSFER_STATE_NEGOTIATING;
    ret = sceNetAdhocMatchingSelectTarget(g_child->matchingId, addr, g_child->optLen, g_child->opt);
    if (ret < 0) {
        g_child->state = TRANSFER_STATE_DONE;
        if (ret >= (s32)MATCHING_ERROR_UNKNOWN_TARGET && ret <= (s32)MATCHING_ERROR_TARGET_NOT_READY)
            ret = SCE_NET_ADHOC_TRANSFER_ERROR_REJECTED;
        sceKernelDeleteEventFlag(g_child->eventFlag);
    } else {
        sceKernelWaitEventFlag(g_child->eventFlag, 3, 0x11, &bits, NULL);
        sceKernelDeleteEventFlag(g_child->eventFlag);
        if (bits & 2)
            ret = SCE_NET_ADHOC_TRANSFER_ERROR_ABORTED;
        else if (g_child->state == TRANSFER_STATE_CONNECTED)
            ret = 0;
        else
            ret = SCE_NET_ADHOC_TRANSFER_ERROR_REJECTED;
    }
    return ret;
}

/* Subroutine sceNetAdhocTransferSendChild - Address 0x000015CC */
s32 sceNetAdhocTransferSendChild(u32 size, void *arg, SceNetAdhocTransferSendCallback callback)
{
    s32 ret;

    if (!g_childInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_child == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED;
    if (callback == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE;
    if (g_child->state != TRANSFER_STATE_CONNECTED)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE;

    ret = adhocTransferPtpSend(&g_child->ptpId, g_child->peerAddr, size, arg, callback);
    g_child->state = TRANSFER_STATE_DONE;
    if (ret == (s32)ADHOC_ERROR_SOCKET_ALERTED)
        ret = SCE_NET_ADHOC_TRANSFER_ERROR_ABORTED;
    return ret;
}

/* Subroutine sceNetAdhocTransferRecvChild - Address 0x00001674 */
s32 sceNetAdhocTransferRecvChild(void *buf, s32 bufSize, void *arg, SceNetAdhocTransferRecvCallback callback)
{
    s32 ret;

    if (!g_childInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_child == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED;
    if (callback == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_ARG;
    if (g_child->state != TRANSFER_STATE_CONNECTED)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE;

    ret = adhocTransferPtpRecv(&g_child->ptpId, g_child->peerAddr, buf, bufSize, arg, callback);
    g_child->state = TRANSFER_STATE_DONE;
    if (ret == (s32)ADHOC_ERROR_SOCKET_ALERTED)
        ret = SCE_NET_ADHOC_TRANSFER_ERROR_ABORTED;
    return ret;
}

/* Subroutine adhocTransferChildHandler - Address 0x00001724 */
static void adhocTransferChildHandler(s32 id, s32 event, u8 *addr, s32 optLen, void *opt)
{
    SceNetAdhocTransferPeerInfo *peer;
    s32 intr;

    if (id != g_child->matchingId)
        return;

    switch (event) {
    case SCE_NET_ADHOC_MATCHING_EVENT_HELLO:
        if (g_child->state != TRANSFER_STATE_STARTED)
            break;
        sceKernelLockLwMutex(&g_peerMutex.mutex, 1, NULL);
        peer = adhocTransferPeerFind(addr);
        if (peer != NULL) {
            if (peer->optLen == optLen && sceNetMemcmp(peer->opt, opt, optLen) == 0) {
                sceKernelUnlockLwMutex(&g_peerMutex.mutex, 1);
                break;
            }
            adhocTransferPeerRemove(peer);
            if (peer->optLen != 0)
                adhocTransferFree(peer->opt);
        } else {
            peer = adhocTransferAlloc(sizeof(SceNetAdhocTransferPeerInfo));
            if (peer == NULL) {
                sceKernelUnlockLwMutex(&g_peerMutex.mutex, 1);
                break;
            }
        }
        sceKernelMemset(peer, 0, sizeof(SceNetAdhocTransferPeerInfo));
        if (adhocTransferPeerSet(peer, addr, optLen, opt) < 0)
            adhocTransferFree(peer);
        else
            adhocTransferPeerAppend(peer);
        sceKernelUnlockLwMutex(&g_peerMutex.mutex, 1);
        break;
    case SCE_NET_ADHOC_MATCHING_EVENT_ACCEPT:
        intr = sceKernelCpuSuspendIntr();
        if (g_child->state == TRANSFER_STATE_NEGOTIATING) {
            g_child->state = TRANSFER_STATE_CONNECTED;
            sceKernelSetEventFlag(g_child->eventFlag, 1);
        }
        sceKernelCpuResumeIntr(intr);
        break;
    case SCE_NET_ADHOC_MATCHING_EVENT_DENY:
    case SCE_NET_ADHOC_MATCHING_EVENT_ERROR:
    denied:
        intr = sceKernelCpuSuspendIntr();
        if (g_child->state == TRANSFER_STATE_NEGOTIATING && sceNetMemcmp(g_child->peerAddr, addr, 6) == 0) {
            g_child->state = TRANSFER_STATE_DONE;
            sceKernelSetEventFlag(g_child->eventFlag, 1);
        }
        sceKernelCpuResumeIntr(intr);
        break;
    case SCE_NET_ADHOC_MATCHING_EVENT_TIMEOUT:
    case SCE_NET_ADHOC_MATCHING_EVENT_BYE:
        if (g_child->state != TRANSFER_STATE_STARTED)
            goto denied;
        sceKernelLockLwMutex(&g_peerMutex.mutex, 1, NULL);
        peer = adhocTransferPeerFind(addr);
        if (peer != NULL) {
            adhocTransferPeerRemove(peer);
            adhocTransferFree(peer->opt);
            adhocTransferFree(peer);
        }
        sceKernelUnlockLwMutex(&g_peerMutex.mutex, 1);
        break;
    }
}

/* Subroutine adhocTransferPeerSet - Address 0x00001988 */
static s32 adhocTransferPeerSet(SceNetAdhocTransferPeerInfo *peer, u8 *addr, s32 optLen, void *opt)
{
    peer->optLen = optLen;
    peer->opt = NULL;
    if (optLen != 0) {
        peer->opt = adhocTransferAlloc(optLen);
        if (peer->opt == NULL)
            return -1;
    }
    peer->optLen = optLen;
    sceKernelMemcpy(peer->opt, opt, optLen);
    sceKernelMemcpy(peer->addr, addr, 6);
    return 0;
}

/* Subroutine adhocTransferPeerFind - Address 0x00001A1C */
static SceNetAdhocTransferPeerInfo *adhocTransferPeerFind(u8 *addr)
{
    SceNetAdhocTransferPeerInfo *peer;

    for (peer = g_peerList; peer != NULL; peer = peer->next) {
        if (sceNetMemcmp(peer->addr, addr, 6) == 0)
            break;
    }
    return peer;
}

/* Subroutine adhocTransferPeerAppend - Address 0x00001A78 */
static void adhocTransferPeerAppend(SceNetAdhocTransferPeerInfo *peer)
{
    SceNetAdhocTransferPeerInfo *cur;

    if (g_peerList == NULL) {
        g_peerList = peer;
    } else {
        for (cur = g_peerList; cur->next != NULL; cur = cur->next)
            ;
        cur->next = peer;
    }
    peer->next = NULL;
}

/* Subroutine adhocTransferPeerRemove - Address 0x00001ABC */
static void adhocTransferPeerRemove(SceNetAdhocTransferPeerInfo *peer)
{
    SceNetAdhocTransferPeerInfo *prev;
    SceNetAdhocTransferPeerInfo *cur;

    if (g_peerList == peer) {
        g_peerList = peer->next;
    } else {
        prev = g_peerList;
        for (cur = prev->next; cur != peer && cur != NULL; cur = cur->next)
            prev = cur;
        if (cur == peer)
            prev->next = peer->next;
    }
    peer->next = NULL;
}

/* Subroutine sceNetAdhocTransferInitChild - Address 0x00001B18 */
s32 sceNetAdhocTransferInitChild(SceSize poolSize)
{
    s32 ret;

    if (g_childInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_ALREADY_INIT;

    ret = adhocTransferCreatePool(poolSize);
    if (ret < 0)
        return ret;
    ret = sceKernelCreateLwMutex(&g_peerMutex.mutex, "SceNetAdhocTransferChild", 0, 0, NULL);
    if (ret < 0) {
        adhocTransferDeletePool();
        return ret;
    }
    g_childInit = 1;
    return 0;
}

/* Subroutine sceNetAdhocTransferStartChild - Address 0x00001BAC */
s32 sceNetAdhocTransferStartChild(s32 eventPriority, s32 inputPriority)
{
    s32 ret;

    if (!g_childInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_child == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED;
    if (g_child->state != TRANSFER_STATE_STOPPED)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE;

    g_child->state = TRANSFER_STATE_STARTED;
    ret = sceNetAdhocMatchingStart(g_child->matchingId, eventPriority, 0x1C00, inputPriority, 0, 0, NULL);
    if (ret < 0) {
        g_child->state = TRANSFER_STATE_STOPPED;
        return ret;
    }
    return 0;
}

/* Subroutine sceNetAdhocTransferAbortRequestSession - Address 0x00001C44 */
s32 sceNetAdhocTransferAbortRequestSession(void)
{
    s32 intr;

    if (!g_childInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_child == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED;

    intr = sceKernelCpuSuspendIntr();
    if (g_child->state != TRANSFER_STATE_NEGOTIATING) {
        sceKernelCpuResumeIntr(intr);
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE;
    }
    g_child->state = TRANSFER_STATE_DONE;
    sceKernelSetEventFlag(g_child->eventFlag, 2);
    sceKernelCpuResumeIntr(intr);
    return 0;
}

/* Subroutine sceNetAdhocTransferSocketAbortChild - Address 0x00001CE8 */
s32 sceNetAdhocTransferSocketAbortChild(void)
{
    if (!g_childInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_child == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED;
    if (g_child->state != TRANSFER_STATE_CONNECTED || g_child->ptpId <= 0)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE;

    adhocTransferSocketAbort(g_child->ptpId);
    return 0;
}

/* Subroutine sceNetAdhocTransferStopChild - Address 0x00001D54 */
s32 sceNetAdhocTransferStopChild(void)
{
    SceNetAdhocTransferPeerInfo *peer;
    SceNetAdhocTransferPeerInfo *next;

    if (!g_childInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_child == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED;

    sceNetAdhocMatchingStop(g_child->matchingId);
    g_child->state = TRANSFER_STATE_STOPPED;
    sceKernelMemset(g_child->peerAddr, 0, 6);
    sceKernelLockLwMutex(&g_peerMutex.mutex, 1, NULL);
    for (peer = g_peerList; peer != NULL; peer = next) {
        next = peer->next;
        adhocTransferFree(peer->opt);
        adhocTransferFree(peer);
    }
    g_peerList = NULL;
    sceKernelUnlockLwMutex(&g_peerMutex.mutex, 1);
    return 0;
}

/* Subroutine sceNetAdhocTransferDeleteChild - Address 0x00001E24 */
s32 sceNetAdhocTransferDeleteChild(void)
{
    if (!g_childInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (g_child == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_CREATED;
    if (g_child->state != TRANSFER_STATE_STOPPED)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_STATE;

    sceNetAdhocMatchingDelete(g_child->matchingId);
    g_child = NULL;
    return 0;
}

/* Subroutine sceNetAdhocTransferTermChild - Address 0x00001E8C */
s32 sceNetAdhocTransferTermChild(void)
{
    if (!g_childInit)
        return 0;
    if (g_child != NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_BUSY;

    sceKernelDeleteLwMutex(&g_peerMutex.mutex);
    adhocTransferDeletePool();
    g_childInit = 0;
    return 0;
}

/* Subroutine sceNetAdhocTransferGetMallocStatChild - Address 0x00001EF0 */
s32 sceNetAdhocTransferGetMallocStatChild(SceKernelVplInfo *info)
{
    if (!g_childInit)
        return SCE_NET_ADHOC_TRANSFER_ERROR_NOT_INITIALIZED;
    if (info == NULL)
        return SCE_NET_ADHOC_TRANSFER_ERROR_INVALID_ARG;
    return adhocTransferGetPoolStatus(info);
}
