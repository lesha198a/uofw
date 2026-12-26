/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * PTP, the stream sockets of pspnet_adhoc.prx.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet_adhoc), checked against and corrected for the 6.60 module.
 */

#include "pspnet_adhoc_int.h"

#define PTP_PKT_SYN       1
#define PTP_PKT_SYN_ACK   2
#define PTP_PKT_ACK       3
#define PTP_PKT_DATA      4
#define PTP_PKT_DATA_ACK  5
#define PTP_PKT_NACK      6
#define PTP_PKT_RST       7

static struct {
    PtpPcb *head;
    PtpPcb **tail;
} g_ptpList;

static u16 g_ptpAnonPort;
static u32 g_ptpConnId;

static struct {
    u32 txSyn;
    u32 rxSynOk;
    u32 rxSynDup;
    u32 rxSynDrop;
    u32 txSynAck;
    u32 rxSynAckOk;
    u32 rxSynAckDup;
    u32 rxSynAckDrop;
    u32 txAck;
    u32 rxAckOk;
    u32 rxAckDup;
    u32 rxAckDrop;
    u32 txData;
    u32 rxDataOk;
    u32 rxDataFull;
    u32 rxDataOld;
    u32 rxDataDrop;
    u32 txDataAck;
    u32 rxDataAckOk;
    u32 rxDataAckDup;
    u32 rxDataAckDrop;
    u32 txNack;
    u32 rxNackOk;
    u32 rxNackDrop;
    u32 txRst;
    u32 rxRstOk;
    u32 rxRstDrop;
    u32 rxNoPcb;
    u32 rexmtData;
    u32 txProbe;
    u32 txWndProbe;
} g_ptpStats;

static s32 ptpCreateSocket(const u8 *addr, u16 port, const u8 *peerAddr, u16 peerPort, u32 sendSize, u32 recvSize,
                           u32 rexmtInterval, s32 rexmtCount, AdhocSocket **sockOut);
static void ptpDestroySocket(AdhocSocket *sock);
static s32 ptpWaitConnect(AdhocSocket *sock, u32 timeout, s32 flags);
static s32 ptpAcceptInternal(AdhocSocket *sock, u8 *peerAddr, u16 *peerPort, u32 timeout, s32 flags);
static s32 ptpSendInternal(AdhocSocket *sock, const void *buf, s32 *len, u32 timeout, s32 flags);
static s32 ptpRecvInternal(AdhocSocket *sock, void *buf, s32 *len, u32 timeout, s32 flags);
static s32 ptpFlushInternal(AdhocSocket *sock, u32 timeout, s32 flags);
static s32 ptpAllocPcb(AdhocSocket *sock);
static void ptpDropQueues(PtpPcb *pcb);
static PtpPcb *ptpSpawnChild(PtpPcb *listener, const u8 *peerAddr, u16 peerPort, u32 connId);
static void ptpMarkConnected(PtpPcb *pcb);
static void ptpDisconnectPcb(PtpPcb *pcb);
static PtpPcb *ptpFindPcb(const u8 *addr, u16 port, const u8 *peerAddr, u16 peerPort);
static s32 ptpBindPcb(PtpPcb *pcb, const u8 *addr, u16 port, const u8 *peerAddr, u16 peerPort);
static s32 ptpSetBufSizes(PtpPcb *pcb, u32 sendSize, u32 recvSize);
static void ptpSetRexmtParams(PtpPcb *pcb, u32 rexmtInterval, s32 rexmtCount);
static s32 ptpStartConnect(PtpPcb *pcb, const u8 *peerAddr, u16 peerPort);
static s32 ptpStartListen(PtpPcb *pcb, s32 backlog);
static void ptpFreeListenQueue(PtpPcb *pcb);
static u16 ptpAllocAnonPort(const u8 *addr);
static void ptpBuildAndSendPacket(const u8 *srcAddr, u16 srcPort, const u8 *dstAddr, u16 dstPort, u8 type, u32 seq,
                                  struct mbuf *payload);
static void ptpSendControlPacket(PtpPcb *pcb, u8 type);
static void ptpTransmitData(PtpPcb *pcb, s32 isRexmt);
static void ptpRexmtTimeout(PtpPcb *pcb);
static void ptpProbeTimeout(PtpPcb *pcb);

static inline void ptpUnlinkPcb(AdhocSocket *sock)
{
    PtpPcb *pcb = sock->pcb;

    sock->pcb = NULL;
    if (pcb->next != NULL)
        pcb->next->prev = pcb->prev;
    else
        g_ptpList.tail = pcb->prev;
    *pcb->prev = pcb->next;
    sceNetFreeInternal(pcb);
}

/* Removes a connection from the queue of its listening socket. */
static inline void ptpQueueRemove(PtpPcb *listener, PtpPcb *child)
{
    if (child->queueNext != NULL)
        child->queueNext->queuePrev = child->queuePrev;
    else
        listener->queueTail = child->queuePrev;
    *child->queuePrev = child->queueNext;
    listener->queueLen--;
}

/* Subroutine sceNetAdhocPtpOpen - Address 0x00002EEC */
s32 sceNetAdhocPtpOpen(u8 *addr, u16 port, u8 *peerAddr, u16 peerPort, u32 bufSize, u32 rexmtInterval, s32 rexmtCount,
                       s32 flags)
{
    s32 intr;
    s32 ret;
    AdhocSocket *sock = NULL;

    if (_sceKernelCheckThreadStack() < 1968)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (addr == NULL || peerAddr == NULL || flags != 0)
        return SCE_NET_ADHOC_ERROR_INVALID_ARG;

    intr = _sce_pspnet_spllock();
    if (intr < 0)
        return intr;

    ret = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    if (g_initialized != 0) {
        u32 delay = sceNetIfhandle_lib_07505747(0);
        if (delay != 0)
            sceKernelDelayThread(delay);

        ret = ptpCreateSocket(addr, port, peerAddr, peerPort, bufSize, bufSize, rexmtInterval, rexmtCount, &sock);
        if (ret >= 0) {
            ret = ptpStartConnect((PtpPcb *)sock->pcb, peerAddr, peerPort);
            if (ret < 0)
                ptpDestroySocket(sock);
            else
                ret = sock->id;
        }
    }

    _sce_pspnet_splunlock(intr);
    return ret;
}

/* Subroutine sceNetAdhocPtpConnect - Address 0x00003060 */
s32 sceNetAdhocPtpConnect(s32 id, u32 timeout, s32 flags)
{
    s32 err = 0;
    AdhocThread *thread;
    s32 intr;

    if (_sceKernelCheckThreadStack() < 2000)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if ((flags & ~1) != 0)
        return SCE_NET_ADHOC_ERROR_INVALID_ARG;

    thread = _sce_pspnet_thread_enter(&err);
    if (thread == NULL)
        return err;

    intr = _sce_pspnet_spllock();
    if (intr < 0) {
        err = intr;
    } else if (g_initialized == 0) {
        err = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    } else {
        AdhocSocket *sock = adhocSockFind(2, id);
        if (sock == NULL) {
            err = SCE_NET_ADHOC_ERROR_INVALID_SOCKET_ID;
        } else {
            thread->next = sock->threads;
            sock->threads = thread;
            err = ptpWaitConnect(sock, timeout, flags);
            adhocSockRemoveThread(sock, thread);
            if ((sock->flags & ADHOC_SOCK_DELETED) != 0) {
                if (sock->threads == NULL) {
                    ptpFreePcb(sock);
                    adhocSockTryFree(sock);
                }
                err = SCE_NET_ADHOC_ERROR_SOCKET_DELETED;
            }
        }
    }

    _sce_pspnet_splunlock(intr);
    _sce_pspnet_thread_leave(thread, 0);
    return err;
}

/* Subroutine sceNetAdhocPtpListen - Address 0x000031D8 */
s32 sceNetAdhocPtpListen(u8 *addr, u16 port, u32 bufSize, u32 rexmtInterval, s32 rexmtCount, s32 backlog, s32 flags)
{
    s32 intr;
    s32 ret;
    AdhocSocket *sock = NULL;

    if (_sceKernelCheckThreadStack() < 1968)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (addr == NULL || flags != 0)
        return SCE_NET_ADHOC_ERROR_INVALID_ARG;

    intr = _sce_pspnet_spllock();
    if (intr < 0)
        return intr;

    ret = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    if (g_initialized != 0) {
        ret = ptpCreateSocket(addr, port, NULL, 0, bufSize, bufSize, rexmtInterval, rexmtCount, &sock);
        if (ret >= 0) {
            ret = ptpStartListen((PtpPcb *)sock->pcb, backlog);
            if (ret < 0)
                ptpDestroySocket(sock);
            else
                ret = sock->id;
        }
    }

    _sce_pspnet_splunlock(intr);
    return ret;
}

/* Subroutine sceNetAdhocPtpAccept - Address 0x00003310 */
s32 sceNetAdhocPtpAccept(s32 id, u8 *peerAddr, u16 *peerPort, u32 timeout, s32 flags)
{
    s32 err = 0;
    AdhocThread *thread;
    s32 intr;

    if (_sceKernelCheckThreadStack() < 2000)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if ((flags & ~1) != 0)
        return SCE_NET_ADHOC_ERROR_INVALID_ARG;

    thread = _sce_pspnet_thread_enter(&err);
    if (thread == NULL)
        return err;

    intr = _sce_pspnet_spllock();
    if (intr < 0) {
        err = intr;
    } else if (g_initialized == 0) {
        err = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    } else {
        AdhocSocket *sock = adhocSockFind(2, id);
        if (sock == NULL) {
            err = SCE_NET_ADHOC_ERROR_INVALID_SOCKET_ID;
        } else {
            u32 delay = sceNetIfhandle_lib_07505747(2);
            if (delay != 0)
                sceKernelDelayThread(delay);
            thread->next = sock->threads;
            sock->threads = thread;
            err = ptpAcceptInternal(sock, peerAddr, peerPort, timeout, flags);
            adhocSockRemoveThread(sock, thread);
            if ((sock->flags & ADHOC_SOCK_DELETED) != 0) {
                if (sock->threads == NULL) {
                    ptpFreePcb(sock);
                    adhocSockTryFree(sock);
                }
                err = SCE_NET_ADHOC_ERROR_SOCKET_DELETED;
            }
        }
    }

    _sce_pspnet_splunlock(intr);
    _sce_pspnet_thread_leave(thread, 0);
    return err;
}

/* Subroutine sceNetAdhocPtpSend - Address 0x000034C8 */
s32 sceNetAdhocPtpSend(s32 id, const void *buf, s32 *len, u32 timeout, s32 flags)
{
    s32 err = 0;
    AdhocThread *thread;
    s32 intr;

    if (_sceKernelCheckThreadStack() < 2000)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (len == NULL || (flags & ~1) != 0)
        return SCE_NET_ADHOC_ERROR_INVALID_ARG;

    thread = _sce_pspnet_thread_enter(&err);
    if (thread == NULL)
        return err;

    intr = _sce_pspnet_spllock();
    if (intr < 0) {
        err = intr;
    } else if (g_initialized == 0) {
        err = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    } else {
        AdhocSocket *sock = adhocSockFind(2, id);
        if (sock == NULL) {
            err = SCE_NET_ADHOC_ERROR_INVALID_SOCKET_ID;
        } else if ((sock->flags & (ADHOC_SOCK_CONNECTED | ADHOC_SOCK_DISCONNECTED)) == 0) {
            err = SCE_NET_ADHOC_ERROR_NOT_CONNECTED;
        } else {
            thread->next = sock->threads;
            sock->threads = thread;
            err = ptpSendInternal(sock, buf, len, timeout, flags);
            adhocSockRemoveThread(sock, thread);
            if ((sock->flags & ADHOC_SOCK_DELETED) != 0) {
                if (sock->threads == NULL) {
                    ptpFreePcb(sock);
                    adhocSockTryFree(sock);
                }
                err = SCE_NET_ADHOC_ERROR_SOCKET_DELETED;
            }
        }
    }

    _sce_pspnet_splunlock(intr);
    _sce_pspnet_thread_leave(thread, 0);
    return err;
}

/* Subroutine sceNetAdhocPtpRecv - Address 0x00003684 */
s32 sceNetAdhocPtpRecv(s32 id, void *buf, s32 *len, u32 timeout, s32 flags)
{
    s32 err = 0;
    AdhocThread *thread;
    s32 intr;

    if (_sceKernelCheckThreadStack() < 2000)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (buf == NULL || len == NULL || (flags & ~1) != 0)
        return SCE_NET_ADHOC_ERROR_INVALID_ARG;

    thread = _sce_pspnet_thread_enter(&err);
    if (thread == NULL)
        return err;

    intr = _sce_pspnet_spllock();
    if (intr < 0) {
        err = intr;
    } else if (g_initialized == 0) {
        err = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    } else {
        AdhocSocket *sock = adhocSockFind(2, id);
        if (sock == NULL) {
            err = SCE_NET_ADHOC_ERROR_INVALID_SOCKET_ID;
        } else if ((sock->flags & (ADHOC_SOCK_CONNECTED | ADHOC_SOCK_DISCONNECTED)) == 0) {
            err = SCE_NET_ADHOC_ERROR_NOT_CONNECTED;
        } else {
            thread->next = sock->threads;
            sock->threads = thread;
            err = ptpRecvInternal(sock, buf, len, timeout, flags);
            adhocSockRemoveThread(sock, thread);
            if ((sock->flags & ADHOC_SOCK_DELETED) != 0) {
                if (sock->threads == NULL) {
                    ptpFreePcb(sock);
                    adhocSockTryFree(sock);
                }
                err = SCE_NET_ADHOC_ERROR_SOCKET_DELETED;
            }
        }
    }

    _sce_pspnet_splunlock(intr);
    _sce_pspnet_thread_leave(thread, 0);
    return err;
}

/* Subroutine sceNetAdhocPtpFlush - Address 0x0000384C */
s32 sceNetAdhocPtpFlush(s32 id, u32 timeout, s32 flags)
{
    s32 err = 0;
    AdhocThread *thread;
    s32 intr;

    if (_sceKernelCheckThreadStack() < 2000)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if ((flags & ~1) != 0)
        return SCE_NET_ADHOC_ERROR_INVALID_ARG;

    thread = _sce_pspnet_thread_enter(&err);
    if (thread == NULL)
        return err;

    intr = _sce_pspnet_spllock();
    if (intr < 0) {
        err = intr;
    } else if (g_initialized == 0) {
        err = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    } else {
        AdhocSocket *sock = adhocSockFind(2, id);
        if (sock == NULL) {
            err = SCE_NET_ADHOC_ERROR_INVALID_SOCKET_ID;
        } else if ((sock->flags & (ADHOC_SOCK_CONNECTED | ADHOC_SOCK_DISCONNECTED)) == 0) {
            err = SCE_NET_ADHOC_ERROR_NOT_CONNECTED;
        } else {
            thread->next = sock->threads;
            sock->threads = thread;
            err = ptpFlushInternal(sock, timeout, flags);
            adhocSockRemoveThread(sock, thread);
            if ((sock->flags & ADHOC_SOCK_DELETED) != 0) {
                if (sock->threads == NULL) {
                    ptpFreePcb(sock);
                    adhocSockTryFree(sock);
                }
                err = SCE_NET_ADHOC_ERROR_SOCKET_DELETED;
            }
        }
    }

    _sce_pspnet_splunlock(intr);
    _sce_pspnet_thread_leave(thread, 0);
    return err;
}

/* Subroutine sceNetAdhocPtpClose - Address 0x000039DC */
s32 sceNetAdhocPtpClose(s32 id, s32 flags)
{
    s32 ret = 0;
    s32 intr;

    if (_sceKernelCheckThreadStack() < 2016)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (flags != 0)
        return SCE_NET_ADHOC_ERROR_INVALID_ARG;

    intr = _sce_pspnet_spllock();
    if (intr < 0)
        return intr;

    if (g_initialized == 0) {
        ret = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    } else {
        AdhocSocket *sock = adhocSockFind(2, id);
        if (sock == NULL) {
            ret = SCE_NET_ADHOC_ERROR_INVALID_SOCKET_ID;
        } else {
            ptpDisconnectPcb((PtpPcb *)sock->pcb);
            ptpFreeListenQueue((PtpPcb *)sock->pcb);
            sock->flags |= ADHOC_SOCK_DELETED;
            sock->id = -1;
            if (sock->threads == NULL) {
                ptpFreePcb(sock);
                adhocSockTryFree(sock);
            }
        }
    }

    _sce_pspnet_splunlock(intr);
    return ret;
}

/* Subroutine ptpCreateSocket - Address 0x00003AD8 */
static s32 ptpCreateSocket(const u8 *addr, u16 port, const u8 *peerAddr, u16 peerPort, u32 sendSize, u32 recvSize,
                           u32 rexmtInterval, s32 rexmtCount, AdhocSocket **sockOut)
{
    s32 id;
    s32 ret;
    AdhocSocket *sock;

    id = adhocSockAllocId();
    if (id < 0)
        return SCE_NET_ADHOC_ERROR_SOCKET_ID_NOT_AVAIL;

    ret = adhocSockCreate(2, &sock);
    if (ret < 0)
        return ret;

    ret = ptpAllocPcb(sock);
    if (ret >= 0) {
        ret = ptpSetBufSizes((PtpPcb *)sock->pcb, sendSize, recvSize);
        if (ret >= 0) {
            ret = ptpBindPcb((PtpPcb *)sock->pcb, addr, port, peerAddr, peerPort);
            if (ret >= 0) {
                ptpSetRexmtParams((PtpPcb *)sock->pcb, rexmtInterval, rexmtCount);
                sock->id = id;
                *sockOut = sock;
                return 0;
            }
            ptpDropQueues((PtpPcb *)sock->pcb);
        }
        ptpFreePcb(sock);
    }
    adhocSockTryFree(sock);
    return ret;
}

/* Subroutine ptpDestroySocket - Address 0x00003C20 */
static void ptpDestroySocket(AdhocSocket *sock)
{
    ptpDropQueues((PtpPcb *)sock->pcb);
    ptpFreePcb(sock);
    adhocSockTryFree(sock);
}

/* Subroutine ptpWaitConnect - Address 0x00003C58 */
static s32 ptpWaitConnect(AdhocSocket *sock, u32 timeout, s32 flags)
{
    s64 start = 0;
    PtpPcb *pcb = (PtpPcb *)sock->pcb;

    for (;;) {
        u32 wait = 0;
        s32 sleepError;

        if ((sock->flags & ADHOC_SOCK_CONNECTED) != 0)
            return 0;
        if ((sock->flags & ADHOC_SOCK_DISCONNECTED) != 0)
            return SCE_NET_ADHOC_ERROR_CONNECTION_REFUSED;
        if ((sock->flags & 0x80u) != 0)
            return SCE_NET_ADHOC_ERROR_SOCKET_ALERTED;
        if ((sock->flags & ADHOC_SOCK_CONNECTING) == 0)
            return SCE_NET_ADHOC_ERROR_NOT_OPENED;
        if ((flags & SCE_NET_ADHOC_F_NONBLOCK) != 0)
            return SCE_NET_ADHOC_ERROR_WOULD_BLOCK;

        if (timeout != 0) {
            s64 now;
            if (start == 0)
                start = sceKernelGetSystemTimeWide();
            now = sceKernelGetSystemTimeWide();
            if ((u64)(now - start) >= (u64)timeout)
                return SCE_NET_ADHOC_ERROR_TIMEOUT;
            wait = timeout - (u32)(now - start);
        }

        pcb->recvWaitFlags |= ADHOC_WAIT_CALL;
        sleepError = _sce_pspnet_tsleep_usec(&pcb->recvHead, wait);
        if ((sock->flags & 0x80u) != 0)
            sleepError = ADHOC_EIO;
        if ((sock->flags & ADHOC_SOCK_DELETED) != 0)
            sleepError = ADHOC_EPIPE;
        if (sleepError != 0) {
            switch (sleepError) {
            case ADHOC_EINTR:
                return SCE_NET_ADHOC_ERROR_THREAD_ABORTED;
            case ADHOC_EIO:
                return SCE_NET_ADHOC_ERROR_SOCKET_ALERTED;
            case ADHOC_EWOULDBLOCK:
                return SCE_NET_ADHOC_ERROR_TIMEOUT;
            case ADHOC_EPIPE:
                return SCE_NET_ADHOC_ERROR_SOCKET_DELETED;
            default:
                return SCE_NET_ERROR_INTERNAL;
            }
        }
    }
}

/* Subroutine ptpAcceptInternal - Address 0x00003E0C */
static s32 ptpAcceptInternal(AdhocSocket *sock, u8 *peerAddr, u16 *peerPort, u32 timeout, s32 flags)
{
    s64 start = 0;
    PtpPcb *pcb = (PtpPcb *)sock->pcb;

    for (;;) {
        PtpPcb *child;
        u32 wait = 0;
        s32 sleepError;

        if ((sock->flags & ADHOC_SOCK_DISCONNECTED) != 0)
            return SCE_NET_ADHOC_ERROR_DISCONNECTED;
        if ((sock->flags & 0x100u) != 0)
            return SCE_NET_ADHOC_ERROR_SOCKET_ALERTED;
        if ((sock->flags & ADHOC_SOCK_LISTENING) == 0)
            return SCE_NET_ADHOC_ERROR_NOT_LISTENED;

        for (child = pcb->queueHead; child != NULL; child = child->queueNext) {
            AdhocSocket *childSock = child->sock;

            if (childSock->flags & ADHOC_SOCK_CONNECTED) {
                s32 newId = adhocSockAllocId();

                if (newId < 0)
                    return SCE_NET_ADHOC_ERROR_SOCKET_ID_NOT_AVAIL;
                ptpQueueRemove(pcb, child);
                child->parent = NULL;
                if (peerAddr != NULL)
                    sceKernelMemcpy(peerAddr, child->peerAddr, 6);
                if (peerPort != NULL)
                    *peerPort = child->peerPort;
                childSock->id = newId;
                return newId;
            }
            if (childSock->flags & ADHOC_SOCK_DISCONNECTED) {
                ptpQueueRemove(pcb, child);
                ptpFreePcb(childSock);
                /* The original reads child->queueNext from the freed PCB. */
                adhocSockTryFree(childSock);
            }
        }

        if ((flags & SCE_NET_ADHOC_F_NONBLOCK) != 0)
            return SCE_NET_ADHOC_ERROR_WOULD_BLOCK;

        if (timeout != 0) {
            s64 now;
            if (start == 0)
                start = sceKernelGetSystemTimeWide();
            now = sceKernelGetSystemTimeWide();
            if ((u64)(now - start) >= (u64)timeout)
                return SCE_NET_ADHOC_ERROR_TIMEOUT;
            wait = timeout - (u32)(now - start);
        }

        pcb->recvWaitFlags |= ADHOC_WAIT_CALL;
        sleepError = _sce_pspnet_tsleep_usec(&pcb->recvHead, wait);
        if ((sock->flags & 0x100u) != 0)
            sleepError = ADHOC_EIO;
        if ((sock->flags & ADHOC_SOCK_DELETED) != 0)
            sleepError = ADHOC_EPIPE;
        if (sleepError != 0) {
            switch (sleepError) {
            case ADHOC_EINTR:
                return SCE_NET_ADHOC_ERROR_THREAD_ABORTED;
            case ADHOC_EIO:
                return SCE_NET_ADHOC_ERROR_SOCKET_ALERTED;
            case ADHOC_EWOULDBLOCK:
                return SCE_NET_ADHOC_ERROR_TIMEOUT;
            case ADHOC_EPIPE:
                return SCE_NET_ADHOC_ERROR_SOCKET_DELETED;
            default:
                return SCE_NET_ERROR_INTERNAL;
            }
        }
    }
}

/* Subroutine ptpSendInternal - Address 0x000040C8 */
static s32 ptpSendInternal(AdhocSocket *sock, const void *data, s32 *len, u32 timeout, s32 flag)
{
    PtpPcb *pcb = sock->pcb;
    s64 start = 0;
    s32 ret = 0;
    s32 rest;

    if (*len < 0 || (*len > 0 && data == NULL))
        return SCE_NET_ADHOC_ERROR_INVALID_DATALEN;

    rest = *len;
    while (rest > 0) {
        s32 space;

        if (sock->flags & ADHOC_SOCK_DISCONNECTED) {
            ret = SCE_NET_ADHOC_ERROR_DISCONNECTED;
            break;
        }
        if (sock->flags & SCE_NET_ADHOC_F_ALERTSEND) {
            ret = SCE_NET_ADHOC_ERROR_SOCKET_ALERTED;
            break;
        }

        space = pcb->sendSize - pcb->sendLen;
        if (space >= rest || space >= (s32)pcb->sendLowat) {
            s32 chunk = pspMin((s32)pcb->mss, pspMin(space, rest));
            struct mbuf *m = sceNetMallocInternal(MSIZE);

            if (m == NULL) {
                ret = SCE_NET_ERROR_NO_MEMORY;
                break;
            }
            adhocMbufInit(m);
            if (chunk > (s32)MHLEN) {
                adhocMbufGetCluster(m);
                if (!(m->m_flags & M_EXT)) {
                    sceNetMFree(m);
                    ret = SCE_NET_ERROR_NO_MEMORY;
                    break;
                }
            }

            sceKernelMemcpy(m->m_data, (const u8 *)data + (*len - rest), chunk);
            m->m_len = chunk;
            m->m_pkthdr.len = chunk;
            sceKernelMemset(ADHOC_PKT_INFO(m), 0, sizeof(AdhocPktInfo));
            m->m_pkthdr.rcvif = NULL;
            ADHOC_ENQUEUE(pcb->sendHead, pcb->sendTail, m);
            pcb->sendLen += m->m_pkthdr.len;
            rest -= chunk;
            ptpTransmitData(pcb, 0);
            pcb->sndMax++;
        } else {
            u32 wait = 0;
            s32 error;

            if (flag & SCE_NET_ADHOC_F_NONBLOCK) {
                ret = SCE_NET_ADHOC_ERROR_WOULD_BLOCK;
                break;
            }
            if (timeout != 0) {
                u64 elapsed;

                if (start == 0)
                    start = sceKernelGetSystemTimeWide();
                elapsed = sceKernelGetSystemTimeWide() - start;
                if (elapsed >= timeout) {
                    ret = SCE_NET_ADHOC_ERROR_TIMEOUT;
                    break;
                }
                wait = timeout - (u32)elapsed;
            }

            pcb->sendWaitFlags |= ADHOC_WAIT_CALL;
            error = _sce_pspnet_tsleep_usec(&pcb->sendHead, wait);
            if (sock->flags & SCE_NET_ADHOC_F_ALERTSEND)
                error = ADHOC_EIO;
            if (sock->flags & ADHOC_SOCK_DELETED)
                error = ADHOC_EPIPE;
            if (error != 0) {
                switch (error) {
                case ADHOC_EINTR:
                    ret = SCE_NET_ADHOC_ERROR_THREAD_ABORTED;
                    break;
                case ADHOC_EIO:
                    ret = SCE_NET_ADHOC_ERROR_SOCKET_ALERTED;
                    break;
                case ADHOC_EWOULDBLOCK:
                    ret = SCE_NET_ADHOC_ERROR_TIMEOUT;
                    break;
                case ADHOC_EPIPE:
                    ret = SCE_NET_ADHOC_ERROR_SOCKET_DELETED;
                    break;
                default:
                    ret = SCE_NET_ERROR_INTERNAL;
                    break;
                }
                break;
            }
        }
    }

    *len -= rest;
    return ret;
}

/* Subroutine ptpRecvInternal - Address 0x00004478 */
static s32 ptpRecvInternal(AdhocSocket *sock, void *buf, s32 *len, u32 timeout, s32 flags)
{
    s64 start = 0;
    s32 rem = *len;
    PtpPcb *pcb = (PtpPcb *)sock->pcb;
    u8 *dstBytes = (u8 *)buf;

    for (;;) {
        if ((sock->flags & ADHOC_SOCK_DISCONNECTED) != 0 && pcb->recvLen == 0)
            return SCE_NET_ADHOC_ERROR_DISCONNECTED;
        if ((sock->flags & SCE_NET_ADHOC_F_ALERTRECV) != 0)
            return SCE_NET_ADHOC_ERROR_SOCKET_ALERTED;

        if (pcb->recvLen >= pcb->recvLowat || (sock->flags & ADHOC_SOCK_DISCONNECTED) != 0) {
            s32 hiwat = (s32)pcb->recvSize;
            s32 oldFree = hiwat - (s32)pcb->recvLen;
            struct mbuf *mbuf = pcb->recvHead;
            s32 quarter;
            s32 newFree;

            while (mbuf != NULL && rem > 0) {
                s32 pktLen = mbuf->m_pkthdr.len;
                if (rem >= pktLen) {
                    struct mbuf *head;
                    sceNetMCopydata(mbuf, 0, pktLen, dstBytes + (*len - rem));
                    rem -= pktLen;
                    head = pcb->recvHead;
                    if (head != NULL) {
                        pcb->recvHead = head->m_nextpkt;
                        if (pcb->recvHead == NULL)
                            pcb->recvTail = NULL;
                        head->m_nextpkt = NULL;
                        pcb->recvLen -= (u32)head->m_pkthdr.len;
                    }
                    sceNetMFreem(head);
                } else {
                    sceNetMCopydata(mbuf, 0, rem, dstBytes + (*len - rem));
                    sceNetMAdj(mbuf, rem);
                    pcb->recvLen -= (u32)rem;
                    rem = 0;
                }
                mbuf = pcb->recvHead;
            }

            hiwat = (s32)pcb->recvSize;
            quarter = hiwat / 4;
            newFree = hiwat - (s32)pcb->recvLen;
            if (oldFree < quarter && oldFree < (s32)pcb->mss) {
                if (newFree >= quarter || newFree >= (s32)pcb->mss)
                    ptpSendControlPacket(pcb, PTP_PKT_DATA_ACK);
            }

            *len = *len - rem;
            return 0;
        }

        if ((flags & SCE_NET_ADHOC_F_NONBLOCK) != 0)
            return SCE_NET_ADHOC_ERROR_WOULD_BLOCK;

        {
            u32 wait = 0;
            s32 sleepError;

            if (timeout != 0) {
                s64 now;
                if (start == 0)
                    start = sceKernelGetSystemTimeWide();
                now = sceKernelGetSystemTimeWide();
                if ((u64)(now - start) >= (u64)timeout) {
                    sceNetMFreem(NULL);
                    return SCE_NET_ADHOC_ERROR_TIMEOUT;
                }
                wait = timeout - (u32)(now - start);
            }

            pcb->recvWaitFlags |= ADHOC_WAIT_CALL;
            sleepError = _sce_pspnet_tsleep_usec(&pcb->recvHead, wait);
            if ((sock->flags & SCE_NET_ADHOC_F_ALERTRECV) != 0)
                sleepError = ADHOC_EIO;
            if ((sock->flags & ADHOC_SOCK_DELETED) != 0)
                sleepError = ADHOC_EPIPE;
            if (sleepError != 0) {
                switch (sleepError) {
                case ADHOC_EINTR:
                    return SCE_NET_ADHOC_ERROR_THREAD_ABORTED;
                case ADHOC_EIO:
                    return SCE_NET_ADHOC_ERROR_SOCKET_ALERTED;
                case ADHOC_EWOULDBLOCK:
                    return SCE_NET_ADHOC_ERROR_TIMEOUT;
                case ADHOC_EPIPE:
                    return SCE_NET_ADHOC_ERROR_SOCKET_DELETED;
                default:
                    return SCE_NET_ERROR_INTERNAL;
                }
            }
        }
    }
}

/* Subroutine ptpFlushInternal - Address 0x000047AC */
static s32 ptpFlushInternal(AdhocSocket *sock, u32 timeout, s32 flags)
{
    s64 start = 0;
    PtpPcb *pcb = (PtpPcb *)sock->pcb;

    while (pcb->sendLen != 0) {
        u32 wait = 0;
        s32 sleepError;

        if ((sock->flags & ADHOC_SOCK_DISCONNECTED) != 0)
            return SCE_NET_ADHOC_ERROR_DISCONNECTED;
        if ((sock->flags & 0x200u) != 0)
            return SCE_NET_ADHOC_ERROR_SOCKET_ALERTED;
        if ((flags & SCE_NET_ADHOC_F_NONBLOCK) != 0)
            return SCE_NET_ADHOC_ERROR_WOULD_BLOCK;

        if (timeout != 0) {
            s64 now;
            if (start == 0)
                start = sceKernelGetSystemTimeWide();
            now = sceKernelGetSystemTimeWide();
            if ((u64)(now - start) >= (u64)timeout)
                return SCE_NET_ADHOC_ERROR_TIMEOUT;
            wait = timeout - (u32)(now - start);
        }

        pcb->sendWaitFlags |= ADHOC_WAIT_CALL;
        sleepError = _sce_pspnet_tsleep_usec(&pcb->sendHead, wait);
        if ((sock->flags & 0x200u) != 0)
            sleepError = ADHOC_EIO;
        if ((sock->flags & ADHOC_SOCK_DELETED) != 0)
            sleepError = ADHOC_EPIPE;
        if (sleepError != 0) {
            switch (sleepError) {
            case ADHOC_EINTR:
                return SCE_NET_ADHOC_ERROR_THREAD_ABORTED;
            case ADHOC_EIO:
                return SCE_NET_ADHOC_ERROR_SOCKET_ALERTED;
            case ADHOC_EWOULDBLOCK:
                return SCE_NET_ADHOC_ERROR_TIMEOUT;
            case ADHOC_EPIPE:
                return SCE_NET_ADHOC_ERROR_SOCKET_DELETED;
            default:
                return SCE_NET_ERROR_INTERNAL;
            }
        }
    }

    return 0;
}

/* Subroutine sceNetAdhoc_lib_62B875A8 - Address 0x00004970 */
void sceNetAdhoc_lib_62B875A8(void)
{
    sceKernelMemset(&g_ptpStats, 0, sizeof(g_ptpStats));
}

/* Subroutine sceNetAdhoc_lib_2CA12790 - Address 0x00004998 */
s32 sceNetAdhoc_lib_2CA12790(void *stat)
{
    if (stat == NULL)
        return SCE_NET_ADHOC_ERROR_INVALID_ARG;
    sceKernelMemcpy(stat, &g_ptpStats, sizeof(g_ptpStats));
    return 0;
}

/* Subroutine ptpAllocPcb - Address 0x000049D4 */
static s32 ptpAllocPcb(AdhocSocket *sock)
{
    PtpPcb *pcb = (PtpPcb *)sceNetMallocInternal(sizeof(PtpPcb));
    PtpPcb **oldTail;

    if (pcb == NULL)
        return SCE_NET_ERROR_NO_MEMORY;

    sceKernelMemset(pcb, 0, sizeof(PtpPcb));
    pcb->queueHead = NULL;
    pcb->queueTail = &pcb->queueHead;
    _sce_pspnet_callout_init(&pcb->rexmtTimer);
    _sce_pspnet_callout_init(&pcb->probeTimer);

    pcb->next = NULL;
    pcb->prev = g_ptpList.tail;
    oldTail = g_ptpList.tail;
    sock->pcb = pcb;
    g_ptpList.tail = &pcb->next;
    *oldTail = pcb;
    ((PtpPcb *)sock->pcb)->state = SCE_NET_ADHOC_PTP_STATE_CLOSED;
    ((PtpPcb *)sock->pcb)->sock = sock;
    return 0;
}

/* Subroutine ptpDropQueues - Address 0x00004A78 */
static void ptpDropQueues(PtpPcb *pcb)
{
    struct mbuf *mbuf;

    while ((mbuf = pcb->sendHead) != NULL) {
        pcb->sendHead = mbuf->m_nextpkt;
        if (pcb->sendHead == NULL)
            pcb->sendTail = NULL;
        mbuf->m_nextpkt = NULL;
        pcb->sendLen -= (u32)mbuf->m_pkthdr.len;
        sceNetMFreem(mbuf);
    }
    pcb->sendSize = 0;

    while ((mbuf = pcb->recvHead) != NULL) {
        pcb->recvHead = mbuf->m_nextpkt;
        if (pcb->recvHead == NULL)
            pcb->recvTail = NULL;
        mbuf->m_nextpkt = NULL;
        pcb->recvLen -= (u32)mbuf->m_pkthdr.len;
        sceNetMFreem(mbuf);
    }
    pcb->recvSize = 0;
}

/* Subroutine ptpSpawnChild - Address 0x00004B20 */
static PtpPcb * ptpSpawnChild(PtpPcb *listener, const u8 *peerAddr, u16 peerPort, u32 connId)
{
    AdhocSocket *childSock = NULL;
    PtpPcb *child;

    if (sceNetMemcmp(peerAddr, g_zeroAddr, 6) == 0)
        return NULL;
    if ((peerAddr[0] & 1u) != 0 && sceNetMemcmp(peerAddr, g_bcastAddr, 6) != 0)
        return NULL;
    if (peerPort == 0 || peerPort == 0xFFFF)
        return NULL;
    if (listener->queueLen >= listener->backlog)
        return NULL;

    if (adhocSockCreate(2, &childSock) < 0)
        return NULL;
    if (ptpAllocPcb(childSock) < 0) {
        adhocSockTryFree(childSock);
        return NULL;
    }

    child = (PtpPcb *)childSock->pcb;
    sceKernelMemcpy(child->addr, listener->addr, 6);
    sceKernelMemcpy(child->peerAddr, peerAddr, 6);
    child->sendLowat = listener->sendLowat;
    child->sendSize = listener->sendSize;
    child->recvLowat = listener->recvLowat;
    child->recvSize = listener->recvSize;
    child->connId = connId;
    child->state = SCE_NET_ADHOC_PTP_STATE_SYN_RCVD;
    child->mss = listener->mss;
    child->rexmtInterval = listener->rexmtInterval;
    child->rexmtCount = listener->rexmtCount;
    childSock->flags |= ADHOC_SOCK_CONNECTING;
    child->port = listener->port;
    child->peerPort = peerPort;
    childSock->sendChan = &child->sendHead;
    childSock->recvChan = &child->recvHead;
    childSock->pollChan = &g_pollChan;

    child->queueNext = NULL;
    child->queuePrev = listener->queueTail;
    *listener->queueTail = child;
    listener->queueTail = &child->queueNext;
    listener->queueLen++;
    child->parent = listener;
    return child;
}

/* Subroutine ptpMarkConnected - Address 0x00004CEC */
static void ptpMarkConnected(PtpPcb *pcb)
{
    PtpPcb *parent;

    _sce_pspnet_callout_stop(&pcb->rexmtTimer);
    pcb->state = SCE_NET_ADHOC_PTP_STATE_ESTABLISHED;
    pcb->sock->flags = (pcb->sock->flags & ~ADHOC_SOCK_CONNECTING) | ADHOC_SOCK_CONNECTED;
    parent = pcb->parent;

    if (parent != NULL) {
        if ((parent->recvWaitFlags & ADHOC_WAIT_CALL) != 0) {
            parent->recvWaitFlags &= ~ADHOC_WAIT_CALL;
            _sce_pspnet_wakeup(&parent->recvHead);
            parent = pcb->parent;
        }
        if ((parent->recvWaitFlags & ADHOC_WAIT_POLL) != 0) {
            parent->recvWaitFlags &= ~ADHOC_WAIT_POLL;
            _sce_pspnet_wakeup(&g_pollChan);
        }
    } else {
        if ((pcb->recvWaitFlags & ADHOC_WAIT_CALL) != 0) {
            pcb->recvWaitFlags &= ~ADHOC_WAIT_CALL;
            _sce_pspnet_wakeup(&pcb->recvHead);
        }
        if ((pcb->recvWaitFlags & ADHOC_WAIT_POLL) != 0) {
            pcb->recvWaitFlags &= ~ADHOC_WAIT_POLL;
            _sce_pspnet_wakeup(&g_pollChan);
        }
    }

    _sce_pspnet_callout_reset_usec(&pcb->probeTimer, pcb->rexmtInterval, ptpProbeTimeout, pcb);
}

/* Subroutine ptpDisconnectPcb - Address 0x00004DE0 */
static void ptpDisconnectPcb(PtpPcb *pcb)
{
    PtpPcb *parent;

    _sce_pspnet_callout_stop(&pcb->probeTimer);
    _sce_pspnet_callout_stop(&pcb->rexmtTimer);

    if ((pcb->sock->flags & 0x6000u) != 0)
        ptpSendControlPacket(pcb, PTP_PKT_RST);

    pcb->sock->flags = (pcb->sock->flags & ~(ADHOC_SOCK_LISTENING | ADHOC_SOCK_CONNECTING)) | ADHOC_SOCK_DISCONNECTED;
    pcb->state = SCE_NET_ADHOC_PTP_STATE_CLOSED;

    parent = pcb->parent;
    if (parent != NULL) {
        if ((parent->recvWaitFlags & ADHOC_WAIT_CALL) != 0) {
            parent->recvWaitFlags &= ~ADHOC_WAIT_CALL;
            _sce_pspnet_wakeup(&parent->recvHead);
            parent = pcb->parent;
        }
        if ((parent->recvWaitFlags & ADHOC_WAIT_POLL) != 0) {
            parent->recvWaitFlags &= ~ADHOC_WAIT_POLL;
            _sce_pspnet_wakeup(&g_pollChan);
            parent = pcb->parent;
        }
        if ((parent->sendWaitFlags & ADHOC_WAIT_CALL) != 0) {
            parent->sendWaitFlags &= ~ADHOC_WAIT_CALL;
            _sce_pspnet_wakeup(&parent->sendHead);
            parent = pcb->parent;
        }
        if ((parent->sendWaitFlags & ADHOC_WAIT_POLL) != 0) {
            parent->sendWaitFlags &= ~ADHOC_WAIT_POLL;
            _sce_pspnet_wakeup(&g_pollChan);
        }
    } else {
        if ((pcb->recvWaitFlags & ADHOC_WAIT_CALL) != 0) {
            pcb->recvWaitFlags &= ~ADHOC_WAIT_CALL;
            _sce_pspnet_wakeup(&pcb->recvHead);
        }
        if ((pcb->recvWaitFlags & ADHOC_WAIT_POLL) != 0) {
            pcb->recvWaitFlags &= ~ADHOC_WAIT_POLL;
            _sce_pspnet_wakeup(&g_pollChan);
        }
        if ((pcb->sendWaitFlags & ADHOC_WAIT_CALL) != 0) {
            pcb->sendWaitFlags &= ~ADHOC_WAIT_CALL;
            _sce_pspnet_wakeup(&pcb->sendHead);
        }
        if ((pcb->sendWaitFlags & ADHOC_WAIT_POLL) != 0) {
            pcb->sendWaitFlags &= ~ADHOC_WAIT_POLL;
            _sce_pspnet_wakeup(&g_pollChan);
        }
    }
}

/* Subroutine ptpPollEvents - Address 0x00004F6C */
s32 ptpPollEvents(AdhocSocket *sock, s32 events)
{
    PtpPcb *pcb = (PtpPcb *)sock->pcb;
    s32 revents = 0;

    if ((events & SCE_NET_ADHOC_EV_RECV) != 0 && pcb->recvLen >= pcb->recvLowat)
        revents = SCE_NET_ADHOC_EV_RECV;

    if ((events & SCE_NET_ADHOC_EV_SEND) != 0 && pcb->sendSize - pcb->sendLen >= pcb->sendLowat)
        revents |= SCE_NET_ADHOC_EV_SEND;

    if ((events & SCE_NET_ADHOC_EV_CONNECT) != 0 && (sock->flags & ADHOC_SOCK_CONNECTED) != 0)
        revents |= SCE_NET_ADHOC_EV_CONNECT;

    if ((events & SCE_NET_ADHOC_EV_ACCEPT) != 0 && (sock->flags & ADHOC_SOCK_LISTENING) != 0) {
        PtpPcb *child = pcb->queueHead;
        while (child != NULL) {
            if ((child->sock->flags & ADHOC_SOCK_CONNECTED) != 0) {
                revents |= SCE_NET_ADHOC_EV_ACCEPT;
                break;
            }
            child = child->queueNext;
        }
    }

    if ((events & SCE_NET_ADHOC_EV_FLUSH) != 0 && pcb->sendLen == 0)
        revents |= SCE_NET_ADHOC_EV_FLUSH;

    if (revents == 0) {
        if ((events & SCE_NET_ADHOC_EV_RECV) != 0)
            pcb->recvWaitFlags |= ADHOC_WAIT_POLL;
        if ((events & SCE_NET_ADHOC_EV_SEND) != 0)
            pcb->sendWaitFlags |= ADHOC_WAIT_POLL;
        if ((events & SCE_NET_ADHOC_EV_CONNECT) != 0)
            pcb->recvWaitFlags |= ADHOC_WAIT_POLL;
        if ((events & SCE_NET_ADHOC_EV_ACCEPT) != 0)
            pcb->recvWaitFlags |= ADHOC_WAIT_POLL;
        if ((events & SCE_NET_ADHOC_EV_FLUSH) != 0)
            pcb->sendWaitFlags |= ADHOC_WAIT_POLL;
    }
    return revents;
}

/* Subroutine sceNetAdhocGetPtpStat - Address 0x000050A8 */
s32 sceNetAdhocGetPtpStat(s32 *bufLen, SceNetAdhocPtpStat *buf)
{
    s32 ret = 0;
    s32 intr;
    s32 written = 0;
    SceNetAdhocPtpStat *prev = NULL;

    if (_sceKernelCheckThreadStack() < 2000)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (bufLen == NULL)
        return SCE_NET_ADHOC_ERROR_INVALID_ARG;
    if (((u32)buf & 3u) != 0)
        return SCE_NET_ADHOC_ERROR_INVALID_ALIGNMENT;

    intr = _sce_pspnet_spllock();
    if (intr < 0)
        return intr;

    if (g_initialized == 0) {
        ret = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    } else {
        PtpPcb *pcb = g_ptpList.head;
        SceNetAdhocPtpStat *out = buf;
        while (pcb != NULL) {
            if (buf != NULL) {
                if (*bufLen < written + (s32)sizeof(SceNetAdhocPtpStat))
                    break;
                out->next = NULL;
                out->id = pcb->sock->id;
                sceKernelMemcpy(out->addr, pcb->addr, 6);
                sceKernelMemcpy(out->peerAddr, pcb->peerAddr, 6);
                out->port = pcb->port;
                out->peerPort = pcb->peerPort;
                out->sndData = pcb->sendLen;
                out->rcvdData = pcb->recvLen;
                out->state = pcb->state;
                if (prev != NULL)
                    prev->next = out;
                prev = out;
                out++;
            }
            written += (s32)sizeof(SceNetAdhocPtpStat);
            pcb = pcb->next;
        }
    }

    _sce_pspnet_splunlock(intr);
    *bufLen = written;
    return ret;
}

/* Subroutine ptpInit - Address 0x0000522C */
s32 ptpInit(void)
{
    g_ptpList.head = NULL;
    g_ptpList.tail = &g_ptpList.head;
    g_ptpAnonPort = (u16)(sceNetRand() / 0x20009u + 0x4000u);
    g_ptpConnId = sceNetRand();
    return 0;
}

/* Subroutine ptpTerm - Address 0x00005284 */
void ptpTerm(void)
{
    PtpPcb *pcb;

    while ((pcb = g_ptpList.head) != NULL) {
        _sce_pspnet_callout_stop(&pcb->rexmtTimer);
        ptpDropQueues(pcb);
        ptpUnlinkPcb(pcb->sock);
    }
}

/* Subroutine ptpFindPcb - Address 0x00005310 */
static PtpPcb * ptpFindPcb(const u8 *addr, u16 port, const u8 *peerAddr, u16 peerPort)
{
    PtpPcb *pcb = g_ptpList.head;

    while (pcb != NULL) {
        if (sceNetMemcmp(pcb->addr, addr, 6) == 0 && pcb->port == port) {
            if (peerAddr == NULL)
                return pcb;
            if (sceNetMemcmp(pcb->peerAddr, peerAddr, 6) == 0 && pcb->peerPort == peerPort)
                return pcb;
        }
        pcb = pcb->next;
    }
    return NULL;
}

/* Subroutine ptpBindPcb - Address 0x000053D0 */
static s32 ptpBindPcb(PtpPcb *pcb, const u8 *addr, u16 port, const u8 *peerAddr, u16 peerPort)
{
    u16 chosenPort = port;
    PtpPcb *cur;

    if (_sce_pspnet_ifplookup_lladdr(addr) == NULL)
        return SCE_NET_ADHOC_ERROR_INVALID_ADDR;

    if (chosenPort == 0) {
        chosenPort = ptpAllocAnonPort(addr);
        if (chosenPort == 0)
            return SCE_NET_ADHOC_ERROR_PORT_NOT_AVAIL;
    } else if (chosenPort == 0xFFFF) {
        return SCE_NET_ADHOC_ERROR_INVALID_PORT;
    }

    for (cur = g_ptpList.head; cur != NULL; cur = cur->next) {
        if (sceNetMemcmp(cur->addr, addr, 6) != 0)
            continue;
        if (cur->port != chosenPort)
            continue;
        if (peerAddr != NULL) {
            if (sceNetMemcmp(cur->peerAddr, peerAddr, 6) != 0)
                continue;
            if (cur->peerPort != peerPort)
                continue;
        }
        return SCE_NET_ADHOC_ERROR_PORT_IN_USE;
    }

    sceKernelMemcpy(pcb->addr, addr, 6);
    pcb->port = chosenPort;
    pcb->mss = 1444;
    pcb->sock->sendChan = &pcb->sendHead;
    pcb->sock->recvChan = &pcb->recvHead;
    pcb->sock->pollChan = &g_pollChan;
    return 0;
}

/* Subroutine ptpFreePcb - Address 0x00005534 */
void ptpFreePcb(AdhocSocket *sock)
{
    ptpUnlinkPcb(sock);
}

/* Subroutine ptpSetBufSizes - Address 0x00005580 */
static s32 ptpSetBufSizes(PtpPcb *pcb, u32 sendSize, u32 recvSize)
{
    pcb->recvLowat = 1;
    pcb->sendSize = sendSize;
    pcb->recvSize = recvSize;
    pcb->sendLowat = 1;
    return 0;
}

/* Subroutine ptpSetRexmtParams - Address 0x0000559C */
static void ptpSetRexmtParams(PtpPcb *pcb, u32 rexmtInterval, s32 rexmtCount)
{
    pcb->rexmtCount = rexmtCount;
    pcb->rexmtInterval = rexmtInterval;
}

/* Subroutine ptpStartConnect - Address 0x000055A8 */
static s32 ptpStartConnect(PtpPcb *pcb, const u8 *peerAddr, u16 peerPort)
{
    if (sceNetMemcmp(peerAddr, g_zeroAddr, 6) == 0)
        return SCE_NET_ADHOC_ERROR_INVALID_ADDR;
    if ((peerAddr[0] & 1u) != 0 && sceNetMemcmp(peerAddr, g_bcastAddr, 6) != 0)
        return SCE_NET_ADHOC_ERROR_INVALID_ADDR;
    if (peerPort == 0 || peerPort == 0xFFFF)
        return SCE_NET_ADHOC_ERROR_INVALID_PORT;

    sceKernelMemcpy(pcb->peerAddr, peerAddr, 6);
    pcb->state = SCE_NET_ADHOC_PTP_STATE_SYN_SENT;
    pcb->connId = g_ptpConnId++;
    pcb->peerPort = peerPort;
    pcb->sock->flags |= ADHOC_SOCK_CONNECTING;

    ptpSendControlPacket(pcb, PTP_PKT_SYN);
    pcb->rexmtLeft = pcb->rexmtCount;
    _sce_pspnet_callout_reset_usec(&pcb->rexmtTimer, pcb->rexmtInterval, ptpRexmtTimeout, pcb);
    return 0;
}

/* Subroutine ptpStartListen - Address 0x000056D0 */
static s32 ptpStartListen(PtpPcb *pcb, s32 backlog)
{
    pcb->state = SCE_NET_ADHOC_PTP_STATE_LISTEN;
    pcb->backlog = backlog;
    pcb->sock->flags |= ADHOC_SOCK_LISTENING;
    return 0;
}

/* Subroutine ptpFreeListenQueue - Address 0x000056F4 */
static void ptpFreeListenQueue(PtpPcb *pcb)
{
    PtpPcb *child;

    while ((child = pcb->queueHead) != NULL) {
        AdhocSocket *childSock = child->sock;

        ptpQueueRemove(pcb, child);

        ptpDisconnectPcb(child);
        ptpFreeListenQueue(child);

        ptpUnlinkPcb(childSock);
        adhocSockTryFree(childSock);
    }

    sceKernelMemset(pcb->addr, 0, 6);
    sceKernelMemset(pcb->peerAddr, 0, 6);
    pcb->port = 0;
    ptpDropQueues(pcb);
}

/* Subroutine ptpAllocAnonPort - Address 0x000057F0 */
static u16 ptpAllocAnonPort(const u8 *addr)
{
    u16 cand = (g_ptpAnonPort == 0x7FFF) ? 0x4000 : (u16)(g_ptpAnonPort + 1);

    while (cand != g_ptpAnonPort) {
        PtpPcb *cur = g_ptpList.head;
        while (cur != NULL) {
            if (sceNetMemcmp(cur->addr, addr, 6) == 0 && cur->port == cand)
                break;
            cur = cur->next;
        }
        if (cur == NULL) {
            g_ptpAnonPort = cand;
            return cand;
        }
        cand = (cand == 0x7FFF) ? 0x4000 : (u16)(cand + 1);
    }
    return 0;
}

/* Subroutine ptpInput - Address 0x000058DC */
void ptpInput(struct mbuf *mbuf)
{
    u8 *hdr;
    u16 bodyLen;
    u16 sport;
    u16 dport;
    u32 seq;
    u32 window = 0;
    u8 type;
    u8 *srcAddr;
    s32 total;

    if (mbuf->m_pkthdr.len < 60) {
        sceNetMFreem(mbuf);
        return;
    }

    if (mbuf->m_len < 60) {
        mbuf = (struct mbuf *)sceNetMPullup(mbuf, 60);
        if (mbuf == NULL)
            return;
    }
    hdr = mbuf->m_data;

    sceKernelMemcpy(&bodyLen, hdr + 50, 2);
    bodyLen = adhocSwap16(bodyLen);
    sceKernelMemcpy(&sport, hdr + 52, 2);
    sport = adhocSwap16(sport);
    sceKernelMemcpy(&dport, hdr + 54, 2);
    dport = adhocSwap16(dport);
    sceKernelMemcpy(&seq, hdr + 56, 4);
    seq = adhocSwap32(seq);

    if (bodyLen < 12u || mbuf->m_pkthdr.len < (s32)(bodyLen + 48u)) {
        sceNetMFreem(mbuf);
        return;
    }

    total = (s32)(bodyLen + 48u);
    if (total < mbuf->m_pkthdr.len) {
        if (mbuf->m_len == mbuf->m_pkthdr.len) {
            mbuf->m_pkthdr.len = total;
            mbuf->m_len = total;
        } else {
            sceNetMAdj(mbuf, total - mbuf->m_pkthdr.len);
        }
    }

    type = hdr[49];
    if ((u8)(type - 1) >= 7u) {
        sceNetMFreem(mbuf);
        return;
    }

    srcAddr = hdr + 6;
    if (type == PTP_PKT_SYN || type == PTP_PKT_SYN_ACK || type == PTP_PKT_DATA_ACK) {
        if (bodyLen < 16u) {
            sceNetMFreem(mbuf);
            return;
        }
        if (mbuf->m_len < 64)
            sceNetMCopydata(mbuf, 60, 4, (u8 *)&window);
        else
            sceKernelMemcpy(&window, mbuf->m_data + 60, 4);
        window = adhocSwap32(window);
    }

    for (;;) {
        PtpPcb *pcb = ptpFindPcb(hdr, dport, srcAddr, sport);
        if (pcb == NULL) {
            type = hdr[49];
            if (type == PTP_PKT_SYN)
                pcb = ptpFindPcb(hdr, dport, g_zeroAddr, 0);
            if (pcb == NULL) {
                if (type != PTP_PKT_RST)
                    ptpBuildAndSendPacket(hdr, dport, srcAddr, sport, PTP_PKT_RST, 0, NULL);
                g_ptpStats.rxNoPcb++;
                break;
            }
        } else {
            type = hdr[49];
        }

        switch (type) {
        case PTP_PKT_SYN:
            switch (pcb->state) {
            case SCE_NET_ADHOC_PTP_STATE_CLOSED:
                g_ptpStats.rxSynDrop++;
                break;
            case SCE_NET_ADHOC_PTP_STATE_LISTEN: {
                PtpPcb *child = ptpSpawnChild(pcb, srcAddr, sport, seq);
                if (child != NULL) {
                    child->peerWindow = window;
                    if (window < child->mss)
                        child->mss = window;
                    ptpSendControlPacket(child, PTP_PKT_SYN_ACK);
                    child->rexmtLeft = child->rexmtCount;
                    _sce_pspnet_callout_reset_usec(&child->rexmtTimer, child->rexmtInterval, ptpRexmtTimeout, child);
                    g_ptpStats.rxSynOk++;
                } else {
                    g_ptpStats.rxSynDrop++;
                }
                break;
            }
            case SCE_NET_ADHOC_PTP_STATE_SYN_SENT:
            case SCE_NET_ADHOC_PTP_STATE_ESTABLISHED:
                ptpDisconnectPcb(pcb);
                continue;
            case SCE_NET_ADHOC_PTP_STATE_SYN_RCVD:
                if (pcb->connId == seq) {
                    ptpSendControlPacket(pcb, PTP_PKT_SYN_ACK);
                    pcb->rexmtLeft = pcb->rexmtCount;
                    _sce_pspnet_callout_reset_usec(&pcb->rexmtTimer, pcb->rexmtInterval, ptpRexmtTimeout, pcb);
                    g_ptpStats.rxSynDup++;
                    break;
                }
                ptpDisconnectPcb(pcb);
                continue;
            default:
                break;
            }
            break;

        case PTP_PKT_SYN_ACK:
            switch (pcb->state) {
            case SCE_NET_ADHOC_PTP_STATE_CLOSED:
                g_ptpStats.rxSynAckDrop++;
                break;
            case SCE_NET_ADHOC_PTP_STATE_LISTEN:
            case SCE_NET_ADHOC_PTP_STATE_SYN_RCVD:
                ptpBuildAndSendPacket(hdr, dport, srcAddr, sport, PTP_PKT_RST, 0, NULL);
                g_ptpStats.rxSynAckDrop++;
                break;
            case SCE_NET_ADHOC_PTP_STATE_SYN_SENT:
                if (pcb->connId == seq) {
                    pcb->peerWindow = window;
                    if (window < pcb->mss)
                        pcb->mss = window;
                    ptpMarkConnected(pcb);
                    ptpSendControlPacket(pcb, PTP_PKT_ACK);
                    g_ptpStats.rxSynAckOk++;
                } else {
                    ptpBuildAndSendPacket(hdr, dport, srcAddr, sport, PTP_PKT_RST, 0, NULL);
                    g_ptpStats.rxSynAckDrop++;
                }
                break;
            case SCE_NET_ADHOC_PTP_STATE_ESTABLISHED:
                if (pcb->connId == seq) {
                    ptpSendControlPacket(pcb, PTP_PKT_ACK);
                    g_ptpStats.rxSynAckDup++;
                } else {
                    ptpBuildAndSendPacket(hdr, dport, srcAddr, sport, PTP_PKT_RST, 0, NULL);
                    g_ptpStats.rxSynAckDrop++;
                }
                break;
            default:
                break;
            }
            break;

        case PTP_PKT_ACK:
            switch (pcb->state) {
            case SCE_NET_ADHOC_PTP_STATE_CLOSED:
                g_ptpStats.rxAckDrop++;
                break;
            case SCE_NET_ADHOC_PTP_STATE_LISTEN:
            case SCE_NET_ADHOC_PTP_STATE_SYN_SENT:
                ptpBuildAndSendPacket(hdr, dport, srcAddr, sport, PTP_PKT_RST, 0, NULL);
                g_ptpStats.rxAckDrop++;
                break;
            case SCE_NET_ADHOC_PTP_STATE_SYN_RCVD:
                if (pcb->connId == seq) {
                    ptpMarkConnected(pcb);
                    g_ptpStats.rxAckOk++;
                }
                if (pcb->connId == seq) {
                    g_ptpStats.rxAckDup++;
                } else {
                    ptpBuildAndSendPacket(hdr, dport, srcAddr, sport, PTP_PKT_RST, 0, NULL);
                    g_ptpStats.rxAckDrop++;
                }
                break;
            case SCE_NET_ADHOC_PTP_STATE_ESTABLISHED:
                if (pcb->connId == seq) {
                    g_ptpStats.rxAckDup++;
                } else {
                    ptpBuildAndSendPacket(hdr, dport, srcAddr, sport, PTP_PKT_RST, 0, NULL);
                    g_ptpStats.rxAckDrop++;
                }
                break;
            default:
                break;
            }
            break;

        case PTP_PKT_DATA:
            switch (pcb->state) {
            case SCE_NET_ADHOC_PTP_STATE_CLOSED:
                g_ptpStats.rxDataDrop++;
                break;
            case SCE_NET_ADHOC_PTP_STATE_LISTEN:
            case SCE_NET_ADHOC_PTP_STATE_SYN_SENT:
                ptpBuildAndSendPacket(hdr, dport, srcAddr, sport, PTP_PKT_RST, 0, NULL);
                g_ptpStats.rxDataDrop++;
                break;
            case SCE_NET_ADHOC_PTP_STATE_SYN_RCVD:
                if (pcb->rcvNxt == seq) {
                    ptpSendControlPacket(pcb, PTP_PKT_SYN_ACK);
                    pcb->rexmtLeft = pcb->rexmtCount;
                    _sce_pspnet_callout_reset_usec(&pcb->rexmtTimer, pcb->rexmtInterval, ptpRexmtTimeout, pcb);
                }
                break;
            case SCE_NET_ADHOC_PTP_STATE_ESTABLISHED: {
                s32 diff = (s32)(pcb->rcvNxt - seq);
                if (diff != 0) {
                    if (diff <= 0) {
                        if ((pcb->flags & PTP_PCB_NACKED) == 0) {
                            pcb->flags |= PTP_PCB_NACKED;
                            ptpSendControlPacket(pcb, PTP_PKT_NACK);
                        }
                        g_ptpStats.rxDataDrop++;
                    } else {
                        ptpSendControlPacket(pcb, PTP_PKT_DATA_ACK);
                        g_ptpStats.rxDataOld++;
                    }
                    break;
                }

                sceNetMAdj(mbuf, 60);
                if ((s32)(pcb->recvSize - pcb->recvLen) < mbuf->m_pkthdr.len) {
                    g_ptpStats.rxDataFull++;
                    break;
                }

                mbuf->m_nextpkt = NULL;
                pcb->flags &= ~PTP_PCB_NACKED;
                if (pcb->recvTail != NULL)
                    pcb->recvTail->m_nextpkt = mbuf;
                else
                    pcb->recvHead = mbuf;
                pcb->recvTail = mbuf;
                pcb->recvLen += (u32)mbuf->m_pkthdr.len;
                pcb->rcvNxt++;

                ptpSendControlPacket(pcb, PTP_PKT_DATA_ACK);
                if ((pcb->recvWaitFlags & ADHOC_WAIT_CALL) != 0) {
                    pcb->recvWaitFlags &= ~ADHOC_WAIT_CALL;
                    _sce_pspnet_wakeup(&pcb->recvHead);
                }
                if ((pcb->recvWaitFlags & ADHOC_WAIT_POLL) != 0) {
                    pcb->recvWaitFlags &= ~ADHOC_WAIT_POLL;
                    _sce_pspnet_wakeup(&g_pollChan);
                }
                g_ptpStats.rxDataOk++;
                return;
            }
            default:
                break;
            }
            break;

        case PTP_PKT_DATA_ACK:
            if (pcb->state < SCE_NET_ADHOC_PTP_STATE_ESTABLISHED) {
                if (pcb->state >= SCE_NET_ADHOC_PTP_STATE_CLOSED) {
                    if (pcb->state > SCE_NET_ADHOC_PTP_STATE_CLOSED)
                        ptpBuildAndSendPacket(hdr, dport, srcAddr, sport, PTP_PKT_RST, 0, NULL);
                    g_ptpStats.rxDataAckDrop++;
                }
            } else if (pcb->state == SCE_NET_ADHOC_PTP_STATE_ESTABLISHED) {
                if ((s32)(pcb->sndUna - seq) <= 0) {
                    s32 badAck = 0;
                    while ((s32)(pcb->sndUna - seq) <= 0) {
                        struct mbuf *head = pcb->sendHead;
                        if (head == NULL) {
                            ptpDisconnectPcb(pcb);
                            g_ptpStats.rxDataAckDrop++;
                            badAck = 1;
                            break;
                        }
                        pcb->sendHead = head->m_nextpkt;
                        if (pcb->sendHead == NULL)
                            pcb->sendTail = NULL;
                        pcb->sndUna++;
                        pcb->sendLen -= (u32)head->m_pkthdr.len;
                        head->m_nextpkt = NULL;
                        sceNetMFreem(head);
                    }
                    if (!badAck) {
                        if ((s32)(pcb->sndNxt - pcb->sndUna) < 0)
                            pcb->sndNxt = pcb->sndUna;
                        if (pcb->sndUna == pcb->sndMax)
                            _sce_pspnet_callout_stop(&pcb->rexmtTimer);
                        pcb->peerWindow = window;
                        if ((pcb->sendWaitFlags & ADHOC_WAIT_CALL) != 0) {
                            pcb->sendWaitFlags &= ~ADHOC_WAIT_CALL;
                            _sce_pspnet_wakeup(&pcb->sendHead);
                        }
                        if ((pcb->sendWaitFlags & ADHOC_WAIT_POLL) != 0) {
                            pcb->sendWaitFlags &= ~ADHOC_WAIT_POLL;
                            _sce_pspnet_wakeup(&g_pollChan);
                        }
                        ptpTransmitData(pcb, 0);
                        g_ptpStats.rxDataAckOk++;
                    }
                } else {
                    pcb->peerWindow = window;
                    if ((pcb->sendWaitFlags & ADHOC_WAIT_CALL) != 0) {
                        pcb->sendWaitFlags &= ~ADHOC_WAIT_CALL;
                        _sce_pspnet_wakeup(&pcb->sendHead);
                    }
                    if ((pcb->sendWaitFlags & ADHOC_WAIT_POLL) != 0) {
                        pcb->sendWaitFlags &= ~ADHOC_WAIT_POLL;
                        _sce_pspnet_wakeup(&g_pollChan);
                    }
                    ptpTransmitData(pcb, 0);
                    g_ptpStats.rxDataAckDup++;
                }
            }
            break;

        case PTP_PKT_NACK:
            if (pcb->state == SCE_NET_ADHOC_PTP_STATE_ESTABLISHED) {
                if (pcb->sndUna == seq) {
                    _sce_pspnet_callout_stop(&pcb->rexmtTimer);
                    pcb->sndNxt = pcb->sndUna;
                    ptpTransmitData(pcb, 0);
                    g_ptpStats.rxNackOk++;
                    break;
                }
                g_ptpStats.rxNackDrop++;
            } else if (pcb->state < SCE_NET_ADHOC_PTP_STATE_ESTABLISHED) {
                if (pcb->state >= SCE_NET_ADHOC_PTP_STATE_CLOSED) {
                    if (pcb->state > SCE_NET_ADHOC_PTP_STATE_CLOSED)
                        ptpBuildAndSendPacket(hdr, dport, srcAddr, sport, PTP_PKT_RST, 0, NULL);
                    g_ptpStats.rxNackDrop++;
                }
            }
            break;

        case PTP_PKT_RST:
            if (pcb->state == SCE_NET_ADHOC_PTP_STATE_CLOSED || pcb->state == SCE_NET_ADHOC_PTP_STATE_LISTEN) {
                g_ptpStats.rxRstDrop++;
            } else if (pcb->state >= SCE_NET_ADHOC_PTP_STATE_SYN_SENT && pcb->state <=
                SCE_NET_ADHOC_PTP_STATE_ESTABLISHED) {
                g_ptpStats.rxRstOk++;
                ptpDisconnectPcb(pcb);
            }
            break;

        default:
            break;
        }
        break;
    }

    if (mbuf != NULL)
        sceNetMFreem(mbuf);
}

/* Subroutine ptpBuildAndSendPacket - Address 0x00006320 */
static void ptpBuildAndSendPacket(const u8 *srcAddr, u16 srcPort, const u8 *dstAddr, u16 dstPort, u8 type, u32 seq,
                                  struct mbuf *payload)
{
    AdhocIfnet *ifp = _sce_pspnet_ifplookup_lladdr(srcAddr);
    s32 dataLen;
    struct mbuf *mbuf;
    s32 padLen;
    s32 alignedLen;
    u8 *hdr;
    u16 be16;
    u32 be32;

    if (ifp == NULL || ifp->sendQueue.len >= ifp->sendQueue.maxLen)
        return;

    dataLen = (payload != NULL) ? payload->m_pkthdr.len : 0;
    mbuf = (struct mbuf *)sceNetMallocInternal(sizeof(struct mbuf));
    if (mbuf == NULL)
        return;

    padLen = (dataLen + 12) % 16;
    adhocMbufInit(mbuf);

    if (padLen > 0)
        padLen = 16 - padLen;
    alignedLen = dataLen + padLen;

    if (alignedLen + ADHOC_HDR_SIZE > (s32)MHLEN) {
        adhocMbufGetCluster(mbuf);
        if (!(mbuf->m_flags & M_EXT)) {
            sceNetMFree(mbuf);
            return;
        }
    }

    hdr = mbuf->m_data;
    sceKernelMemcpy(hdr, dstAddr, 6);
    sceKernelMemcpy(hdr + 6, srcAddr, 6);
    sceKernelMemcpy(hdr + 12, &g_adhocEtherType, 2);
    sceKernelMemcpy(hdr + 14, &g_adhocHdrVersion, 2);

    hdr = mbuf->m_data;
    hdr[48] = 2;
    hdr[49] = type;
    be16 = adhocSwap16((u16)(dataLen + 12));
    sceKernelMemcpy(hdr + 50, &be16, 2);
    be16 = adhocSwap16(srcPort);
    sceKernelMemcpy(hdr + 52, &be16, 2);
    be16 = adhocSwap16(dstPort);
    sceKernelMemcpy(hdr + 54, &be16, 2);
    be32 = adhocSwap32(seq);
    sceKernelMemcpy(hdr + 56, &be32, 4);

    if (dataLen > 0) {
        if (payload->m_len < dataLen)
            sceNetMCopydata(payload, 0, dataLen, mbuf->m_data + 60);
        else
            sceKernelMemcpy(mbuf->m_data + 60, payload->m_data, (u32)dataLen);
    }
    if (padLen > 0)
        sceKernelMemset(mbuf->m_data + 60 + dataLen, 0, (u32)padLen);

    mbuf->m_pkthdr.rcvif = NULL;
    mbuf->m_pkthdr.len = alignedLen + 60;
    mbuf->m_len = alignedLen + 60;
    ifp->obytes += (u64)(s64)mbuf->m_pkthdr.len;
    adhocIfOutput(ifp, mbuf);
}

/* Subroutine ptpSendControlPacket - Address 0x00006630 */
static void ptpSendControlPacket(PtpPcb *pcb, u8 type)
{
    u32 seq;
    struct mbuf *opt = NULL;

    switch (type) {
    case PTP_PKT_SYN:
    case PTP_PKT_SYN_ACK:
    case PTP_PKT_ACK:
    case PTP_PKT_RST:
        seq = pcb->connId;
        break;
    case PTP_PKT_DATA_ACK:
        seq = pcb->rcvNxt - 1;
        break;
    case PTP_PKT_NACK:
        seq = pcb->rcvNxt;
        break;
    default:
        seq = 0;
        break;
    }

    if (type == PTP_PKT_SYN || type == PTP_PKT_SYN_ACK || type == PTP_PKT_DATA_ACK) {
        u32 beWindow;
        opt = (struct mbuf *)sceNetMallocInternal(sizeof(struct mbuf));
        if (opt == NULL)
            return;
        opt->m_pkthdr.aux = 0;
        opt->m_type = 1;
        opt->m_flags = 2;
        opt->m_next = NULL;
        opt->m_nextpkt = NULL;
        opt->m_data = opt->m_pktdat;
        beWindow = adhocSwap32(pcb->recvSize - pcb->recvLen);
        sceKernelMemcpy(opt->m_pktdat, &beWindow, 4);
        opt->m_pkthdr.len = 4;
        opt->m_len = 4;
        opt->m_pkthdr.rcvif = NULL;
    }

    switch (type) {
    case PTP_PKT_SYN:
        g_ptpStats.txSyn++;
        break;
    case PTP_PKT_SYN_ACK:
        g_ptpStats.txSynAck++;
        break;
    case PTP_PKT_ACK:
        g_ptpStats.txAck++;
        break;
    case PTP_PKT_DATA_ACK:
        g_ptpStats.txDataAck++;
        break;
    case PTP_PKT_NACK:
        g_ptpStats.txNack++;
        break;
    case PTP_PKT_RST:
        g_ptpStats.txRst++;
        break;
    default:
        break;
    }

    ptpBuildAndSendPacket(pcb->addr, pcb->port, pcb->peerAddr, pcb->peerPort, type, seq, opt);
    if (opt != NULL)
        sceNetMFreem(opt);
}

/* Subroutine ptpTransmitData - Address 0x0000681C */
static void ptpTransmitData(PtpPcb *pcb, s32 isRexmt)
{
    s32 sent = 0;
    s32 inFlight = 0;
    struct mbuf *cur = pcb->sendHead;
    u32 seq = pcb->sndUna;
    s32 startTimer = 0;

    while (cur != NULL && seq != pcb->sndNxt) {
        inFlight += cur->m_pkthdr.len;
        cur = cur->m_nextpkt;
        seq++;
    }

    if (cur != NULL) {
        while (cur != NULL) {
            if ((s32)pcb->peerWindow - inFlight < cur->m_pkthdr.len)
                break;
            sent++;
            ptpBuildAndSendPacket(pcb->addr, pcb->port, pcb->peerAddr, pcb->peerPort, PTP_PKT_DATA, pcb->sndNxt, cur);
            if (ADHOC_PKT_INFO(cur)->sendTime == 0)
                ADHOC_PKT_INFO(cur)->sendTime = sceKernelGetSystemTimeWide();
            pcb->sndNxt++;
            inFlight += cur->m_pkthdr.len;
            cur = cur->m_next;
            g_ptpStats.txData++;
        }

        if (sent == 0 && cur != NULL) {
            if (isRexmt != 0) {
                ptpBuildAndSendPacket(pcb->addr, pcb->port, pcb->peerAddr, pcb->peerPort, PTP_PKT_DATA,
                    pcb->sndUna - 1, NULL);
                g_ptpStats.txProbe++;
                return;
            }
            if (CALLOUT_PENDING(&pcb->rexmtTimer) == 0) {
                g_ptpStats.txWndProbe++;
                pcb->rexmtLeft = pcb->rexmtCount;
                _sce_pspnet_callout_reset_usec(&pcb->rexmtTimer, pcb->rexmtInterval, ptpRexmtTimeout, pcb);
            }
            return;
        }
    }

    if (isRexmt == 0 && sent > 0)
        startTimer = 1;
    if (startTimer != 0) {
        pcb->rexmtLeft = pcb->rexmtCount;
        _sce_pspnet_callout_reset_usec(&pcb->rexmtTimer, pcb->rexmtInterval, ptpRexmtTimeout, pcb);
    }
}

/* Subroutine ptpRexmtTimeout - Address 0x000069F8 */
static void ptpRexmtTimeout(PtpPcb *pcb)
{
    if ((u32)pcb->state < SCE_NET_ADHOC_PTP_STATE_SYN_SENT)
        return;

    if (pcb->rexmtLeft-- <= 0) {
        ptpDisconnectPcb(pcb);
        return;
    }

    switch (pcb->state) {
    case SCE_NET_ADHOC_PTP_STATE_SYN_SENT:
        ptpSendControlPacket(pcb, PTP_PKT_SYN);
        break;
    case SCE_NET_ADHOC_PTP_STATE_SYN_RCVD:
        ptpSendControlPacket(pcb, PTP_PKT_SYN_ACK);
        break;
    case SCE_NET_ADHOC_PTP_STATE_ESTABLISHED:
        pcb->sndNxt = pcb->sndUna;
        ptpTransmitData(pcb, 1);
        g_ptpStats.rexmtData++;
        break;
    }
    _sce_pspnet_callout_reset_usec(&pcb->rexmtTimer, pcb->rexmtInterval, ptpRexmtTimeout, pcb);
}

/* Subroutine ptpProbeTimeout - Address 0x00006AC4 */
static void ptpProbeTimeout(PtpPcb *pcb)
{
    if (pcb->state == SCE_NET_ADHOC_PTP_STATE_ESTABLISHED) {
        struct mbuf *head = pcb->sendHead;
        if (head != NULL) {
            s64 now = sceKernelGetSystemTimeWide();
            if (ADHOC_PKT_INFO(head)->sendTime != 0) {
                u64 elapsed = (u64)(now - ADHOC_PKT_INFO(head)->sendTime);
                u64 limit = (u64)(s64)(pcb->rexmtCount + 1) * (u64)pcb->rexmtInterval;
                if (elapsed > limit) {
                    ptpDisconnectPcb(pcb);
                    return;
                }
            }
        }
        _sce_pspnet_callout_reset_usec(&pcb->probeTimer, pcb->rexmtInterval, ptpProbeTimeout, pcb);
    }
}
