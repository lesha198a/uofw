/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNetAdhoc_Library (pspnet_adhoc.prx): datagram (PDP) and stream (PTP) sockets over the ad hoc mode of the WLAN, and
 * the GameMode buffers. This file: initialization, the input and output of packets, and what both socket types share.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet_adhoc), checked against and corrected for the 6.60 module.
 */

#include "pspnet_adhoc_int.h"

SCE_MODULE_INFO("sceNetAdhoc_Library", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 4);
SCE_SDK_VERSION(SDK_VERSION);

/* Stored as they are on the wire: 0x88C8 and 2. */
const u16 g_adhocEtherType = 0xC888;
const u16 g_adhocHdrVersion = 0x0200;
const u8 g_bcastAddr[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
const u8 g_zeroAddr[6] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };

s32 g_initialized;
u32 g_pollChan;
static s32 g_lastSockId;

static SceNetIfQueue g_recvQueue;

static struct {
    AdhocSocket *head;
    AdhocSocket **tail;
} g_sockList;

static void adhocRecvIntr(void);
static s32 adhocGetRecvQueue(s32 unk0, s32 unk1, SceNetIfQueue **queue);
static void adhocIfSent(AdhocIfnet *ifp);
static s32 adhocPollSockets(AdhocPollEntry *entries, s32 count);
static s32 adhocSockInit(void);
static void adhocSockTerm(void);
static s32 adhocSockHasThreads(void);
static void adhocSockAbort(AdhocSocket *sock, s32 flag);

/* Subroutine sceNetAdhocInit - Address 0x00000000 */
s32 sceNetAdhocInit(void)
{
    s32 intr;
    s32 ret;

    if (_sceKernelCheckThreadStack() < 2032)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;

    intr = _sce_pspnet_spllock();
    if (intr < 0)
        return intr;

    ret = SCE_NET_ADHOC_ERROR_ALREADY_INITIALIZED;
    if (g_initialized <= 0) {
        sceKernelMemset(&g_recvQueue, 0, sizeof(g_recvQueue));
        g_recvQueue.maxLen = 50;

        ret = adhocSockInit();
        if (ret >= 0) {
            ret = pdpInit();
            if (ret >= 0) {
                ret = ptpInit();
                if (ret >= 0) {
                    ret = _sce_pspnet_start_of_adhoc_module_in_netintr(adhocRecvIntr, adhocIfSent);
                    if (ret >= 0) {
                        ret = _sce_pspnet_start_of_adhoc_module_in_if_ethersubr_core(adhocGetRecvQueue);
                        if (ret >= 0) {
                            if (gameModeInit() >= 0) {
                                g_initialized = 1;
                                _sce_pspnet_splunlock(intr);
                                return 0;
                            }
                            _sce_pspnet_stop_of_adhoc_module_in_if_ethersubr_core();
                        }
                        _sce_pspnet_stop_of_adhoc_module_in_netintr();
                    }
                    ptpTerm();
                }
                pdpTerm();
            }
            adhocSockTerm();
        }
    }

    _sce_pspnet_splunlock(intr);
    return ret;
}

/* Subroutine sceNetAdhocTerm - Address 0x00000148 */
s32 sceNetAdhocTerm(void)
{
    s32 intr;
    s32 ret = 0;

    if (_sceKernelCheckThreadStack() < 2016)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;

    intr = _sce_pspnet_spllock();
    if (intr < 0)
        return intr;

    if (g_initialized != 0) {
        if (adhocSockHasThreads() != 0) {
            ret = SCE_NET_ADHOC_ERROR_BUSY;
        } else {
            struct mbuf *mbuf;
            gameModeTerm();
            _sce_pspnet_stop_of_adhoc_module_in_if_ethersubr_core();
            _sce_pspnet_stop_of_adhoc_module_in_netintr();
            ptpTerm();
            pdpTerm();
            adhocSockTerm();
            while (g_recvQueue.head != NULL) {
                ADHOC_DEQUEUE(g_recvQueue.head, g_recvQueue.tail, mbuf);
                if (mbuf != NULL)
                    g_recvQueue.len--;
                sceNetMFreem(mbuf);
            }
            g_initialized = 0;
        }
    }

    _sce_pspnet_splunlock(intr);
    return ret;
}

/* Subroutine adhocRecvIntr - Address 0x00000270 */
static void adhocRecvIntr(void)
{
    struct mbuf *mbuf;
    u8 proto;

    while ((mbuf = g_recvQueue.head) != NULL) {
        g_recvQueue.head = mbuf->m_nextpkt;
        if (g_recvQueue.head == NULL)
            g_recvQueue.tail = NULL;
        mbuf->m_nextpkt = NULL;
        g_recvQueue.len--;

        if (mbuf->m_pkthdr.len < 49) {
            sceNetMFreem(mbuf);
            continue;
        }
        if (mbuf->m_len < 49)
            sceNetMCopydata(mbuf, 48, 1, &proto);
        else
            proto = mbuf->m_data[48];

        if (proto == 1)
            pdpInput(mbuf);
        else if (proto == 2)
            ptpInput(mbuf);
        else
            sceNetMFreem(mbuf);
    }
}

/* Subroutine adhocIfOutput - Address 0x0000036C */
void adhocIfOutput(AdhocIfnet *ifp, struct mbuf *m)
{
    /* A packet for the interface's own address is received instead of sent. */
    if (sceNetMemcmp(m->m_data, ADHOC_IF_ADDR(ifp), 6) == 0) {
        if (g_recvQueue.len < g_recvQueue.maxLen) {
            m->m_pkthdr.rcvif = ifp;
            ADHOC_ENQUEUE(g_recvQueue.head, g_recvQueue.tail, m);
            g_recvQueue.len++;
            _sce_pspnet_schednetintr_with_evf(29);
        } else {
            g_recvQueue.drops++;
            sceNetMFreem(m);
        }
    } else {
        m->m_nextpkt = NULL;
        m->m_flags |= M_ADHOC_AUTH;
        if (ifp->sendQueue.tail != NULL)
            ifp->sendQueue.tail->m_nextpkt = m;
        else
            ifp->sendQueue.head = m;
        ifp->sendQueue.tail = m;
        ifp->sendQueue.len++;
        if (!(ifp->flags & IFF_OACTIVE))
            ifp->start(ifp);
    }
}

/* Subroutine adhocGetRecvQueue - Address 0x0000047C */
static s32 adhocGetRecvQueue(s32 unk0 __attribute__((unused)), s32 unk1 __attribute__((unused)), SceNetIfQueue **queue)
{
    *queue = &g_recvQueue;
    return 0;
}

/* Subroutine adhocIfSent - Address 0x00000490 */
static void adhocIfSent(AdhocIfnet *ifp)
{
    pdpIfSent(ifp);
}

/* Subroutine sceNetAdhocPollSocket - Address 0x000004AC */
s32 sceNetAdhocPollSocket(SceNetAdhocPollSd *sds, s32 count, u32 timeout, s32 flags)
{
    s32 err = 0;
    s32 intr;
    AdhocThread *thread;
    AdhocPollEntry *entries;
    s64 start;
    s32 i;

    if (_sceKernelCheckThreadStack() < 1984)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (sds == NULL || count < 1 || (flags & ~1) != 0)
        return SCE_NET_ADHOC_ERROR_INVALID_ARG;

    thread = _sce_pspnet_thread_enter(&err);
    if (thread == NULL)
        return err;

    intr = _sce_pspnet_spllock();
    if (intr < 0) {
        _sce_pspnet_splunlock(intr);
        _sce_pspnet_thread_leave(thread, 0);
        return intr;
    }

    if (g_initialized == 0) {
        _sce_pspnet_splunlock(intr);
        _sce_pspnet_thread_leave(thread, 0);
        return SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    }

    entries = (AdhocPollEntry *)sceNetMallocInternal((u32)(count * 8));
    start = 0;
    if (entries == NULL) {
        err = SCE_NET_ERROR_NO_MEMORY;
    } else {
        for (i = 0; i < count; i++) {
            AdhocSocket *sock = g_sockList.head;
            while (sock != NULL && sock->id != sds[i].id)
                sock = sock->next;
            if (sock != NULL) {
                entries[i].sock = sock;
                entries[i].sd = &sds[i];
            } else {
                err = SCE_NET_ADHOC_ERROR_INVALID_SOCKET_ID;
                sds[0].revents = SCE_NET_ADHOC_EV_INVALID;
            }
        }

        if (err >= 0) {
            for (i = 0; i < count; i++) {
                AdhocSocket *sock = entries[i].sock;
                if ((sock->flags & SCE_NET_ADHOC_F_ALERTPOLL) != 0) {
                    err = SCE_NET_ADHOC_ERROR_EXCEPTION_EVENT;
                    entries[i].sd->revents = SCE_NET_ADHOC_EV_ALERT;
                }
                if ((sock->flags & ADHOC_SOCK_DISCONNECTED) != 0) {
                    err = SCE_NET_ADHOC_ERROR_EXCEPTION_EVENT;
                    entries[i].sd->revents = SCE_NET_ADHOC_EV_DISCONNECT;
                }
            }
        }

        if (err >= 0) {
            for (;;) {
                u32 wait = 0;
                err = adhocPollSockets(entries, count);
                if (err != 0 || (flags & SCE_NET_ADHOC_F_NONBLOCK) != 0)
                    break;

                if (timeout != 0) {
                    s64 now;
                    if (start == 0)
                        start = sceKernelGetSystemTimeWide();
                    now = sceKernelGetSystemTimeWide();
                    if ((u64)(now - start) >= (u64)timeout) {
                        err = SCE_NET_ADHOC_ERROR_TIMEOUT;
                        break;
                    }
                    wait = timeout - (u32)(now - start);
                }

                for (i = 0; i < count; i++) {
                    AdhocSocket *sock = entries[i].sock;
                    thread->next = sock->threads;
                    sock->threads = thread;
                }

                err = _sce_pspnet_tsleep_usec(&g_pollChan, wait);

                for (i = 0; i < count; i++) {
                    AdhocSocket *sock = entries[i].sock;
                    adhocSockRemoveThread(sock, thread);
                    if ((sock->flags & SCE_NET_ADHOC_F_ALERTPOLL) != 0) {
                        entries[i].sd->revents = SCE_NET_ADHOC_EV_ALERT;
                        err = ADHOC_EIO;
                    }
                    if ((sock->flags & ADHOC_SOCK_DISCONNECTED) != 0) {
                        entries[i].sd->revents = SCE_NET_ADHOC_EV_DISCONNECT;
                        err = ADHOC_EIO;
                    }
                    if ((sock->flags & ADHOC_SOCK_DELETED) != 0) {
                        entries[i].sd->revents = SCE_NET_ADHOC_EV_DELETE;
                        err = ADHOC_EIO;
                        if (sock->threads == NULL) {
                            if (sock->type == 1)
                                pdpFreePcb(sock);
                            else if (sock->type == 2)
                                ptpFreePcb(sock);
                            if (sock->pcb == NULL) {
                                if (sock->next != NULL)
                                    sock->next->prev = sock->prev;
                                else
                                    g_sockList.tail = sock->prev;
                                *sock->prev = sock->next;
                                sceNetFreeInternal(sock);
                            }
                        }
                    }
                }

                if (err != 0) {
                    if (err == 4)
                        err = SCE_NET_ADHOC_ERROR_THREAD_ABORTED;
                    else if (err == 5)
                        err = SCE_NET_ADHOC_ERROR_EXCEPTION_EVENT;
                    else if (err == 11)
                        err = SCE_NET_ADHOC_ERROR_TIMEOUT;
                    else
                        err = SCE_NET_ERROR_INTERNAL;
                    break;
                }
            }
        }

        sceNetFreeInternal(entries);
    }

    _sce_pspnet_splunlock(intr);
    _sce_pspnet_thread_leave(thread, 0);
    return err;
}

/* Subroutine adhocPollSockets - Address 0x00000974 */
static s32 adhocPollSockets(AdhocPollEntry *entries, s32 count)
{
    s32 ready = 0;
    s32 i;

    for (i = 0; i < count; i++) {
        AdhocSocket *sock = entries[i].sock;
        SceNetAdhocPollSd *sd = entries[i].sd;
        if (sock->type == 1)
            sd->revents = pdpPollEvents(sock, sd->events);
        else if (sock->type == 2)
            sd->revents = ptpPollEvents(sock, sd->events);
        if (sd->revents != 0)
            ready++;
    }
    return ready;
}

/* Subroutine sceNetAdhocSetSocketAlert - Address 0x00000A2C */
s32 sceNetAdhocSetSocketAlert(s32 id, s32 alertMask)
{
    s32 ret = 0;
    s32 intr;

    if (_sceKernelCheckThreadStack() < 2016)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;

    intr = _sce_pspnet_spllock();
    if (intr < 0)
        return intr;

    if (g_initialized == 0) {
        ret = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    } else {
        AdhocSocket *sock = g_sockList.head;
        while (sock != NULL && sock->id != id)
            sock = sock->next;

        if (sock == NULL) {
            ret = SCE_NET_ADHOC_ERROR_INVALID_SOCKET_ID;
        } else {
            s32 wake = 0;
            if ((alertMask & 0x10) != 0) {
                if ((sock->flags & SCE_NET_ADHOC_F_ALERTSEND) == 0) {
                    sock->flags |= SCE_NET_ADHOC_F_ALERTSEND;
                    wake++;
                }
            } else {
                sock->flags &= ~SCE_NET_ADHOC_F_ALERTSEND;
            }
            if ((alertMask & 0x20) != 0) {
                if ((sock->flags & SCE_NET_ADHOC_F_ALERTRECV) == 0) {
                    sock->flags |= SCE_NET_ADHOC_F_ALERTRECV;
                    wake++;
                }
            } else {
                sock->flags &= ~SCE_NET_ADHOC_F_ALERTRECV;
            }
            if ((alertMask & 0x40) != 0) {
                if ((sock->flags & SCE_NET_ADHOC_F_ALERTPOLL) == 0) {
                    sock->flags |= SCE_NET_ADHOC_F_ALERTPOLL;
                    wake++;
                }
            } else {
                sock->flags &= ~SCE_NET_ADHOC_F_ALERTPOLL;
            }
            if ((alertMask & 0x80) != 0) {
                if ((sock->flags & 0x80u) == 0) {
                    sock->flags |= 0x80u;
                    wake++;
                }
            } else {
                sock->flags &= ~0x80u;
            }
            if ((alertMask & 0x100) != 0) {
                if ((sock->flags & 0x100u) == 0) {
                    sock->flags |= 0x100u;
                    wake++;
                }
            } else {
                sock->flags &= ~0x100u;
            }
            if ((alertMask & 0x200) != 0) {
                if ((sock->flags & 0x200u) == 0) {
                    sock->flags |= 0x200u;
                    wake++;
                }
            } else {
                sock->flags &= ~0x200u;
            }
            if (wake != 0)
                _sce_pspnet_adhoc_sabort(sock, alertMask);
        }
    }

    _sce_pspnet_splunlock(intr);
    return ret;
}

/* Subroutine sceNetAdhocGetSocketAlert - Address 0x00000C58 */
s32 sceNetAdhocGetSocketAlert(s32 id, s32 *alertOut)
{
    s32 ret = 0;
    s32 intr;

    if (_sceKernelCheckThreadStack() < 2032)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (alertOut == NULL)
        return SCE_NET_ADHOC_ERROR_INVALID_ARG;

    intr = _sce_pspnet_spllock();
    if (intr < 0)
        return intr;

    if (g_initialized == 0) {
        ret = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    } else {
        AdhocSocket *sock = g_sockList.head;
        while (sock != NULL && sock->id != id)
            sock = sock->next;

        if (sock == NULL) {
            ret = SCE_NET_ADHOC_ERROR_INVALID_SOCKET_ID;
        } else {
            *alertOut = 0;
            if ((sock->flags & SCE_NET_ADHOC_F_ALERTSEND) != 0)
                *alertOut = 0x10;
            if ((sock->flags & SCE_NET_ADHOC_F_ALERTRECV) != 0)
                *alertOut |= 0x20;
            if ((sock->flags & SCE_NET_ADHOC_F_ALERTPOLL) != 0)
                *alertOut |= 0x40;
            if ((sock->flags & 0x80u) != 0)
                *alertOut |= 0x80;
            if ((sock->flags & 0x100u) != 0)
                *alertOut |= 0x100;
            if ((sock->flags & 0x200u) != 0)
                *alertOut |= 0x200;
        }
    }

    _sce_pspnet_splunlock(intr);
    return ret;
}

/* Subroutine adhocSockInit - Address 0x00000DD0 */
static s32 adhocSockInit(void)
{
    s32 ret;

    g_sockList.head = NULL;
    g_sockList.tail = &g_sockList.head;
    ret = _sce_pspnet_start_of_adhoc_module_in_sched(adhocSockAbort);
    if (ret >= 0) {
        g_lastSockId = 0;
        return 0;
    }
    return ret;
}

/* Subroutine adhocSockTerm - Address 0x00000E18 */
static void adhocSockTerm(void)
{
    AdhocSocket *sock;

    _sce_pspnet_stop_of_adhoc_module_in_sched();
    sock = g_sockList.head;
    while (sock != NULL) {
        if (sock->pcb != NULL) {
            sock = g_sockList.head;
        } else {
            if (sock->next != NULL)
                sock->next->prev = sock->prev;
            else
                g_sockList.tail = sock->prev;
            *sock->prev = sock->next;
            sceNetFreeInternal(sock);
            sock = g_sockList.head;
        }
    }
}

/* Subroutine adhocSockFind - Address 0x00000E90 */
AdhocSocket *adhocSockFind(u8 type, s32 id)
{
    AdhocSocket *sock = g_sockList.head;

    while (sock != NULL) {
        if (type == 0 || sock->type == type) {
            if (sock->id == id)
                return sock;
        }
        sock = sock->next;
    }
    return NULL;
}

/* Subroutine adhocSockAllocId - Address 0x00000ED8 */
s32 adhocSockAllocId(void)
{
    s32 cand = (g_lastSockId == 255) ? 1 : (g_lastSockId + 1);

    while (cand != g_lastSockId) {
        AdhocSocket *sock = g_sockList.head;
        while (sock != NULL && sock->id != cand)
            sock = sock->next;
        if (sock == NULL) {
            g_lastSockId = cand;
            return cand;
        }
        cand = (cand == 255) ? 1 : (cand + 1);
    }
    return -1;
}

/* Subroutine adhocSockCreate - Address 0x00000F60 */
s32 adhocSockCreate(u8 type, AdhocSocket **sockOut)
{
    AdhocSocket *sock = (AdhocSocket *)sceNetMallocInternal(sizeof(AdhocSocket));
    AdhocSocket **oldTail;

    if (sock == NULL)
        return SCE_NET_ERROR_NO_MEMORY;

    sceKernelMemset(sock, 0, sizeof(AdhocSocket));
    sock->type = type;
    sock->next = NULL;
    sock->prev = g_sockList.tail;
    oldTail = g_sockList.tail;
    g_sockList.tail = &sock->next;
    *oldTail = sock;
    *sockOut = sock;
    (*sockOut)->id = -1;
    return 0;
}

/* Subroutine adhocSockTryFree - Address 0x00000FFC */
void adhocSockTryFree(AdhocSocket *sock)
{
    if (sock->pcb == NULL) {
        if (sock->next != NULL)
            sock->next->prev = sock->prev;
        else
            g_sockList.tail = sock->prev;
        *sock->prev = sock->next;
        sceNetFreeInternal(sock);
    }
}

/* Subroutine adhocSockHasThreads - Address 0x00001044 */
static s32 adhocSockHasThreads(void)
{
    AdhocSocket *sock = g_sockList.head;
    while (sock != NULL) {
        if (sock->threads != NULL)
            return 1;
        sock = sock->next;
    }
    return 0;
}

/* Subroutine adhocSockAbort - Address 0x00001078 */
static void adhocSockAbort(AdhocSocket *sock, s32 flag)
{
    AdhocThread *thread = sock->threads;
    s32 maskPoll = flag & 0x40;
    s32 maskSend = flag & 0x210;
    s32 maskRecv = flag & 0x1A0;

    while (thread != NULL) {
        void *chan = thread->waitChan;
        if (chan != NULL) {
            if ((maskSend != 0 && chan == sock->sendChan) ||
                (maskRecv != 0 && chan == sock->recvChan) ||
                (maskPoll != 0 && chan == sock->pollChan)) {
                thread->waitChan = NULL;
                sceKernelSignalSema(thread->semaId, 1);
            }
        }
        thread = thread->next;
    }
}
