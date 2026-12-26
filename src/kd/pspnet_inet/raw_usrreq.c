/*	$NetBSD: raw_usrreq.c,v 1.15 2000/03/30 09:45:40 augustss Exp $	*/

/*
 * Copyright (c) 1980, 1986, 1993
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
 *	@(#)raw_usrreq.c	8.1 (Berkeley) 6/10/93
 */

/*
 * This is NetBSD 1.5's sys/net/raw_usrreq.c as Sony ships it in pspnet_inet.prx 6.60. Sony's changes:
 * - PRU_ATTACH needs no privilege (there is no struct proc).
 * - An unknown request is ignored instead of a panic().
 */

#include "inet_int.h"

#include "domain.h"
#include "protosw.h"
#include "raw_cb.h"
#include "socket.h"
#include "socketvar.h"

#define equal(a1, a2)   (sceNetBcmp((a1), (a2), (a1)->sa_len) == 0)

struct rawcbhead rawcb;

/*
 * Initialize raw connection block q.
 */
/* Subroutine raw_init - Address 0x0000F8FC */
void raw_init(void)
{
    LIST_INIT(&rawcb);
}

/*
 * Raw protocol input routine.  Find the socket
 * associated with the packet(s) and move them over.  If
 * nothing exists for this packet, drop it.
 */
/* Subroutine raw_input - Address 0x0000F4FC */
void raw_input(struct mbuf *m0, ...)
{
    struct rawcb *rp;
    struct mbuf *m = m0;
    s32 sockets = 0;
    struct socket *last;
    va_list ap;
    struct sockproto *proto;
    struct sockaddr *src, *dst;

    va_start(ap, m0);
    proto = va_arg(ap, struct sockproto *);
    src = va_arg(ap, struct sockaddr *);
    dst = va_arg(ap, struct sockaddr *);
    va_end(ap);

    last = NULL;
    for (rp = LIST_FIRST(&rawcb); rp != NULL; rp = LIST_NEXT(rp, rcb_list)) {
        if (rp->rcb_proto.sp_family != proto->sp_family)
            continue;
        if (rp->rcb_proto.sp_protocol && rp->rcb_proto.sp_protocol != proto->sp_protocol)
            continue;
        /*
         * We assume the lower level routines have
         * placed the address in a canonical format
         * suitable for a structure comparison.
         *
         * Note that if the lengths are not the same
         * the comparison will fail at the first byte.
         */
        if (rp->rcb_laddr && !equal(rp->rcb_laddr, dst))
            continue;
        if (rp->rcb_faddr && !equal(rp->rcb_faddr, src))
            continue;
        if (last) {
            struct mbuf *n;
            if ((n = sceNetMCopym(m, 0, (s32)M_COPYALL, M_DONTWAIT)) != NULL) {
                if (sbappendaddr(&last->so_rcv, src, n, NULL) == 0)
                    /* should notify about lost packet */
                    sceNetMFreem(n);
                else {
                    sorwakeup(last);
                    sockets++;
                }
            }
        }
        last = rp->rcb_socket;
    }
    if (last) {
        if (sbappendaddr(&last->so_rcv, src, m, NULL) == 0)
            sceNetMFreem(m);
        else {
            sorwakeup(last);
            sockets++;
        }
    } else
        sceNetMFreem(m);
}

/* Subroutine raw_ctlinput - Address 0x0000F908 */
void *raw_ctlinput(s32 cmd, struct sockaddr *arg __attribute__((unused)), void *d __attribute__((unused)))
{
    if (cmd < 0 || cmd > PRC_NCMDS)
        return NULL;
    return NULL;
    /* INCOMPLETE */
}

static void raw_setsockaddr(struct rawcb *rp, struct mbuf *nam)
{
    nam->m_len = rp->rcb_laddr->sa_len;
    sceNetBcopy(rp->rcb_laddr, mtod(nam, char *), (u32)nam->m_len);
}

static void raw_setpeeraddr(struct rawcb *rp, struct mbuf *nam)
{
    nam->m_len = rp->rcb_faddr->sa_len;
    sceNetBcopy(rp->rcb_faddr, mtod(nam, char *), (u32)nam->m_len);
}

/* Subroutine raw_usrreq - Address 0x0000F6D4 */
s32 raw_usrreq(struct socket *so, s32 req, struct mbuf *m, struct mbuf *nam, struct mbuf *control)
{
    struct rawcb *rp;
    s32 s;
    s32 error = 0;

    if (req == PRU_CONTROL)
        return EOPNOTSUPP;

    s = _sce_pspnet_spllock();
    rp = sotorawcb(so);
    if (rp == NULL && req != PRU_ATTACH) {
        error = EINVAL;
        goto release;
    }

    switch (req) {
    /*
     * Allocate a raw control block and fill in the
     * necessary info to allow packets to be routed to
     * the appropriate raw interface routine.
     */
    case PRU_ATTACH:
        error = raw_attach(so, (s32)nam);
        break;

    /*
     * Destroy state just before socket deallocation.
     * Flush data or not depending on the options.
     */
    case PRU_DETACH:
        raw_detach(rp);
        break;

    /*
     * If a socket isn't bound to a single address,
     * the raw input routine will hand it anything
     * within that protocol family (assuming there's
     * nothing else around it should go to).
     */
    case PRU_BIND:
    case PRU_LISTEN:
    case PRU_CONNECT:
    case PRU_CONNECT2:
        error = EOPNOTSUPP;
        break;

    case PRU_DISCONNECT:
        soisdisconnected(so);
        raw_disconnect(rp);
        break;

    /*
     * Mark the connection as being incapable of further input.
     */
    case PRU_SHUTDOWN:
        socantsendmore(so);
        break;

    case PRU_RCVD:
        error = EOPNOTSUPP;
        break;

    /*
     * Ship a packet out.  The appropriate raw output
     * routine handles any massaging necessary.
     */
    case PRU_SEND:
        if (control && control->m_len) {
            sceNetMFreem(control);
            sceNetMFreem(m);
            error = EINVAL;
            break;
        }
        if (nam) {
            if ((so->so_state & SS_ISCONNECTED) != 0) {
                error = EISCONN;
                goto die;
            }
            error = (*so->so_proto->pr_usrreq)(so, PRU_CONNECT, NULL, nam, NULL);
            if (error) {
die:
                sceNetMFreem(m);
                break;
            }
        } else {
            if ((so->so_state & SS_ISCONNECTED) == 0) {
                error = ENOTCONN;
                goto die;
            }
        }
        error = (*so->so_proto->pr_output)(m, so);
        if (nam)
            raw_disconnect(rp);
        break;

    case PRU_SENSE:
        /*
         * stat: don't bother with a blocksize.
         */
        return 0;

    /*
     * Not supported.
     */
    case PRU_RCVOOB:
        error = EOPNOTSUPP;
        break;

    case PRU_SENDOOB:
        sceNetMFreem(control);
        sceNetMFreem(m);
        error = EOPNOTSUPP;
        break;

    case PRU_SOCKADDR:
        if (rp->rcb_laddr == NULL) {
            error = EINVAL;
            break;
        }
        raw_setsockaddr(rp, nam);
        break;

    case PRU_PEERADDR:
        if (rp->rcb_faddr == NULL) {
            error = ENOTCONN;
            break;
        }
        raw_setpeeraddr(rp, nam);
        break;
    }

release:
    _sce_pspnet_splunlock(s);
    return error;
}
