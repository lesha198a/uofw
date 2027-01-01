/*	$NetBSD: tcp_subr.c,v 1.91.4.5 2003/09/09 11:07:06 msaitoh Exp $	*/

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

/*-
 * Copyright (c) 1997, 1998 The NetBSD Foundation, Inc.
 * All rights reserved.
 *
 * This code is derived from software contributed to The NetBSD Foundation
 * by Jason R. Thorpe and Kevin M. Lahey of the Numerical Aerospace Simulation
 * Facility, NASA Ames Research Center.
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
 *	This product includes software developed by the NetBSD
 *	Foundation, Inc. and its contributors.
 * 4. Neither the name of The NetBSD Foundation nor the names of its
 *    contributors may be used to endorse or promote products derived
 *    from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE NETBSD FOUNDATION, INC. AND CONTRIBUTORS
 * ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
 * TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE FOUNDATION OR CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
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
 *	@(#)tcp_subr.c	8.2 (Berkeley) 5/24/95
 */

/*
 * This is NetBSD 1.5's sys/netinet/tcp_subr.c as Sony ships it in pspnet_inet.prx 6.60, changed as follows:
 *  - tcp_init() sets all variables again, so that the module can be initialized again,
 *  - IPv6, IPsec and the pools are gone; tcpcbs come from the heap of the network libraries,
 *  - connections over UDPP2P: tcp_respond() sends through udpp2p_output(), and tcp_udpp2p_reset() is new,
 *  - tcp_respond() only uses the route of the connection, and does not look one up,
 *  - the MSS to advertise can be set with the TCP_USERMSS socket option,
 *  - path MTU discovery is decided per connection (t_mtudisc).
 */

#include "inet_int.h"

#include "queue.h"
#include "socket.h"
#include "select.h"
#include "uio.h"
#include "protosw.h"
#include "socketvar.h"
#include "domain.h"
#include "radix.h"
#include "if.h"
#include "route.h"
#include "in.h"
#include "in_var.h"
#include "ip.h"
#include "ip_var.h"
#include "in_pcb.h"
#include "if_types.h"
#include "if_dl.h"
#include "if_ether.h"
#include "if_arp.h"
#include "if_inarp.h"
#include "ethertypes.h"
#include "raw_cb.h"
#include "slcompress.h"
#include "igmp.h"
#include "igmp_var.h"
#include "ip_icmp.h"
#include "icmp_var.h"
#include "tcp.h"
#include "tcp_timer.h"
#include "tcpip.h"
#include "tcp_var.h"
#include "tcp_seq.h"
#include "tcp_fsm.h"
#include "udpp2p.h"
#include "udp.h"
#include "udp_var.h"
#include "sockio.h"
#include "sysctl.h"
#include "uio.h"
#include "poll.h"

struct inpcbtable tcbtable; /* head of queue of active tcpcb's */
struct tcpstat tcpstat; /* tcp statistics */
u32 tcp_now; /* for RFC 1323 timestamps */

/* patchable/settable parameters for tcp */
s32 tcp_mssdflt = TCP_MSS;
s32 tcp_rttdflt = TCPTV_SRTTDFLT / PR_SLOWHZ;
s32 tcp_do_rfc1323 = 1; /* window scaling / timestamps (obsolete) */
s32 tcp_do_sack = 1; /* selective acknowledgement */
s32 tcp_do_win_scale = 1; /* RFC1323 window scaling */
s32 tcp_do_timestamps = 1; /* RFC1323 timestamps */
s32 tcp_do_newreno = 0; /* Use the New Reno algorithms */
s32 tcp_ack_on_push = 0; /* set to enable immediate ACK-on-PUSH */
s32 tcp_init_win = 1;
s32 tcp_mss_ifmtu = 0;
s32 tcp_compat_42 = 0;
u32 tcp_iss_seq = 0; /* tcp initial seq # */

#define TCBHASHSIZE 128
s32 tcbhashsize = TCBHASHSIZE;

#define roundup(x, y)   ((((x) + ((y) - 1)) / (y)) * (y))

static void tcp_mtudisc_callback(struct in_addr);

/*
 * Tcp initialization
 */
/* Subroutine tcp_init - Address 0x0002623C */
void tcp_init(void)
{
    s32 linkhdr, protohdr;

    tcprexmtthresh = 3;
    tcp_cwm_burstsize = 4;
    tcp_mssdflt = TCP_MSS;
    tcp_rttdflt = TCPTV_SRTTDFLT / PR_SLOWHZ;
    tcp_log_refused = 0;
    tcp_cwm = 0;
    tcp_do_rfc1323 = 1;
    tcp_do_sack = 1;
    tcp_do_win_scale = 1;
    tcp_do_timestamps = 1;
    tcp_init_win = 1;
    tcp_do_newreno = 0;
    tcp_ack_on_push = 0;
    tcp_mss_ifmtu = 0;
    tcp_compat_42 = 0;
    tcp_iss_seq = 0;
    tcp_now = 0;
    sceKernelMemset(&tcpstat, 0, sizeof(tcpstat));
    tcp_timer_init();

    in_pcbinit(&tcbtable, tcbhashsize, tcbhashsize);
    LIST_INIT(&tcp_delacks);

    _sce_pspnet_get_mbuf_variables(&linkhdr, &protohdr, NULL, NULL);
    if (protohdr < (s32)(sizeof(struct ip) + sizeof(struct tcphdr)))
        protohdr = sizeof(struct ip) + sizeof(struct tcphdr);
    _sce_pspnet_set_mbuf_variables(linkhdr, protohdr, 0, 0);

    icmp_mtudisc_callback_register(tcp_mtudisc_callback);

    /* Initialize the compressed state engine. */
    syn_cache_init();
}

/*
 * Create template to be used to send tcp packets on a connection.
 * Call after host entry created, allocates an mbuf and fills
 * in a skeletal tcp/ip header, minimizing the amount of work
 * necessary when the connection is used.
 */
/* Subroutine tcp_template - Address 0x00026374 */
struct mbuf *tcp_template(struct tcpcb *tp)
{
    struct inpcb *inp = tp->t_inpcb;
    struct tcphdr *n;
    struct mbuf *m;
    s32 hlen;

    switch (tp->t_family) {
    case AF_INET:
        hlen = sizeof(struct ip);
        if (inp)
            break;
        return NULL; /*EINVAL*/
    default:
        hlen = 0; /*pacify gcc*/
        return NULL; /*EAFNOSUPPORT*/
    }
    m = tp->t_template;
    if (m && m->m_len == (s32)(hlen + sizeof(struct tcphdr)))
        ;
    else {
        if (m)
            sceNetMFreem(m);
        m = tp->t_template = NULL;
        MGETHDR(m, M_DONTWAIT, MT_HEADER);
        if (m && hlen + sizeof(struct tcphdr) > MHLEN) {
            MCLGET(m, M_DONTWAIT);
            if ((m->m_flags & M_EXT) == 0) {
                sceNetMFree(m);
                m = NULL;
            }
        }
        if (m == NULL)
            return NULL;
        m->m_pkthdr.len = m->m_len = hlen + sizeof(struct tcphdr);
    }
    sceNetBzero(mtod(m, char *), m->m_len);
    switch (tp->t_family) {
    case AF_INET: {
        struct ipovly *ipov;
        mtod(m, struct ip *)->ip_v = 4;
        ipov = mtod(m, struct ipovly *);
        ipov->ih_pr = IPPROTO_TCP;
        ipov->ih_len = htons(sizeof(struct tcphdr));
        if (inp) {
            ipov->ih_src = inp->inp_laddr;
            ipov->ih_dst = inp->inp_faddr;
        }
        break;
    }
    }
    n = (struct tcphdr *)(mtod(m, char *) + hlen);
    if (inp) {
        n->th_sport = inp->inp_lport;
        n->th_dport = inp->inp_fport;
    }
    n->th_seq = 0;
    n->th_ack = 0;
    n->th_x2 = 0;
    n->th_off = 5;
    n->th_flags = 0;
    n->th_win = 0;
    n->th_sum = 0;
    n->th_urp = 0;
    return m;
}

/*
 * Send a single message to the TCP at address specified by
 * the given TCP/IP header.  If m == 0, then we make a copy
 * of the tcpiphdr at ti and send directly to the addressed host.
 * This is used to force keep alive messages out using the TCP
 * template for a connection tp->t_template.  If flags are given
 * then we send a message back to the TCP which originated the
 * segment ti, and discard the mbuf containing it and any other
 * attached mbufs.
 *
 * In any case the ack and sequence number of the transmitted
 * segment are as specified by the parameters.
 */
/* Subroutine tcp_respond - Address 0x0002651C */
s32 tcp_respond(
    struct tcpcb *tp, struct mbuf *template, struct mbuf *m, struct tcphdr *th0, u32 ack, u32 seq, s32 flags)
{
    struct socket *so;
    struct route *ro;
    s32 tlen, win = 0;
    s32 hlen, linkhdr, error;
    struct ip *ip;
    s32 family; /* family on packet, not inpcb/in6pcb! */
    struct tcphdr *th;

    _sce_pspnet_get_mbuf_variables(&linkhdr, NULL, NULL, NULL);
    if (tp != NULL && (flags & TH_RST) == 0) {
        if (tp->t_inpcb)
            win = sbspace(&tp->t_inpcb->inp_socket->so_rcv);
    }

    ip = NULL;
    if (m == 0) {
        if (!template)
            return EINVAL;

        /* get family information from template */
        switch (mtod(template, struct ip *)->ip_v) {
        case 4:
            family = AF_INET;
            hlen = sizeof(struct ip);
            break;
        default:
            return EAFNOSUPPORT;
        }

        MGETHDR(m, M_DONTWAIT, MT_HEADER);
        if (m) {
            MCLGET(m, M_DONTWAIT);
            if ((m->m_flags & M_EXT) == 0) {
                sceNetMFree(m);
                m = NULL;
            }
        }
        if (m == NULL)
            return ENOBUFS;

        if (tcp_compat_42)
            tlen = 1;
        else
            tlen = 0;

        m->m_data += linkhdr;
        sceNetBcopy(mtod(template, char *), mtod(m, char *), template->m_len);
        switch (family) {
        case AF_INET:
            ip = mtod(m, struct ip *);
            th = (struct tcphdr *)(ip + 1);
            break;
        }
        flags = TH_ACK;
    } else {
        if ((m->m_flags & M_PKTHDR) == 0) {
            sceNetMFreem(m);
            return EINVAL;
        }

        /* get family information from m */
        switch (mtod(m, struct ip *)->ip_v) {
        case 4:
            family = AF_INET;
            hlen = sizeof(struct ip);
            ip = mtod(m, struct ip *);
            break;
        default:
            sceNetMFreem(m);
            return EAFNOSUPPORT;
        }
        if ((flags & TH_SYN) == 0 || (s32)sizeof(*th0) > (th0->th_off << 2))
            tlen = sizeof(*th0);
        else
            tlen = th0->th_off << 2;

        if (m->m_len > hlen + tlen && (m->m_flags & M_EXT) == 0 && mtod(m, char *) + hlen == (char *)th0) {
            m->m_len = hlen + tlen;
            sceNetMFreem(m->m_next);
            m->m_next = NULL;
        } else {
            struct mbuf *n;

            MGETHDR(n, M_DONTWAIT, MT_HEADER);
            if (n && linkhdr + hlen + tlen > (s32)MHLEN) {
                MCLGET(n, M_DONTWAIT);
                if ((n->m_flags & M_EXT) == 0) {
                    sceNetMFreem(n);
                    n = NULL;
                }
            }
            if (!n) {
                sceNetMFreem(m);
                return ENOBUFS;
            }

            n->m_data += linkhdr;
            n->m_len = hlen + tlen;
            sceNetMCopyback(n, 0, hlen, mtod(m, u8 *));
            sceNetMCopyback(n, hlen, tlen, (u8 *)th0);

            sceNetMFreem(m);
            m = n;
            n = NULL;
        }

#define xchg(a, b, type) \
    {                    \
        type t;          \
        t = a;           \
        a = b;           \
        b = t;           \
    }
        switch (family) {
        case AF_INET:
            ip = mtod(m, struct ip *);
            th = (struct tcphdr *)(ip + 1);
            ip->ip_p = IPPROTO_TCP;
            xchg(ip->ip_dst, ip->ip_src, struct in_addr);
            ip->ip_p = IPPROTO_TCP;
            break;
        }
        xchg(th->th_dport, th->th_sport, u16);
#undef xchg
        tlen = 0; /*be friendly with the following code*/
    }
    th->th_seq = htonl(seq);
    th->th_ack = htonl(ack);
    th->th_x2 = 0;
    if ((flags & TH_SYN) == 0) {
        if (tp)
            win >>= tp->rcv_scale;
        if (win > TCP_MAXWIN)
            win = TCP_MAXWIN;
        th->th_win = htons((u16)win);
        th->th_off = sizeof(struct tcphdr) >> 2;
        tlen += sizeof(*th);
    } else
        tlen += th->th_off << 2;
    m->m_len = hlen + tlen;
    m->m_pkthdr.len = hlen + tlen;
    m->m_pkthdr.rcvif = (struct ifnet *)0;
    th->th_flags = flags;
    th->th_urp = 0;

    switch (family) {
    case AF_INET: {
        struct ipovly *ipov = (struct ipovly *)ip;
        sceNetBzero(ipov->ih_x1, sizeof ipov->ih_x1);
        ipov->ih_len = htons((u16)tlen);

        th->th_sum = 0;
        if (tp == NULL || (tp->t_flags & TF_UDPP2P) == 0)
            th->th_sum = in_cksum(m, hlen + tlen);
        ip->ip_len = hlen + tlen; /*will be flipped on output*/
        ip->ip_ttl = ip_defttl;
        break;
    }
    }

    so = NULL;
    ro = NULL;
    if (tp != NULL && tp->t_inpcb != NULL) {
        so = tp->t_inpcb->inp_socket;
        ro = &tp->t_inpcb->inp_route;
    }

    switch (family) {
    case AF_INET:
        if (tp != NULL && tp->t_flags & TF_UDPP2P) {
            struct sockaddr_in dst, src;

            src.sin_addr = ip->ip_src;
            src.sin_port = tp->t_udpp2p_sport;
            dst.sin_port = tp->t_udpp2p_dport;
            dst.sin_addr = ip->ip_dst;
            sceNetMAdj(m, sizeof(struct ip));
            error = udpp2p_output(&src, &dst, m, ro, so, tp->t_flags & TF_UDPP2P_CRYPT, tp->t_flags & TF_UDPP2P_SIGN);
        } else
            error = ip_output(m, NULL, ro, tp != NULL && tp->t_mtudisc ? IP_MTUDISC : 0, NULL);
        break;
    default:
        error = EAFNOSUPPORT;
        break;
    }

    return error;
}

/*
 * Create a new TCP control block, making an
 * empty reassembly queue and hooking it to the argument
 * protocol control block.
 */
/* Subroutine tcp_newtcpcb - Address 0x00026B84 */
struct tcpcb *tcp_newtcpcb(s32 family, void *aux)
{
    struct tcpcb *tp;

    switch (family) {
    case PF_INET:
        break;
    default:
        return NULL;
    }

    tp = sceNetMallocInternal(sizeof(struct tcpcb));
    if (tp == NULL)
        return NULL;
    sceNetBzero(tp, sizeof(struct tcpcb));
    LIST_INIT(&tp->segq);
    LIST_INIT(&tp->timeq);
    tp->t_family = family; /* may be overridden later on */
    tp->t_peermss = tcp_mssdflt;
    tp->t_ourmss = tcp_mssdflt;
    tp->t_segsz = tcp_mssdflt;
    LIST_INIT(&tp->t_sc);

    tp->t_flags = 0;
    if (tcp_do_rfc1323 && tcp_do_win_scale)
        tp->t_flags |= TF_REQ_SCALE;
    if (tcp_do_rfc1323 && tcp_do_timestamps)
        tp->t_flags |= TF_REQ_TSTMP;
    if (tcp_do_sack == 2)
        tp->t_flags |= TF_WILL_SACK;
    else if (tcp_do_sack == 1)
        tp->t_flags |= TF_WILL_SACK | TF_IGNR_RXSACK;
    tp->t_flags |= TF_CANT_TXSACK;
    switch (family) {
    case PF_INET:
        tp->t_inpcb = (struct inpcb *)aux;
        tp->t_mtudisc = ip_mtudisc;
        tp->t_udpp2p_sport = 0;
        tp->t_udpp2p_dport = 0;
        break;
    }
    /*
     * Init srtt to TCPTV_SRTTBASE (0), so we can tell that we have no
     * rtt estimate.  Set rttvar so that srtt + 2 * rttvar gives
     * reasonable initial retransmit time.
     */
    tp->t_srtt = TCPTV_SRTTBASE;
    tp->t_rttvar = tcp_rttdflt * PR_SLOWHZ << (TCP_RTTVAR_SHIFT + 2 - 1);
    tp->t_rttmin = TCPTV_MIN;
    TCPT_RANGESET(tp->t_rxtcur, TCP_REXMTVAL(tp), TCPTV_MIN, TCPTV_REXMTMAX);
    tp->snd_cwnd = TCP_MAXWIN << TCP_MAX_WINSHIFT;
    tp->snd_ssthresh = TCP_MAXWIN << TCP_MAX_WINSHIFT;
    if (family == AF_INET) {
        struct inpcb *inp = (struct inpcb *)aux;
        inp->inp_ip.ip_ttl = ip_defttl;
        inp->inp_ppcb = (char *)tp;
    }
    return tp;
}

/*
 * Close a TCP control block:
 *	discard all space held by the tcp
 *	discard internet protocol block
 *	wake up any sleepers
 */
/* Subroutine tcp_close - Address 0x00026D38 */
struct tcpcb *tcp_close(struct tcpcb *tp)
{
    struct inpcb *inp;
    struct socket *so;
    struct rtentry *rt;
    struct route *ro;

    inp = tp->t_inpcb;
    so = NULL;
    ro = NULL;
    if (inp) {
        so = inp->inp_socket;
        ro = &inp->inp_route;
    }

    /*
     * If we sent enough data to get some meaningful characteristics,
     * save them in the routing entry.  'Enough' is arbitrarily
     * defined as the sendpipesize (default 4K) * 16.  This would
     * give us 16 rtt samples assuming we only get one sample per
     * window (the usual case on a long haul net).  16 samples is
     * enough for the srtt filter to converge to within 5% of the correct
     * value; fewer samples and we could save a very bogus rtt.
     *
     * Don't update the default route's characteristics and don't
     * update anything that the user "locked".
     */
    if (SEQ_LT(tp->iss + so->so_snd.sb_hiwat * 16, tp->snd_max) && ro && (rt = ro->ro_rt)
        && !in_nullhost(satosin(rt_key(rt))->sin_addr)) {
        u32 i = 0;

        if ((rt->rt_rmx.rmx_locks & RTV_RTT) == 0) {
            i = tp->t_srtt * ((RTM_RTTUNIT / PR_SLOWHZ) >> (TCP_RTT_SHIFT + 2));
            if (rt->rt_rmx.rmx_rtt && i)
                /*
                 * filter this update to half the old & half
                 * the new values, converting scale.
                 * See route.h and tcp_var.h for a
                 * description of the scaling constants.
                 */
                rt->rt_rmx.rmx_rtt = (rt->rt_rmx.rmx_rtt + i) / 2;
            else
                rt->rt_rmx.rmx_rtt = i;
        }
        if ((rt->rt_rmx.rmx_locks & RTV_RTTVAR) == 0) {
            i = tp->t_rttvar * ((RTM_RTTUNIT / PR_SLOWHZ) >> (TCP_RTTVAR_SHIFT + 2));
            if (rt->rt_rmx.rmx_rttvar && i)
                rt->rt_rmx.rmx_rttvar = (rt->rt_rmx.rmx_rttvar + i) / 2;
            else
                rt->rt_rmx.rmx_rttvar = i;
        }
        /*
         * update the pipelimit (ssthresh) if it has been updated
         * already or if a pipesize was specified & the threshhold
         * got below half the pipesize.  I.e., wait for bad news
         * before we start updating, then update on both good
         * and bad news.
         */
        if (((rt->rt_rmx.rmx_locks & RTV_SSTHRESH) == 0 && (i = tp->snd_ssthresh) && rt->rt_rmx.rmx_ssthresh)
            || i < (rt->rt_rmx.rmx_sendpipe / 2)) {
            /*
             * convert the limit from user data bytes to
             * packets then to packet data bytes.
             */
            i = (i + tp->t_segsz / 2) / tp->t_segsz;
            if (i < 2)
                i = 2;
            i *= (u32)(tp->t_segsz + sizeof(struct tcpiphdr));
            if (rt->rt_rmx.rmx_ssthresh)
                rt->rt_rmx.rmx_ssthresh = (rt->rt_rmx.rmx_ssthresh + i) / 2;
            else
                rt->rt_rmx.rmx_ssthresh = i;
        }
    }
    /* free the reassembly queue, if any */
    TCP_REASS_LOCK(tp);
    (void)tcp_freeq(tp);
    TCP_REASS_UNLOCK(tp);

    TCP_CLEAR_DELACK(tp);
    syn_cache_cleanup(tp);

    if (tp->t_template) {
        sceNetMFree(tp->t_template);
        tp->t_template = NULL;
    }
    sceNetFreeInternal(tp);
    if (inp) {
        inp->inp_ppcb = 0;
        soisdisconnected(so);
        in_pcbdetach(inp);
    }
    tcpstat.tcps_closed++;
    return (struct tcpcb *)0;
}

/* Subroutine tcp_freeq - Address 0x00026FC4 */
s32 tcp_freeq(struct tcpcb *tp)
{
    struct ipqent *qe;
    s32 rv = 0;

    TCP_REASS_LOCK_CHECK(tp);

    while ((qe = tp->segq.lh_first) != NULL) {
        LIST_REMOVE(qe, ipqe_q);
        LIST_REMOVE(qe, ipqe_timeq);
        sceNetMFreem(qe->ipqe_m);
        sceNetFreeInternal(qe);
        rv = 1;
    }
    return rv;
}

/* assumes that ip header and tcp header are contiguous on mbuf */
/* Subroutine tcp_ctlinput - Address 0x00027048 */
void *tcp_ctlinput(s32 cmd, struct sockaddr *sa, void *v)
{
    struct ip *ip = v;
    struct tcphdr *th;
    void (*notify)(struct inpcb *, s32) = tcp_notify;
    s32 errno;
    s32 nmatch;

    if (sa->sa_family != AF_INET || sa->sa_len != sizeof(struct sockaddr_in))
        return NULL;
    if ((u32)cmd >= PRC_NCMDS)
        return NULL;
    errno = inetctlerrmap[cmd];
    if (cmd == PRC_QUENCH)
        notify = tcp_quench;
    else if (PRC_IS_REDIRECT(cmd))
        notify = in_rtchange, ip = 0;
    else if (cmd == PRC_MSGSIZE && ip && ip->ip_v == 4) {
        th = (struct tcphdr *)((char *)ip + (ip->ip_hl << 2));
        if (in_pcblookup_connect(&tcbtable, ip->ip_dst, th->th_dport, ip->ip_src, th->th_sport) == NULL)
            return NULL;
        icmp_mtudisc((struct icmp *)((u8 *)ip - offsetof(struct icmp, icmp_ip)), ip->ip_dst);
        return NULL;
    }
    else if (cmd == PRC_HOSTDEAD)
        ip = 0;
    else if (errno == 0)
        return NULL;
    if (ip && ip->ip_v == 4 && sa->sa_family == AF_INET) {
        th = (struct tcphdr *)((char *)ip + (ip->ip_hl << 2));
        nmatch = in_pcbnotify(&tcbtable, satosin(sa)->sin_addr, th->th_dport, ip->ip_src, th->th_sport, errno, notify);
        if (nmatch == 0 && syn_cache_count
            && (inetctlerrmap[cmd] == EHOSTUNREACH || inetctlerrmap[cmd] == ENETUNREACH
                || inetctlerrmap[cmd] == EHOSTDOWN)) {
            struct sockaddr_in sin;
            sceNetBzero(&sin, sizeof(sin));
            sin.sin_len = sizeof(sin);
            sin.sin_family = AF_INET;
            sin.sin_port = th->th_sport;
            sin.sin_addr = ip->ip_src;
            syn_cache_unreach((struct sockaddr *)&sin, sa, th);
        }

        /* XXX mapped address case */
    } else {
        (void)in_pcbnotifyall(&tcbtable, satosin(sa)->sin_addr, errno, notify);
    }
    return NULL;
}

/*
 * Set connection variables based on the peer's advertised MSS.
 * We are passed the TCPCB for the actual connection.  If we
 * are the server, we are called by the compressed state engine
 * when the 3-way handshake is complete.  If we are the client,
 * we are called when we recieve the SYN,ACK from the server.
 *
 * NOTE: Our advertised MSS value must be initialized in the TCPCB
 * before this routine is called!
 */
/* Subroutine tcp_mss_from_peer - Address 0x000272D4 */
void tcp_mss_from_peer(struct tcpcb *tp, s32 offer)
{
    struct socket *so;
    struct rtentry *rt;
    u32 bufsize;
    s32 mss;

    so = NULL;
    rt = NULL;
    if (tp->t_inpcb) {
        so = tp->t_inpcb->inp_socket;
        rt = in_pcbrtentry(tp->t_inpcb);
    }

    /*
     * As per RFC1122, use the default MSS value, unless they
     * sent us an offer.  Do not accept offers less than 32 bytes.
     */
    mss = tcp_mssdflt;
    if (offer)
        mss = offer;
    mss = max(mss, 32); /* sanity */
    tp->t_peermss = mss;
    mss -= tcp_optlen(tp);
    if (tp->t_inpcb)
        mss -= ip_optlen(tp->t_inpcb);

    /*
     * If there's a pipesize, change the socket buffer to that size.
     * Make the socket buffer an integral number of MSS units.  If
     * the MSS is larger than the socket buffer, artificially decrease
     * the MSS.
     */
    if (rt != NULL && rt->rt_rmx.rmx_sendpipe != 0)
        bufsize = rt->rt_rmx.rmx_sendpipe;
    else
        bufsize = so->so_snd.sb_hiwat;
    if (bufsize < (u32)mss)
        mss = bufsize;
    else {
        bufsize = roundup(bufsize, mss);
        if (bufsize > sb_max)
            bufsize = sb_max;
        (void)sbreserve(&so->so_snd, bufsize);
    }
    tp->t_segsz = mss;

    if (rt != NULL && rt->rt_rmx.rmx_ssthresh) {
        /*
         * There's some sort of gateway or interface buffer
         * limit on the path.  Use this to set the slow
         * start threshold, but set the threshold to no less
         * than 2 * MSS.
         */
        tp->snd_ssthresh = max(2 * mss, rt->rt_rmx.rmx_ssthresh);
    }
}

/*
 * Check if there's an initial rtt or rttvar.  Convert from the
 * route-table units to scaled multiples of the slow timeout timer.
 * Called only during the 3-way handshake.
 */
/* Subroutine tcp_rmx_rtt - Address 0x00027408 */
void tcp_rmx_rtt(struct tcpcb *tp)
{
    struct rtentry *rt = NULL;
    s32 rtt;

    if (tp->t_inpcb)
        rt = in_pcbrtentry(tp->t_inpcb);
    if (rt == NULL)
        return;

    if (tp->t_srtt == 0 && (rtt = rt->rt_rmx.rmx_rtt)) {
        /*
         * XXX The lock bit for MTU indicates that the value
         * is also a minimum value; this is subject to time.
         */
        if (rt->rt_rmx.rmx_locks & RTV_RTT)
            TCPT_RANGESET(tp->t_rttmin, rtt / (RTM_RTTUNIT / PR_SLOWHZ), TCPTV_MIN, TCPTV_REXMTMAX);
        tp->t_srtt = rtt / ((RTM_RTTUNIT / PR_SLOWHZ) >> (TCP_RTT_SHIFT + 2));
        if (rt->rt_rmx.rmx_rttvar) {
            tp->t_rttvar = rt->rt_rmx.rmx_rttvar / ((RTM_RTTUNIT / PR_SLOWHZ) >> (TCP_RTTVAR_SHIFT + 2));
        } else {
            /* Default variation is +- 1 rtt */
            tp->t_rttvar = tp->t_srtt >> (TCP_RTT_SHIFT - TCP_RTTVAR_SHIFT);
        }
        TCPT_RANGESET(tp->t_rxtcur, ((tp->t_srtt >> 2) + tp->t_rttvar) >> (1 + 2), tp->t_rttmin, TCPTV_REXMTMAX);
    }
}

/*
 * Determine the length of the TCP options for this connection.
 *
 * XXX:  What do we do for SACK, when we add that?  Just reserve
 *       all of the space?  Otherwise we can't exactly be incrementing
 *       cwnd by an amount that varies depending on the amount we last
 *       had to SACK!
 */

/* Subroutine tcp_optlen - Address 0x0002752C */
u32 tcp_optlen(struct tcpcb *tp)
{
    if ((tp->t_flags & (TF_REQ_TSTMP | TF_RCVD_TSTMP | TF_NOOPT)) == (TF_REQ_TSTMP | TF_RCVD_TSTMP))
        return TCPOLEN_TSTAMP_APPA;
    else
        return 0;
}

/*
 * Drop a TCP connection, reporting
 * the specified error.  If connection is synchronized,
 * then send a RST to peer.
 */
/* Subroutine tcp_drop - Address 0x00027544 */
struct tcpcb *tcp_drop(struct tcpcb *tp, s32 errno)
{
    struct socket *so;

    if (tp->t_inpcb)
        so = tp->t_inpcb->inp_socket;
    else
        return NULL;

    if (TCPS_HAVERCVDSYN(tp->t_state)) {
        tp->t_state = TCPS_CLOSED;
        (void)tcp_output(tp);
        tcpstat.tcps_drops++;
    } else
        tcpstat.tcps_conndrops++;
    if (errno == ETIMEDOUT && tp->t_softerror)
        errno = tp->t_softerror;
    so->so_error = errno;
    return tcp_close(tp);
}

/*
 * Protocol drain routine.  Called when memory is in short supply.
 */
/* Subroutine tcp_drain - Address 0x0002760C */
void tcp_drain(void)
{
    struct inpcb *inp;
    struct tcpcb *tp;

    /*
     * Free the sequence queue of all TCP connections.
     */
    inp = tcbtable.inpt_queue.cqh_first;
    if (inp) /* XXX */
        for (; inp != (struct inpcb *)&tcbtable.inpt_queue; inp = inp->inp_queue.cqe_next) {
            if ((tp = intotcpcb(inp)) != NULL) {
                /*
                 * We may be called from a device's interrupt
                 * context.  If the tcpcb is already busy,
                 * just bail out now.
                 */
                if (tcp_reass_lock_try(tp) == 0)
                    continue;
                if (tcp_freeq(tp))
                    tcpstat.tcps_connsdrained++;
                TCP_REASS_UNLOCK(tp);
            }
        }
}

/*
 * Notify a tcp user of an asynchronous error;
 * store error as soft error, but wake up user
 * (for now, won't do anything until can select for soft error).
 */
/* Subroutine tcp_notify - Address 0x000276E8 */
void tcp_notify(struct inpcb *inp, s32 error)
{
    struct tcpcb *tp = (struct tcpcb *)inp->inp_ppcb;
    struct socket *so = inp->inp_socket;

    /*
     * Ignore some errors if we are hooked up.
     * If connection hasn't completed, has retransmitted several times,
     * and receives a second error, give up now.  This is better
     * than waiting a long time to establish a connection that
     * can never complete.
     */
    if (tp->t_state == TCPS_ESTABLISHED && (error == EHOSTUNREACH || error == ENETUNREACH || error == EHOSTDOWN)) {
        return;
    } else if (TCPS_HAVEESTABLISHED(tp->t_state) == 0 && tp->t_rxtshift > 3 && tp->t_softerror)
        so->so_error = error;
    else
        tp->t_softerror = error;
    _sce_pspnet_wakeup((char *)&so->so_timeo);
    sorwakeup(so);
    sowwakeup(so);
}

/*
 * When a source quence is received, we are being notifed of congestion.
 * Close the congestion window down to the Loss Window (one segment).
 * We will gradually open it again as we proceed.
 */
/* Subroutine tcp_quench - Address 0x000277BC */
void tcp_quench(struct inpcb *inp, s32 errno __attribute__((unused)))
{
    struct tcpcb *tp = intotcpcb(inp);

    if (tp)
        tp->snd_cwnd = tp->t_segsz;
}

/* Subroutine tcp_mtudisc_callback - Address 0x000277D8 */
static void tcp_mtudisc_callback(struct in_addr faddr)
{
    in_pcbnotifyall(&tcbtable, faddr, EMSGSIZE, tcp_mtudisc);
}

/*
 * On receipt of path MTU corrections, flush old route and replace it
 * with the new one.  Retransmit all unacknowledged packets, to ensure
 * that all packets will be received.
 */
/* Subroutine tcp_mtudisc - Address 0x0002780C */
void tcp_mtudisc(struct inpcb *inp, s32 errno)
{
    struct tcpcb *tp = intotcpcb(inp);
    struct rtentry *rt = in_pcbrtentry(inp);

    if (tp != 0) {
        if (rt != 0) {
            /*
             * If this was not a host route, remove and realloc.
             */
            if ((rt->rt_flags & RTF_HOST) == 0) {
                in_rtchange(inp, errno);
                if ((rt = in_pcbrtentry(inp)) == 0)
                    return;
            }

            /*
             * Slow start out of the error condition.  We
             * use the MTU because we know it's smaller
             * than the previously transmitted segment.
             *
             * Note: This is more conservative than the
             * suggestion in draft-floyd-incr-init-win-03.
             */
            if (rt->rt_rmx.rmx_mtu != 0)
                tp->snd_cwnd = TCP_INITIAL_WINDOW(tcp_init_win, rt->rt_rmx.rmx_mtu);
        }

        /*
         * Resend unacknowledged packets.
         */
        tp->snd_nxt = tp->snd_una;
        tcp_output(tp);
    }
}

/*
 * Compute the MSS to advertise to the peer.  Called only during
 * the 3-way handshake.  If we are the server (peer initiated
 * connection), we are called with a pointer to the interface
 * on which the SYN packet arrived.  If we are the client (we
 * initiated connection), we are called with a pointer to the
 * interface out which this connection should go.
 *
 * NOTE: Do not subtract IP option/extension header size nor IPsec
 * header size from MSS advertisement.  MSS option must hold the maximum
 * segment size we can accept, so it must always be:
 *	 max(if mtu) - ip header - tcp header
 */
/* Subroutine tcp_mss_to_advertise - Address 0x000278DC */
u32 tcp_mss_to_advertise(const struct ifnet *ifp, s32 af, struct tcpcb *tp)
{
    u32 mss = 0;
    u32 hdrsiz;
    u32 usermss;

    /*
     * In order to avoid defeating path MTU discovery on the peer,
     * we advertise the max MTU of all attached networks as our MSS,
     * per RFC 1191, section 3.1.
     *
     * We provide the option to advertise just the MTU of
     * the interface on which we hope this connection will
     * be receiving.  If we are responding to a SYN, we
     * will have a pretty good idea about this, but when
     * initiating a connection there is a bit more doubt.
     *
     * We also need to ensure that loopback has a large enough
     * MSS, as the loopback MTU is never included in in_maxmtu.
     */

    if (ifp != NULL)
        mss = ifp->if_mtu;

    if (tp->t_usermss == 0 && tcp_mss_ifmtu == 0)
        mss = max(in_maxmtu, mss);

    switch (af) {
    case AF_INET:
        hdrsiz = sizeof(struct ip);
        break;
    default:
        hdrsiz = 0;
        break;
    }
    hdrsiz += sizeof(struct tcphdr);
    if (mss > hdrsiz)
        mss -= hdrsiz;

    usermss = tp->t_usermss;
    if (usermss != 0) {
        if (usermss < mss)
            return usermss;
    }
    return max(tcp_mssdflt, mss);
}

/*
 * Processing necessary when a TCP connection is established.
 */
/* Subroutine tcp_established - Address 0x00027960 */
void tcp_established(struct tcpcb *tp)
{
    struct socket *so;
    struct rtentry *rt;
    u32 bufsize;

    so = NULL;
    rt = NULL;
    if (tp->t_inpcb) {
        so = tp->t_inpcb->inp_socket;
        rt = in_pcbrtentry(tp->t_inpcb);
    }

    tp->t_state = TCPS_ESTABLISHED;
    TCP_TIMER_ARM(tp, TCPT_KEEP, tcp_keepidle);

    if (rt != NULL && rt->rt_rmx.rmx_recvpipe != 0)
        bufsize = rt->rt_rmx.rmx_recvpipe;
    else
        bufsize = so->so_rcv.sb_hiwat;
    if (bufsize > tp->t_ourmss) {
        bufsize = roundup(bufsize, tp->t_ourmss);
        if (bufsize > sb_max)
            bufsize = sb_max;
        (void)sbreserve(&so->so_rcv, bufsize);
    }
}

/*
 * Get a new sequence value given a tcp control block
 */
/* Subroutine tcp_new_iss - Address 0x00027A20 */
u32 tcp_new_iss(void *tp __attribute__((unused)), u32 len __attribute__((unused)), u32 addin)
{
    u32 tcp_iss;

    /*
     * Randomize.
     */
    tcp_iss = sceNetRand();

    /*
     * If we were asked to add some amount to a known value,
     * we will take a random value obtained above, mask off the upper
     * bits, and add in the known value.  We also add in a constant to
     * ensure that we are at least a certain distance from the original
     * value.
     *
     * This is used when an old connection is in timed wait
     * and we have a new one coming in, for instance.
     */
    if (addin != 0) {
        tcp_iss &= TCP_ISS_RANDOM_MASK;
        tcp_iss += addin + TCP_ISSINCR;
    } else {
        tcp_iss &= TCP_ISS_RANDOM_MASK;
        tcp_iss += tcp_iss_seq;
        tcp_iss_seq += TCP_ISSINCR;
    }

    if (tcp_compat_42) {
        /*
         * Limit it to the positive range for really old TCP
         * implementations.
         */
        if (tcp_iss >= 0x80000000)
            tcp_iss &= 0x7fffffff; /* XXX */
    }

    return tcp_iss;
}

/* Resets the TCP connections which go over UDPP2P to the given address and virtual port. */
/* Subroutine tcp_udpp2p_reset - Address 0x00027A9C */
void tcp_udpp2p_reset(struct sockaddr_in *sin)
{
    struct inpcb *inp;
    struct tcpcb *tp;

    for (inp = tcbtable.inpt_queue.cqh_first; inp != (struct inpcb *)&tcbtable.inpt_queue;
        inp = inp->inp_queue.cqe_next) {
        tp = intotcpcb(inp);
        if (tp != NULL && tp->t_inpcb != NULL && tp->t_flags & TF_UDPP2P
            && in_hosteq(tp->t_inpcb->inp_faddr, sin->sin_addr) && tp->t_udpp2p_dport == sin->sin_port)
            (void)tcp_drop(tp, ECONNRESET);
    }
}
