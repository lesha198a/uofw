/*	$NetBSD: raw_ip.c,v 1.53.4.2 2001/04/06 00:25:38 he Exp $	*/

/*
 * Copyright (C) 1995, 1996, 1997, and 1998 WIDE Project.
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the project nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE PROJECT AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE PROJECT OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

/*
 * Copyright (c) 1982, 1986, 1988, 1993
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
 *	@(#)raw_ip.c	8.7 (Berkeley) 5/15/95
 */

/*
 * This is NetBSD 1.5's sys/netinet/raw_ip.c as Sony ships it in pspnet_inet.prx 6.60, changed as follows:
 *  - rip_init() sets the buffer sizes, so that the module can be initialized again,
 *  - attaching needs no privileges,
 *  - PRU_ABORT disconnects and detaches,
 *  - the interface list comes from pspnet.prx.
 */

#include "inet_int.h"

#include "queue.h"
#include "socket.h"
#include "protosw.h"
#include "socketvar.h"
#include "if.h"
#include "route.h"
#include "in.h"
#include "in_var.h"
#include "ip.h"
#include "ip_var.h"
#include "in_pcb.h"
#include "ip_icmp.h"

struct inpcbtable rawcbtable;

static inline s32 rip_bind(struct inpcb *, struct mbuf *) __attribute__((always_inline));
static inline s32 rip_connect(struct inpcb *, struct mbuf *) __attribute__((always_inline));
static inline void rip_disconnect(struct inpcb *) __attribute__((always_inline));

u32 rip_sendspace;
u32 rip_recvspace;

/*
 * Nominal space allocated to a raw ip socket.
 */
#define RIPSNDQ 8192
#define RIPRCVQ 8192

/* NetBSD passes the malloc type of socket options to m_get() in rip_ctloutput(), not MT_SOOPTS. */
#define M_SOOPTS 10

/*
 * Raw interface to IP protocol.
 */

/*
 * Initialize raw connection block q.
 */
/* Subroutine rip_init - Address 0x0001C590 */
void rip_init(void)
{
    rip_sendspace = RIPSNDQ;
    rip_recvspace = RIPRCVQ;
    in_pcbinit(&rawcbtable, 1, 1);
}

/*
 * Setup generic address and protocol structures
 * for raw_input routine, then pass them along with
 * mbuf chain.
 */
/* Subroutine rip_input - Address 0x0001BACC */
void rip_input(struct mbuf *m, ...)
{
    s32 proto;
    struct ip *ip = mtod(m, struct ip *);
    struct inpcb *inp;
    struct inpcb *last = 0;
    struct mbuf *opts = 0;
    struct sockaddr_in ripsrc;
    va_list ap;

    va_start(ap, m);
    va_arg(ap, s32); /* offset */
    proto = va_arg(ap, s32);
    va_end(ap);

    ripsrc.sin_family = AF_INET;
    ripsrc.sin_len = sizeof(struct sockaddr_in);
    ripsrc.sin_addr = ip->ip_src;
    ripsrc.sin_port = 0;
    sceNetBzero(ripsrc.sin_zero, sizeof(ripsrc.sin_zero));

    /*
     * XXX Compatibility: programs using raw IP expect ip_len
     * XXX to have the header length subtracted.
     */
    ip->ip_len -= ip->ip_hl << 2;

    for (inp = rawcbtable.inpt_queue.cqh_first; inp != (struct inpcb *)&rawcbtable.inpt_queue;
        inp = inp->inp_queue.cqe_next) {
        if (inp->inp_ip.ip_p && inp->inp_ip.ip_p != proto)
            continue;
        if (!in_nullhost(inp->inp_laddr) && !in_hosteq(inp->inp_laddr, ip->ip_dst))
            continue;
        if (!in_nullhost(inp->inp_faddr) && !in_hosteq(inp->inp_faddr, ip->ip_src))
            continue;
        if (last) {
            struct mbuf *n;

            if ((n = sceNetMCopym(m, 0, (s32)M_COPYALL, M_DONTWAIT)) != NULL) {
                if (last->inp_flags & INP_CONTROLOPTS || last->inp_socket->so_options & SO_TIMESTAMP)
                    ip_savecontrol(last, &opts, ip, n);
                if (sbappendaddr(&last->inp_socket->so_rcv, sintosa(&ripsrc), n, opts) == 0) {
                    /* should notify about lost packet */
                    sceNetMFreem(n);
                    if (opts)
                        sceNetMFreem(opts);
                } else
                    sorwakeup(last->inp_socket);
                opts = NULL;
            }
        }
        last = inp;
    }
    if (last) {
        if (last->inp_flags & INP_CONTROLOPTS || last->inp_socket->so_options & SO_TIMESTAMP)
            ip_savecontrol(last, &opts, ip, m);
        if (sbappendaddr(&last->inp_socket->so_rcv, sintosa(&ripsrc), m, opts) == 0) {
            sceNetMFreem(m);
            if (opts)
                sceNetMFreem(opts);
        } else
            sorwakeup(last->inp_socket);
    } else {
        if (inetsw[ip_protox[ip->ip_p]].pr_input == rip_input) {
            icmp_error(m, ICMP_UNREACH, ICMP_UNREACH_PROTOCOL, 0, 0);
            ipstat.ips_noproto++;
            ipstat.ips_delivered--;
        } else
            sceNetMFreem(m);
    }
    return;
}

/*
 * Generate IP header and pass packet to ip_output.
 * Tack on options user may have setup with control call.
 */
/* Subroutine rip_output - Address 0x0001BE38 */
s32 rip_output(struct mbuf *m, ...)
{
    struct inpcb *inp;
    struct ip *ip;
    struct mbuf *opts;
    s32 flags;
    va_list ap;

    va_start(ap, m);
    inp = va_arg(ap, struct inpcb *);
    va_end(ap);

    flags = (inp->inp_socket->so_options & SO_DONTROUTE) | IP_ALLOWBROADCAST | IP_RETURNMTU;

    /*
     * If the user handed us a complete IP packet, use it.
     * Otherwise, allocate an mbuf for a header and fill it in.
     */
    if ((inp->inp_flags & INP_HDRINCL) == 0) {
        if ((m->m_pkthdr.len + sizeof(struct ip)) > IP_MAXPACKET) {
            sceNetMFreem(m);
            return EMSGSIZE;
        }
        M_PREPEND(m, sizeof(struct ip), M_WAIT);
        ip = mtod(m, struct ip *);
        ip->ip_tos = 0;
        ip->ip_off = 0;
        ip->ip_p = inp->inp_ip.ip_p;
        ip->ip_len = m->m_pkthdr.len;
        ip->ip_src = inp->inp_laddr;
        ip->ip_dst = inp->inp_faddr;
        ip->ip_ttl = MAXTTL;
        opts = inp->inp_options;
    } else {
        if (m->m_pkthdr.len > IP_MAXPACKET) {
            sceNetMFreem(m);
            return EMSGSIZE;
        }
        ip = mtod(m, struct ip *);
        if (m->m_pkthdr.len != ip->ip_len) {
            sceNetMFreem(m);
            return EINVAL;
        }
        if (ip->ip_id == 0)
            ip->ip_id = htons(ip_id++);
        opts = NULL;
        /* XXX prevent ip_output from overwriting header fields */
        flags |= IP_RAWOUTPUT;
        ipstat.ips_rawout++;
    }
    return ip_output(m, opts, &inp->inp_route, flags, inp->inp_moptions, &inp->inp_errormtu);
}

/*
 * Raw IP socket option processing.
 */
/* Subroutine rip_ctloutput - Address 0x0001C064 */
s32 rip_ctloutput(s32 op, struct socket *so, s32 level, s32 optname, struct mbuf **m)
{
    struct inpcb *inp = sotoinpcb(so);
    s32 error = 0;

    if (level != IPPROTO_IP) {
        error = ENOPROTOOPT;
        if (op == PRCO_SETOPT && *m != 0)
            sceNetMFree(*m);
    } else
        switch (op) {
        case PRCO_SETOPT:
            switch (optname) {
            case IP_HDRINCL:
                if (*m == 0 || (*m)->m_len < (s32)sizeof(s32))
                    error = EINVAL;
                else {
                    if (*mtod(*m, s32 *))
                        inp->inp_flags |= INP_HDRINCL;
                    else
                        inp->inp_flags &= ~INP_HDRINCL;
                }
                if (*m != 0)
                    sceNetMFree(*m);
                break;

            default:
                error = ip_ctloutput(op, so, level, optname, m);
                break;
            }
            break;

        case PRCO_GETOPT:
            switch (optname) {
            case IP_HDRINCL:
                *m = sceNetMGet(M_WAIT, M_SOOPTS);
                if (*m == NULL) {
                    error = ENOBUFS;
                    break;
                }
                (*m)->m_len = sizeof(s32);
                *mtod(*m, s32 *) = inp->inp_flags & INP_HDRINCL ? 1 : 0;
                break;

            default:
                error = ip_ctloutput(op, so, level, optname, m);
                break;
            }
            break;
        }
    return error;
}

static s32 rip_bind(struct inpcb *inp, struct mbuf *nam)
{
    struct sockaddr_in *addr = mtod(nam, struct sockaddr_in *);
    struct ifnet_head ifnet;

    _sce_pspnet_get_if_core_variables(NULL, NULL, NULL, &ifnet);
    if (nam->m_len != sizeof(*addr))
        return EINVAL;
    if (ifnet.tqh_first == 0)
        return EADDRNOTAVAIL;
    if (addr->sin_family != AF_INET && addr->sin_family != AF_IMPLINK)
        return EAFNOSUPPORT;
    if (!in_nullhost(addr->sin_addr) && ifa_ifwithaddr(sintosa(addr)) == 0)
        return EADDRNOTAVAIL;
    inp->inp_laddr = addr->sin_addr;
    return 0;
}

static s32 rip_connect(struct inpcb *inp, struct mbuf *nam)
{
    struct sockaddr_in *addr = mtod(nam, struct sockaddr_in *);
    struct ifnet_head ifnet;

    _sce_pspnet_get_if_core_variables(NULL, NULL, NULL, &ifnet);
    if (nam->m_len != sizeof(*addr))
        return EINVAL;
    if (ifnet.tqh_first == 0)
        return EADDRNOTAVAIL;
    if (addr->sin_family != AF_INET && addr->sin_family != AF_IMPLINK)
        return EAFNOSUPPORT;
    inp->inp_faddr = addr->sin_addr;
    return 0;
}

static void rip_disconnect(struct inpcb *inp)
{
    inp->inp_faddr = zeroin_addr;
}

/*ARGSUSED*/
/* Subroutine rip_usrreq - Address 0x0001C180 */
s32 rip_usrreq(struct socket *so, s32 req, struct mbuf *m, struct mbuf *nam, struct mbuf *control)
{
    struct inpcb *inp;
    s32 s;
    s32 error = 0;

    if (req == PRU_CONTROL)
        return in_control(so, (s32)m, (char *)nam, (struct ifnet *)control);

    if (req == PRU_PURGEIF) {
        in_purgeif((struct ifnet *)control);
        in_pcbpurgeif(&rawcbtable, (struct ifnet *)control);
        return 0;
    }

    s = _sce_pspnet_spllock();
    inp = sotoinpcb(so);
    if (inp == 0 && req != PRU_ATTACH) {
        error = EINVAL;
        goto release;
    }

    switch (req) {
    case PRU_ATTACH:
        if (inp != 0) {
            error = EISCONN;
            break;
        }
        if (so->so_snd.sb_hiwat == 0 || so->so_rcv.sb_hiwat == 0) {
            error = soreserve(so, rip_sendspace, rip_recvspace);
            if (error)
                break;
        }
        error = in_pcballoc(so, &rawcbtable);
        if (error)
            break;
        inp = sotoinpcb(so);
        inp->inp_ip.ip_p = (s32)nam;
        break;

    case PRU_DETACH:
        in_pcbdetach(inp);
        break;

    case PRU_BIND:
        error = rip_bind(inp, nam);
        break;

    case PRU_LISTEN:
        error = EOPNOTSUPP;
        break;

    case PRU_CONNECT:
        error = rip_connect(inp, nam);
        if (error)
            break;
        soisconnected(so);
        break;

    case PRU_CONNECT2:
        error = EOPNOTSUPP;
        break;

    case PRU_DISCONNECT:
        soisdisconnected(so);
        rip_disconnect(inp);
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
        {
            if (nam) {
                if ((so->so_state & SS_ISCONNECTED) != 0) {
                    error = EISCONN;
                    goto die;
                }
                error = rip_connect(inp, nam);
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
            error = rip_output(m, inp);
            if (nam)
                rip_disconnect(inp);
        }
        break;

    case PRU_ABORT:
        soisdisconnected(so);
        in_pcbdetach(inp);
        break;

    case PRU_SENSE:
        /*
         * stat: don't bother with a blocksize.
         */
        _sce_pspnet_splunlock(s);
        return 0;

    case PRU_RCVOOB:
        error = EOPNOTSUPP;
        break;

    case PRU_SENDOOB:
        sceNetMFreem(control);
        sceNetMFreem(m);
        error = EOPNOTSUPP;
        break;

    case PRU_SOCKADDR:
        in_setsockaddr(inp, nam);
        break;

    case PRU_PEERADDR:
        in_setpeeraddr(inp, nam);
        break;

    default:
        panic();
    }

release:
    _sce_pspnet_splunlock(s);
    return error;
}
