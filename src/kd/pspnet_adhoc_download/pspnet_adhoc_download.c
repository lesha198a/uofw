/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNetAdhocDownload_Library (pspnet_adhoc_download.prx): sends data from one PSP to others over ad hoc PTP sockets,
 * using adhoc matching to find each other. It has a server (one client at a time), a client and a distribution
 * server (several clients at once, one worker thread each).
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet_adhoc_download),
 * checked against and corrected for the 6.60 module.
 */

#include <common_imp.h>

#include <interruptman.h>
#include <threadman_kernel.h>
#include <threadman_user.h>
#include <usersystemlib_kernel.h>

#include <net/psp_net_error.h>
#include <net/pspnet.h>
#include <net/pspnet_adhoc.h>
#include <net/pspnet_adhoc_download.h>
#include <net/pspnet_adhoc_matching.h>
#include <utility/utility_sysparam.h>

SCE_MODULE_INFO("sceNetAdhocDownload_Library", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START,
                1, 4);
SCE_SDK_VERSION(SDK_VERSION);

/* The memory partitions a pool or a worker's stack can be in. */
#define USER_PARTITION                      2
#define VSHELL_PARTITION                    5

#define ADHOC_DOWNLOAD_PORT                 0x8001 /* Matching and PTP port. */
#define MATCHING_BUF_SIZE                   2048
#define MATCHING_HELLO_INTERVAL             1000000
#define MATCHING_KEEPALIVE_INTERVAL         30000000
#define MATCHING_INIT_COUNT                 3
#define MATCHING_REXMT_INTERVAL             1000000

#define PTP_SEND_BUF_SIZE                   0x2D20
#define PTP_RECV_BUF_SIZE                   0xB480
#define PTP_RETRY_DELAY                     200000
#define PTP_RETRY_COUNT                     50
#define PTP_TIMEOUT                         10000000
#define PTP_ALERT_FLAGS                     0x3F0
#define PTP_CHUNK_SIZE                      1444

/* Attempts to connect again while the client is not listening yet, and the delay between them. */
#define CONNECT_RETRIES                     20
#define CONNECT_RETRY_DELAY                 500000

#define MAX_WORKERS                         8

/* The tags of the matching data: a tag byte, a big endian 16 bit length and the value. */
#define TAG_NICKNAME                        1
#define TAG_DATA                            2
#define TAG_EXTRA                           3
#define EXTRA_SIZE                          8

/* Event flag bits. */
#define EVENT_DONE                          1
#define EVENT_ABORT                         2

/* The states of the server. */
enum {
    SERVER_STATE_STOPPED = 0,
    SERVER_STATE_LISTENING = 1,
    SERVER_STATE_REQUESTED = 2,
    SERVER_STATE_ACCEPTING = 3,
    SERVER_STATE_ESTABLISHED = 4,
    SERVER_STATE_DONE = 5
};

/* The states of the client. */
enum {
    CLIENT_STATE_STOPPED = 0,
    CLIENT_STATE_SEARCHING = 1,
    CLIENT_STATE_REQUESTING = 2,
    CLIENT_STATE_ESTABLISHED = 3,
    CLIENT_STATE_DONE = 4
};

/* The states of a distribution server's workers. */
enum {
    WORKER_STATE_STOPPED = 0,
    WORKER_STATE_IDLE = 1,
    WORKER_STATE_SELECTING = 2,
    WORKER_STATE_SENDING = 3,
    WORKER_STATE_DONE = 4
};

/* A client waiting for the server. */
typedef struct QueueItem {
    struct QueueItem *next;
    char nickname[SCE_NET_ADHOC_DOWNLOAD_NICKNAME_LEN]; // 4
    u8 addr[6]; // 132
    u8 padding[2]; // 138
} QueueItem; // size: 140

typedef struct {
    QueueItem *head;
    QueueItem *tail;
} Queue;

typedef struct {
    s32 state; // 0
    SceSize optLen; // 4
    void *opt; // 8
    SceNetAdhocDownloadRequestHandler handler; // 12
    SceNetAdhocDownloadProgress *progress; // 16
    s32 matchingId; // 20
    SceUID eventId; // 24
    s32 ptpId; // 28
    u8 peerAddr[6]; // 32
    char peerNickname[SCE_NET_ADHOC_DOWNLOAD_NICKNAME_LEN]; // 38
    Queue queue; // 168
} ServerContext; // size: 176

/* A server found by the client. */
typedef struct Peer {
    struct Peer *next; // 0
    SceSize optLen; // 4
    u8 *opt; // 8
    u8 addr[6]; // 12
    char nickname[SCE_NET_ADHOC_DOWNLOAD_NICKNAME_LEN]; // 18
    u32 dataLen; // 148
    void *data; // 152
    void *extra; // 156
} Peer; // size: 160

typedef struct {
    s32 state; // 0
    SceSize optLen; // 4
    void *opt; // 8
    SceNetAdhocDownloadServerHandler handler; // 12
    void *arg; // 16
    s32 matchingId; // 20
    SceUID eventId; // 24
    s32 ptpId; // 28
    u8 targetAddr[6]; // 32
} ClientContext; // size: 40

typedef struct {
    SceUID threadId; // 0
    s32 ptpId; // 4
    SceUID eventId; // 8
    s32 state; // 12
    s32 result; // 16
    u8 addr[6]; // 20
    u8 padding[2]; // 26
    char nickname[SCE_NET_ADHOC_DOWNLOAD_NICKNAME_LEN]; // 28
    u32 totalSize; // 156
    u32 sentSize; // 160
} Worker; // size: 164

typedef struct {
    s32 state; // 0
    s32 maxWorkers; // 4
    SceSize optLen; // 8
    void *opt; // 12
    s32 totalSize; // 16
    void *arg; // 20
    SceNetAdhocDownloadDistributeHandler handler; // 24
    s32 matchingId; // 28
    SceUID queueSemaId; // 32
    s32 maxConcurrent; // 36
    SceUID concurrentSemaId; // 40
    Worker *workers; // 44
    Queue queue; // 48
} DistributeContext; // size: 56

static void ServerMatchingHandler(s32 id, s32 event, u8 *addr, s32 optLen, void *opt);
static s32 ServerStart(s32 eventPriority, s32 eventStackSize, s32 eventPartition, s32 inputPriority,
                       s32 inputStackSize, s32 inputPartition);
static void ClientMatchingHandler(s32 id, s32 event, u8 *addr, s32 optLen, void *opt);
static s32 PeerParse(Peer *peer, u8 *addr, SceSize optLen, void *opt);
static Peer *PeerFind(u8 *addr);
static void PeerAdd(Peer *peer);
static void PeerRemove(Peer *peer);
static void *TlvFind(u8 tag, u8 *buf, SceSize size, u32 *len);
static s32 PoolCreate(SceSize size, s32 partition);
static void PoolDelete(void);
static void *PoolAlloc(SceSize size);
static void PoolFree(void *ptr);
static u8 *TlvWrite(u8 tag, const void *data, SceSize len, u8 *dst);
static void QueuePush(Queue *queue, QueueItem *item);
static QueueItem *QueuePop(Queue *queue);
static QueueItem *QueueFind(Queue *queue, u8 *addr);
static void QueueRemove(Queue *queue, QueueItem *item);
static void DistributeMatchingHandler(s32 id, s32 event, u8 *addr, s32 optLen, void *opt);
static Worker *WorkerFind(u8 *addr);
static s32 WorkerThread(SceSize args, void *argp);
static void WorkerReset(Worker *worker);
static s32 WorkerSend(s32 workerId);
static s32 DistributeCreate(s32 maxWorkers, s32 workerPriority, s32 workerStackSize, s32 workerPartition,
                            SceSize dataLen, const void *data, const void *extra, s32 totalSize, void *arg,
                            SceNetAdhocDownloadDistributeHandler handler, s32 maxConcurrent);
static s32 DistributeStart(s32 eventPriority, s32 eventStackSize, s32 eventPartition, s32 inputPriority,
                           s32 inputStackSize, s32 inputPartition);

static s32 g_serverInited; // 0x4470
static s32 g_clientInited; // 0x4474
static s32 g_distributeInited; // 0x4478
static ServerContext *g_server; // 0x447C
static DistributeContext *g_distribute; // 0x4480
static ServerContext g_serverBuf; // 0x4484
static DistributeContext g_distributeBuf; // 0x4534
static s32 g_recvAbort; // 0x456C
static ClientContext *g_client; // 0x4570
static Peer *g_peerList; // 0x4574
static ClientContext g_clientBuf; // 0x4578
static SceLwMutex g_clientMutex; // 0x45A0
static SceUID g_poolId; // 0x45C0
static s32 g_poolMaxUsed; // 0x45C4

/* Subroutine sceNetAdhocDownloadCreateServer - Address 0x00000000 */
s32 sceNetAdhocDownloadCreateServer(SceSize dataLen, const void *data, const void *extra,
                                    SceNetAdhocDownloadRequestHandler handler, SceNetAdhocDownloadProgress *progress)
{
    char nickname[SCE_NET_ADHOC_DOWNLOAD_NICKNAME_LEN];
    u8 *p;
    s32 res;

    if (_sceKernelCheckThreadStack() < 0xF40)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_serverInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (dataLen == 0 || data == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_ARG;
    if (g_server != NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_BUSY;

    res = sceUtilityGetSystemParamString(SCE_UTILITY_SYSTEMPARAM_ID_STRING_NICKNAME, nickname, sizeof(nickname));
    if (res < 0)
        return res;

    sceKernelMemset(&g_serverBuf, 0, sizeof(g_serverBuf));
    g_serverBuf.optLen = dataLen + 0x86;
    g_serverBuf.eventId = -1;
    g_serverBuf.state = SERVER_STATE_STOPPED;
    g_server = &g_serverBuf;
    if (extra != NULL)
        g_serverBuf.optLen = dataLen + 0x91;

    g_serverBuf.opt = PoolAlloc(g_serverBuf.optLen);
    if (g_server->opt == NULL) {
        g_server = NULL;
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NO_MEMORY;
    }

    p = TlvWrite(TAG_NICKNAME, nickname, sizeof(nickname), g_server->opt);
    p = TlvWrite(TAG_DATA, data, dataLen, p);
    if (extra != NULL)
        TlvWrite(TAG_EXTRA, extra, EXTRA_SIZE, p);

    g_server->handler = handler;
    g_server->progress = progress;
    if (progress != NULL && progress->size >= sizeof(*progress)) {
        progress->version = 0x20000;
        progress->sentSize = 0;
        progress->totalSize = 0;
    }

    sceKernelMemset(g_server->peerAddr, 0, sizeof(g_server->peerAddr));
    sceKernelMemset(g_server->peerNickname, 0, sizeof(g_server->peerNickname));

    res = sceNetAdhocMatchingCreate(SCE_NET_ADHOC_MATCHING_MODE_PARENT, 2, ADHOC_DOWNLOAD_PORT, MATCHING_BUF_SIZE,
                                    MATCHING_HELLO_INTERVAL, MATCHING_KEEPALIVE_INTERVAL, MATCHING_INIT_COUNT,
                                    MATCHING_REXMT_INTERVAL, ServerMatchingHandler);
    if (res < 0) {
        PoolFree(g_server->opt);
        g_server = NULL;
        return res;
    }

    g_server->matchingId = res;
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDownloadReplySession - Address 0x00000238 */
s32 sceNetAdhocDownloadReplySession(u8 *addr, s32 reply)
{
    QueueItem *item;
    u32 bits;
    s32 res;
    s32 intr;

    if (_sceKernelCheckThreadStack() < 0xFD0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_serverInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_server == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;
    if (g_server->state != SERVER_STATE_REQUESTED)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;

    switch (reply) {
    case SCE_NET_ADHOC_DOWNLOAD_REPLY_ACCEPT:
        res = sceNetAdhocMatchingSetHelloOpt(g_server->matchingId, 0, NULL);
        if (res < 0)
            return res;
        res = sceKernelCreateEventFlag("SceNetAdhocDownloadReplySession", 0, 0, NULL);
        if (res < 0)
            return res;
        g_server->eventId = res;
        g_server->state = SERVER_STATE_ACCEPTING;
        res = sceNetAdhocMatchingSelectTarget(g_server->matchingId, addr, 0, NULL);
        if (res < 0) {
            g_server->state = SERVER_STATE_DONE;
            if (res == (s32)SCE_NET_ADHOC_MATCHING_ERROR_UNKNOWN_TARGET
                || res == (s32)SCE_NET_ADHOC_MATCHING_ERROR_TARGET_NOT_READY)
                res = SCE_NET_ADHOC_DOWNLOAD_ERROR_SESSION_NOT_ACCEPTED;
            sceKernelDeleteEventFlag(g_server->eventId);
            g_server->eventId = -1;
            return res;
        }
        sceKernelWaitEventFlag(g_server->eventId, EVENT_DONE | EVENT_ABORT,
                               SCE_KERNEL_EW_OR | SCE_KERNEL_EW_CLEAR_ALL, &bits, NULL);
        sceKernelDeleteEventFlag(g_server->eventId);
        g_server->eventId = -1;
        if (bits & EVENT_ABORT)
            return SCE_NET_ADHOC_DOWNLOAD_ERROR_ABORTED;
        if (g_server->state != SERVER_STATE_ESTABLISHED)
            return SCE_NET_ADHOC_DOWNLOAD_ERROR_SESSION_NOT_ACCEPTED;
        return res;

    case SCE_NET_ADHOC_DOWNLOAD_REPLY_REJECT:
        res = sceNetAdhocMatchingCancelTarget(g_server->matchingId, addr);
        if (res == (s32)SCE_NET_ADHOC_MATCHING_ERROR_UNKNOWN_TARGET)
            res = 0;
        intr = sceKernelCpuSuspendIntr();
        item = QueuePop(&g_server->queue);
        if (item != NULL) {
            sceKernelMemcpy(g_server->peerAddr, item->addr, sizeof(item->addr));
            sceKernelMemcpy(g_server->peerNickname, item->nickname, sizeof(item->nickname));
            PoolFree(item);
        } else {
            sceKernelMemset(g_server->peerAddr, 0, sizeof(g_server->peerAddr));
            sceKernelMemset(g_server->peerNickname, 0, sizeof(g_server->peerNickname));
            g_server->state = SERVER_STATE_LISTENING;
        }
        sceKernelCpuResumeIntr(intr);
        if (g_server->state == SERVER_STATE_REQUESTED)
            g_server->handler(g_server->progress, g_server->peerAddr, g_server->peerNickname);
        return res;

    case SCE_NET_ADHOC_DOWNLOAD_REPLY_STOP_LISTENING:
        res = sceNetAdhocMatchingSetHelloOpt(g_server->matchingId, 0, NULL);
        if (res < 0)
            return res;
        g_server->state = SERVER_STATE_DONE;
        return res;

    default:
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_ARG;
    }
}

/* Subroutine sceNetAdhocDownloadSend - Address 0x00000510 */
s32 sceNetAdhocDownloadSend(s32 totalSize, void *arg, SceNetAdhocDownloadSendHandler handler)
{
    u8 addr[6];
    u32 bits;
    SceUInt timeout;
    u32 header;
    s32 len;
    void *chunk;
    s32 chunkSize;
    s32 retries = CONNECT_RETRIES;
    s32 ptpId;
    s32 offset;
    s32 res;

    if (_sceKernelCheckThreadStack() < 0xFA0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_serverInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_server == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;
    if (g_server->state != SERVER_STATE_ESTABLISHED)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;

    res = sceNetGetLocalEtherAddr(addr);
    if (res < 0)
        return res;
    res = sceKernelCreateEventFlag("SceNetAdhocDownloadSend", 0, 0, NULL);
    if (res < 0)
        return res;

    g_server->eventId = res;
    if (g_server->progress != NULL && g_server->progress->size >= sizeof(*g_server->progress))
        g_server->progress->totalSize = totalSize;

    for (;;) {
        ptpId = -1;
        res = sceKernelPollEventFlag(g_server->eventId, EVENT_ABORT, SCE_KERNEL_EW_OR | SCE_KERNEL_EW_CLEAR_ALL,
                                     &bits);
        if (res != (s32)SCE_ERROR_KERNEL_EVENT_FLAG_POLL_FAILED) {
            res = SCE_NET_ADHOC_DOWNLOAD_ERROR_ABORTED;
            goto end;
        }
        ptpId = sceNetAdhocPtpOpen(addr, ADHOC_DOWNLOAD_PORT, g_server->peerAddr, ADHOC_DOWNLOAD_PORT,
                                   PTP_SEND_BUF_SIZE, PTP_RETRY_DELAY, PTP_RETRY_COUNT, 0);
        res = ptpId;
        if (ptpId < 0)
            goto end;
        g_server->ptpId = ptpId;
        res = sceNetAdhocPtpConnect(ptpId, PTP_TIMEOUT, 0);
        if (res >= 0)
            break;
        if (res != (s32)SCE_NET_ADHOC_ERROR_CONNECTION_REFUSED || retries-- <= 0)
            goto end;
        g_server->ptpId = 0;
        sceNetAdhocPtpClose(ptpId, 0);
        timeout = CONNECT_RETRY_DELAY;
        sceKernelWaitEventFlag(g_server->eventId, EVENT_ABORT, SCE_KERNEL_EW_OR, &bits, &timeout);
    }

    header = pspWsbw(totalSize);
    len = sizeof(header);
    res = sceNetAdhocPtpSend(ptpId, &header, &len, 0, 0);
    if (res < 0)
        goto end;
    res = sceNetAdhocPtpFlush(ptpId, 0, 0);
    if (res < 0)
        goto end;

    for (; totalSize > 0; totalSize -= chunkSize) {
        if (handler(arg, &chunk, &chunkSize) < 0) {
            res = SCE_NET_ADHOC_DOWNLOAD_ERROR_SEND_CALLBACK;
            goto end;
        }
        for (offset = 0; offset < chunkSize; ) {
            len = chunkSize - offset;
            if ((u32)len > PTP_CHUNK_SIZE)
                len = PTP_CHUNK_SIZE;
            res = sceNetAdhocPtpSend(ptpId, (u8 *)chunk + offset, &len, 0, 0);
            offset += PTP_CHUNK_SIZE;
            if (res < 0)
                goto end;
            if (g_server->progress != NULL && g_server->progress->size >= sizeof(*g_server->progress))
                g_server->progress->sentSize += len;
        }
    }
    res = sceNetAdhocPtpFlush(ptpId, 0, 0);

end:
    g_server->state = SERVER_STATE_DONE;
    if (res == (s32)SCE_NET_ADHOC_ERROR_SOCKET_ALERTED)
        res = SCE_NET_ADHOC_DOWNLOAD_ERROR_ABORTED;
    g_server->ptpId = 0;
    if (ptpId >= 0)
        sceNetAdhocPtpClose(ptpId, 0);
    sceKernelDeleteEventFlag(g_server->eventId);
    g_server->eventId = -1;
    return res;
}

/* Subroutine sceNetAdhocDownloadAbortSend - Address 0x00000880 */
s32 sceNetAdhocDownloadAbortSend(void)
{
    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_serverInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_server == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;
    if (g_server->state != SERVER_STATE_ESTABLISHED)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;

    if (g_server->ptpId > 0)
        sceNetAdhocSetSocketAlert(g_server->ptpId, PTP_ALERT_FLAGS);
    if (g_server->eventId >= 0)
        sceKernelSetEventFlag(g_server->eventId, EVENT_ABORT);
    return SCE_ERROR_OK;
}

/* Subroutine ServerMatchingHandler - Address 0x00000928 */
static void ServerMatchingHandler(s32 id, s32 event, u8 *addr, s32 optLen, void *opt)
{
    QueueItem *item;
    void *nickname;
    u32 len;
    s32 intr;

    if (g_server->matchingId != id)
        return;

    switch (event) {
    case SCE_NET_ADHOC_MATCHING_EVENT_REQUEST:
        nickname = TlvFind(TAG_NICKNAME, opt, optLen, &len);
        if (nickname == NULL || len != SCE_NET_ADHOC_DOWNLOAD_NICKNAME_LEN)
            return;
        if (g_server->state == SERVER_STATE_LISTENING) {
            g_server->state = SERVER_STATE_REQUESTED;
            sceKernelMemcpy(g_server->peerAddr, addr, sizeof(g_server->peerAddr));
            sceKernelMemcpy(g_server->peerNickname, nickname, sizeof(g_server->peerNickname));
            g_server->handler(g_server->progress, g_server->peerAddr, g_server->peerNickname);
            return;
        }
        intr = sceKernelCpuSuspendIntr();
        if (g_server->state == SERVER_STATE_REQUESTED
            && sceNetMemcmp(g_server->peerAddr, addr, sizeof(g_server->peerAddr)) != 0) {
            item = PoolAlloc(sizeof(*item));
            if (item != NULL) {
                sceKernelMemcpy(item->addr, addr, sizeof(item->addr));
                sceKernelMemcpy(item->nickname, nickname, sizeof(item->nickname));
                QueuePush(&g_server->queue, item);
            }
        }
        sceKernelCpuResumeIntr(intr);
        break;

    case SCE_NET_ADHOC_MATCHING_EVENT_ESTABLISHED:
        intr = sceKernelCpuSuspendIntr();
        if (g_server->state == SERVER_STATE_ACCEPTING) {
            g_server->state = SERVER_STATE_ESTABLISHED;
            sceKernelSetEventFlag(g_server->eventId, EVENT_DONE);
        }
        sceKernelCpuResumeIntr(intr);
        break;

    case SCE_NET_ADHOC_MATCHING_EVENT_CANCEL:
    case SCE_NET_ADHOC_MATCHING_EVENT_TIMEOUT:
    case SCE_NET_ADHOC_MATCHING_EVENT_ERROR:
    case SCE_NET_ADHOC_MATCHING_EVENT_BYE:
        intr = sceKernelCpuSuspendIntr();
        if (g_server->state == SERVER_STATE_ACCEPTING
            && sceNetMemcmp(g_server->peerAddr, addr, sizeof(g_server->peerAddr)) == 0) {
            g_server->state = SERVER_STATE_DONE;
            sceKernelSetEventFlag(g_server->eventId, EVENT_DONE);
        } else if (g_server->state == SERVER_STATE_REQUESTED) {
            item = QueueFind(&g_server->queue, addr);
            if (item != NULL) {
                QueueRemove(&g_server->queue, item);
                PoolFree(item);
            }
        }
        sceKernelCpuResumeIntr(intr);
        break;
    }
}

/* Subroutine sceNetAdhocDownloadInitServer - Address 0x00000B84 */
s32 sceNetAdhocDownloadInitServer(SceSize poolSize)
{
    s32 res;

    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (g_serverInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_ALREADY_INITIALIZED;
    res = PoolCreate(poolSize, USER_PARTITION);
    if (res < 0)
        return res;
    g_serverInited = 1;
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDownloadInitServerWithMpid - Address 0x00000C04 */
s32 sceNetAdhocDownloadInitServerWithMpid(SceSize poolSize, s32 partition)
{
    s32 res;

    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (g_serverInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_ALREADY_INITIALIZED;
    if (partition != USER_PARTITION && partition != VSHELL_PARTITION)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_ARG;
    res = PoolCreate(poolSize, partition);
    if (res < 0)
        return res;
    g_serverInited = 1;
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDownloadStartServer - Address 0x00000CB0 */
s32 sceNetAdhocDownloadStartServer(s32 eventPriority, s32 eventStackSize, s32 inputPriority, s32 inputStackSize)
{
    if (_sceKernelCheckThreadStack() < 0xFD0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    return ServerStart(eventPriority, eventStackSize, USER_PARTITION, inputPriority, inputStackSize, USER_PARTITION);
}

/* Subroutine sceNetAdhocDownloadStartServerWithMpid - Address 0x00000D30 */
s32 sceNetAdhocDownloadStartServerWithMpid(s32 eventPriority, s32 eventStackSize, s32 eventPartition, s32 inputPriority,
                                           s32 inputStackSize, s32 inputPartition)
{
    if (_sceKernelCheckThreadStack() < 0xFD0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    return ServerStart(eventPriority, eventStackSize, eventPartition, inputPriority, inputStackSize, inputPartition);
}

/* Subroutine sceNetAdhocDownloadAbortReplySession - Address 0x00000DC8 */
s32 sceNetAdhocDownloadAbortReplySession(void)
{
    s32 intr;

    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_serverInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_server == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;

    intr = sceKernelCpuSuspendIntr();
    if (g_server->state != SERVER_STATE_ACCEPTING) {
        sceKernelCpuResumeIntr(intr);
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;
    }
    g_server->state = SERVER_STATE_DONE;
    sceKernelSetEventFlag(g_server->eventId, EVENT_ABORT);
    sceKernelCpuResumeIntr(intr);
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDownloadStopServer - Address 0x00000E80 */
s32 sceNetAdhocDownloadStopServer(void)
{
    QueueItem *item;

    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_serverInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_server == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;

    sceNetAdhocMatchingStop(g_server->matchingId);
    g_server->state = SERVER_STATE_STOPPED;
    sceKernelMemset(g_server->peerAddr, 0, sizeof(g_server->peerAddr));
    sceKernelMemset(g_server->peerNickname, 0, sizeof(g_server->peerNickname));
    while ((item = QueuePop(&g_server->queue)) != NULL)
        PoolFree(item);
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDownloadDeleteServer - Address 0x00000F38 */
s32 sceNetAdhocDownloadDeleteServer(void)
{
    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_serverInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_server == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;
    if (g_server->state != SERVER_STATE_STOPPED)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;

    sceNetAdhocMatchingDelete(g_server->matchingId);
    PoolFree(g_server->opt);
    g_server = NULL;
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDownloadTermServer - Address 0x00000FC0 */
s32 sceNetAdhocDownloadTermServer(void)
{
    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_serverInited)
        return SCE_ERROR_OK;
    if (g_server != NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_BUSY;
    PoolDelete();
    g_serverInited = 0;
    return SCE_ERROR_OK;
}

/* Subroutine ServerStart - Address 0x00001028 */
static s32 ServerStart(s32 eventPriority, s32 eventStackSize, s32 eventPartition, s32 inputPriority,
                       s32 inputStackSize, s32 inputPartition)
{
    s32 res;

    if (!g_serverInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_server == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;
    if (g_server->state != SERVER_STATE_STOPPED)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;

    g_server->state = SERVER_STATE_LISTENING;
    res = sceNetAdhocMatchingStartInternal(g_server->matchingId, eventPriority, eventStackSize, eventPartition,
                                           inputPriority, inputStackSize, inputPartition, g_server->optLen,
                                           g_server->opt);
    if (res < 0) {
        g_server->state = SERVER_STATE_STOPPED;
        return res;
    }
    if (g_server->progress != NULL && g_server->progress->size >= sizeof(*g_server->progress)) {
        g_server->progress->totalSize = 0;
        g_server->progress->sentSize = 0;
    }
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDownloadCreateClient - Address 0x00001100 */
s32 sceNetAdhocDownloadCreateClient(SceNetAdhocDownloadServerHandler handler, void *arg)
{
    char nickname[SCE_NET_ADHOC_DOWNLOAD_NICKNAME_LEN];
    s32 res;

    if (_sceKernelCheckThreadStack() < 0xF50)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_clientInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_client != NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_BUSY;

    res = sceUtilityGetSystemParamString(SCE_UTILITY_SYSTEMPARAM_ID_STRING_NICKNAME, nickname, sizeof(nickname));
    if (res < 0)
        return res;

    sceKernelMemset(&g_clientBuf, 0, sizeof(g_clientBuf));
    g_clientBuf.optLen = 0x83;
    g_clientBuf.state = CLIENT_STATE_STOPPED;
    g_client = &g_clientBuf;
    g_clientBuf.opt = PoolAlloc(0x83);
    if (g_client->opt == NULL) {
        g_client = NULL;
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NO_MEMORY;
    }

    TlvWrite(TAG_NICKNAME, nickname, sizeof(nickname), g_client->opt);
    g_client->handler = handler;
    g_client->arg = arg;
    sceKernelMemset(g_client->targetAddr, 0, sizeof(g_client->targetAddr));

    res = sceNetAdhocMatchingCreate(SCE_NET_ADHOC_MATCHING_MODE_CHILD, 2, ADHOC_DOWNLOAD_PORT, MATCHING_BUF_SIZE,
                                    MATCHING_HELLO_INTERVAL, MATCHING_KEEPALIVE_INTERVAL, MATCHING_INIT_COUNT,
                                    MATCHING_REXMT_INTERVAL, ClientMatchingHandler);
    if (res < 0) {
        PoolFree(g_client->opt);
        g_client = NULL;
        return res;
    }

    g_client->matchingId = res;
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDownloadGetServerList - Address 0x00001284 */
s32 sceNetAdhocDownloadGetServerList(s32 *bufLen, void *buf)
{
    SceNetAdhocDownloadServerInfo *info;
    SceNetAdhocDownloadServerInfo *prev;
    Peer *peer;
    Peer *next;
    s32 size;
    s32 newSize;

    if (_sceKernelCheckThreadStack() < 0xFD0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_clientInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_client == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;
    if (g_client->state != CLIENT_STATE_SEARCHING)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;

    sceKernelLockLwMutex(&g_clientMutex, 1, NULL);
    prev = NULL;
    size = 0;
    for (peer = g_peerList; peer != NULL; peer = next) {
        info = (SceNetAdhocDownloadServerInfo *)((u8 *)buf + size);
        newSize = ((peer->dataLen + 3) & ~3) + sizeof(*info);
        if (peer->extra != NULL)
            newSize = ((peer->dataLen + 3) & ~3) + sizeof(*info) + EXTRA_SIZE;
        next = peer->next;
        newSize += size;
        if (buf != NULL) {
            if (*bufLen < newSize)
                break;
            sceKernelMemcpy(info->addr, peer->addr, sizeof(info->addr));
            sceKernelMemcpy(info->nickname, peer->nickname, sizeof(info->nickname));
            info->data = info + 1;
            info->dataLen = peer->dataLen;
            sceKernelMemcpy(info + 1, peer->data, peer->dataLen);
            if (peer->extra != NULL) {
                info->extra = (u8 *)info + ((peer->dataLen + 3) & ~3) + sizeof(*info);
                sceKernelMemcpy(info->extra, peer->extra, EXTRA_SIZE);
            } else {
                info->extra = NULL;
            }
            info->next = NULL;
            if (prev != NULL)
                prev->next = info;
            prev = info;
            g_peerList = peer->next;
            PoolFree(peer->opt);
            PoolFree(peer);
        }
        size = newSize;
    }
    sceKernelUnlockLwMutex(&g_clientMutex, 1);
    *bufLen = size;
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDownloadRequestSession - Address 0x00001470 */
s32 sceNetAdhocDownloadRequestSession(u8 *addr)
{
    u32 bits;
    s32 res;

    if (_sceKernelCheckThreadStack() < 0xFE0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_clientInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_client == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;
    if (g_client->state != CLIENT_STATE_SEARCHING)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;

    res = sceKernelCreateEventFlag("SceNetAdhocDownloadRequestSession", 0, 0, NULL);
    if (res < 0)
        return res;
    g_client->eventId = res;
    sceKernelMemcpy(g_client->targetAddr, addr, sizeof(g_client->targetAddr));
    g_client->state = CLIENT_STATE_REQUESTING;

    res = sceNetAdhocMatchingSelectTarget(g_client->matchingId, addr, g_client->optLen, g_client->opt);
    if (res < 0) {
        if (res == (s32)SCE_NET_ADHOC_MATCHING_ERROR_UNKNOWN_TARGET
            || res == (s32)SCE_NET_ADHOC_MATCHING_ERROR_TARGET_NOT_READY)
            res = SCE_NET_ADHOC_DOWNLOAD_ERROR_SESSION_REJECTED;
        g_client->state = CLIENT_STATE_DONE;
        sceKernelDeleteEventFlag(g_client->eventId);
        return res;
    }

    sceKernelWaitEventFlag(g_client->eventId, EVENT_DONE | EVENT_ABORT, SCE_KERNEL_EW_OR | SCE_KERNEL_EW_CLEAR_ALL,
                           &bits, NULL);
    sceKernelDeleteEventFlag(g_client->eventId);
    if (bits & EVENT_ABORT)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_ABORTED;
    if (g_client->state != CLIENT_STATE_ESTABLISHED)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_SESSION_REJECTED;
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDownloadRecv - Address 0x000015E4 */
s32 sceNetAdhocDownloadRecv(void *buf, s32 bufSize, void *arg, SceNetAdhocDownloadRecvHandler handler)
{
    u8 addr[6];
    u16 port;
    u32 totalSize;
    s32 len;
    s32 listenId;
    s32 ptpId;
    s32 acceptedId;
    u32 received;
    s32 res;

    if (_sceKernelCheckThreadStack() < 0xFB0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_clientInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_client == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;
    if (g_client->state != CLIENT_STATE_ESTABLISHED)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;

    res = sceNetGetLocalEtherAddr(addr);
    if (res < 0)
        return res;

    listenId = sceNetAdhocPtpListen(addr, ADHOC_DOWNLOAD_PORT, PTP_RECV_BUF_SIZE, PTP_RETRY_DELAY, PTP_RETRY_COUNT,
                                    1, 0);
    ptpId = listenId;
    res = listenId;
    if (listenId < 0)
        goto end;
    g_client->ptpId = listenId;

    /* Wait for the server. */
    for (;;) {
        acceptedId = sceNetAdhocPtpAccept(listenId, addr, &port, PTP_TIMEOUT, 0);
        res = acceptedId;
        if (acceptedId < 0)
            goto end;
        if (sceNetMemcmp(addr, g_client->targetAddr, sizeof(addr)) == 0 && port == ADHOC_DOWNLOAD_PORT)
            break;
        sceNetAdhocPtpClose(acceptedId, 0);
    }
    g_client->ptpId = acceptedId;
    sceNetAdhocPtpClose(listenId, 0);
    ptpId = acceptedId;

    if (g_recvAbort > 0) {
        res = SCE_NET_ADHOC_DOWNLOAD_ERROR_ABORTED;
        goto end;
    }

    len = sizeof(totalSize);
    res = sceNetAdhocPtpRecv(ptpId, &totalSize, &len, PTP_TIMEOUT, 0);
    if (res < 0)
        goto end;
    totalSize = pspWsbw(totalSize);

    for (received = 0; received < totalSize; received += len) {
        len = bufSize;
        res = sceNetAdhocPtpRecv(ptpId, buf, &len, PTP_TIMEOUT, 0);
        if (res < 0)
            goto end;
        if (handler(arg, totalSize, buf, len) < 0) {
            res = SCE_NET_ADHOC_DOWNLOAD_ERROR_RECV_CALLBACK;
            goto end;
        }
    }

end:
    g_client->state = CLIENT_STATE_DONE;
    if (res == (s32)SCE_NET_ADHOC_ERROR_SOCKET_ALERTED)
        res = SCE_NET_ADHOC_DOWNLOAD_ERROR_ABORTED;
    g_client->ptpId = 0;
    if (ptpId >= 0)
        sceNetAdhocPtpClose(ptpId, 0);
    g_recvAbort = 0;
    return res;
}

/* Subroutine sceNetAdhocDownloadStopClient - Address 0x00001874 */
s32 sceNetAdhocDownloadStopClient(void)
{
    Peer *peer;
    Peer *next;

    if (_sceKernelCheckThreadStack() < 0xFE0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_clientInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_client == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;

    sceNetAdhocMatchingStop(g_client->matchingId);
    g_client->state = CLIENT_STATE_STOPPED;
    sceKernelMemset(g_client->targetAddr, 0, sizeof(g_client->targetAddr));

    sceKernelLockLwMutex(&g_clientMutex, 1, NULL);
    for (peer = g_peerList; peer != NULL; peer = next) {
        next = peer->next;
        PoolFree(peer->opt);
        PoolFree(peer);
    }
    g_peerList = NULL;
    sceKernelUnlockLwMutex(&g_clientMutex, 1);
    return SCE_ERROR_OK;
}

/* Subroutine ClientMatchingHandler - Address 0x0000195C */
static void ClientMatchingHandler(s32 id, s32 event, u8 *addr, s32 optLen, void *opt)
{
    Peer *peer;
    s32 intr;

    if (g_client->matchingId != id)
        return;

    switch (event) {
    case SCE_NET_ADHOC_MATCHING_EVENT_HELLO:
        if (g_client->state != CLIENT_STATE_SEARCHING)
            return;
        sceKernelLockLwMutex(&g_clientMutex, 1, NULL);
        peer = PeerFind(addr);
        if (peer != NULL) {
            if (peer->optLen != (SceSize)optLen || sceNetMemcmp(peer->opt, opt, optLen) != 0) {
                PeerRemove(peer);
                PoolFree(peer->opt);
                if (optLen != 0)
                    goto parse;
            }
        } else if (optLen != 0) {
            peer = PoolAlloc(sizeof(*peer));
            if (peer != NULL)
                goto parse;
        }
        sceKernelUnlockLwMutex(&g_clientMutex, 1);
        break;
parse:
        sceKernelMemset(peer, 0, sizeof(*peer));
        if (PeerParse(peer, addr, optLen, opt) < 0) {
            PoolFree(peer);
        } else {
            PeerAdd(peer);
            g_client->handler(g_client->arg, addr, peer->nickname, peer->dataLen, peer->data, peer->extra);
        }
        sceKernelUnlockLwMutex(&g_clientMutex, 1);
        break;

    case SCE_NET_ADHOC_MATCHING_EVENT_ACCEPT:
        intr = sceKernelCpuSuspendIntr();
        if (g_client->state == CLIENT_STATE_REQUESTING) {
            g_client->state = CLIENT_STATE_ESTABLISHED;
            sceKernelSetEventFlag(g_client->eventId, EVENT_DONE);
        }
        sceKernelCpuResumeIntr(intr);
        break;

    case SCE_NET_ADHOC_MATCHING_EVENT_TIMEOUT:
    case SCE_NET_ADHOC_MATCHING_EVENT_BYE:
        if (g_client->state == CLIENT_STATE_SEARCHING) {
            sceKernelLockLwMutex(&g_clientMutex, 1, NULL);
            peer = PeerFind(addr);
            if (peer != NULL) {
                PeerRemove(peer);
                PoolFree(peer->opt);
                PoolFree(peer);
            }
            sceKernelUnlockLwMutex(&g_clientMutex, 1);
            return;
        }
        /* FALLTHROUGH */
    case SCE_NET_ADHOC_MATCHING_EVENT_DENY:
    case SCE_NET_ADHOC_MATCHING_EVENT_ERROR:
        intr = sceKernelCpuSuspendIntr();
        if (g_client->state == CLIENT_STATE_REQUESTING
            && sceNetMemcmp(g_client->targetAddr, addr, sizeof(g_client->targetAddr)) == 0) {
            g_client->state = CLIENT_STATE_DONE;
            sceKernelSetEventFlag(g_client->eventId, EVENT_DONE);
        }
        sceKernelCpuResumeIntr(intr);
        break;
    }
}

/* Subroutine PeerParse - Address 0x00001BE8 */
static s32 PeerParse(Peer *peer, u8 *addr, SceSize optLen, void *opt)
{
    void *nickname;
    void *data;
    u32 len;

    peer->opt = PoolAlloc(optLen);
    if (peer->opt == NULL)
        return -1;
    peer->optLen = optLen;
    sceKernelMemcpy(peer->opt, opt, optLen);
    sceKernelMemcpy(peer->addr, addr, sizeof(peer->addr));

    nickname = TlvFind(TAG_NICKNAME, peer->opt, peer->optLen, &len);
    if (nickname != NULL)
        sceKernelMemcpy(peer->nickname, nickname, sizeof(peer->nickname));

    data = TlvFind(TAG_DATA, peer->opt, peer->optLen, &len);
    peer->data = data;
    if (data != NULL)
        peer->dataLen = len;
    else
        peer->dataLen = 0;

    peer->extra = TlvFind(TAG_EXTRA, peer->opt, peer->optLen, &len);
    return 0;
}

/* Subroutine PeerFind - Address 0x00001CDC */
static Peer *PeerFind(u8 *addr)
{
    Peer *peer;

    for (peer = g_peerList; peer != NULL; peer = peer->next) {
        if (sceNetMemcmp(peer->addr, addr, sizeof(peer->addr)) == 0)
            break;
    }
    return peer;
}

/* Subroutine PeerAdd - Address 0x00001D38 */
static void PeerAdd(Peer *peer)
{
    Peer *cur;

    if (g_peerList == NULL) {
        g_peerList = peer;
    } else {
        for (cur = g_peerList; cur->next != NULL; cur = cur->next)
            ;
        cur->next = peer;
    }
    peer->next = NULL;
}

/* Subroutine PeerRemove - Address 0x00001D7C */
static void PeerRemove(Peer *peer)
{
    Peer *prev;

    if (g_peerList == peer) {
        g_peerList = peer->next;
    } else {
        for (prev = g_peerList; prev->next != peer && prev->next != NULL; prev = prev->next)
            ;
        if (prev->next == peer)
            prev->next = peer->next;
    }
    peer->next = NULL;
}

/* Subroutine sceNetAdhocDownloadInitClient - Address 0x00001DD8 */
s32 sceNetAdhocDownloadInitClient(SceSize poolSize)
{
    s32 res;

    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (g_clientInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_ALREADY_INITIALIZED;
    res = PoolCreate(poolSize, USER_PARTITION);
    if (res < 0)
        return res;
    res = sceKernelCreateLwMutex(&g_clientMutex, "SceNetAdhocDownloadClient", 0, 0, NULL);
    if (res < 0) {
        PoolDelete();
        return res;
    }
    g_clientInited = 1;
    g_recvAbort = 0;
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDownloadInitClientWithMpid - Address 0x00001EA0 */
s32 sceNetAdhocDownloadInitClientWithMpid(SceSize poolSize, s32 partition)
{
    s32 res;

    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (g_clientInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_ALREADY_INITIALIZED;
    if (partition != USER_PARTITION && partition != VSHELL_PARTITION)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_ARG;
    res = PoolCreate(poolSize, partition);
    if (res < 0)
        return res;
    res = sceKernelCreateLwMutex(&g_clientMutex, "SceNetAdhocDownloadClient", 0, 0, NULL);
    if (res < 0) {
        PoolDelete();
        return res;
    }
    g_clientInited = 1;
    g_recvAbort = 0;
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDownloadStartClient - Address 0x00001F90 */
s32 sceNetAdhocDownloadStartClient(s32 eventPriority, s32 eventStackSize, s32 inputPriority, s32 inputStackSize)
{
    s32 res;

    if (_sceKernelCheckThreadStack() < 0xFD0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_clientInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_client == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;
    if (g_client->state != CLIENT_STATE_STOPPED)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;

    g_client->state = CLIENT_STATE_SEARCHING;
    res = sceNetAdhocMatchingStartInternal(g_client->matchingId, eventPriority, eventStackSize, USER_PARTITION,
                                           inputPriority, inputStackSize, USER_PARTITION, 0, NULL);
    if (res < 0) {
        g_client->state = CLIENT_STATE_STOPPED;
        return res;
    }
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDownloadStartClientWithMpid - Address 0x00002078 */
s32 sceNetAdhocDownloadStartClientWithMpid(s32 eventPriority, s32 eventStackSize, s32 eventPartition, s32 inputPriority,
                                           s32 inputStackSize, s32 inputPartition)
{
    s32 res;

    if (_sceKernelCheckThreadStack() < 0xFD0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_clientInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_client == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;
    if (g_client->state != CLIENT_STATE_STOPPED)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;

    g_client->state = CLIENT_STATE_SEARCHING;
    res = sceNetAdhocMatchingStartInternal(g_client->matchingId, eventPriority, eventStackSize, eventPartition,
                                           inputPriority, inputStackSize, inputPartition, 0, NULL);
    if (res < 0) {
        g_client->state = CLIENT_STATE_STOPPED;
        return res;
    }
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDownloadAbortRequestSession - Address 0x00002178 */
s32 sceNetAdhocDownloadAbortRequestSession(void)
{
    s32 intr;

    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_clientInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_client == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;

    intr = sceKernelCpuSuspendIntr();
    if (g_client->state != CLIENT_STATE_REQUESTING) {
        sceKernelCpuResumeIntr(intr);
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;
    }
    g_client->state = CLIENT_STATE_DONE;
    sceKernelSetEventFlag(g_client->eventId, EVENT_ABORT);
    sceKernelCpuResumeIntr(intr);
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDownloadAbortRecv - Address 0x00002230 */
s32 sceNetAdhocDownloadAbortRecv(void)
{
    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_clientInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_client == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;
    if (g_client->state != CLIENT_STATE_ESTABLISHED || g_client->ptpId <= 0)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;

    g_recvAbort = 1;
    sceNetAdhocSetSocketAlert(g_client->ptpId, PTP_ALERT_FLAGS);
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDownloadDeleteClient - Address 0x000022C0 */
s32 sceNetAdhocDownloadDeleteClient(void)
{
    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_clientInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_client == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;
    if (g_client->state != CLIENT_STATE_STOPPED)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;

    sceNetAdhocMatchingDelete(g_client->matchingId);
    g_client = NULL;
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDownloadTermClient - Address 0x0000233C */
s32 sceNetAdhocDownloadTermClient(void)
{
    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_clientInited)
        return SCE_ERROR_OK;
    if (g_client != NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_BUSY;
    sceKernelDeleteLwMutex(&g_clientMutex);
    PoolDelete();
    g_clientInited = 0;
    return SCE_ERROR_OK;
}

/* Subroutine TlvFind - Address 0x000023B4 */
static void *TlvFind(u8 tag, u8 *buf, SceSize size, u32 *len)
{
    u8 *end = buf + size;
    u8 curTag;
    u16 itemLen;

    while (buf < end) {
        curTag = buf[0];
        if (end - (buf + 1) < 2)
            return NULL;
        sceKernelMemcpy(&itemLen, buf + 1, sizeof(itemLen));
        buf += 3;
        itemLen = pspWsbh(itemLen);
        if (end - buf < itemLen)
            return NULL;
        if (curTag == tag) {
            *len = itemLen;
            return buf;
        }
        buf += itemLen;
    }
    return NULL;
}

/* Subroutine PoolCreate - Address 0x00002480 */
static s32 PoolCreate(SceSize size, s32 partition)
{
    s32 res = sceKernelCreateVpl("SceNetAdhocDownloadMemoryPool", partition, 0, size, NULL);
    if (res < 0)
        return res;
    g_poolId = res;
    return 0;
}

/* Subroutine PoolDelete - Address 0x000024BC */
static void PoolDelete(void)
{
    if (g_poolId > 0) {
        sceKernelDeleteVpl(g_poolId);
        g_poolId = 0;
    }
}

/* Subroutine PoolAlloc - Address 0x000024F4 */
static void *PoolAlloc(SceSize size)
{
    SceKernelVplInfo info;
    void *ptr = NULL;
    s32 used;

    if (g_poolId <= 0)
        return NULL;
    if (sceKernelTryAllocateVpl(g_poolId, size, &ptr) < 0)
        return NULL;
    info.size = sizeof(info);
    if (sceKernelReferVplStatus(g_poolId, &info) == 0) {
        used = info.poolSize - info.freeSize;
        if (used > g_poolMaxUsed)
            g_poolMaxUsed = used;
    }
    return ptr;
}

/* Subroutine PoolFree - Address 0x00002578 */
static void PoolFree(void *ptr)
{
    if (g_poolId > 0)
        sceKernelFreeVpl(g_poolId, ptr);
}

/* Subroutine TlvWrite - Address 0x000025A8 */
static u8 *TlvWrite(u8 tag, const void *data, SceSize len, u8 *dst)
{
    u16 beLen;

    dst[0] = tag;
    beLen = pspWsbh((u16)len);
    sceKernelMemcpy(dst + 1, &beLen, sizeof(beLen));
    sceKernelMemcpy(dst + 3, data, len);
    return dst + 3 + len;
}

/* Subroutine QueuePush - Address 0x0000261C */
static void QueuePush(Queue *queue, QueueItem *item)
{
    item->next = NULL;
    if (queue->tail == NULL)
        queue->head = item;
    else
        queue->tail->next = item;
    queue->tail = item;
}

/* Subroutine QueuePop - Address 0x00002638 */
static QueueItem *QueuePop(Queue *queue)
{
    QueueItem *item = queue->head;

    if (item != NULL) {
        queue->head = item->next;
        if (item->next == NULL)
            queue->tail = NULL;
        item->next = NULL;
    }
    return item;
}

/* Subroutine QueueFind - Address 0x00002660 */
static QueueItem *QueueFind(Queue *queue, u8 *addr)
{
    QueueItem *item;

    for (item = queue->head; item != NULL; item = item->next) {
        if (sceNetMemcmp(item->addr, addr, sizeof(item->addr)) == 0)
            break;
    }
    return item;
}

/* Subroutine QueueRemove - Address 0x000026B8 */
static void QueueRemove(Queue *queue, QueueItem *item)
{
    QueueItem *cur;
    QueueItem *prev = NULL;

    for (cur = queue->head; cur != NULL; cur = cur->next) {
        if (cur == item) {
            if (prev != NULL)
                prev->next = item->next;
            else
                queue->head = item->next;
            break;
        }
        prev = cur;
    }
    if (item == queue->tail)
        queue->tail = prev;
    item->next = NULL;
}

/* Subroutine sceNetAdhocDistributeStopServer - Address 0x00002708 */
s32 sceNetAdhocDistributeStopServer(void)
{
    QueueItem *item;
    Worker *worker;
    int numWait; /* the type of the sceKernelCancelSema() prototype */
    s32 i;

    if (_sceKernelCheckThreadStack() < 0xFE0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_distributeInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_distribute == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;

    g_distribute->state = 0;
    sceNetAdhocMatchingStop(g_distribute->matchingId);
    sceKernelCancelSema(g_distribute->queueSemaId, 0, &numWait);
    if (g_distribute->concurrentSemaId >= 0)
        sceKernelCancelSema(g_distribute->concurrentSemaId, 0, &numWait);

    worker = g_distribute->workers;
    for (i = 0; i < g_distribute->maxWorkers; i++, worker++) {
        sceKernelSetEventFlag(worker->eventId, EVENT_ABORT);
        if (worker->ptpId >= 0)
            sceNetAdhocSetSocketAlert(worker->ptpId, PTP_ALERT_FLAGS);
        if (worker->threadId >= 0)
            sceKernelWaitThreadEnd(worker->threadId, NULL);
    }

    while ((item = QueuePop(&g_distribute->queue)) != NULL)
        PoolFree(item);
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDistributeDeleteServer - Address 0x00002840 */
s32 sceNetAdhocDistributeDeleteServer(void)
{
    Worker *worker;
    s32 i;

    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_distributeInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_distribute == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;
    if (g_distribute->state != 0)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;

    worker = g_distribute->workers;
    for (i = 0; i < g_distribute->maxWorkers; i++, worker++) {
        if (worker->eventId >= 0)
            sceKernelDeleteEventFlag(worker->eventId);
        if (worker->threadId >= 0)
            sceKernelDeleteThread(worker->threadId);
    }

    if (g_distribute->concurrentSemaId >= 0)
        sceKernelDeleteSema(g_distribute->concurrentSemaId);
    sceKernelDeleteSema(g_distribute->queueSemaId);
    sceNetAdhocMatchingDelete(g_distribute->matchingId);
    PoolFree(g_distribute->opt);
    PoolFree(g_distribute->workers);
    g_distribute = NULL;
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDistributeRestartWorker - Address 0x00002960 */
s32 sceNetAdhocDistributeRestartWorker(s32 workerId)
{
    Worker *worker;

    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_distributeInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_distribute == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;
    /* The original accepts workerId == maxWorkers and negative values. */
    if (workerId > g_distribute->maxWorkers)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_ARG;

    worker = &g_distribute->workers[workerId];
    if (g_distribute->state != 1 || worker->state != WORKER_STATE_DONE)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;
    sceKernelSetEventFlag(worker->eventId, EVENT_DONE);
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDistributeGetWorkerStatus - Address 0x00002A1C */
s32 sceNetAdhocDistributeGetWorkerStatus(s32 workerId, SceNetAdhocDownloadWorkerStatus *status)
{
    Worker *worker;
    s32 intr;

    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_distributeInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_distribute == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;
    if (workerId > g_distribute->maxWorkers || status == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_ARG;
    if (g_distribute->state != 1)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;

    worker = &g_distribute->workers[workerId];
    intr = sceKernelCpuSuspendIntr();
    status->state = worker->state;
    status->result = worker->result;
    sceKernelMemcpy(status->addr, worker->addr, sizeof(status->addr));
    sceKernelMemcpy(status->nickname, worker->nickname, sizeof(status->nickname));
    status->totalSize = worker->totalSize;
    status->sentSize = worker->sentSize;
    sceKernelCpuResumeIntr(intr);
    return SCE_ERROR_OK;
}

/* Subroutine DistributeMatchingHandler - Address 0x00002B28 */
static void DistributeMatchingHandler(s32 id, s32 event, u8 *addr, s32 optLen, void *opt)
{
    QueueItem *item;
    Worker *worker;
    void *nickname;
    u32 len;
    s32 intr;

    if (g_distribute->matchingId != id)
        return;

    switch (event) {
    case SCE_NET_ADHOC_MATCHING_EVENT_REQUEST:
        nickname = TlvFind(TAG_NICKNAME, opt, optLen, &len);
        if (nickname == NULL || len != SCE_NET_ADHOC_DOWNLOAD_NICKNAME_LEN)
            return;
        item = PoolAlloc(sizeof(*item));
        if (item == NULL) {
            sceNetAdhocMatchingCancelTarget(g_distribute->matchingId, addr);
            return;
        }
        sceKernelMemcpy(item->addr, addr, sizeof(item->addr));
        sceKernelMemcpy(item->nickname, nickname, sizeof(item->nickname));
        intr = sceKernelCpuSuspendIntr();
        QueuePush(&g_distribute->queue, item);
        sceKernelCpuResumeIntr(intr);
        sceKernelSignalSema(g_distribute->queueSemaId, 1);
        break;

    case SCE_NET_ADHOC_MATCHING_EVENT_ESTABLISHED:
        intr = sceKernelCpuSuspendIntr();
        worker = WorkerFind(addr);
        if (worker != NULL) {
            worker->state = WORKER_STATE_SENDING;
            sceKernelSetEventFlag(worker->eventId, EVENT_DONE);
        }
        sceKernelCpuResumeIntr(intr);
        break;

    case SCE_NET_ADHOC_MATCHING_EVENT_CANCEL:
    case SCE_NET_ADHOC_MATCHING_EVENT_TIMEOUT:
    case SCE_NET_ADHOC_MATCHING_EVENT_ERROR:
    case SCE_NET_ADHOC_MATCHING_EVENT_BYE:
        intr = sceKernelCpuSuspendIntr();
        worker = WorkerFind(addr);
        if (worker != NULL) {
            worker->result = SCE_NET_ADHOC_DOWNLOAD_ERROR_SESSION_NOT_ACCEPTED;
            worker->state = WORKER_STATE_DONE;
            sceKernelSetEventFlag(worker->eventId, EVENT_DONE);
        } else {
            item = QueueFind(&g_distribute->queue, addr);
            if (item != NULL) {
                QueueRemove(&g_distribute->queue, item);
                PoolFree(item);
            }
        }
        sceKernelCpuResumeIntr(intr);
        break;
    }
}

/* Subroutine WorkerFind - Address 0x00002CF8 */
static Worker *WorkerFind(u8 *addr)
{
    Worker *worker = g_distribute->workers;
    s32 i;

    for (i = 0; i < g_distribute->maxWorkers; i++, worker++) {
        if (worker->state == WORKER_STATE_SELECTING
            && sceNetMemcmp(worker->addr, addr, sizeof(worker->addr)) == 0)
            return worker;
    }
    return NULL;
}

/* Subroutine WorkerThread - Address 0x00002DA0 */
static s32 WorkerThread(SceSize args __attribute__((unused)), void *argp)
{
    s32 workerId = *(s32 *)argp;
    Worker *worker = &g_distribute->workers[workerId];
    QueueItem *item;
    u32 bits;
    s32 intr;
    s32 res;

    for (;;) {
        WorkerReset(worker);
        res = sceKernelWaitSema(g_distribute->queueSemaId, 1, NULL);
        if (res < 0)
            break;
        if (g_distribute->maxConcurrent > 0) {
            res = sceKernelWaitSema(g_distribute->concurrentSemaId, 1, NULL);
            if (res < 0)
                break;
        }

        intr = sceKernelCpuSuspendIntr();
        item = QueuePop(&g_distribute->queue);
        sceKernelCpuResumeIntr(intr);
        if (item == NULL) {
            if (g_distribute->maxConcurrent > 0)
                sceKernelSignalSema(g_distribute->concurrentSemaId, 1);
            continue;
        }

        res = sceNetAdhocMatchingSelectTarget(g_distribute->matchingId, item->addr, 0, NULL);
        if (res < 0) {
            PoolFree(item);
            if (res != (s32)SCE_NET_ADHOC_MATCHING_ERROR_UNKNOWN_TARGET
                && res != (s32)SCE_NET_ADHOC_MATCHING_ERROR_TARGET_NOT_READY)
                break;
            if (g_distribute->maxConcurrent > 0)
                sceKernelSignalSema(g_distribute->concurrentSemaId, 1);
            continue;
        }

        intr = sceKernelCpuSuspendIntr();
        sceKernelMemcpy(worker->addr, item->addr, sizeof(worker->addr));
        sceKernelMemcpy(worker->nickname, item->nickname, sizeof(worker->nickname));
        worker->state = WORKER_STATE_SELECTING;
        sceKernelCpuResumeIntr(intr);
        PoolFree(item);

        /* Wait for the connection. */
        res = sceKernelWaitEventFlag(worker->eventId, EVENT_DONE | EVENT_ABORT,
                                     SCE_KERNEL_EW_OR | SCE_KERNEL_EW_CLEAR_ALL, &bits, NULL);
        if (res < 0 || (bits & EVENT_ABORT))
            break;

        if (worker->state == WORKER_STATE_DONE) {
            if (g_distribute->maxConcurrent > 0)
                sceKernelSignalSema(g_distribute->concurrentSemaId, 1);
        } else {
            res = WorkerSend(workerId);
            if (res < 0 && g_distribute->maxConcurrent > 0)
                sceKernelSignalSema(g_distribute->concurrentSemaId, 1);
            sceNetAdhocMatchingCancelTarget(g_distribute->matchingId, worker->addr);
            intr = sceKernelCpuSuspendIntr();
            worker->result = res;
            worker->state = WORKER_STATE_DONE;
            sceKernelCpuResumeIntr(intr);
        }

        /* Wait for sceNetAdhocDistributeRestartWorker(). */
        res = sceKernelWaitEventFlag(worker->eventId, EVENT_DONE | EVENT_ABORT,
                                     SCE_KERNEL_EW_OR | SCE_KERNEL_EW_CLEAR_ALL, &bits, NULL);
        if (res < 0 || (bits & EVENT_ABORT))
            break;
        /* Not tested after the two "continue"s above. */
        if (g_distribute->state != 1)
            break;
    }

    sceNetFreeThreadinfo(worker->threadId);
    intr = sceKernelCpuSuspendIntr();
    worker->result = res;
    worker->state = WORKER_STATE_STOPPED;
    sceKernelCpuResumeIntr(intr);
    return 0;
}

/* Subroutine WorkerReset - Address 0x0000305C */
static void WorkerReset(Worker *worker)
{
    s32 intr = sceKernelCpuSuspendIntr();

    worker->state = WORKER_STATE_IDLE;
    worker->result = 0;
    sceKernelMemset(worker->addr, 0, sizeof(worker->addr));
    sceKernelMemset(worker->nickname, 0, sizeof(worker->nickname));
    worker->totalSize = g_distribute->totalSize;
    worker->sentSize = 0;
    sceKernelCpuResumeIntr(intr);
}

/* Subroutine WorkerSend - Address 0x000030D4 */
static s32 WorkerSend(s32 workerId)
{
    Worker *worker = &g_distribute->workers[workerId];
    u8 addr[6];
    u32 header;
    s32 len;
    void *chunk;
    s32 chunkSize;
    s32 retries = CONNECT_RETRIES;
    s32 remaining;
    s32 offset;
    s32 ptpId;
    s32 res;

    res = sceNetGetLocalEtherAddr(addr);
    if (res < 0)
        return res;

    for (;;) {
        if (g_distribute->state != 1)
            return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;
        ptpId = sceNetAdhocPtpOpen(addr, ADHOC_DOWNLOAD_PORT, worker->addr, ADHOC_DOWNLOAD_PORT, PTP_SEND_BUF_SIZE,
                                   PTP_RETRY_DELAY, PTP_RETRY_COUNT, 0);
        res = ptpId;
        if (ptpId < 0)
            goto end;
        worker->ptpId = ptpId;
        res = sceNetAdhocPtpConnect(ptpId, PTP_TIMEOUT, 0);
        if (res >= 0)
            break;
        if (res != (s32)SCE_NET_ADHOC_ERROR_CONNECTION_REFUSED || retries-- <= 0)
            goto end;
        worker->ptpId = -1;
        sceNetAdhocPtpClose(ptpId, 0);
        sceKernelDelayThread(CONNECT_RETRY_DELAY);
    }

    header = pspWsbw(g_distribute->totalSize);
    len = sizeof(header);
    res = sceNetAdhocPtpSend(ptpId, &header, &len, 0, 0);
    if (res < 0)
        goto end;
    res = sceNetAdhocPtpFlush(ptpId, 0, 0);
    if (res < 0)
        goto end;

    for (remaining = g_distribute->totalSize; remaining > 0; remaining -= chunkSize) {
        if (g_distribute->handler(workerId, g_distribute->arg, g_distribute->totalSize - remaining, &chunk,
                                  &chunkSize) < 0) {
            res = SCE_NET_ADHOC_DOWNLOAD_ERROR_SEND_CALLBACK;
            goto end;
        }
        for (offset = 0; offset < chunkSize; ) {
            len = chunkSize - offset;
            if ((u32)len > PTP_CHUNK_SIZE)
                len = PTP_CHUNK_SIZE;
            res = sceNetAdhocPtpSend(ptpId, (u8 *)chunk + offset, &len, 0, 0);
            offset += PTP_CHUNK_SIZE;
            if (res < 0)
                goto end;
            worker->sentSize += len;
        }
    }
    res = sceNetAdhocPtpFlush(ptpId, 0, 0);

end:
    worker->ptpId = -1;
    if (ptpId >= 0)
        sceNetAdhocPtpClose(ptpId, 0);
    return res;
}

/* Subroutine sceNetAdhocDistributeInitServer - Address 0x0000334C */
s32 sceNetAdhocDistributeInitServer(SceSize poolSize)
{
    s32 res;

    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (g_distributeInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_ALREADY_INITIALIZED;
    res = PoolCreate(poolSize, USER_PARTITION);
    if (res < 0)
        return res;
    g_distributeInited = 1;
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDistributeInitServerWithMpid - Address 0x000033CC */
s32 sceNetAdhocDistributeInitServerWithMpid(SceSize poolSize, s32 partition)
{
    s32 res;

    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (g_distributeInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_ALREADY_INITIALIZED;
    if (partition != USER_PARTITION && partition != VSHELL_PARTITION)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_ARG;
    res = PoolCreate(poolSize, partition);
    if (res < 0)
        return res;
    g_distributeInited = 1;
    return SCE_ERROR_OK;
}

/* Subroutine sceNetAdhocDistributeCreateServer - Address 0x00003478 */
s32 sceNetAdhocDistributeCreateServer(s32 maxWorkers, s32 workerPriority, s32 workerStackSize, SceSize dataLen,
                                      const void *data, const void *extra, s32 totalSize, void *arg,
                                      SceNetAdhocDownloadDistributeHandler handler, s32 maxConcurrent)
{
    if (_sceKernelCheckThreadStack() < 0xFC0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    return DistributeCreate(maxWorkers, workerPriority, workerStackSize, USER_PARTITION, dataLen, data, extra,
                            totalSize, arg, handler, maxConcurrent);
}

/* Subroutine sceNetAdhocDistributeCreateServerWithMpid - Address 0x00003540 */
s32 sceNetAdhocDistributeCreateServerWithMpid(s32 maxWorkers, s32 workerPriority, s32 workerStackSize,
                                              s32 workerPartition, SceSize dataLen, const void *data, const void *extra,
                                              s32 totalSize, void *arg, SceNetAdhocDownloadDistributeHandler handler,
                                              s32 maxConcurrent)
{
    if (_sceKernelCheckThreadStack() < 0xFC0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    return DistributeCreate(maxWorkers, workerPriority, workerStackSize, workerPartition, dataLen, data, extra,
                            totalSize, arg, handler, maxConcurrent);
}

/* Subroutine sceNetAdhocDistributeStartServer - Address 0x0000360C */
s32 sceNetAdhocDistributeStartServer(s32 eventPriority, s32 eventStackSize, s32 inputPriority, s32 inputStackSize)
{
    if (_sceKernelCheckThreadStack() < 0xFD0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    return DistributeStart(eventPriority, eventStackSize, USER_PARTITION, inputPriority, inputStackSize,
                           USER_PARTITION);
}

/* Subroutine sceNetAdhocDistributeStartServerWithMpid - Address 0x0000368C */
s32 sceNetAdhocDistributeStartServerWithMpid(s32 eventPriority, s32 eventStackSize, s32 eventPartition,
                                             s32 inputPriority, s32 inputStackSize, s32 inputPartition)
{
    if (_sceKernelCheckThreadStack() < 0xFD0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    return DistributeStart(eventPriority, eventStackSize, eventPartition, inputPriority, inputStackSize,
                           inputPartition);
}

/* Subroutine sceNetAdhocDistributeTermServer - Address 0x00003724 */
s32 sceNetAdhocDistributeTermServer(void)
{
    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (!g_distributeInited)
        return SCE_ERROR_OK;
    if (g_distribute != NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_BUSY;
    PoolDelete();
    g_distributeInited = 0;
    return SCE_ERROR_OK;
}

/* Subroutine DistributeCreate - Address 0x0000378C */
static s32 DistributeCreate(s32 maxWorkers, s32 workerPriority, s32 workerStackSize, s32 workerPartition,
                            SceSize dataLen, const void *data, const void *extra, s32 totalSize, void *arg,
                            SceNetAdhocDownloadDistributeHandler handler, s32 maxConcurrent)
{
    char nickname[SCE_NET_ADHOC_DOWNLOAD_NICKNAME_LEN];
    SceKernelThreadOptParam threadOpt;
    Worker *worker;
    u8 *p;
    s32 i;
    s32 res;

    if (!g_distributeInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    /* Negative values of maxWorkers are not rejected. */
    if (maxWorkers == 0 || maxWorkers > MAX_WORKERS)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_ARG;
    if (workerPartition != USER_PARTITION && workerPartition != VSHELL_PARTITION)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_ARG;
    if (dataLen == 0 || data == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_ARG;
    if (g_distribute != NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_BUSY;

    res = sceUtilityGetSystemParamString(SCE_UTILITY_SYSTEMPARAM_ID_STRING_NICKNAME, nickname, sizeof(nickname));
    if (res < 0)
        return res;

    sceKernelMemset(&g_distributeBuf, 0, sizeof(g_distributeBuf));
    g_distributeBuf.concurrentSemaId = -1;
    g_distributeBuf.matchingId = -1;
    g_distributeBuf.queueSemaId = -1;
    g_distributeBuf.workers = PoolAlloc(maxWorkers * sizeof(Worker));
    if (g_distributeBuf.workers == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NO_MEMORY;

    sceKernelMemset(g_distributeBuf.workers, 0, maxWorkers * sizeof(Worker));
    worker = g_distributeBuf.workers;
    for (i = 0; i < maxWorkers; i++, worker++) {
        worker->threadId = -1;
        worker->ptpId = -1;
        worker->eventId = -1;
    }

    g_distributeBuf.state = 0;
    g_distributeBuf.optLen = dataLen + 0x86;
    g_distribute = &g_distributeBuf;
    g_distributeBuf.maxWorkers = maxWorkers;
    if (extra != NULL)
        g_distributeBuf.optLen = dataLen + 0x91;

    res = SCE_NET_ADHOC_DOWNLOAD_ERROR_NO_MEMORY;
    g_distribute->opt = PoolAlloc(g_distribute->optLen);
    if (g_distribute->opt == NULL)
        goto error;

    p = TlvWrite(TAG_NICKNAME, nickname, sizeof(nickname), g_distribute->opt);
    p = TlvWrite(TAG_DATA, data, dataLen, p);
    if (extra != NULL)
        TlvWrite(TAG_EXTRA, extra, EXTRA_SIZE, p);

    g_distribute->maxConcurrent = maxConcurrent;
    g_distribute->totalSize = totalSize;
    g_distribute->arg = arg;
    g_distribute->handler = handler;

    res = sceNetAdhocMatchingCreate(SCE_NET_ADHOC_MATCHING_MODE_PARENT, maxWorkers + 1, ADHOC_DOWNLOAD_PORT,
                                    MATCHING_BUF_SIZE, MATCHING_HELLO_INTERVAL, MATCHING_KEEPALIVE_INTERVAL,
                                    MATCHING_INIT_COUNT, MATCHING_REXMT_INTERVAL, DistributeMatchingHandler);
    if (res < 0)
        goto error;
    g_distribute->matchingId = res;

    res = sceKernelCreateSema("SceNetAdhocDistribute", 0, 0, 128, NULL);
    if (res < 0)
        goto error;
    g_distribute->queueSemaId = res;

    if (g_distribute->maxConcurrent > 0) {
        res = sceKernelCreateSema("SceNetAdhocDistributeCounter", 0, g_distribute->maxConcurrent,
                                  g_distribute->maxConcurrent, NULL);
        if (res < 0)
            goto error;
        g_distribute->concurrentSemaId = res;
    }

    sceKernelMemset(&threadOpt, 0, sizeof(threadOpt));
    threadOpt.stackMpid = workerPartition;
    threadOpt.size = sizeof(threadOpt);

    worker = g_distribute->workers;
    for (i = 0; i < maxWorkers; i++, worker++) {
        res = sceKernelCreateThread("SceNetAdhocDistributeWorker", WorkerThread, workerPriority, workerStackSize, 0,
                                    &threadOpt);
        if (res < 0)
            goto error;
        worker->threadId = res;
        res = sceKernelCreateEventFlag("SceNetAdhocDistributeWorker", 0, 0, NULL);
        if (res < 0)
            goto error;
        worker->eventId = res;
    }
    return SCE_ERROR_OK;

error:
    if (g_distribute != NULL) {
        worker = g_distribute->workers;
        for (i = 0; i < maxWorkers; i++, worker++) {
            if (worker->eventId >= 0)
                sceKernelDeleteEventFlag(worker->eventId);
            if (worker->threadId >= 0)
                sceKernelDeleteThread(worker->threadId);
        }
        if (g_distribute->concurrentSemaId >= 0)
            sceKernelDeleteSema(g_distribute->concurrentSemaId);
        if (g_distribute->queueSemaId >= 0)
            sceKernelDeleteSema(g_distribute->queueSemaId);
        if (g_distribute->matchingId >= 0)
            sceNetAdhocMatchingDelete(g_distribute->matchingId);
        if (g_distribute->opt != NULL)
            PoolFree(g_distribute->opt);
        PoolFree(g_distribute->workers);
        g_distribute = NULL;
    }
    return res;
}

/* Subroutine DistributeStart - Address 0x00003BF0 */
static s32 DistributeStart(s32 eventPriority, s32 eventStackSize, s32 eventPartition, s32 inputPriority,
                           s32 inputStackSize, s32 inputPartition)
{
    Worker *worker;
    SceUInt timeout;
    SceUID threadId;
    int numWait; /* the type of the sceKernelCancelSema() prototype */
    s32 i;
    s32 res;

    if (!g_distributeInited)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED;
    if (g_distribute == NULL)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED;
    if (g_distribute->state != 0)
        return SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE;

    g_distribute->state = 1;
    worker = g_distribute->workers;
    for (i = 0; i < g_distribute->maxWorkers; i++, worker++) {
        WorkerReset(worker);
        if (worker->threadId >= 0) {
            res = sceKernelStartThread(worker->threadId, sizeof(i), &i);
            if (res < 0)
                goto error;
        }
    }

    res = sceNetAdhocMatchingStartInternal(g_distribute->matchingId, eventPriority, eventStackSize, eventPartition,
                                           inputPriority, inputStackSize, inputPartition, g_distribute->optLen,
                                           g_distribute->opt);
    if (res >= 0)
        return SCE_ERROR_OK;

error:
    /* Wait for the threads to end. */
    sceKernelCancelSema(g_distribute->queueSemaId, 0, &numWait);
    worker = g_distribute->workers;
    for (i = 0; i < g_distribute->maxWorkers; i++, worker++) {
        threadId = worker->threadId;
        if (threadId >= 0) {
            timeout = 100000;
            if (sceKernelWaitThreadEnd(threadId, &timeout) == (s32)SCE_ERROR_KERNEL_WAIT_TIMEOUT)
                goto error;
        }
    }
    g_distribute->state = 0;
    return res;
}
