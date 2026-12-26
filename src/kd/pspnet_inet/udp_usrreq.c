/*	$NetBSD: udp_usrreq.c,v 1.66.4.6 2004/04/12 04:58:25 jmc Exp $	*/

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
 * Copyright (c) 1982, 1986, 1988, 1990, 1993, 1995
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
 *	@(#)udp_usrreq.c	8.6 (Berkeley) 5/23/95
 */

/*
 * This is NetBSD 1.5's sys/netinet/udp_usrreq.c as Sony ships it in pspnet_inet.prx 6.60, changed as follows:
 *  - udp_input() hands the datagrams to UDPP2P (udpp2p_input() and udpp2p_tcp_input()) first,
 *  - PRU_ABORT disconnects and detaches,
 *  - udp_init() sets the variables and clears the statistics, so that the module can be initialized again,
 *  - the statistics are read with sysctl (UDPCTL_STATS).
 */

#include "inet_int.h"

#include "queue.h"
#include "socket.h"
#include "protosw.h"
#include "socketvar.h"
#include "domain.h"
#include "if.h"
#include "route.h"
#include "in.h"
#include "in_var.h"
#include "ip.h"
#include "ip_var.h"
#include "in_pcb.h"
#include "ip_icmp.h"
#include "udp.h"
#include "udp_var.h"
#include "udpp2p.h"
#include "sysctl.h"

/*
 * UDP protocol implementation.
 * Per RFC 768, August, 1980.
 */
s32 udpcksum = 1;

struct inpcbtable udbtable;
struct udpstat udpstat;

static void udp4_sendup(struct mbuf *, s32, struct sockaddr *, struct socket *);
static s32 udp4_realinput(struct sockaddr_in *, struct sockaddr_in *, struct mbuf *, s32);
static void udp_notify(struct inpcb *, s32);

#define UDBHASHSIZE 128
s32 udbhashsize = UDBHASHSIZE;

s32 udp_sendspace = 9216; /* really max datagram size */
s32 udp_recvspace = 40 * (1024 + sizeof(struct sockaddr_in)); /* 40 1K datagrams */

/* Subroutine udp_init - Address 0x0001D094 */
void udp_init(void)
{
    udp_sendspace = 9216;
    udp_recvspace = 40 * (1024 + sizeof(struct sockaddr_in));
    udpcksum = 1;
    sceKernelMemset(&udpstat, 0, sizeof(udpstat));
    in_pcbinit(&udbtable, udbhashsize, udbhashsize);
}

/* Subroutine udp_input - Address 0x0001C5CC */
void udp_input(struct mbuf *m, ...)
{
    va_list ap;
    struct sockaddr_in src, dst;
    struct ip *ip;
    struct udphdr *uh;
    s32 iphlen;
    s32 len;
    s32 n;

    va_start(ap, m);
    iphlen = va_arg(ap, s32);
    va_arg(ap, s32); /* protocol */
    va_end(ap);

    udpstat.udps_ipackets++;

    /*
     * Strip IP options, if any; should skip this,
     * make available to user, and use on returned packets,
     * but we don't yet have a way to check the checksum
     * with options still present.
     */
    if (iphlen > (s32)sizeof(struct ip)) {
        ip_stripoptions(m, (struct mbuf *)0);
        iphlen = sizeof(struct ip);
    }

    /*
     * Get IP and UDP header together in first mbuf.
     */
    ip = mtod(m, struct ip *);
    if (m->m_len < iphlen + (s32)sizeof(struct udphdr)) {
        if ((m = sceNetMPullup(m, iphlen + sizeof(struct udphdr))) == 0) {
            udpstat.udps_hdrops++;
            return;
        }
        ip = mtod(m, struct ip *);
    }
    uh = (struct udphdr *)((char *)ip + iphlen);

    /* destination port of 0 is illegal, based on RFC768. */
    if (uh->uh_dport == 0)
        goto bad;

    /*
     * Make mbuf data length reflect UDP length.
     * If not enough data to reflect UDP length, drop.
     */
    len = ntohs((u16)uh->uh_ulen);
    if (ip->ip_len != iphlen + len) {
        if (ip->ip_len < iphlen + len || len < (s32)sizeof(struct udphdr)) {
            udpstat.udps_badlen++;
            goto bad;
        }
        sceNetMAdj(m, iphlen + len - ip->ip_len);
    }

    /*
     * Checksum extended UDP header and data.
     */
    if (uh->uh_sum) {
        if (in4_cksum(m, IPPROTO_UDP, iphlen, len) != 0) {
            udpstat.udps_badsum++;
            sceNetMFreem(m);
            return;
        }
    }

    /* construct source and dst sockaddrs. */
    sceNetBzero(&src, sizeof(src));
    src.sin_family = AF_INET;
    src.sin_len = sizeof(struct sockaddr_in);
    sceNetBcopy(&ip->ip_src, &src.sin_addr, sizeof(src.sin_addr));
    src.sin_port = uh->uh_sport;
    sceNetBzero(&dst, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_len = sizeof(struct sockaddr_in);
    sceNetBcopy(&ip->ip_dst, &dst.sin_addr, sizeof(dst.sin_addr));
    dst.sin_port = uh->uh_dport;

    if (udpp2p_input(&src, &dst, m, iphlen) != 0)
        goto bad;
    if (udpp2p_tcp_input(&src, &dst, m, iphlen) != 0)
        goto bad;

    n = udp4_realinput(&src, &dst, m, iphlen);

    if (n == 0) {
        if (m->m_flags & (M_BCAST | M_MCAST)) {
            udpstat.udps_noportbcast++;
            goto bad;
        }
        udpstat.udps_noport++;
        icmp_error(m, ICMP_UNREACH, ICMP_UNREACH_PORT, 0, 0);
        m = NULL;
    }

bad:
    if (m)
        sceNetMFreem(m);
}

/* Subroutine udp4_sendup - Address 0x0001D2D4 */
static void udp4_sendup(struct mbuf *m, s32 off, struct sockaddr *src, struct socket *so)
{
    struct mbuf *opts = NULL;
    struct mbuf *n;
    struct inpcb *inp = NULL;

    if (!so)
        return;
    switch (so->so_proto->pr_domain->dom_family) {
    case AF_INET:
        inp = sotoinpcb(so);
        break;
    default:
        return;
    }

    if ((n = sceNetMCopym(m, 0, M_COPYALL, M_DONTWAIT)) != NULL) {
        if (inp && (inp->inp_flags & INP_CONTROLOPTS || so->so_options & SO_TIMESTAMP)) {
            struct ip *ip = mtod(n, struct ip *);
            ip_savecontrol(inp, &opts, ip, n);
        }

        sceNetMAdj(n, off);
        if (sbappendaddr(&so->so_rcv, src, n, opts) == 0) {
            sceNetMFreem(n);
            if (opts)
                sceNetMFreem(opts);
        } else
            sorwakeup(so);
    }
}

/* Subroutine udp4_realinput - Address 0x0001C900 */
static s32 udp4_realinput(struct sockaddr_in *src, struct sockaddr_in *dst, struct mbuf *m, s32 off)
{
    u16 *sport, *dport;
    s32 rcvcnt;
    struct in_addr *src4, *dst4;
    struct inpcb *inp;

    rcvcnt = 0;
    off += sizeof(struct udphdr); /* now, offset of payload */

    if (src->sin_family != AF_INET || dst->sin_family != AF_INET)
        goto bad;

    src4 = &src->sin_addr;
    sport = &src->sin_port;
    dst4 = &dst->sin_addr;
    dport = &dst->sin_port;

    if (IN_MULTICAST(dst4->s_addr) || in_broadcast(*dst4, m->m_pkthdr.rcvif)) {
        /*
         * Deliver a multicast or broadcast datagram to *all* sockets
         * for which the local and remote addresses and ports match
         * those of the incoming datagram.  This allows more than
         * one process to receive multi/broadcasts on the same port.
         * (This really ought to be done for unicast datagrams as
         * well, but that would cause problems with existing
         * applications that open both address-specific sockets and
         * a wildcard socket listening to the same port -- they would
         * end up receiving duplicates of every unicast datagram.
         * Those applications open the multiple sockets to overcome an
         * inadequacy of the UDP socket interface, but for backwards
         * compatibility we avoid the problem here rather than
         * fixing the interface.  Maybe 4.5BSD will remedy this?)
         */

        /*
         * KAME note: usually we drop udpiphdr from mbuf here.
         * we need udpiphdr for iPsec processing so we do that later.
         */
        /*
         * Locate pcb(s) for datagram.
         */
        for (inp = udbtable.inpt_queue.cqh_first; inp != (struct inpcb *)&udbtable.inpt_queue;
            inp = inp->inp_queue.cqe_next) {
            if (inp->inp_lport != *dport)
                continue;
            if (!in_nullhost(inp->inp_laddr)) {
                if (!in_hosteq(inp->inp_laddr, *dst4))
                    continue;
            }
            if (!in_nullhost(inp->inp_faddr)) {
                if (!in_hosteq(inp->inp_faddr, *src4) || inp->inp_fport != *sport)
                    continue;
            }

            udp4_sendup(m, off, (struct sockaddr *)src, inp->inp_socket);
            rcvcnt++;

            /*
             * Don't look for additional matches if this one does
             * not have either the SO_REUSEPORT or SO_REUSEADDR
             * socket options set.  This heuristic avoids searching
             * through all pcbs in the common case of a non-shared
             * port.  It assumes that an application will never
             * clear these options after setting them.
             */
            if ((inp->inp_socket->so_options & (SO_REUSEPORT | SO_REUSEADDR)) == 0)
                break;
        }

    } else {
        /*
         * Locate pcb for datagram.
         */
        inp = in_pcblookup_connect(&udbtable, *src4, *sport, *dst4, *dport);
        if (inp == 0) {
            ++udpstat.udps_pcbhashmiss;
            inp = in_pcblookup_bind(&udbtable, *dst4, *dport);
            if (inp == 0) {
                return rcvcnt;
            }
        }

        udp4_sendup(m, off, (struct sockaddr *)src, inp->inp_socket);
        rcvcnt++;
    }

bad:
    return rcvcnt;
}

/*
 * Notify a udp user of an asynchronous error;
 * just wake up so that he can collect error status.
 */
/* Subroutine udp_notify - Address 0x0001D408 */
static void udp_notify(struct inpcb *inp, s32 errno)
{
    inp->inp_socket->so_error = errno;
    sorwakeup(inp->inp_socket);
    sowwakeup(inp->inp_socket);
}

/* Subroutine udp_ctlinput - Address 0x0001D0F8 */
void *udp_ctlinput(s32 cmd, struct sockaddr *sa, void *v)
{
    struct ip *ip = v;
    struct udphdr *uh;
    void (*notify)(struct inpcb *, s32) = udp_notify;
    s32 errno;

    if (sa->sa_family != AF_INET || sa->sa_len != sizeof(struct sockaddr_in))
        return NULL;
    if ((u32)cmd >= PRC_NCMDS)
        return NULL;
    errno = inetctlerrmap[cmd];
    if (PRC_IS_REDIRECT(cmd))
        notify = in_rtchange, ip = 0;
    else if (cmd == PRC_HOSTDEAD)
        ip = 0;
    else if (errno == 0)
        return NULL;
    if (ip) {
        uh = (struct udphdr *)((char *)ip + (ip->ip_hl << 2));
        in_pcbnotify(&udbtable, satosin(sa)->sin_addr, uh->uh_dport, ip->ip_src, uh->uh_sport, errno, notify);

        /* XXX mapped address case */
    } else
        in_pcbnotifyall(&udbtable, satosin(sa)->sin_addr, errno, notify);
    return NULL;
}

/* Subroutine udp_output - Address 0x0001CB24 */
s32 udp_output(struct mbuf *m, ...)
{
    struct inpcb *inp;
    struct udpiphdr *ui;
    s32 len = m->m_pkthdr.len;
    s32 error = 0;
    va_list ap;

    va_start(ap, m);
    inp = va_arg(ap, struct inpcb *);
    va_end(ap);

    /*
     * Calculate data length and get a mbuf
     * for UDP and IP headers.
     */
    M_PREPEND(m, sizeof(struct udpiphdr), M_DONTWAIT);
    if (m == 0) {
        error = ENOBUFS;
        goto release;
    }

    /*
     * Compute the packet length of the IP header, and
     * punt if the length looks bogus.
     */
    if ((len + sizeof(struct udpiphdr)) > IP_MAXPACKET) {
        error = EMSGSIZE;
        goto release;
    }

    /*
     * Fill in mbuf with extended UDP header
     * and addresses and length put into network format.
     */
    ui = mtod(m, struct udpiphdr *);
    sceNetBzero(ui->ui_x1, sizeof ui->ui_x1);
    ui->ui_pr = IPPROTO_UDP;
    ui->ui_len = htons((u16)(len + sizeof(struct udphdr)));
    ui->ui_src = inp->inp_laddr;
    ui->ui_dst = inp->inp_faddr;
    ui->ui_sport = inp->inp_lport;
    ui->ui_dport = inp->inp_fport;
    ui->ui_ulen = ui->ui_len;

    /*
     * Stuff checksum and output datagram.
     */
    ui->ui_sum = 0;
    if (udpcksum) {
        if ((ui->ui_sum = in_cksum(m, sizeof(struct udpiphdr) + len)) == 0)
            ui->ui_sum = 0xffff;
    }
    ((struct ip *)ui)->ip_len = sizeof(struct udpiphdr) + len;
    ((struct ip *)ui)->ip_ttl = inp->inp_ip.ip_ttl; /* XXX */
    ((struct ip *)ui)->ip_tos = inp->inp_ip.ip_tos; /* XXX */
    udpstat.udps_opackets++;

    return ip_output(m, inp->inp_options, &inp->inp_route, inp->inp_socket->so_options & (SO_DONTROUTE | SO_BROADCAST),
        inp->inp_moptions);

release:
    sceNetMFreem(m);
    return error;
}

/*ARGSUSED*/
/* Subroutine udp_usrreq - Address 0x0001CD68 */
s32 udp_usrreq(struct socket *so, s32 req, struct mbuf *m, struct mbuf *nam, struct mbuf *control)
{
    struct inpcb *inp;
    s32 s;
    s32 error = 0;

    if (req == PRU_CONTROL)
        return in_control(so, (s32)m, (char *)nam, (struct ifnet *)control);

    if (req == PRU_PURGEIF) {
        in_purgeif((struct ifnet *)control);
        in_pcbpurgeif(&udbtable, (struct ifnet *)control);
        return 0;
    }

    s = _sce_pspnet_spllock();
    inp = sotoinpcb(so);
    if (inp == 0 && req != PRU_ATTACH) {
        error = EINVAL;
        goto release;
    }

    /*
     * Note: need to block udp_input while changing
     * the udp pcb queue and/or pcb addresses.
     */
    switch (req) {
    case PRU_ATTACH:
        if (inp != 0) {
            error = EISCONN;
            break;
        }
        if (so->so_snd.sb_hiwat == 0 || so->so_rcv.sb_hiwat == 0) {
            error = soreserve(so, udp_sendspace, udp_recvspace);
            if (error)
                break;
        }
        error = in_pcballoc(so, &udbtable);
        if (error)
            break;
        inp = sotoinpcb(so);
        inp->inp_ip.ip_ttl = ip_defttl;
        break;

    case PRU_DETACH:
        in_pcbdetach(inp);
        break;

    case PRU_BIND:
        error = in_pcbbind(inp, nam);
        break;

    case PRU_LISTEN:
        error = EOPNOTSUPP;
        break;

    case PRU_CONNECT:
        error = in_pcbconnect(inp, nam);
        if (error)
            break;
        soisconnected(so);
        break;

    case PRU_CONNECT2:
        error = EOPNOTSUPP;
        break;

    case PRU_DISCONNECT:
        so->so_state &= ~SS_ISCONNECTED; /* XXX */
        in_pcbdisconnect(inp);
        inp->inp_laddr = zeroin_addr; /* XXX */
        in_pcbstate(inp, INP_BOUND); /* XXX */
        break;

    case PRU_SHUTDOWN:
        socantsendmore(so);
        break;

    case PRU_RCVD:
        error = EOPNOTSUPP;
        break;

    case PRU_SEND:
        if (control && control->m_len) {
            sceNetMFreem(control);
            sceNetMFreem(m);
            error = EINVAL;
            break;
        }
        {
            struct in_addr laddr; /* XXX */

            if (nam) {
                laddr = inp->inp_laddr; /* XXX */
                if ((so->so_state & SS_ISCONNECTED) != 0) {
                    error = EISCONN;
                    goto die;
                }
                error = in_pcbconnect(inp, nam);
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
            error = udp_output(m, inp);
            if (nam) {
                in_pcbdisconnect(inp);
                inp->inp_laddr = laddr; /* XXX */
                in_pcbstate(inp, INP_BOUND); /* XXX */
            }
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

/*
 * Sysctl for udp variables.
 */
/* Subroutine udp_sysctl - Address 0x0001D200 */
s32 udp_sysctl(s32 *name, u32 namelen, void *oldp, u32 *oldlenp, void *newp, u32 newlen)
{
    /* All sysctl names at this level are terminal. */
    if (namelen != 1)
        return ENOTDIR;

    switch (name[0]) {
    case UDPCTL_CHECKSUM:
        return sysctl_int(oldp, oldlenp, newp, newlen, &udpcksum);
    case UDPCTL_SENDSPACE:
        return sysctl_int(oldp, oldlenp, newp, newlen, &udp_sendspace);
    case UDPCTL_RECVSPACE:
        return sysctl_int(oldp, oldlenp, newp, newlen, &udp_recvspace);
    case UDPCTL_STATS:
        return sysctl_rdstruct(oldp, oldlenp, newp, &udpstat, sizeof(udpstat));
    default:
        return ENOPROTOOPT;
    }
    /* NOTREACHED */
}
