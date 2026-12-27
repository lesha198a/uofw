/*	$NetBSD: uipc_socket2.c,v 1.36 2000/03/30 09:27:14 augustss Exp $	*/

/*
 * Copyright (c) 1982, 1986, 1988, 1990, 1993
 *	The Regents of the University of California.  All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. All advertising materials mentioning features or use of this software
 *    must display the following acknowledgement:
 *	This product includes software developed by the University of
 *	California, Berkeley and its contributors.
 * 4. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 *
 *	@(#)uipc_socket2.c	8.2 (Berkeley) 2/14/95
 */

/*
 * This is NetBSD 1.5's sys/kern/uipc_socket2.c as Sony ships it in pspnet_inet.prx 6.60, changed as follows:
 *  - sockets are allocated from the heap of the network libraries and kept in socket_list, without a socket number,
 *  - there are no process groups or user IDs: no SIGIO,
 *  - sb_max is a constant,
 *  - sbappendrecord() is only used by sbappend(); sbappendcontrol(), sbinsertoob() and sbcheck() are gone,
 *  - __cmsg_alignbytes() is here,
 *  - sonewid() and getsock(), which give and look up the socket numbers, are here.
 */

#include "inet_int.h"

#include "protosw.h"
#include "socket.h"
#include "socketvar.h"

/* NetBSD's MEXTMALLOC(), allocating from the heap of the network libraries. */
#define MEXTMALLOC(m, size)                                     \
    do {                                                        \
        (m)->m_ext.ext_buf = sceNetMallocInternal(size);        \
        if ((m)->m_ext.ext_buf != NULL) {                       \
            (m)->m_data = (m)->m_ext.ext_buf;                   \
            (m)->m_flags |= M_EXT;                              \
            (m)->m_flags &= ~M_CLUSTER;                         \
            (m)->m_ext.ext_size = (size);                       \
            (m)->m_ext.ext_free = NULL;                         \
            (m)->m_ext.ext_arg = NULL;                          \
            (m)->m_ext.ext_type = (m)->m_type;                  \
            (m)->m_ext.ext_prevref = (m);                       \
            (m)->m_ext.ext_nextref = (m);                       \
        }                                                       \
    } while (0)

/* Highest socket number. */
#define SOCKET_ID_MAX   255

#define SOCKET_ID_NEXT(id)  ((id) != SOCKET_ID_MAX ? (id) + 1 : 1)

/*
 * Socket numbers. Sony's functions; they are here, and not in uipc_syscalls.c, because the original does not inline
 * getsock() into the system calls.
 */

static inline struct socket *so_lookup(s32 id)
{
    struct socket *so = NULL;
    s32 s;

    if ((u32)(id - 1) < SOCKET_ID_MAX) {
        s = _sce_pspnet_spllock();
        TAILQ_FOREACH(so, &socket_list, so_list) {
            if (so->so_id == id)
                break;
        }
        _sce_pspnet_splunlock(s);
    }
    return so;
}

/* Returns an unused socket number, or -1. */
/* Subroutine sonewid - Address 0x00006024 */
s32 sonewid(void)
{
    s32 id;

    for (id = SOCKET_ID_NEXT(g_LastSocketId); id != g_LastSocketId; id = SOCKET_ID_NEXT(id)) {
        if (so_lookup(id) == NULL) {
            g_LastSocketId = id;
            return id;
        }
    }
    return -1;
}

/* Returns the socket with the number id, or NULL. */
/* Subroutine getsock - Address 0x000060F8 */
struct socket *getsock(s32 id)
{
    struct socket *so;
    s32 s;

    if ((u32)(id - 1) >= SOCKET_ID_MAX)
        return NULL;
    s = _sce_pspnet_spllock();
    TAILQ_FOREACH(so, &socket_list, so_list) {
        if (so->so_id == id)
            break;
    }
    _sce_pspnet_splunlock(s);
    return so;
}

/*
 * Primitive routines for operating on sockets and socket buffers
 */

/*
 * Procedures to manipulate state flags of socket
 * and do appropriate wakeups.  Normal sequence from the
 * active (originating) side is that soisconnecting() is
 * called during processing of connect() call,
 * resulting in an eventual call to soisconnected() if/when the
 * connection is established.  When the connection is torn down
 * soisdisconnecting() is called during processing of disconnect() call,
 * and soisdisconnected() is called when the connection to the peer
 * is totally severed.  The semantics of these routines are such that
 * connectionless protocols can call soisconnected() and soisdisconnected()
 * only, bypassing the in-progress calls when setting up a ``connection''
 * takes no time.
 *
 * From the passive side, a socket is created with
 * two queues of sockets: so_q0 for connections in progress
 * and so_q for connections already made and awaiting user acceptance.
 * As a protocol is preparing incoming connections, it creates a socket
 * structure queued on so_q0 by calling sonewconn().  When the connection
 * is established, soisconnected() is called, and transfers the
 * socket structure to so_q, making it available to accept().
 *
 * If a socket is closed with sockets on either
 * so_q0 or so_q, these sockets are dropped.
 *
 * If higher level protocols are implemented in
 * the kernel, the wakeups done here will sometimes
 * cause software-interrupt process scheduling.
 */

/* Subroutine soisconnecting - Address 0x00006170 */
void soisconnecting(struct socket *so)
{
    so->so_state &= ~(SS_ISCONNECTED | SS_ISDISCONNECTING);
    so->so_state |= SS_ISCONNECTING;
}

/* Subroutine soisconnected - Address 0x00005224 */
void soisconnected(struct socket *so)
{
    struct socket *head = so->so_head;

    so->so_state &= ~(SS_ISCONNECTING | SS_ISDISCONNECTING | SS_ISCONFIRMING);
    so->so_state |= SS_ISCONNECTED;
    if (head && soqremque(so, 0)) {
        soqinsque(head, so, 1);
        sorwakeup(head);
        _sce_pspnet_wakeup((char *)&head->so_timeo);
    } else {
        _sce_pspnet_wakeup((char *)&so->so_timeo);
        sorwakeup(so);
        sowwakeup(so);
    }
}

/* Subroutine soisdisconnecting - Address 0x00006184 */
void soisdisconnecting(struct socket *so)
{
    so->so_state &= ~SS_ISCONNECTING;
    so->so_state |= (SS_ISDISCONNECTING | SS_CANTRCVMORE | SS_CANTSENDMORE);
    _sce_pspnet_wakeup((char *)&so->so_timeo);
    sowwakeup(so);
    sorwakeup(so);
}

/* Subroutine soisdisconnected - Address 0x00006204 */
void soisdisconnected(struct socket *so)
{
    so->so_state &= ~(SS_ISCONNECTING | SS_ISCONNECTED | SS_ISDISCONNECTING);
    so->so_state |= (SS_CANTRCVMORE | SS_CANTSENDMORE | SS_ISDISCONNECTED);
    _sce_pspnet_wakeup((char *)&so->so_timeo);
    sowwakeup(so);
    sorwakeup(so);
}

/*
 * When an attempt at a new connection is noted on a socket
 * which accepts connections, sonewconn is called.  If the
 * connection is possible (subject to space constraints, etc.)
 * then we allocate a new structure, propoerly linked into the
 * data structure of the original socket, and return this.
 * Connstatus may be 0, or SO_ISCONFIRMING, or SO_ISCONNECTED.
 *
 * Currently, sonewconn() is defined as sonewconn1() in socketvar.h
 * to catch calls that are missing the (new) second parameter.
 */
/* Subroutine sonewconn1 - Address 0x00005308 */
struct socket *sonewconn1(struct socket *head, s32 connstatus)
{
    struct socket *so;
    s32 soqueue = connstatus ? 1 : 0;

    if (head->so_qlen + head->so_q0len > 3 * head->so_qlimit / 2)
        return (struct socket *)0;
    so = sceNetMallocInternal(sizeof(struct socket));
    if (so == NULL)
        return NULL;
    sceKernelMemset(so, 0, sizeof(*so));
    so->so_type = head->so_type;
    so->so_options = head->so_options & ~SO_ACCEPTCONN;
    so->so_linger = head->so_linger;
    so->so_state = head->so_state | SS_NOFDREF;
    so->so_proto = head->so_proto;
    so->so_timeo = head->so_timeo;
    so->so_send = head->so_send;
    so->so_receive = head->so_receive;
    so->so_id = -1;
    soreserve(so, head->so_snd.sb_hiwat, head->so_rcv.sb_hiwat);
    soqinsque(head, so, soqueue);
    if ((*so->so_proto->pr_usrreq)(so, PRU_ATTACH, (struct mbuf *)0, (struct mbuf *)0, (struct mbuf *)0)) {
        soqremque(so, soqueue);
        sceNetFreeInternal(so);
        return NULL;
    }
    if (connstatus) {
        sorwakeup(head);
        _sce_pspnet_wakeup((char *)&head->so_timeo);
        so->so_state |= connstatus;
    }
    TAILQ_INSERT_TAIL(&socket_list, so, so_list);
    return so;
}

/* Subroutine soqinsque - Address 0x000054C4 */
void soqinsque(struct socket *head, struct socket *so, s32 q)
{
    so->so_head = head;
    if (q == 0) {
        head->so_q0len++;
        so->so_onq = &head->so_q0;
    } else {
        head->so_qlen++;
        so->so_onq = &head->so_q;
    }
    TAILQ_INSERT_TAIL(so->so_onq, so, so_qe);
}

/* Subroutine soqremque - Address 0x00005520 */
s32 soqremque(struct socket *so, s32 q)
{
    struct socket *head = so->so_head;

    if (q == 0) {
        if (so->so_onq != &head->so_q0)
            return 0;
        head->so_q0len--;
    } else {
        if (so->so_onq != &head->so_q)
            return 0;
        head->so_qlen--;
    }
    TAILQ_REMOVE(so->so_onq, so, so_qe);
    so->so_onq = NULL;
    so->so_head = NULL;
    return 1;
}

/*
 * Socantsendmore indicates that no more data will be sent on the
 * socket; it would normally be applied to a socket when the user
 * informs the system that no more data is to be sent, by the protocol
 * code (in case PRU_SHUTDOWN).  Socantrcvmore indicates that no more data
 * will be received, and will normally be applied to the socket by a
 * protocol when it detects that the peer will send no more data.
 * Data queued for reading in the socket may yet be read.
 */

/* Subroutine socantsendmore - Address 0x00006284 */
void socantsendmore(struct socket *so)
{
    so->so_state |= SS_CANTSENDMORE;
    sowwakeup(so);
}

/* Subroutine socantrcvmore - Address 0x000062C4 */
void socantrcvmore(struct socket *so)
{
    so->so_state |= SS_CANTRCVMORE;
    sorwakeup(so);
}

/*
 * Wait for data to arrive at/drain from a socket buffer.
 */
/* Subroutine sbwait - Address 0x00006304 */
s32 sbwait(struct sockbuf *sb)
{
    sb->sb_flags |= SB_WAIT;
    return _sce_pspnet_tsleep((char *)&sb->sb_cc, sb->sb_timeo);
}

/*
 * Lock a sockbuf already known to be locked;
 * return any error returned from sleep (EINTR).
 */
/* Subroutine sb_lock - Address 0x0000632C */
s32 sb_lock(struct sockbuf *sb)
{
    s32 error;

    while (sb->sb_flags & SB_LOCK) {
        sb->sb_flags |= SB_WANT;
        error = _sce_pspnet_tsleep((char *)&sb->sb_flags, 0);
        if (error)
            return error;
    }
    sb->sb_flags |= SB_LOCK;
    return 0;
}

/*
 * Wakeup processes waiting on a socket buffer.
 */
/* Subroutine sowakeup - Address 0x000055A0 */
void sowakeup(struct socket *so, struct sockbuf *sb)
{
    _sce_pspnet_selwakeup(&sb->sb_sel);
    sb->sb_flags &= ~SB_SEL;
    if (sb->sb_flags & SB_WAIT) {
        sb->sb_flags &= ~SB_WAIT;
        _sce_pspnet_wakeup((char *)&sb->sb_cc);
    }
    if (sb->sb_flags & SB_UPCALL)
        (*so->so_upcall)(so, so->so_upcallarg, M_DONTWAIT);
}

/*
 * Socket buffer (struct sockbuf) utility routines.
 *
 * Each socket contains two socket buffers: one for sending data and
 * one for receiving data.  Each buffer contains a queue of mbufs,
 * information about the number of mbufs and amount of data in the
 * queue, and other fields allowing poll() statements and notification
 * on data availability to be implemented.
 *
 * Data stored in a socket buffer is maintained as a list of records.
 * Each record is a list of mbufs chained together with the m_next
 * field.  Records are chained together with the m_nextpkt field. The upper
 * level routine soreceive() expects the following conventions to be
 * observed when placing information in the receive buffer:
 *
 * 1. If the protocol requires each message be preceded by the sender's
 *    name, then a record containing that name must be present before
 *    any associated data (mbuf's must be of type MT_SONAME).
 * 2. If the protocol supports the exchange of ``access rights'' (really
 *    just additional data associated with the message), and there are
 *    ``rights'' to be received, then a record containing this data
 *    should be present (mbuf's must be of type MT_CONTROL).
 * 3. If a name or rights record exists, then it must be followed by
 *    a data record, perhaps of zero length.
 *
 * Before using a new socket structure it is first necessary to reserve
 * buffer space to the socket, by calling sbreserve().  This should commit
 * some of the available buffer space in the system buffer pool for the
 * socket (currently, it does nothing but enforce limits).  The space
 * should be released by calling sbrelease() when the socket is destroyed.
 */

/* Subroutine soreserve - Address 0x0000562C */
s32 soreserve(struct socket *so, u32 sndcc, u32 rcvcc)
{
    if (sbreserve(&so->so_snd, sndcc) == 0)
        goto bad;
    if (sbreserve(&so->so_rcv, rcvcc) == 0)
        goto bad2;
    if (so->so_rcv.sb_lowat == 0)
        so->so_rcv.sb_lowat = 1;
    if (so->so_snd.sb_lowat == 0)
        so->so_snd.sb_lowat = MCLBYTES;
    if ((u32)so->so_snd.sb_lowat > so->so_snd.sb_hiwat)
        so->so_snd.sb_lowat = so->so_snd.sb_hiwat;
    return 0;
bad2:
    sbrelease(&so->so_snd);
bad:
    return ENOBUFS;
}

/*
 * Allot mbufs to a sockbuf.
 * Attempt to scale mbmax so that mbcnt doesn't become limiting
 * if buffering efficiency is near the normal case.
 */
/* Subroutine sbreserve - Address 0x000056D4 */
s32 sbreserve(struct sockbuf *sb, u32 cc)
{
    if (cc == 0 || cc > sb_max * MCLBYTES / (MSIZE + MCLBYTES))
        return 0;
    sb->sb_hiwat = cc;
    sb->sb_mbmax = min(cc * 2, sb_max);
    if ((u32)sb->sb_lowat > sb->sb_hiwat)
        sb->sb_lowat = sb->sb_hiwat;
    return 1;
}

/*
 * Free mbufs held by a socket, and reserved mbuf space.
 */
/* Subroutine sbrelease - Address 0x00005724 */
void sbrelease(struct sockbuf *sb)
{
    sbflush(sb);
    sb->sb_hiwat = sb->sb_mbmax = 0;
}

/*
 * Routines to add and remove
 * data from an mbuf queue.
 *
 * The routines sbappend() or sbappendrecord() are normally called to
 * append new mbufs to a socket buffer, after checking that adequate
 * space is available, comparing the function sbspace() with the amount
 * of data to be added.  sbappendrecord() differs from sbappend() in
 * that data supplied is treated as the beginning of a new record.
 * To place a sender's address, optional access rights, and data in a
 * socket receive buffer, sbappendaddr() should be used.  To place
 * access rights and data in a socket receive buffer, sbappendrights()
 * should be used.  In either case, the new data begins a new record.
 * Note that unlike sbappend() and sbappendrecord(), these routines check
 * for the caller that there will be enough space to store the data.
 * Each fails if there is not enough space, or if it cannot find mbufs
 * to store additional information in.
 *
 * Reliable protocols may use the socket send buffer to hold data
 * awaiting acknowledgement.  Data is normally copied from a socket
 * send buffer in a protocol with m_copy for output to a peer,
 * and then removing the data from the socket buffer with sbdrop()
 * or sbdroprecord() when the data is acknowledged by the peer.
 */

/*
 * Append mbuf chain m0 to the socket buffer sb as a new record.
 */
static inline void sbappendrecord(struct sockbuf *sb, struct mbuf *m0)
{
    struct mbuf *m;

    if (m0 == 0)
        return;
    if ((m = sb->sb_mb) != NULL)
        while (m->m_nextpkt)
            m = m->m_nextpkt;
    /*
     * Put the first mbuf on the queue.
     * Note this permits zero length records.
     */
    sballoc(sb, m0);
    if (m)
        m->m_nextpkt = m0;
    else
        sb->sb_mb = m0;
    m = m0->m_next;
    m0->m_next = 0;
    if (m && (m0->m_flags & M_EOR)) {
        m0->m_flags &= ~M_EOR;
        m->m_flags |= M_EOR;
    }
    sbcompress(sb, m, m0);
}

/*
 * Append mbuf chain m to the last record in the
 * socket buffer sb.  The additional space associated
 * the mbuf chain is recorded in sb.  Empty mbufs are
 * discarded and mbufs are compacted where possible.
 */
/* Subroutine sbappend - Address 0x000063A4 */
void sbappend(struct sockbuf *sb, struct mbuf *m)
{
    struct mbuf *n;

    if (m == 0)
        return;
    if ((n = sb->sb_mb) != NULL) {
        while (n->m_nextpkt)
            n = n->m_nextpkt;
        do {
            if (n->m_flags & M_EOR) {
                sbappendrecord(sb, m); /* XXXXXX!!!! */
                return;
            }
        } while (n->m_next && (n = n->m_next));
    }
    sbcompress(sb, m, n);
}

/*
 * Append address and data, and optionally, control (ancillary) data
 * to the receive queue of a socket.  If present,
 * m0 must include a packet header with total length.
 * Returns 0 if no space in sockbuf or insufficient mbufs.
 */
/* Subroutine sbappendaddr - Address 0x00005750 */
s32 sbappendaddr(struct sockbuf *sb, struct sockaddr *asa, struct mbuf *m0, struct mbuf *control)
{
    struct mbuf *m, *n;
    s32 space = asa->sa_len;

    if (m0 && (m0->m_flags & M_PKTHDR) == 0)
        panic();
    if (m0)
        space += m0->m_pkthdr.len;
    for (n = control; n; n = n->m_next) {
        space += n->m_len;
        if (n->m_next == 0) /* keep pointer to last control buf */
            break;
    }
    if (space > sbspace(sb))
        return 0;
    MGET(m, M_DONTWAIT, MT_SONAME);
    if (m == 0)
        return 0;
    if (asa->sa_len > MLEN) {
        MEXTMALLOC(m, asa->sa_len);
        if ((m->m_flags & M_EXT) == 0) {
            sceNetMFree(m);
            return 0;
        }
    }
    m->m_len = asa->sa_len;
    sceKernelMemcpy(mtod(m, char *), asa, asa->sa_len);
    if (n)
        n->m_next = m0; /* concatenate data to control */
    else
        control = m0;
    m->m_next = control;
    for (n = m; n; n = n->m_next)
        sballoc(sb, n);
    if ((n = sb->sb_mb) != NULL) {
        while (n->m_nextpkt)
            n = n->m_nextpkt;
        n->m_nextpkt = m;
    } else
        sb->sb_mb = m;
    return 1;
}

/*
 * Compress mbuf chain m into the socket
 * buffer sb following mbuf n.  If n
 * is null, the buffer is presumed empty.
 */
/* Subroutine sbcompress - Address 0x0000594C */
void sbcompress(struct sockbuf *sb, struct mbuf *m, struct mbuf *n)
{
    s32 eor = 0;
    struct mbuf *o;

    while (m) {
        eor |= m->m_flags & M_EOR;
        if (m->m_len == 0 && (eor == 0 || (((o = m->m_next) || (o = n)) && o->m_type == m->m_type))) {
            m = sceNetMFree(m);
            continue;
        }
        if (n && (n->m_flags & M_EOR) == 0 && n->m_type == m->m_type
            && (((n->m_flags & M_EXT) == 0 && n->m_data + n->m_len + m->m_len <= &n->m_dat[MLEN])
                || ((~n->m_flags & (M_EXT | M_CLUSTER)) == 0 && !MCLISREFERENCED(n)
                    && n->m_data + n->m_len + m->m_len <= &n->m_ext.ext_buf[MCLBYTES]))) {
            sceKernelMemcpy(mtod(n, char *) + n->m_len, mtod(m, char *), (u32)m->m_len);
            n->m_len += m->m_len;
            sb->sb_cc += m->m_len;
            m = sceNetMFree(m);
            continue;
        }
        if (n)
            n->m_next = m;
        else
            sb->sb_mb = m;
        sballoc(sb, m);
        n = m;
        m->m_flags &= ~M_EOR;
        m = m->m_next;
        n->m_next = 0;
    }
    if (eor) {
        if (n)
            n->m_flags |= eor;
    }
}

/*
 * Free all mbufs in a sockbuf.
 * Check that all resources are reclaimed.
 */
/* Subroutine sbflush - Address 0x00005B2C */
void sbflush(struct sockbuf *sb)
{
    if (sb->sb_flags & SB_LOCK)
        panic();
    while (sb->sb_mbcnt)
        sbdrop(sb, (s32)sb->sb_cc);
    if (sb->sb_cc || sb->sb_mb)
        panic();
}

/*
 * Drop data from (the front of) a sockbuf.
 */
/* Subroutine sbdrop - Address 0x00005B74 */
void sbdrop(struct sockbuf *sb, s32 len)
{
    struct mbuf *m, *mn;
    struct mbuf *next;

    next = (m = sb->sb_mb) ? m->m_nextpkt : 0;
    while (len > 0) {
        if (m == 0) {
            if (next == 0)
                panic();
            m = next;
            next = m->m_nextpkt;
            continue;
        }
        if (m->m_len > len) {
            m->m_len -= len;
            m->m_data += len;
            sb->sb_cc -= len;
            break;
        }
        len -= m->m_len;
        sbfree(sb, m);
        MFREE(m, mn);
        m = mn;
    }
    while (m && m->m_len == 0) {
        sbfree(sb, m);
        MFREE(m, mn);
        m = mn;
    }
    if (m) {
        sb->sb_mb = m;
        m->m_nextpkt = next;
    } else
        sb->sb_mb = next;
}

/*
 * Drop a record off the front of a sockbuf
 * and move the next record to the front.
 */
/* Subroutine sbdroprecord - Address 0x00005D60 */
void sbdroprecord(struct sockbuf *sb)
{
    struct mbuf *m, *mn;

    m = sb->sb_mb;
    if (m) {
        sb->sb_mb = m->m_nextpkt;
        do {
            sbfree(sb, m);
            MFREE(m, mn);
        } while ((m = mn) != NULL);
    }
}

/*
 * Create a "control" mbuf containing the specified data
 * with the specified type for presentation on a socket buffer.
 */
/* Subroutine sbcreatecontrol - Address 0x00005E38 */
struct mbuf *sbcreatecontrol(char *p, s32 size, s32 type, s32 level)
{
    struct cmsghdr *cp;
    struct mbuf *m;

    if (CMSG_SPACE(size) > MCLBYTES) {
        return NULL;
    }

    if ((m = sceNetMGet(M_DONTWAIT, MT_CONTROL)) == NULL)
        return NULL;
    if (CMSG_SPACE(size) > MLEN) {
        MCLGET(m, M_DONTWAIT);
        if ((m->m_flags & M_EXT) == 0) {
            sceNetMFree(m);
            return NULL;
        }
    }
    cp = mtod(m, struct cmsghdr *);
    sceKernelMemcpy(CMSG_DATA(cp), p, size);
    m->m_len = CMSG_SPACE(size);
    cp->cmsg_len = CMSG_LEN(size);
    cp->cmsg_level = level;
    cp->cmsg_type = type;
    return m;
}

/* The mask of CMSG_ALIGN() (__ALIGNBYTES of NetBSD). */
/* Subroutine __cmsg_alignbytes - Address 0x000064C8 */
s32 __cmsg_alignbytes(void)
{
    return 3;
}
