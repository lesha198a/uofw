/*	$NetBSD: uipc_socket.c,v 1.50.4.5 2002/09/18 16:04:53 itojun Exp $	*/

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
 *	@(#)uipc_socket.c	8.6 (Berkeley) 5/2/95
 */

/*
 * This is NetBSD 1.5's sys/kern/uipc_socket.c as Sony ships it in pspnet_inet.prx 6.60, with soo_poll() and
 * soo_ioctl() of sys/kern/sys_socket.c, changed as follows:
 *  - sockets are allocated from the heap of the network libraries and kept in socket_list; so_id is their number,
 *  - there are no user IDs, process groups or statistics,
 *  - SO_LINGER and SO_RCVTIMEO/SO_SNDTIMEO are set in ticks and microseconds, and read back in ticks,
 *  - SO_ERROR returns a PSP error code, SO_NBIO is new,
 *  - MSG_UDPP2P_CRYPT and MSG_UDPP2P_SIGN set SO_UDPP2P_CRYPT and SO_UDPP2P_SIGN while sending,
 *  - sosend() and soreceive() fail with ENOBUFS when there is no mbuf,
 *  - soconnect2() is gone.
 */

#include "inet_int.h"

#include <threadman_kernel.h>

#include "domain.h"
#include "ioccom.h"
#include "poll.h"
#include "protosw.h"
#include "route.h"
#include "socket.h"
#include "socketvar.h"
#include "uio.h"

/* NetBSD's error codes of the PSP SDK, as SO_ERROR returns them. */
#define SCE_ERRNO(error)    (0x80010000 | (error))

/* The smallest amount that is put in a cluster. */
#define MINCLSIZE           (MHLEN + MLEN + 1)

s32 somaxconn = SOMAXCONN; /* 0x31D70 */
s32 g_LastSocketId; /* 0x323F4 */
struct soqhead socket_list; /* 0x34A88 */

/*
 * Socket operation routines.
 * These routines are called by the routines in
 * sys_socket.c or from a system process, and
 * implement the semantics of socket operations by
 * switching out to the protocol specific routines.
 */
/*ARGSUSED*/
/* Subroutine socreate - Address 0x00002FA8 */
s32 socreate(s32 dom, struct socket **aso, s32 type, s32 proto)
{
    struct protosw *prp;
    struct socket *so;
    s32 error;
    s32 s;

    /* NetBSD's curproc, which is not used here. */
    sceKernelGetThreadId();
    if (proto)
        prp = pffindproto(dom, proto, type);
    else
        prp = pffindtype(dom, type);
    if (prp == NULL || prp->pr_usrreq == NULL)
        return EPROTONOSUPPORT;
    if (prp->pr_type != type)
        return EPROTOTYPE;
    s = _sce_pspnet_spllock();
    so = sceNetMallocInternal(sizeof(struct socket));
    if (so == NULL) {
        _sce_pspnet_splunlock(s);
        return ENOMEM;
    }
    sceKernelMemset(so, 0, sizeof(*so));
    TAILQ_INIT(&so->so_q0);
    TAILQ_INIT(&so->so_q);
    so->so_type = type;
    so->so_proto = prp;
    so->so_send = sosend;
    so->so_receive = soreceive;
    so->so_id = -1;
    TAILQ_INSERT_TAIL(&socket_list, so, so_list);
    error = (*prp->pr_usrreq)(so, PRU_ATTACH, NULL, (struct mbuf *)proto, NULL);
    if (error) {
        so->so_state |= SS_NOFDREF;
        sofree(so);
        _sce_pspnet_splunlock(s);
        return error;
    }
    _sce_pspnet_splunlock(s);
    *aso = so;
    return 0;
}

/* Subroutine sofree - Address 0x00003144 */
void sofree(struct socket *so)
{
    if (so->so_pcb || (so->so_state & SS_NOFDREF) == 0)
        return;
    if (so->so_head) {
        /*
         * We must not decommission a socket that's on the accept(2)
         * queue.  If we do, then accept(2) may hang after select(2)
         * indicated that the listening socket was ready.
         */
        if (!soqremque(so, 0))
            return;
    }
    sbrelease(&so->so_snd);
    sorflush(so);
    TAILQ_REMOVE(&socket_list, so, so_list);
    sceNetFreeInternal(so);
}

/*
 * Close a socket on last file table reference removal.
 * Initiate disconnect if connected.
 * Free socket when disconnect complete.
 */
/* Subroutine soclose - Address 0x000031D8 */
s32 soclose(struct socket *so)
{
    struct socket *so2;
    s32 s = _sce_pspnet_spllock(); /* conservative */
    s32 error = 0;

    if (so->so_options & SO_ACCEPTCONN) {
        while ((so2 = so->so_q0.tqh_first) != NULL) {
            soqremque(so2, 0);
            soabort(so2);
        }
        while ((so2 = so->so_q.tqh_first) != NULL) {
            soqremque(so2, 1);
            soabort(so2);
        }
    }
    if (so->so_pcb == NULL)
        goto discard;
    if (so->so_state & SS_ISCONNECTED) {
        if ((so->so_state & SS_ISDISCONNECTING) == 0) {
            error = sodisconnect(so);
            if (error)
                goto drop;
        }
        if (so->so_options & SO_LINGER) {
            if ((so->so_state & SS_ISDISCONNECTING) && (so->so_state & SS_NBIO))
                goto drop;
            while (so->so_state & SS_ISCONNECTED) {
                error = _sce_pspnet_tsleep((char *)&so->so_timeo, so->so_linger);
                if (error)
                    break;
            }
        }
    }
drop:
    if (so->so_pcb) {
        s32 error2 = (*so->so_proto->pr_usrreq)(so, PRU_DETACH, NULL, NULL, NULL);
        if (error == 0)
            error = error2;
    }
discard:
    so->so_id = -1;
    so->so_state |= SS_NOFDREF;
    sofree(so);
    _sce_pspnet_splunlock(s);
    return error;
}

/* Subroutine soabort - Address 0x00003368 */
s32 soabort(struct socket *so)
{
    return (*so->so_proto->pr_usrreq)(so, PRU_ABORT, NULL, NULL, NULL);
}

/* Subroutine sodisconnect - Address 0x00003398 */
s32 sodisconnect(struct socket *so)
{
    s32 s = _sce_pspnet_spllock();
    s32 error;

    if ((so->so_state & SS_ISCONNECTED) == 0) {
        error = ENOTCONN;
        goto bad;
    }
    if (so->so_state & SS_ISDISCONNECTING) {
        error = EALREADY;
        goto bad;
    }
    error = (*so->so_proto->pr_usrreq)(so, PRU_DISCONNECT, NULL, NULL, NULL);
bad:
    _sce_pspnet_splunlock(s);
    return error;
}

#define SBLOCKWAIT(f) (((f) & MSG_DONTWAIT) ? M_DONTWAIT : M_WAIT)
/*
 * Send on a socket.
 * If send must go all at once and message is larger than
 * send buffering, then hard error.
 * Lock against other senders.
 * If must go all at once and not enough room now, then
 * inform user that this would block and do nothing.
 * Otherwise, if nonblocking, send as much as possible.
 * The data to be sent is described by "uio" if nonzero,
 * otherwise by the mbuf chain "top" (which must be null
 * if uio is not).  Data provided in mbuf chain must be small
 * enough to send all at once.
 *
 * Returns nonzero on error, timeout or signal; callers
 * must check for short counts if EINTR/ERESTART are returned.
 * Data and control buffers are freed on return.
 */
/* Subroutine sosend - Address 0x00003420 */
s32 sosend(struct socket *so, struct mbuf *addr, struct uio *uio, struct mbuf *top, struct mbuf *control, s32 flags)
{
    struct mbuf **mp;
    struct mbuf *m;
    s32 space, len, resid;
    s32 clen = 0, error, s, dontroute, crypt, sign, mlen, max_hdr;
    s32 atomic = sosendallatonce(so) || top;

    if (uio)
        resid = uio->uio_resid;
    else
        resid = top->m_pkthdr.len;
    /*
     * In theory resid should be unsigned.
     * However, space must be signed, as it might be less than 0
     * if we over-committed, and we must use a signed comparison
     * of space and resid.  On the other hand, a negative resid
     * causes us to loop sending 0-length segments to the protocol.
     */
    if (resid < 0) {
        error = EINVAL;
        goto out;
    }
    dontroute = (flags & MSG_DONTROUTE) && (so->so_options & SO_DONTROUTE) == 0 && (so->so_proto->pr_flags & PR_ATOMIC);
    crypt = (flags & MSG_UDPP2P_CRYPT) && (so->so_options & SO_UDPP2P_CRYPT) == 0
        && (so->so_proto->pr_flags & PR_ATOMIC);
    sign = (flags & MSG_UDPP2P_SIGN) && (so->so_options & SO_UDPP2P_SIGN) == 0
        && (so->so_proto->pr_flags & PR_ATOMIC);
    if (control)
        clen = control->m_len;
#define snderr(errno)             \
    {                             \
        error = errno;            \
        _sce_pspnet_splunlock(s); \
        goto release;             \
    }

restart:
    if ((error = sblock(&so->so_snd, SBLOCKWAIT(flags))) != 0)
        goto out;
    do {
        s = _sce_pspnet_spllock();
        if (so->so_state & SS_CANTSENDMORE)
            snderr(EPIPE);
        if (so->so_error) {
            error = so->so_error;
            so->so_error = 0;
            _sce_pspnet_splunlock(s);
            goto release;
        }
        if ((so->so_state & SS_ISCONNECTED) == 0) {
            if (so->so_proto->pr_flags & PR_CONNREQUIRED) {
                if ((so->so_state & SS_ISCONFIRMING) == 0 && !(resid == 0 && clen != 0))
                    snderr(ENOTCONN);
            } else if (addr == NULL)
                snderr(EDESTADDRREQ);
        }
        space = sbspace(&so->so_snd);
        if (flags & MSG_OOB)
            space += 1024;
        if ((atomic && (u32)resid > so->so_snd.sb_hiwat) || (u32)clen > so->so_snd.sb_hiwat)
            snderr(EMSGSIZE);
        if (space < resid + clen && uio && (atomic || space < so->so_snd.sb_lowat || space < clen)) {
            if (so->so_state & SS_NBIO)
                snderr(EAGAIN);
            sbunlock(&so->so_snd);
            error = sbwait(&so->so_snd);
            _sce_pspnet_splunlock(s);
            if (error)
                goto out;
            goto restart;
        }
        _sce_pspnet_splunlock(s);
        mp = &top;
        space -= clen;
        do {
            if (uio == NULL) {
                /*
                 * Data is prepackaged in "top".
                 */
                resid = 0;
                if (flags & MSG_EOR)
                    top->m_flags |= M_EOR;
            } else
                do {
                    if (top == NULL) {
                        MGETHDR(m, M_WAIT, MT_DATA);
                        if (m == NULL) {
                            error = ENOBUFS;
                            goto release;
                        }
                        mlen = MHLEN;
                        m->m_pkthdr.len = 0;
                        m->m_pkthdr.rcvif = NULL;
                    } else {
                        MGET(m, M_WAIT, MT_DATA);
                        if (m == NULL) {
                            error = ENOBUFS;
                            goto release;
                        }
                        mlen = MLEN;
                    }
                    if (resid >= (s32)MINCLSIZE && space >= MCLBYTES) {
                        MCLGET(m, M_WAIT);
                        if ((m->m_flags & M_EXT) == 0)
                            goto nopages;
                        mlen = MCLBYTES;
                        if (atomic && top == NULL) {
                            _sce_pspnet_get_mbuf_variables(NULL, NULL, &max_hdr, NULL);
                            len = min(MCLBYTES - max_hdr, resid);
                            m->m_data += max_hdr;
                        } else
                            len = min(MCLBYTES, resid);
                        space -= len;
                    } else {
nopages:
                        len = min(min(mlen, resid), space);
                        space -= len;
                        /*
                         * For datagram protocols, leave room
                         * for protocol headers in first mbuf.
                         */
                        if (atomic && top == NULL && len < mlen)
                            MH_ALIGN(m, len);
                    }
                    error = uiomove(mtod(m, char *), len, uio);
                    resid = uio->uio_resid;
                    m->m_len = len;
                    *mp = m;
                    top->m_pkthdr.len += len;
                    if (error)
                        goto release;
                    mp = &m->m_next;
                    if (resid <= 0) {
                        if (flags & MSG_EOR)
                            top->m_flags |= M_EOR;
                        break;
                    }
                } while (space > 0 && atomic);

            s = _sce_pspnet_spllock();

            if (so->so_state & SS_CANTSENDMORE)
                snderr(EPIPE);

            if (dontroute)
                so->so_options |= SO_DONTROUTE;
            if (resid > 0)
                so->so_state |= SS_MORETOCOME;
            if (crypt)
                so->so_options |= SO_UDPP2P_CRYPT;
            if (sign)
                so->so_options |= SO_UDPP2P_SIGN;
            error = (*so->so_proto->pr_usrreq)(so, (flags & MSG_OOB) ? PRU_SENDOOB : PRU_SEND, top, addr, control);
            if (dontroute)
                so->so_options &= ~SO_DONTROUTE;
            if (resid > 0)
                so->so_state &= ~SS_MORETOCOME;
            if (crypt)
                so->so_options &= ~SO_UDPP2P_CRYPT;
            if (sign)
                so->so_options &= ~SO_UDPP2P_SIGN;
            _sce_pspnet_splunlock(s);

            clen = 0;
            control = NULL;
            top = NULL;
            mp = &top;
            if (error)
                goto release;
        } while (resid && space > 0);
    } while (resid);

release:
    sbunlock(&so->so_snd);
out:
    if (top)
        sceNetMFreem(top);
    if (control)
        sceNetMFreem(control);
    return error;
}

/*
 * Implement receive operations on a socket.
 * We depend on the way that records are added to the sockbuf
 * by sbappend*.  In particular, each record (mbufs linked through m_next)
 * must begin with an address if the protocol so specifies,
 * followed by an optional mbuf or mbufs containing ancillary data,
 * and then zero or more mbufs of data.
 * In order to avoid blocking network interrupts for the entire time here,
 * we splx() while doing the actual copy to user space.
 * Although the sockbuf is locked, new data may still be appended,
 * and thus we must maintain consistency of the sockbuf during that time.
 *
 * The caller may receive the data as a single mbuf chain by supplying
 * an mbuf **mp0 for use in returning the chain.  The uio is then used
 * only for the count in uio_resid.
 */
/* Subroutine soreceive - Address 0x00003AFC */
s32 soreceive(
    struct socket *so, struct mbuf **paddr, struct uio *uio, struct mbuf **mp0, struct mbuf **controlp, s32 *flagsp)
{
    struct mbuf *m, **mp;
    s32 flags, len, error, s, offset;
    struct protosw *pr = so->so_proto;
    struct mbuf *nextrecord;
    s32 moff, type = 0;
    s32 orig_resid = uio->uio_resid;
    s32 mbuf_removed = 0;

    mp = mp0;
    if (paddr)
        *paddr = NULL;
    if (controlp)
        *controlp = NULL;
    if (flagsp)
        flags = *flagsp & ~MSG_EOR;
    else
        flags = 0;
    if (flags & MSG_OOB) {
        m = sceNetMGet(M_WAIT, MT_DATA);
        if (m == NULL)
            return ENOBUFS;
        error = (*pr->pr_usrreq)(so, PRU_RCVOOB, m, (struct mbuf *)(flags & MSG_PEEK), NULL);
        if (error)
            goto bad;
        do {
            error = uiomove(mtod(m, char *), min(uio->uio_resid, m->m_len), uio);
            m = sceNetMFree(m);
        } while (uio->uio_resid && error == 0 && m);
bad:
        if (m)
            sceNetMFreem(m);
        return error;
    }
    if (mp)
        *mp = NULL;
    if (so->so_state & SS_ISCONFIRMING && uio->uio_resid)
        (*pr->pr_usrreq)(so, PRU_RCVD, NULL, NULL, NULL);

restart:
    if ((error = sblock(&so->so_rcv, SBLOCKWAIT(flags))) != 0)
        return error;
    s = _sce_pspnet_spllock();

    m = so->so_rcv.sb_mb;
    /*
     * If we have less data than requested, block awaiting more
     * (subject to any timeout) if:
     *   1. the current count is less than the low water mark,
     *   2. MSG_WAITALL is set, and it is possible to do the entire
     *	receive operation at once if we block (resid <= hiwat), or
     *   3. MSG_DONTWAIT is not set.
     * If MSG_WAITALL is set but resid is larger than the receive buffer,
     * we have to do the receive in sections, and thus risk returning
     * a short count if a timeout or signal occurs after we start.
     */
    if (m == NULL
        || (((flags & MSG_DONTWAIT) == 0 && so->so_rcv.sb_cc < (u32)uio->uio_resid)
            && (so->so_rcv.sb_cc < (u32)so->so_rcv.sb_lowat
                || ((flags & MSG_WAITALL) && (u32)uio->uio_resid <= so->so_rcv.sb_hiwat))
            && m->m_nextpkt == NULL && (pr->pr_flags & PR_ATOMIC) == 0)) {
        if (so->so_error) {
            if (m)
                goto dontblock;
            error = so->so_error;
            if ((flags & MSG_PEEK) == 0)
                so->so_error = 0;
            goto release;
        }
        if (so->so_state & SS_CANTRCVMORE) {
            if (m)
                goto dontblock;
            else
                goto release;
        }
        for (; m; m = m->m_next)
            if (m->m_type == MT_OOBDATA || (m->m_flags & M_EOR)) {
                m = so->so_rcv.sb_mb;
                goto dontblock;
            }
        if ((so->so_state & (SS_ISCONNECTED | SS_ISCONNECTING)) == 0 && (so->so_proto->pr_flags & PR_CONNREQUIRED)) {
            error = ENOTCONN;
            goto release;
        }
        if (uio->uio_resid == 0)
            goto release;
        if ((so->so_state & SS_NBIO) || (flags & MSG_DONTWAIT)) {
            error = EAGAIN;
            goto release;
        }
        sbunlock(&so->so_rcv);
        error = sbwait(&so->so_rcv);
        _sce_pspnet_splunlock(s);
        if (error)
            return error;
        goto restart;
    }
dontblock:
    nextrecord = m->m_nextpkt;
    if (pr->pr_flags & PR_ADDR) {
        orig_resid = 0;
        if (flags & MSG_PEEK) {
            if (paddr)
                *paddr = sceNetMCopym(m, 0, m->m_len, M_DONTWAIT);
            m = m->m_next;
        } else {
            sbfree(&so->so_rcv, m);
            mbuf_removed = 1;
            if (paddr) {
                *paddr = m;
                so->so_rcv.sb_mb = m->m_next;
                m->m_next = NULL;
                m = so->so_rcv.sb_mb;
            } else {
                MFREE(m, so->so_rcv.sb_mb);
                m = so->so_rcv.sb_mb;
            }
        }
    }
    while (m && m->m_type == MT_CONTROL && error == 0) {
        if (flags & MSG_PEEK) {
            if (controlp)
                *controlp = sceNetMCopym(m, 0, m->m_len, M_DONTWAIT);
            m = m->m_next;
        } else {
            sbfree(&so->so_rcv, m);
            mbuf_removed = 1;
            if (controlp) {
                if (pr->pr_domain->dom_externalize && mtod(m, struct cmsghdr *)->cmsg_type == SCM_RIGHTS)
                    error = (*pr->pr_domain->dom_externalize)(m);
                *controlp = m;
                so->so_rcv.sb_mb = m->m_next;
                m->m_next = NULL;
                m = so->so_rcv.sb_mb;
            } else {
                MFREE(m, so->so_rcv.sb_mb);
                m = so->so_rcv.sb_mb;
            }
        }
        if (controlp) {
            orig_resid = 0;
            controlp = &(*controlp)->m_next;
        }
    }
    if (m) {
        if ((flags & MSG_PEEK) == 0)
            m->m_nextpkt = nextrecord;
        type = m->m_type;
        if (type == MT_OOBDATA)
            flags |= MSG_OOB;
    }
    moff = 0;
    offset = 0;
    while (m && uio->uio_resid != 0 && error == 0) {
        if (m->m_type == MT_OOBDATA) {
            if (type != MT_OOBDATA)
                break;
        } else if (type == MT_OOBDATA)
            break;
        so->so_state &= ~SS_RCVATMARK;
        len = uio->uio_resid;
        if (so->so_oobmark && len > (s32)(so->so_oobmark - offset))
            len = so->so_oobmark - offset;
        if (len > m->m_len - moff)
            len = m->m_len - moff;
        /*
         * If mp is set, just pass back the mbufs.
         * Otherwise copy them out via the uio, then free.
         * Sockbuf must be consistent here (points to current mbuf,
         * it points to next record) when we drop priority;
         * we must note any additions to the sockbuf when we
         * block interrupts again.
         */
        if (mp == NULL) {
            _sce_pspnet_splunlock(s);
            error = uiomove(mtod(m, char *) + moff, len, uio);
            s = _sce_pspnet_spllock();
            if (error) {
                /*
                 * If any part of the record has been removed
                 * (such as the MT_SONAME mbuf, which will
                 * happen when PR_ADDR, and thus also
                 * PR_ATOMIC, is set), then drop the entire
                 * record to maintain the atomicity of the
                 * receive operation.
                 */
                if (m && mbuf_removed && (pr->pr_flags & PR_ATOMIC))
                    sbdroprecord(&so->so_rcv);
                goto release;
            }
        } else
            uio->uio_resid -= len;
        if (len == m->m_len - moff) {
            if (m->m_flags & M_EOR)
                flags |= MSG_EOR;
            if (flags & MSG_PEEK) {
                m = m->m_next;
                moff = 0;
            } else {
                nextrecord = m->m_nextpkt;
                sbfree(&so->so_rcv, m);
                if (mp) {
                    *mp = m;
                    mp = &m->m_next;
                    so->so_rcv.sb_mb = m = m->m_next;
                    *mp = NULL;
                } else {
                    MFREE(m, so->so_rcv.sb_mb);
                    m = so->so_rcv.sb_mb;
                }
                if (m)
                    m->m_nextpkt = nextrecord;
            }
        } else {
            if (flags & MSG_PEEK)
                moff += len;
            else {
                if (mp)
                    *mp = sceNetMCopym(m, 0, len, M_WAIT);
                m->m_data += len;
                m->m_len -= len;
                so->so_rcv.sb_cc -= len;
            }
        }
        if (so->so_oobmark) {
            if ((flags & MSG_PEEK) == 0) {
                so->so_oobmark -= len;
                if (so->so_oobmark == 0) {
                    so->so_state |= SS_RCVATMARK;
                    break;
                }
            } else {
                offset += len;
                if ((u32)offset == so->so_oobmark)
                    break;
            }
        }
        if (flags & MSG_EOR)
            break;
        /*
         * If the MSG_WAITALL flag is set (for non-atomic socket),
         * we must not quit until "uio->uio_resid == 0" or an error
         * termination.  If a signal/timeout occurs, return
         * with a short count but without error.
         * Keep sockbuf locked against other readers.
         */
        while (flags & MSG_WAITALL && m == NULL && uio->uio_resid != 0 && !sosendallatonce(so) && !nextrecord) {
            if (so->so_error || so->so_state & SS_CANTRCVMORE)
                break;
            error = sbwait(&so->so_rcv);
            if (error) {
                sbunlock(&so->so_rcv);
                _sce_pspnet_splunlock(s);
                return 0;
            }
            if ((m = so->so_rcv.sb_mb) != NULL)
                nextrecord = m->m_nextpkt;
        }
    }

    if (m && pr->pr_flags & PR_ATOMIC) {
        flags |= MSG_TRUNC;
        if ((flags & MSG_PEEK) == 0)
            sbdroprecord(&so->so_rcv);
    }
    if ((flags & MSG_PEEK) == 0) {
        if (m == NULL)
            so->so_rcv.sb_mb = nextrecord;
        if (pr->pr_flags & PR_WANTRCVD && so->so_pcb)
            (*pr->pr_usrreq)(so, PRU_RCVD, NULL, (struct mbuf *)flags, NULL);
    }
    if (orig_resid == uio->uio_resid && orig_resid && (flags & MSG_EOR) == 0
        && (so->so_state & SS_CANTRCVMORE) == 0) {
        sbunlock(&so->so_rcv);
        _sce_pspnet_splunlock(s);
        goto restart;
    }

    if (flagsp)
        *flagsp |= flags;
release:
    sbunlock(&so->so_rcv);
    _sce_pspnet_splunlock(s);
    return error;
}

/* Subroutine sorflush - Address 0x000045F0 */
void sorflush(struct socket *so)
{
    struct sockbuf *sb = &so->so_rcv;
    struct protosw *pr = so->so_proto;
    s32 s;
    struct sockbuf asb;

    sb->sb_flags |= SB_NOINTR;
    (void)sblock(sb, M_WAIT);
    s = _sce_pspnet_spllock();
    socantrcvmore(so);
    sbunlock(sb);
    asb = *sb;
    sceKernelMemset(sb, 0, sizeof(*sb));
    _sce_pspnet_splunlock(s);
    if (pr->pr_flags & PR_RIGHTS && pr->pr_domain->dom_dispose)
        (*pr->pr_domain->dom_dispose)(asb.sb_mb);
    sbrelease(&asb);
}

/* Subroutine sosetopt - Address 0x00004734 */
s32 sosetopt(struct socket *so, s32 level, s32 optname, struct mbuf *m0)
{
    s32 error = 0;
    struct mbuf *m = m0;

    if (level != SOL_SOCKET) {
        if (so->so_proto && so->so_proto->pr_ctloutput)
            return (*so->so_proto->pr_ctloutput)(PRCO_SETOPT, so, level, optname, &m0);
        error = ENOPROTOOPT;
    } else {
        switch (optname) {
        case SO_LINGER:
            if (m == NULL || m->m_len != sizeof(struct linger)) {
                error = EINVAL;
                goto bad;
            }
            so->so_linger = mtod(m, struct linger *)->l_linger;
            /* fall thru... */

        case SO_DEBUG:
        case SO_KEEPALIVE:
        case SO_DONTROUTE:
        case SO_USELOOPBACK:
        case SO_BROADCAST:
        case SO_REUSEADDR:
        case SO_REUSEPORT:
        case SO_OOBINLINE:
        case SO_TIMESTAMP:
        case SO_ONESBCAST:
        case SO_UDPP2P_CRYPT:
        case SO_UDPP2P_SIGN:
            if (m == NULL || m->m_len < (s32)sizeof(s32)) {
                error = EINVAL;
                goto bad;
            }
            if (*mtod(m, s32 *))
                so->so_options |= optname;
            else
                so->so_options &= ~optname;
            break;

        case SO_SNDBUF:
        case SO_RCVBUF:
        case SO_SNDLOWAT:
        case SO_RCVLOWAT: {
            s32 optval;

            if (m == NULL || m->m_len < (s32)sizeof(s32)) {
                error = EINVAL;
                goto bad;
            }

            /*
             * Values < 1 make no sense for any of these
             * options, so disallow them.
             */
            optval = *mtod(m, s32 *);
            if (optval < 1) {
                error = EINVAL;
                goto bad;
            }

            switch (optname) {
            case SO_SNDBUF:
            case SO_RCVBUF:
                if (sbreserve(optname == SO_SNDBUF ? &so->so_snd : &so->so_rcv, (u32)optval) == 0) {
                    error = ENOBUFS;
                    goto bad;
                }
                break;

            /*
             * Make sure the low-water is never greater than
             * the high-water.
             */
            case SO_SNDLOWAT:
                so->so_snd.sb_lowat = ((u32)optval > so->so_snd.sb_hiwat) ? so->so_snd.sb_hiwat : (u32)optval;
                break;
            case SO_RCVLOWAT:
                so->so_rcv.sb_lowat = ((u32)optval > so->so_rcv.sb_hiwat) ? so->so_rcv.sb_hiwat : (u32)optval;
                break;
            }
            break;
        }

        case SO_SNDTIMEO:
        case SO_RCVTIMEO: {
            u32 val;

            if (m == NULL || m->m_len < (s32)sizeof(u32)) {
                error = EINVAL;
                goto bad;
            }
            /* Microseconds to ticks. */
            val = *mtod(m, u32 *);

            switch (optname) {
            case SO_SNDTIMEO:
                so->so_snd.sb_timeo = val / (1000000 / HZ);
                break;
            case SO_RCVTIMEO:
                so->so_rcv.sb_timeo = val / (1000000 / HZ);
                break;
            }
            break;
        }

        case SO_NBIO:
            if (m == NULL || m->m_len < (s32)sizeof(s32)) {
                error = EINVAL;
                goto bad;
            }
            if (*mtod(m, s32 *))
                so->so_state |= SS_NBIO;
            else
                so->so_state &= ~SS_NBIO;
            break;

        default:
            error = ENOPROTOOPT;
            break;
        }
        if (error == 0 && so->so_proto && so->so_proto->pr_ctloutput) {
            (*so->so_proto->pr_ctloutput)(PRCO_SETOPT, so, level, optname, &m0);
            m = NULL; /* freed by protocol */
        }
    }
bad:
    if (m)
        sceNetMFree(m);
    return error;
}

/* Subroutine sogetopt - Address 0x00004A6C */
s32 sogetopt(struct socket *so, s32 level, s32 optname, struct mbuf **mp)
{
    struct mbuf *m;

    if (level != SOL_SOCKET) {
        if (so->so_proto && so->so_proto->pr_ctloutput) {
            return (*so->so_proto->pr_ctloutput)(PRCO_GETOPT, so, level, optname, mp);
        } else
            return ENOPROTOOPT;
    } else {
        m = sceNetMGet(M_WAIT, MT_SOOPTS);
        if (m == NULL)
            return ENOBUFS;
        m->m_len = sizeof(s32);

        switch (optname) {
        case SO_LINGER:
            m->m_len = sizeof(struct linger);
            mtod(m, struct linger *)->l_onoff = so->so_options & SO_LINGER;
            mtod(m, struct linger *)->l_linger = so->so_linger;
            break;

        case SO_USELOOPBACK:
        case SO_DONTROUTE:
        case SO_DEBUG:
        case SO_KEEPALIVE:
        case SO_REUSEADDR:
        case SO_REUSEPORT:
        case SO_BROADCAST:
        case SO_OOBINLINE:
        case SO_TIMESTAMP:
        case SO_ONESBCAST:
        case SO_UDPP2P_CRYPT:
        case SO_UDPP2P_SIGN:
            *mtod(m, s32 *) = so->so_options & optname;
            break;

        case SO_TYPE:
            *mtod(m, s32 *) = so->so_type;
            break;

        case SO_ERROR:
            *mtod(m, s32 *) = so->so_error ? SCE_ERRNO(so->so_error) : 0;
            so->so_error = 0;
            break;

        case SO_SNDBUF:
            *mtod(m, s32 *) = so->so_snd.sb_hiwat;
            break;

        case SO_RCVBUF:
            *mtod(m, s32 *) = so->so_rcv.sb_hiwat;
            break;

        case SO_SNDLOWAT:
            *mtod(m, s32 *) = so->so_snd.sb_lowat;
            break;

        case SO_RCVLOWAT:
            *mtod(m, s32 *) = so->so_rcv.sb_lowat;
            break;

        case SO_SNDTIMEO:
            *mtod(m, s32 *) = so->so_snd.sb_timeo;
            break;

        case SO_RCVTIMEO:
            *mtod(m, s32 *) = so->so_rcv.sb_timeo;
            break;

        case SO_NBIO:
            *mtod(m, s32 *) = so->so_state & SS_NBIO;
            break;

        default:
            sceNetMFree(m);
            return ENOPROTOOPT;
        }
        *mp = m;
        return 0;
    }
}

/* Subroutine soo_poll - Address 0x00004CBC */
s32 soo_poll(struct socket *so, s32 events, struct proc *p)
{
    s32 revents = 0;
    s32 s = _sce_pspnet_spllock();

    if (events & (POLLIN | POLLRDNORM))
        if (soreadable(so))
            revents |= events & (POLLIN | POLLRDNORM);

    if (events & POLLOUT)
        if (sowriteable(so))
            revents |= events & POLLOUT;

    if (events & (POLLPRI | POLLRDBAND))
        if (so->so_oobmark || (so->so_state & SS_RCVATMARK))
            revents |= events & (POLLPRI | POLLRDBAND);

    if (revents == 0) {
        if (events & (POLLIN | POLLPRI | POLLRDNORM | POLLRDBAND)) {
            selrecord(p, &so->so_rcv.sb_sel);
            so->so_rcv.sb_flags |= SB_SEL;
        }

        if (events & POLLOUT) {
            selrecord(p, &so->so_snd.sb_sel);
            so->so_snd.sb_flags |= SB_SEL;
        }
    }

    _sce_pspnet_splunlock(s);
    return revents;
}

/* Subroutine soinit - Address 0x00004E50 */
void soinit(void)
{
    somaxconn = SOMAXCONN;
    g_LastSocketId = 0;
    TAILQ_INIT(&socket_list);
}

/* Subroutine sobind - Address 0x00004E78 */
s32 sobind(struct socket *so, struct mbuf *nam)
{
    s32 s = _sce_pspnet_spllock();
    s32 error;

    error = (*so->so_proto->pr_usrreq)(so, PRU_BIND, NULL, nam, NULL);
    _sce_pspnet_splunlock(s);
    return error;
}

/* Subroutine solisten - Address 0x00004EE4 */
s32 solisten(struct socket *so, s32 backlog)
{
    s32 s = _sce_pspnet_spllock(), error;

    error = (*so->so_proto->pr_usrreq)(so, PRU_LISTEN, NULL, NULL, NULL);
    if (error) {
        _sce_pspnet_splunlock(s);
        return error;
    }
    if (so->so_q.tqh_first == NULL)
        so->so_options |= SO_ACCEPTCONN;
    if (backlog < 0)
        backlog = 0;
    so->so_qlimit = min(backlog, somaxconn);
    _sce_pspnet_splunlock(s);
    return 0;
}

/* Subroutine soaccept - Address 0x00004F9C */
s32 soaccept(struct socket *so, struct mbuf *nam)
{
    s32 s = _sce_pspnet_spllock();
    s32 error = 0;

    so->so_state &= ~SS_NOFDREF;
    if ((so->so_state & SS_ISDISCONNECTED) == 0)
        error = (*so->so_proto->pr_usrreq)(so, PRU_ACCEPT, NULL, nam, NULL);
    else
        error = ECONNABORTED;

    _sce_pspnet_splunlock(s);
    return error;
}

/* Subroutine soconnect - Address 0x00005028 */
s32 soconnect(struct socket *so, struct mbuf *nam)
{
    s32 s;
    s32 error;

    if (so->so_options & SO_ACCEPTCONN)
        return EOPNOTSUPP;
    s = _sce_pspnet_spllock();
    /*
     * If protocol is connection-based, can only connect once.
     * Otherwise, if connected, try to disconnect first.
     * This allows user to disconnect by connecting to, e.g.,
     * a null address.
     */
    if (so->so_state & (SS_ISCONNECTED | SS_ISCONNECTING)
        && ((so->so_proto->pr_flags & PR_CONNREQUIRED) || (error = sodisconnect(so))))
        error = EISCONN;
    else
        error = (*so->so_proto->pr_usrreq)(so, PRU_CONNECT, NULL, nam, NULL);
    _sce_pspnet_splunlock(s);
    return error;
}

/* Subroutine soshutdown - Address 0x000050EC */
s32 soshutdown(struct socket *so, s32 how)
{
    struct protosw *pr = so->so_proto;

    if (!(how == SHUT_RD || how == SHUT_WR || how == SHUT_RDWR))
        return EINVAL;

    if (how == SHUT_RD || how == SHUT_RDWR)
        sorflush(so);
    if (how == SHUT_WR || how == SHUT_RDWR)
        return (*pr->pr_usrreq)(so, PRU_SHUTDOWN, NULL, NULL, NULL);
    return 0;
}

/* Subroutine sohasoutofband - Address 0x00005194 */
void sohasoutofband(struct socket *so)
{
    _sce_pspnet_selwakeup(&so->so_rcv.sb_sel);
}

/* Subroutine soo_ioctl - Address 0x000051B0 */
s32 soo_ioctl(struct socket *so, u32 com, void *data)
{
    if (IOCGROUP(com) == 'i')
        return _sce_pspnet_ifioctl(so, com, data, 1);
    if (IOCGROUP(com) == 'r')
        return rtioctl(com, data);
    return (*so->so_proto->pr_usrreq)(so, PRU_CONTROL, (struct mbuf *)com, data, NULL);
}
