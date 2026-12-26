/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * PDP, the datagram sockets of pspnet_adhoc.prx.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet_adhoc), checked against and corrected for the 6.60 module.
 */

#include "pspnet_adhoc_int.h"

static struct {
    PdpPcb *head;
    PdpPcb **tail;
} g_pdpList;

static u16 g_pdpAnonPort;
static u16 g_pdpSeq;

static struct {
    u32 rxOk;
    u32 rxDropFull;
    u32 rxFrags;
    u32 rxFragErr;
    u32 rxNoPort;
    u32 rxFragTimeout;
} g_pdpStats;

static s32 pdpSendInternal(AdhocSocket *sock, const u8 *dstAddr, u16 dport, const void *buf, s32 len, u32 timeout,
                           s32 flags);
static s32 pdpRecvInternal(AdhocSocket *sock, u8 *srcAddr, u16 *sport, void *buf, s32 *len, u32 timeout, s32 flags,
                           SceNetAdhocPdpRfInfo *extra);
static s32 pdpRecvById(s32 id, u8 *srcAddr, u16 *sport, void *buf, s32 *len, u32 timeout, s32 flags,
                       SceNetAdhocPdpRfInfo *extra);
static void pdpFlushQueues(PdpPcb *pdp);
static s32 pdpAllocPcb(AdhocSocket *sock);
static s32 pdpBindPcb(PdpPcb *pdp, const u8 *mac, u16 port);
static s32 pdpSetBufSize(PdpPcb *pdp, u32 bufSize);
static void pdpFragTimeout(PdpFrag *frag);

static inline void pdpUnlinkPcb(AdhocSocket *sock)
{
    PdpPcb *pdp = sock->pcb;

    sock->pcb = NULL;
    if (pdp->next != NULL)
        pdp->next->prev = pdp->prev;
    else
        g_pdpList.tail = pdp->prev;
    *pdp->prev = pdp->next;
    sceNetFreeInternal(pdp);
}

/* Subroutine sceNetAdhocPdpCreate - Address 0x00001130 */
s32 sceNetAdhocPdpCreate(const u8 *mac, u16 port, u32 bufSize, s32 flags)
{
    u32 delay;
    s32 intr;
    s32 ret;
    s32 id;
    AdhocSocket *sock = NULL;

    if (_sceKernelCheckThreadStack() < 2000)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (mac == NULL || flags != 0)
        return SCE_NET_ADHOC_ERROR_INVALID_ARG;

    delay = sceNetIfhandle_lib_07505747(3);
    if (delay != 0)
        sceKernelDelayThread(delay);

    intr = _sce_pspnet_spllock();
    if (intr < 0)
        return intr;

    ret = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    if (g_initialized != 0) {
        id = adhocSockAllocId();
        ret = SCE_NET_ADHOC_ERROR_SOCKET_ID_NOT_AVAIL;
        if (id >= 0) {
            ret = adhocSockCreate(1, &sock);
            if (ret >= 0) {
                ret = pdpAllocPcb(sock);
                if (ret >= 0) {
                    ret = pdpSetBufSize((PdpPcb *)sock->pcb, bufSize);
                    if (ret >= 0) {
                        ret = pdpBindPcb((PdpPcb *)sock->pcb, mac, port);
                        if (ret >= 0) {
                            sock->id = id;
                            _sce_pspnet_splunlock(intr);
                            return id;
                        }
                        pdpFlushQueues((PdpPcb *)sock->pcb);
                    }
                    pdpFreePcb(sock);
                }
                adhocSockTryFree(sock);
            }
        }
    }

    _sce_pspnet_splunlock(intr);
    return ret;
}

/* Subroutine sceNetAdhocPdpSend - Address 0x000012AC */
s32 sceNetAdhocPdpSend(s32 id, const u8 *dstAddr, u16 dport, const void *buf, s32 len, u32 timeout, s32 flags)
{
    s32 err = 0;
    AdhocThread *thread;
    s32 intr;

    if (_sceKernelCheckThreadStack() < 1984)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (dstAddr == NULL || (flags & ~1) != 0)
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
        AdhocSocket *sock = adhocSockFind(1, id);
        if (sock == NULL) {
            err = SCE_NET_ADHOC_ERROR_INVALID_SOCKET_ID;
        } else {
            thread->next = sock->threads;
            sock->threads = thread;
            err = pdpSendInternal(sock, dstAddr, dport, buf, len, timeout, flags);
            adhocSockRemoveThread(sock, thread);
            if ((sock->flags & ADHOC_SOCK_DELETED) != 0) {
                if (sock->threads == NULL) {
                    pdpFreePcb(sock);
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

/* Subroutine sceNetAdhocPdpDelete - Address 0x00001470 */
s32 sceNetAdhocPdpDelete(s32 id, s32 flags)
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
        AdhocSocket *sock = adhocSockFind(1, id);
        if (sock == NULL) {
            ret = SCE_NET_ADHOC_ERROR_INVALID_SOCKET_ID;
        } else {
            PdpPcb *pdp = (PdpPcb *)sock->pcb;
            AdhocIfnet *ifp;

            if ((pdp->recvWaitFlags & ADHOC_WAIT_CALL) != 0) {
                pdp->recvWaitFlags &= ~ADHOC_WAIT_CALL;
                _sce_pspnet_wakeup(&pdp->recvHead);
            }
            if ((pdp->recvWaitFlags & ADHOC_WAIT_POLL) != 0) {
                pdp->recvWaitFlags &= ~ADHOC_WAIT_POLL;
                _sce_pspnet_wakeup(&g_pollChan);
            }

            ifp = _sce_pspnet_ifplookup_lladdr(pdp->addr);
            if (ifp != NULL) {
                if ((ifp->waitFlags & ADHOC_WAIT_CALL) != 0) {
                    ifp->waitFlags &= ~1u;
                    _sce_pspnet_wakeup(&ifp->sendQueue.head);
                }
                if ((ifp->waitFlags & ADHOC_WAIT_POLL) != 0) {
                    ifp->waitFlags &= ~2u;
                    _sce_pspnet_wakeup(&g_pollChan);
                }
            } else {
                _sce_pspnet_wakeup(sock->sendChan);
                _sce_pspnet_wakeup(&g_pollChan);
            }

            pdpFlushQueues(pdp);
            sock->flags |= ADHOC_SOCK_DELETED;
            sock->id = -1;
            if (sock->threads == NULL) {
                pdpFreePcb(sock);
                adhocSockTryFree(sock);
            }
        }
    }

    _sce_pspnet_splunlock(intr);
    return ret;
}

/* Subroutine pdpSendInternal - Address 0x00001620 */
static s32 pdpSendInternal(AdhocSocket *sock, const u8 *destAddr, u16 destPort, const void *data, s32 len,
                           u32 timeout, s32 flag)
{
    PdpPcb *pdp = sock->pcb;
    struct mbuf *head = NULL;
    struct mbuf **tail = NULL;
    struct mbuf *m;
    s32 isBcast = 0;
    u16 offset = 0;
    u16 seq;
    u16 beDestPort;
    u16 beSeq;
    s32 ret = 0;
    s64 start = 0;

    if (sceNetMemcmp(destAddr, g_zeroAddr, 6) == 0)
        return SCE_NET_ADHOC_ERROR_INVALID_ADDR;

    if (destAddr[0] & 1) {
        isBcast = 1;
        if (sceNetMemcmp(destAddr, g_bcastAddr, 6) != 0)
            return SCE_NET_ADHOC_ERROR_INVALID_ADDR;
    }

    if (destPort == 0 || destPort == 0xFFFF)
        return SCE_NET_ADHOC_ERROR_INVALID_PORT;
    if ((u32)len > 0xFFF3 || (len != 0 && data == NULL))
        return SCE_NET_ADHOC_ERROR_INVALID_DATALEN;

    seq = g_pdpSeq++;
    beDestPort = adhocSwap16(destPort);
    beSeq = adhocSwap16(seq);

    while (offset < len || (len == 0 && head == NULL)) {
        s32 chunk = pspMin(len - offset, ADHOC_MSS);
        s32 padLen;
        u8 *hdr;
        u16 tmp;

        m = sceNetMallocInternal(MSIZE);
        if (m == NULL) {
            ret = SCE_NET_ERROR_NO_MEMORY;
            goto end;
        }
        padLen = (chunk + 12) % 16;
        adhocMbufInit(m);
        if (padLen > 0)
            padLen = 16 - padLen;

        if (chunk + padLen + ADHOC_HDR_SIZE > (s32)MHLEN) {
            adhocMbufGetCluster(m);
            if (!(m->m_flags & M_EXT)) {
                sceNetMFree(m);
                ret = SCE_NET_ERROR_NO_MEMORY;
                goto end;
            }
        }

        hdr = m->m_data;
        sceKernelMemcpy(hdr, destAddr, 6);
        sceKernelMemcpy(hdr + 6, pdp->addr, 6);
        sceKernelMemcpy(hdr + 12, &g_adhocEtherType, 2);
        sceKernelMemcpy(hdr + 14, &g_adhocHdrVersion, 2);

        hdr = m->m_data + ADHOC_HDR_OFFSET;
        hdr[0] = ADHOC_PROTO_PDP;
        hdr[1] = (offset + chunk != len) ? 1 : 0;
        tmp = adhocSwap16(chunk + 12);
        sceKernelMemcpy(hdr + 2, &tmp, 2);
        tmp = adhocSwap16(pdp->port);
        sceKernelMemcpy(hdr + 4, &tmp, 2);
        tmp = beDestPort;
        sceKernelMemcpy(hdr + 6, &tmp, 2);
        tmp = beSeq;
        sceKernelMemcpy(hdr + 8, &tmp, 2);
        tmp = adhocSwap16(offset);
        sceKernelMemcpy(hdr + 10, &tmp, 2);

        if (chunk > 0)
            sceKernelMemcpy(m->m_data + ADHOC_HDR_SIZE, (const u8 *)data + offset, chunk);
        if (padLen > 0)
            sceKernelMemset(m->m_data + ADHOC_HDR_SIZE + chunk, 0, padLen);

        m->m_len = chunk + padLen + ADHOC_HDR_SIZE;
        if (isBcast)
            m->m_flags |= M_BCAST;
        m->m_pkthdr.rcvif = NULL;
        m->m_pkthdr.len = m->m_len;

        if (head == NULL)
            head = m;
        else
            *tail = m;
        tail = &m->m_nextpkt;

        offset += chunk;
    }

    while (head != NULL) {
        AdhocIfnet *ifp;
        u32 wait = 0;
        s32 error;

        if (sock->flags & SCE_NET_ADHOC_F_ALERTSEND) {
            ret = SCE_NET_ADHOC_ERROR_SOCKET_ALERTED;
            break;
        }
        ret = 0;
        ifp = _sce_pspnet_ifplookup_lladdr(pdp->addr);
        if (ifp == NULL)
            break;
        if (ifp->sendQueue.len < ifp->sendQueue.maxLen) {
            m = head;
            head = m->m_nextpkt;
            m->m_nextpkt = NULL;
            ifp->obytes += m->m_pkthdr.len;
            adhocIfOutput(ifp, m);
            continue;
        }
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

        ifp->waitFlags |= ADHOC_WAIT_CALL;
        error = _sce_pspnet_tsleep_usec(&ifp->sendQueue, wait);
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

end:
    while (head != NULL) {
        m = head;
        head = m->m_nextpkt;
        m->m_nextpkt = NULL;
        sceNetMFreem(m);
    }
    return ret;
}

/* Subroutine pdpRecvInternal - Address 0x00001C48 */
static s32 pdpRecvInternal(AdhocSocket *sock, u8 *srcAddr, u16 *sport, void *buf, s32 *len, u32 timeout, s32 flags,
                           SceNetAdhocPdpRfInfo *extra)
{
    s64 start = 0;
    PdpPcb *pdp = (PdpPcb *)sock->pcb;
    struct mbuf *mbuf;
    u8 *pkt;
    u16 lenField;
    s32 dataLen;

    for (;;) {
        u32 wait = 0;
        s32 sleepError;

        if ((sock->flags & SCE_NET_ADHOC_F_ALERTRECV) != 0)
            return SCE_NET_ADHOC_ERROR_SOCKET_ALERTED;
        mbuf = pdp->recvHead;
        if (mbuf != NULL)
            break;
        if ((flags & SCE_NET_ADHOC_F_NONBLOCK) != 0)
            return SCE_NET_ADHOC_ERROR_WOULD_BLOCK;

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

        pdp->recvWaitFlags |= ADHOC_WAIT_CALL;
        sleepError = _sce_pspnet_tsleep_usec(&pdp->recvHead, wait);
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

    pdp->recvHead = mbuf->m_nextpkt;
    if (pdp->recvHead == NULL)
        pdp->recvTail = NULL;
    mbuf->m_nextpkt = NULL;
    pdp->recvLen = pdp->recvLen - (u32)mbuf->m_pkthdr.len + 60u;

    pkt = mbuf->m_data;
    if (srcAddr != NULL) {
        sceKernelMemcpy(srcAddr, pkt + 6, 6);
        pkt = mbuf->m_data;
    }
    sceKernelMemcpy(&lenField, pkt + 52, 2);
    if (sport != NULL)
        *sport = adhocSwap16(lenField);

    sceKernelMemcpy(&lenField, pkt + 50, 2);
    dataLen = (s32)adhocSwap16(lenField) - 12;
    if (*len < dataLen) {
        mbuf->m_nextpkt = pdp->recvHead;
        if (pdp->recvTail == NULL)
            pdp->recvTail = mbuf;
        pdp->recvHead = mbuf;
        pdp->recvLen = pdp->recvLen + (u32)mbuf->m_pkthdr.len - 60u;
        *len = dataLen;
        return SCE_NET_ADHOC_ERROR_NOT_ENOUGH_SPACE;
    }

    *len = dataLen;
    if (dataLen > 0)
        sceNetMCopydata(mbuf, 60, dataLen, buf);
    if (extra != NULL) {
        extra->rssi = ADHOC_PKT_INFO(mbuf)->rssi;
        extra->rate = ADHOC_PKT_INFO(mbuf)->rate;
    }
    sceNetMFreem(mbuf);
    return 0;
}

/* Subroutine sceNetAdhocPdpRecv - Address 0x00001F30 */
s32 sceNetAdhocPdpRecv(s32 id, u8 *srcAddr, u16 *sport, void *buf, s32 *len, u32 timeout, s32 flags)
{
    if (_sceKernelCheckThreadStack() < 2016)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (buf == NULL || len == NULL || (flags & ~1) != 0)
        return SCE_NET_ADHOC_ERROR_INVALID_ARG;
    return pdpRecvById(id, srcAddr, sport, buf, len, timeout, flags, NULL);
}

/* Subroutine sceNetAdhocPdpRecvWithRfInfo - Address 0x00002004 */
s32 sceNetAdhocPdpRecvWithRfInfo(s32 id, u8 *srcAddr, u16 *sport, void *buf, s32 *len, u32 timeout, s32 flags,
                                 SceNetAdhocPdpRfInfo *extra)
{
    if (buf == NULL || len == NULL || (flags & ~1) != 0 || extra == NULL)
        return SCE_NET_ADHOC_ERROR_INVALID_ARG;
    return pdpRecvById(id, srcAddr, sport, buf, len, timeout, flags, extra);
}

/* Subroutine sceNetAdhoc_lib_F9240FBA - Address 0x00002060 */
void sceNetAdhoc_lib_F9240FBA(void)
{
    sceKernelMemset(&g_pdpStats, 0, sizeof(g_pdpStats));
}

/* Subroutine sceNetAdhoc_lib_1059683E - Address 0x00002088 */
s32 sceNetAdhoc_lib_1059683E(void *stat)
{
    if (stat == NULL)
        return SCE_NET_ADHOC_ERROR_INVALID_ARG;
    sceKernelMemcpy(stat, &g_pdpStats, sizeof(g_pdpStats));
    return 0;
}

/* Subroutine pdpRecvById - Address 0x000020C4 */
static s32 pdpRecvById(s32 id, u8 *srcAddr, u16 *sport, void *buf, s32 *len, u32 timeout, s32 flags,
                       SceNetAdhocPdpRfInfo *extra)
{
    s32 err = 0;
    AdhocThread *thread = _sce_pspnet_thread_enter(&err);
    s32 intr;

    if (thread == NULL)
        return err;

    intr = _sce_pspnet_spllock();
    if (intr < 0) {
        err = intr;
    } else if (g_initialized == 0) {
        err = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    } else {
        AdhocSocket *sock = adhocSockFind(1, id);
        if (sock == NULL) {
            err = SCE_NET_ADHOC_ERROR_INVALID_SOCKET_ID;
        } else {
            thread->next = sock->threads;
            sock->threads = thread;
            err = pdpRecvInternal(sock, srcAddr, sport, buf, len, timeout, flags, extra);
            adhocSockRemoveThread(sock, thread);
            if ((sock->flags & ADHOC_SOCK_DELETED) != 0) {
                if (sock->threads == NULL) {
                    pdpFreePcb(sock);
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

/* Subroutine pdpFlushQueues - Address 0x0000225C */
static void pdpFlushQueues(PdpPcb *pdp)
{
    struct mbuf *mbuf;
    PdpFrag *frag;

    while ((mbuf = pdp->recvHead) != NULL) {
        pdp->recvHead = mbuf->m_nextpkt;
        if (pdp->recvHead == NULL)
            pdp->recvTail = NULL;
        mbuf->m_nextpkt = NULL;
        pdp->recvLen = pdp->recvLen - (u32)mbuf->m_pkthdr.len + 60u;
        sceNetMFreem(mbuf);
    }
    pdp->recvSize = 0;

    while ((frag = pdp->fragHead) != NULL) {
        _sce_pspnet_callout_stop(&frag->timer);
        sceNetMFreem(frag->m);
        if (frag->next != NULL)
            frag->next->prev = frag->prev;
        else
            pdp->fragTail = frag->prev;
        *frag->prev = frag->next;
        sceNetFreeInternal(frag);
    }
}

/* Subroutine pdpInput - Address 0x0000231C */
void pdpInput(struct mbuf *mbuf)
{
    u8 *hdr;
    u8 *pdpHdr;
    u16 lenField;
    u32 bodyLen;
    s32 total;
    u16 dport;
    PdpPcb *pdp;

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

    sceKernelMemcpy(&lenField, hdr + 50, 2);
    bodyLen = adhocSwap16(lenField);
    pdpHdr = hdr + 48;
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

    sceKernelMemcpy(&lenField, hdr + 54, 2);
    dport = adhocSwap16(lenField);

    if (sceNetMemcmp(g_bcastAddr, hdr, 6) != 0) {
        pdp = g_pdpList.head;
        while (pdp != NULL) {
            if (sceNetMemcmp(pdp->addr, hdr, 6) == 0 && pdp->port == dport)
                break;
            pdp = pdp->next;
        }
    } else {
        AdhocIfnet *ifp = (AdhocIfnet *)mbuf->m_pkthdr.rcvif;
        u8 *sadl = ifp->sadl;
        u8 *if_mac = sadl + sadl[5] + 8;
        pdp = g_pdpList.head;
        while (pdp != NULL) {
            if (sceNetMemcmp(pdp->addr, if_mac, 6) == 0 && pdp->port == dport)
                break;
            pdp = pdp->next;
        }
    }

    if (pdp == NULL) {
        g_pdpStats.rxNoPort++;
        sceNetMFreem(mbuf);
        return;
    }

    if (pdpHdr[10] != 0 || pdpHdr[11] != 0 || (pdpHdr[1] & 1u) != 0) {
        u8 *base = mbuf->m_data;
        u8 *other = base + 48;
        PdpFrag *frag = pdp->fragHead;

        while (frag != NULL) {
            u8 *firstHdr = frag->m->m_data;
            if (sceNetMemcmp(base + 6, firstHdr + 6, 6) == 0 &&
                sceNetMemcmp(other + 8, firstHdr + 56, 2) == 0) {
                break;
            }
            frag = frag->next;
        }

        if (frag == NULL) {
            if (pdpHdr[10] != 0 || pdpHdr[11] != 0) {
                g_pdpStats.rxFragErr++;
                sceNetMFreem(mbuf);
                return;
            }
            frag = (PdpFrag *)sceNetMallocInternal(sizeof(PdpFrag));
            if (frag == NULL) {
                g_pdpStats.rxFragErr++;
                sceNetMFreem(mbuf);
                return;
            }
            sceKernelMemcpy(&frag->len, pdpHdr + 2, 2);
            frag->len = adhocSwap16(frag->len);
            frag->m = mbuf;
            _sce_pspnet_callout_init(&frag->timer);
            frag->next = NULL;
            frag->prev = pdp->fragTail;
            *pdp->fragTail = frag;
            pdp->fragTail = &frag->next;
            frag->pcb = pdp;
            g_pdpStats.rxFrags++;
            _sce_pspnet_callout_reset_usec(&frag->timer, 1000000, pdpFragTimeout, frag);
            return;
        }

        sceKernelMemcpy(&lenField, pdpHdr + 10, 2);
        if (adhocSwap16(lenField) != (u16)(frag->len - 12)) {
            _sce_pspnet_callout_stop(&frag->timer);
            sceNetMFreem(frag->m);
            if (frag->next != NULL)
                frag->next->prev = frag->prev;
            else
                pdp->fragTail = frag->prev;
            *frag->prev = frag->next;
            sceNetFreeInternal(frag);
            g_pdpStats.rxFragErr++;
            sceNetMFreem(mbuf);
            return;
        }

        {
            u8 *firstHdr = frag->m->m_data;
            u8 moreFrags = pdpHdr[1];
            u16 newTotal;

            sceKernelMemcpy(&lenField, pdpHdr + 2, 2);
            newTotal = (u16)(frag->len + adhocSwap16(lenField) - 12);
            frag->len = newTotal;
            lenField = adhocSwap16(newTotal);
            sceKernelMemcpy(firstHdr + 50, &lenField, 2);

            sceNetMAdj(mbuf, 60);
            frag->m->m_pkthdr.len += mbuf->m_pkthdr.len;
            sceNetMCat(frag->m, mbuf);
            g_pdpStats.rxFrags++;

            if ((moreFrags & 1u) != 0) {
                _sce_pspnet_callout_reset_usec(&frag->timer, 1000000, pdpFragTimeout, frag);
                return;
            }

            _sce_pspnet_callout_stop(&frag->timer);
            mbuf = frag->m;
            if (frag->next != NULL)
                frag->next->prev = frag->prev;
            else
                pdp->fragTail = frag->prev;
            *frag->prev = frag->next;
            sceNetFreeInternal(frag);
        }
    }

    if (pdp->recvSize < pdp->recvLen + (u32)mbuf->m_pkthdr.len - 60u) {
        g_pdpStats.rxDropFull++;
        sceNetMFreem(mbuf);
        return;
    }

    mbuf->m_nextpkt = NULL;
    if (pdp->recvTail != NULL)
        pdp->recvTail->m_nextpkt = mbuf;
    else
        pdp->recvHead = mbuf;
    pdp->recvTail = mbuf;
    pdp->recvLen = pdp->recvLen + (u32)mbuf->m_pkthdr.len - 60u;

    if ((pdp->recvWaitFlags & ADHOC_WAIT_CALL) != 0) {
        pdp->recvWaitFlags &= ~ADHOC_WAIT_CALL;
        _sce_pspnet_wakeup(&pdp->recvHead);
    }
    if ((pdp->recvWaitFlags & ADHOC_WAIT_POLL) != 0) {
        pdp->recvWaitFlags &= ~ADHOC_WAIT_POLL;
        _sce_pspnet_wakeup(&g_pollChan);
    }
    g_pdpStats.rxOk++;
}

/* Subroutine sceNetAdhocGetPdpStat - Address 0x00002850 */
s32 sceNetAdhocGetPdpStat(s32 *bufLen, SceNetAdhocPdpStat *buf)
{
    s32 ret = 0;
    s32 intr;
    s32 written = 0;
    SceNetAdhocPdpStat *prev = NULL;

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
        PdpPcb *pdp = g_pdpList.head;
        SceNetAdhocPdpStat *out = buf;
        while (pdp != NULL) {
            if (buf != NULL) {
                if (*bufLen < written + (s32)sizeof(SceNetAdhocPdpStat))
                    break;
                out->next = NULL;
                out->id = pdp->sock->id;
                sceKernelMemcpy(out->addr, pdp->addr, 6);
                out->port = pdp->port;
                out->rcvdData = pdp->recvLen;
                if (prev != NULL)
                    prev->next = out;
                prev = out;
                out++;
            }
            written += (s32)sizeof(SceNetAdhocPdpStat);
            pdp = pdp->next;
        }
    }

    _sce_pspnet_splunlock(intr);
    *bufLen = written;
    return ret;
}

/* Subroutine pdpInit - Address 0x000029AC */
s32 pdpInit(void)
{
    g_pdpList.head = NULL;
    g_pdpList.tail = &g_pdpList.head;
    g_pdpAnonPort = (u16)(sceNetRand() / 0x20009u + 0x4000u);
    g_pdpSeq = (u16)(sceNetRand() / 0x8001u);
    return 0;
}

/* Subroutine pdpTerm - Address 0x00002A18 */
void pdpTerm(void)
{
    PdpPcb *pdp;

    while ((pdp = g_pdpList.head) != NULL) {
        pdpFlushQueues(pdp);
        pdpUnlinkPcb(pdp->sock);
    }
}

/* Subroutine pdpAllocPcb - Address 0x00002A9C */
static s32 pdpAllocPcb(AdhocSocket *sock)
{
    PdpPcb *pdp = (PdpPcb *)sceNetMallocInternal(sizeof(PdpPcb));
    PdpPcb **oldTail;

    if (pdp == NULL)
        return SCE_NET_ERROR_NO_MEMORY;

    sceKernelMemset(pdp, 0, sizeof(PdpPcb));
    pdp->next = NULL;
    pdp->prev = g_pdpList.tail;
    oldTail = g_pdpList.tail;
    sock->pcb = pdp;
    g_pdpList.tail = &pdp->next;
    *oldTail = pdp;
    ((PdpPcb *)sock->pcb)->fragHead = NULL;
    ((PdpPcb *)sock->pcb)->sock = sock;
    ((PdpPcb *)sock->pcb)->fragTail = &pdp->fragHead;
    return 0;
}

/* Subroutine pdpBindPcb - Address 0x00002B2C */
static s32 pdpBindPcb(PdpPcb *pdp, const u8 *mac, u16 port)
{
    AdhocIfnet *ifp = _sce_pspnet_ifplookup_lladdr(mac);
    u16 chosenPort = port;

    if (ifp == NULL)
        return SCE_NET_ADHOC_ERROR_INVALID_ADDR;

    if (chosenPort == 0) {
        u16 cand = (g_pdpAnonPort == 0x7FFF) ? 0x4000 : (u16)(g_pdpAnonPort + 1);
        chosenPort = 0;
        while (cand != g_pdpAnonPort) {
            PdpPcb *cur = g_pdpList.head;
            while (cur != NULL) {
                if (sceNetMemcmp(cur->addr, mac, 6) == 0 && cur->port == cand)
                    break;
                cur = cur->next;
            }
            if (cur == NULL) {
                g_pdpAnonPort = cand;
                chosenPort = cand;
                break;
            }
            cand = (cand == 0x7FFF) ? 0x4000 : (u16)(cand + 1);
        }
        if (chosenPort == 0)
            return SCE_NET_ADHOC_ERROR_PORT_NOT_AVAIL;
    } else {
        PdpPcb *cur;
        if (chosenPort == 0xFFFF)
            return SCE_NET_ADHOC_ERROR_INVALID_PORT;
        cur = g_pdpList.head;
        while (cur != NULL) {
            if (sceNetMemcmp(cur->addr, mac, 6) == 0 && cur->port == chosenPort)
                return SCE_NET_ADHOC_ERROR_PORT_IN_USE;
            cur = cur->next;
        }
    }

    sceKernelMemcpy(pdp->addr, mac, 6);
    pdp->port = chosenPort;
    pdp->sock->sendChan = &ifp->sendQueue.head;
    pdp->sock->recvChan = &pdp->recvHead;
    pdp->sock->pollChan = &g_pollChan;
    return 0;
}

/* Subroutine pdpFreePcb - Address 0x00002D04 */
void pdpFreePcb(AdhocSocket *sock)
{
    pdpUnlinkPcb(sock);
}

/* Subroutine pdpSetBufSize - Address 0x00002D50 */
static s32 pdpSetBufSize(PdpPcb *pdp, u32 bufSize)
{
    pdp->recvSize = bufSize;
    return 0;
}

/* Subroutine pdpIfSent - Address 0x00002D5C */
void pdpIfSent(AdhocIfnet *ifp)
{
    if (ifp->waitFlags & ADHOC_WAIT_CALL) {
        ifp->waitFlags &= ~ADHOC_WAIT_CALL;
        _sce_pspnet_wakeup(&ifp->sendQueue);
    }
    if (ifp->waitFlags & ADHOC_WAIT_POLL) {
        ifp->waitFlags &= ~ADHOC_WAIT_POLL;
        _sce_pspnet_wakeup(&g_pollChan);
    }
}

/* Subroutine pdpPollEvents - Address 0x00002DC4 */
s32 pdpPollEvents(AdhocSocket *sock, s32 events)
{
    PdpPcb *pdp = (PdpPcb *)sock->pcb;
    AdhocIfnet *ifp = _sce_pspnet_ifplookup_lladdr(pdp->addr);
    s32 revents = 0;

    if ((events & SCE_NET_ADHOC_EV_RECV) != 0 && pdp->recvHead != NULL)
        revents = SCE_NET_ADHOC_EV_RECV;

    if ((events & SCE_NET_ADHOC_EV_SEND) != 0) {
        if (ifp == NULL || ifp->sendQueue.len < ifp->sendQueue.maxLen)
            revents |= SCE_NET_ADHOC_EV_SEND;
    }

    if (revents == 0) {
        if ((events & SCE_NET_ADHOC_EV_RECV) != 0)
            pdp->recvWaitFlags |= ADHOC_WAIT_POLL;
        if ((events & SCE_NET_ADHOC_EV_SEND) != 0 && ifp != NULL)
            ifp->waitFlags |= ADHOC_WAIT_POLL;
    }
    return revents;
}

/* Subroutine pdpFragTimeout - Address 0x00002E78 */
static void pdpFragTimeout(PdpFrag *frag)
{
    _sce_pspnet_callout_stop(&frag->timer);
    sceNetMFreem(frag->m);
    if (frag->next != NULL)
        frag->next->prev = frag->prev;
    else
        frag->pcb->fragTail = frag->prev;
    *frag->prev = frag->next;
    sceNetFreeInternal(frag);
    g_pdpStats.rxFragTimeout++;
}
