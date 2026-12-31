/*	$NetBSD: tcp_output.c,v 1.56.4.5 2002/01/24 22:44:37 he Exp $	*/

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
 *	@(#)tcp_output.c	8.4 (Berkeley) 5/24/95
 */

/*
 * This is NetBSD 1.5's sys/netinet/tcp_output.c as Sony ships it in pspnet_inet.prx 6.60, changed as follows:
 *  - struct proc, IPv6, the panics and the call of tcp_trace() are gone (SO_DEBUG only sets ip_v again),
 *  - connections over UDPP2P (TF_UDPP2P) take room for its header, are not checksummed and go to udpp2p_output(),
 *  - path MTU discovery is decided per connection (t_mtudisc), and the route is not looked up here,
 *  - tcp_mss_to_advertise() takes the tcpcb; tcp_segsize() is not inline.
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

#define MAX_TCPOPTLEN 32 /* max # bytes that go in options */

/*
 * Knob to enable Congestion Window Monitoring, and control the
 * the burst size it allows.  Default burst is 4 packets, per
 * the Internet draft.
 */
s32 tcp_cwm = 0;
s32 tcp_cwm_burstsize = 4;

/*
 * Flags used when sending segments in tcp_output.
 * Basic flags (TH_RST,TH_ACK,TH_SYN,TH_FIN) are totally
 * determined by state, with the proviso that TH_FIN is sent only
 * if all data queued for output is included in the segment.
 */
u8 tcp_outflags[TCP_NSTATES] = {
    TH_RST | TH_ACK, 0, TH_SYN, TH_SYN | TH_ACK,
    TH_ACK, TH_ACK,
    TH_FIN | TH_ACK, TH_FIN | TH_ACK, TH_FIN | TH_ACK, TH_ACK, TH_ACK,
};

/* Subroutine tcp_segsize - Address 0x00026084 */
void tcp_segsize(struct tcpcb *tp, s32 *txsegsizep, s32 *rxsegsizep)
{
    struct inpcb *inp = tp->t_inpcb;
    struct rtentry *rt;
    struct ifnet *ifp;
    s32 size;
    s32 iphlen;
    s32 optlen;

    switch (tp->t_family) {
    case AF_INET:
        iphlen = sizeof(struct ip);
        break;
    default:
        size = tcp_mssdflt;
        goto out;
    }

    if (inp)
        rt = in_pcbrtentry(inp);
    else
        rt = NULL;
    if (rt == NULL) {
        size = tcp_mssdflt;
        goto out;
    }

    ifp = rt->rt_ifp;

    size = tcp_mssdflt;
    if (tp->t_mtudisc && rt->rt_rmx.rmx_mtu != 0)
        size = rt->rt_rmx.rmx_mtu - iphlen - sizeof(struct tcphdr);
    else if (tp->t_mtudisc || ifp->if_flags & IFF_LOOPBACK)
        size = ifp->if_mtu - iphlen - sizeof(struct tcphdr);
    else if (inp && in_localaddr(inp->inp_faddr))
        size = ifp->if_mtu - iphlen - sizeof(struct tcphdr);

out:
    /*
     * XXX tp->t_ourmss should have the right size, but without this code
     * fragmentation will occur... need more investigation
     */
    optlen = tcp_optlen(tp);
    if (inp)
        optlen += ip_optlen(inp);
    /* Sony: the UDPP2P header takes room too. */
    if (tp->t_flags & TF_UDPP2P) {
        optlen += 12;
        if (tp->t_flags & TF_UDPP2P_CRYPT)
            optlen += 8;
        if (tp->t_flags & TF_UDPP2P_SIGN)
            optlen += 8;
    }
    size -= optlen;

    /*
     * *rxsegsizep holds *estimated* inbound segment size (estimation
     * assumes that path MTU is the same for both ways).  this is only
     * for silly window avoidance, do not use the value for other purposes.
     */
    *txsegsizep = min(tp->t_peermss - optlen, size);
    *rxsegsizep = min(tp->t_ourmss - optlen, size);

    if (*txsegsizep != tp->t_segsz) {
        /*
         * If the new segment size is larger, we don't want to
         * mess up the congestion window, but if it is smaller
         * we'll have to reduce the congestion window to ensure
         * that we don't get into trouble with initial windows
         * and the rest.  In any case, if the segment size
         * has changed, chances are the path has, too, and
         * our congestion window will be different.
         */
        if (*txsegsizep < tp->t_segsz) {
            tp->snd_cwnd = max((tp->snd_cwnd / tp->t_segsz) * *txsegsizep, *txsegsizep);
            tp->snd_ssthresh = max((tp->snd_ssthresh / tp->t_segsz) * *txsegsizep, *txsegsizep);
        }
        tp->t_segsz = *txsegsizep;
    }
}

/*
 * Tcp output routine: figure out what should be sent and send it.
 */
/* Subroutine tcp_output - Address 0x0002516C */
s32 tcp_output(struct tcpcb *tp)
{
    struct socket *so;
    struct route *ro;
    s32 len, win;
    s32 off, flags, error;
    struct mbuf *m;
    struct ip *ip;
    struct tcphdr *th;
    u8 opt[MAX_TCPOPTLEN];
    u32 optlen, hdrlen;
    s32 linkhdr;
    s32 idle, sendalot, txsegsize, rxsegsize;
    s32 maxburst = TCP_MAXBURST;
    s32 af; /* address family on the wire */
    s32 iphdrlen;

    so = NULL;
    ro = NULL;
    if (tp->t_inpcb) {
        so = tp->t_inpcb->inp_socket;
        ro = &tp->t_inpcb->inp_route;
    }

    switch (af = tp->t_family) {
    case AF_INET:
        if (tp->t_inpcb)
            break;
        return EINVAL;
    default:
        return EAFNOSUPPORT;
    }

    tcp_segsize(tp, &txsegsize, &rxsegsize);

    idle = (tp->snd_max == tp->snd_una);

    /*
     * Restart Window computation.  From draft-floyd-incr-init-win-03:
     *
     *	Optionally, a TCP MAY set the restart window to the
     *	minimum of the value used for the initial window and
     *	the current value of cwnd (in other words, using a
     *	larger value for the restart window should never increase
     *	the size of cwnd).
     */
    if (tcp_cwm) {
        /*
         * Hughes/Touch/Heidemann Congestion Window Monitoring.
         * Count the number of packets currently pending
         * acknowledgement, and limit our congestion window
         * to a pre-determined allowed burst size plus that count.
         * This prevents bursting once all pending packets have
         * been acknowledged (i.e. transmission is idle).
         *
         * XXX Link this to Initial Window?
         */
        tp->snd_cwnd = min(tp->snd_cwnd, (tcp_cwm_burstsize * txsegsize) + (tp->snd_nxt - tp->snd_una));
    } else {
        if (idle && tp->t_idle >= tp->t_rxtcur) {
            /*
             * We have been idle for "a while" and no acks are
             * expected to clock out any data we send --
             * slow start to get ack "clock" running again.
             */
            tp->snd_cwnd = min(tp->snd_cwnd, TCP_INITIAL_WINDOW(tcp_init_win, txsegsize));
        }
    }

again:
    /*
     * Determine length of data that should be transmitted, and
     * flags that should be used.  If there is some data or critical
     * controls (SYN, RST) to send, then transmit; otherwise,
     * investigate further.
     */
    sendalot = 0;
    off = tp->snd_nxt - tp->snd_una;
    win = min(tp->snd_wnd, tp->snd_cwnd);

    flags = tcp_outflags[tp->t_state];
    /*
     * If in persist timeout with window of 0, send 1 byte.
     * Otherwise, if window is small but nonzero
     * and timer expired, we will send what we can
     * and go to transmit state.
     */
    if (tp->t_force) {
        if (win == 0) {
            /*
             * If we still have some data to send, then
             * clear the FIN bit.  Usually this would
             * happen below when it realizes that we
             * aren't sending all the data.  However,
             * if we have exactly 1 byte of unset data,
             * then it won't clear the FIN bit below,
             * and if we are in persist state, we wind
             * up sending the packet without recording
             * that we sent the FIN bit.
             *
             * We can't just blindly clear the FIN bit,
             * because if we don't have any more data
             * to send then the probe will be the FIN
             * itself.
             */
            if ((u32)off < so->so_snd.sb_cc)
                flags &= ~TH_FIN;
            win = 1;
        } else {
            TCP_TIMER_DISARM(tp, TCPT_PERSIST);
            tp->t_rxtshift = 0;
        }
    }

    if ((u32)win < so->so_snd.sb_cc) {
        len = win - off;
        flags &= ~TH_FIN;
    } else
        len = so->so_snd.sb_cc - off;

    if (len < 0) {
        /*
         * If FIN has been sent but not acked,
         * but we haven't been called to retransmit,
         * len will be -1.  Otherwise, window shrank
         * after we sent into it.  If window shrank to 0,
         * cancel pending retransmit, pull snd_nxt back
         * to (closed) window, and set the persist timer
         * if it isn't already going.  If the window didn't
         * close completely, just wait for an ACK.
         *
         * If we have a pending FIN, either it has already been
         * transmitted or it is outside the window, so drop it.
         * If the FIN has been transmitted, but this is not a
         * retransmission, then len must be -1.  Therefore we also
         * prevent here the sending of `gratuitous FINs'.  This
         * eliminates the need to check for that case below (e.g.
         * to back up snd_nxt before the FIN so that the sequence
         * number is correct).
         */
        len = 0;
        flags &= ~TH_FIN;
        if (win == 0) {
            TCP_TIMER_DISARM(tp, TCPT_REXMT);
            tp->t_rxtshift = 0;
            tp->snd_nxt = tp->snd_una;
            if (TCP_TIMER_ISARMED(tp, TCPT_PERSIST) == 0)
                tcp_setpersist(tp);
        }
    }
    if (len > txsegsize) {
        len = txsegsize;
        flags &= ~TH_FIN;
        sendalot = 1;
    }

    win = sbspace(&so->so_rcv);

    /*
     * Sender silly window avoidance.  If connection is idle
     * and can send all data, a maximum segment,
     * at least a maximum default-size segment do it,
     * or are forced, do it; otherwise don't bother.
     * If peer's buffer is tiny, then send
     * when window is at least half open.
     * If retransmitting (possibly after persist timer forced us
     * to send into a small window), then must resend.
     */
    if (len) {
        if (len == txsegsize)
            goto send;
        if ((so->so_state & SS_MORETOCOME) == 0
            && ((idle || tp->t_flags & TF_NODELAY) && (u32)(len + off) >= so->so_snd.sb_cc))
            goto send;
        if (tp->t_force)
            goto send;
        if ((u32)len >= tp->max_sndwnd / 2)
            goto send;
        if (SEQ_LT(tp->snd_nxt, tp->snd_max))
            goto send;
    }

    /*
     * Compare available window to amount of window known to peer
     * (as advertised window less next expected input).  If the
     * difference is at least twice the size of the largest segment
     * we expect to receive (i.e. two segments) or at least 50% of
     * the maximum possible window, then want to send a window update
     * to peer.
     */
    if (win > 0) {
        /*
         * "adv" is the amount we can increase the window,
         * taking into account that we are limited by
         * TCP_MAXWIN << tp->rcv_scale.
         */
        s32 adv = min(win, (s32)TCP_MAXWIN << tp->rcv_scale) - (tp->rcv_adv - tp->rcv_nxt);

        if (adv >= (s32)(2 * rxsegsize))
            goto send;
        if (2 * adv >= (s32)so->so_rcv.sb_hiwat)
            goto send;
    }

    /*
     * Send if we owe peer an ACK.
     */
    if (tp->t_flags & TF_ACKNOW)
        goto send;
    if (flags & (TH_SYN | TH_FIN | TH_RST))
        goto send;
    if (SEQ_GT(tp->snd_up, tp->snd_una))
        goto send;

    /*
     * TCP window updates are not reliable, rather a polling protocol
     * using ``persist'' packets is used to insure receipt of window
     * updates.  The three ``states'' for the output side are:
     *	idle			not doing retransmits or persists
     *	persisting		to move a small or zero window
     *	(re)transmitting	and thereby not persisting
     *
     * tp->t_timer[TCPT_PERSIST]
     *	is set when we are in persist state.
     * tp->t_force
     *	is set when we are called to send a persist packet.
     * tp->t_timer[TCPT_REXMT]
     *	is set when we are retransmitting
     * The output side is idle when both timers are zero.
     *
     * If send window is too small, there is data to transmit, and no
     * retransmit or persist is pending, then go to persist state.
     * If nothing happens soon, send when timer expires:
     * if window is nonzero, transmit what we can,
     * otherwise force out a byte.
     */
    if (so->so_snd.sb_cc && TCP_TIMER_ISARMED(tp, TCPT_REXMT) == 0 && TCP_TIMER_ISARMED(tp, TCPT_PERSIST) == 0) {
        tp->t_rxtshift = 0;
        tcp_setpersist(tp);
    }

    /*
     * No reason to send a segment, just return.
     */
    return 0;

send:
    /*
     * Before ESTABLISHED, force sending of initial options
     * unless TCP set not to do any options.
     * NOTE: we assume that the IP/TCP header plus TCP options
     * always fit in a single mbuf, leaving room for a maximum
     * link header, i.e.
     *	max_linkhdr + sizeof (struct tcpiphdr) + optlen <= MCLBYTES
     */
    optlen = 0;
    switch (af) {
    case AF_INET:
        iphdrlen = sizeof(struct ip) + sizeof(struct tcphdr);
        break;
    default: /*pacify gcc*/
        iphdrlen = 0;
        break;
    }
    hdrlen = iphdrlen;
    if (flags & TH_SYN) {
        struct rtentry *rt;

        if (tp->t_inpcb)
            rt = in_pcbrtentry(tp->t_inpcb);
        else
            rt = NULL;

        tp->snd_nxt = tp->iss;
        tp->t_ourmss = tcp_mss_to_advertise(rt != NULL ? rt->rt_ifp : NULL, af, tp);
        if ((tp->t_flags & TF_NOOPT) == 0) {
            opt[0] = TCPOPT_MAXSEG;
            opt[1] = 4;
            opt[2] = (tp->t_ourmss >> 8) & 0xff;
            opt[3] = tp->t_ourmss & 0xff;
            optlen = 4;

            if ((tp->t_flags & TF_REQ_SCALE) && ((flags & TH_ACK) == 0 || (tp->t_flags & TF_RCVD_SCALE))) {
                *((u32 *)(opt + optlen))
                    = htonl(TCPOPT_NOP << 24 | TCPOPT_WINDOW << 16 | TCPOLEN_WINDOW << 8 | tp->request_r_scale);
                optlen += 4;
            }
        }
    }

    /*
     * Send a timestamp and echo-reply if this is a SYN and our side
     * wants to use timestamps (TF_REQ_TSTMP is set) or both our side
     * and our peer have sent timestamps in our SYN's.
     */
    if ((tp->t_flags & (TF_REQ_TSTMP | TF_NOOPT)) == TF_REQ_TSTMP && (flags & TH_RST) == 0
        && ((flags & (TH_SYN | TH_ACK)) == TH_SYN || (tp->t_flags & TF_RCVD_TSTMP))) {
        u32 *lp = (u32 *)(opt + optlen);

        /* Form timestamp option as shown in appendix A of RFC 1323. */
        *lp++ = htonl(TCPOPT_TSTAMP_HDR);
        *lp++ = htonl(tcp_now);
        *lp = htonl(tp->ts_recent);
        optlen += TCPOLEN_TSTAMP_APPA;
    }

    hdrlen += optlen;

    /*
     * Grab a header mbuf, attaching a copy of data to
     * be transmitted, and initialize the header from
     * the template for sends on this connection.
     */
    if (len) {
        _sce_pspnet_get_mbuf_variables(&linkhdr, NULL, NULL, NULL);
        if (tp->t_force && len == 1)
            tcpstat.tcps_sndprobe++;
        else if (SEQ_LT(tp->snd_nxt, tp->snd_max)) {
            tcpstat.tcps_sndrexmitpack++;
            tcpstat.tcps_sndrexmitbyte += len;
        } else {
            tcpstat.tcps_sndpack++;
            tcpstat.tcps_sndbyte += len;
        }
        MGETHDR(m, M_DONTWAIT, MT_HEADER);
        if (m != NULL && (linkhdr + hdrlen > MHLEN || linkhdr + hdrlen + len <= MCLBYTES)) {
            MCLGET(m, M_DONTWAIT);
            if ((m->m_flags & M_EXT) == 0) {
                sceNetMFreem(m);
                m = NULL;
            }
        }
        if (m == NULL) {
            error = ENOBUFS;
            goto out;
        }
        m->m_data += linkhdr;
        m->m_len = hdrlen;
        if (len <= M_TRAILINGSPACE(m)) {
            sceNetMCopydata(so->so_snd.sb_mb, off, (s32)len, mtod(m, u8 *) + hdrlen);
            m->m_len += len;
        } else {
            m->m_next = sceNetMCopym(so->so_snd.sb_mb, off, (s32)len, M_DONTWAIT);
            if (m->m_next == NULL) {
                sceNetMFreem(m);
                error = ENOBUFS;
                goto out;
            }
        }
        /*
         * If we're sending everything we've got, set PUSH.
         * (This will keep happy those implementations which only
         * give data to the user when a buffer fills or
         * a PUSH comes in.)
         */
        if ((u32)(off + len) == so->so_snd.sb_cc)
            flags |= TH_PUSH;
    } else {
        _sce_pspnet_get_mbuf_variables(&linkhdr, NULL, NULL, NULL);
        if (tp->t_flags & TF_ACKNOW)
            tcpstat.tcps_sndacks++;
        else if (flags & (TH_SYN | TH_FIN | TH_RST))
            tcpstat.tcps_sndctrl++;
        else if (SEQ_GT(tp->snd_up, tp->snd_una))
            tcpstat.tcps_sndurg++;
        else
            tcpstat.tcps_sndwinup++;

        MGETHDR(m, M_DONTWAIT, MT_HEADER);
        if (m != NULL && linkhdr + hdrlen > MHLEN) {
            MCLGET(m, M_DONTWAIT);
            if ((m->m_flags & M_EXT) == 0) {
                sceNetMFreem(m);
                m = NULL;
            }
        }
        if (m == NULL) {
            error = ENOBUFS;
            goto out;
        }
        m->m_data += linkhdr;
        m->m_len = hdrlen;
    }
    m->m_pkthdr.rcvif = (struct ifnet *)0;
    switch (af) {
    case AF_INET:
        ip = mtod(m, struct ip *);
        th = (struct tcphdr *)(ip + 1);
        break;
    default: /*pacify gcc*/
        ip = NULL;
        th = NULL;
        break;
    }
    sceNetBcopy(mtod(tp->t_template, char *), mtod(m, char *), iphdrlen);

    /*
     * If we are doing retransmissions, then snd_nxt will
     * not reflect the first unsent octet.  For ACK only
     * packets, we do not want the sequence number of the
     * retransmitted packet, we want the sequence number
     * of the next unsent octet.  So, if there is no data
     * (and no SYN or FIN), use snd_max instead of snd_nxt
     * when filling in ti_seq.  But if we are in persist
     * state, snd_max might reflect one byte beyond the
     * right edge of the window, so use snd_nxt in that
     * case, since we know we aren't doing a retransmission.
     * (retransmit and persist are mutually exclusive...)
     */
    if (len || (flags & (TH_SYN | TH_FIN)) || TCP_TIMER_ISARMED(tp, TCPT_PERSIST))
        th->th_seq = htonl(tp->snd_nxt);
    else
        th->th_seq = htonl(tp->snd_max);
    th->th_ack = htonl(tp->rcv_nxt);
    if (optlen) {
        sceNetBcopy(opt, (th + 1), optlen);
        th->th_off = (sizeof(struct tcphdr) + optlen) >> 2;
    }
    th->th_flags = flags;
    /*
     * Calculate receive window.  Don't shrink window,
     * but avoid silly window syndrome.
     */
    if (win < (s32)(so->so_rcv.sb_hiwat / 4) && win < (s32)rxsegsize)
        win = 0;
    if (win > (s32)TCP_MAXWIN << tp->rcv_scale)
        win = (s32)TCP_MAXWIN << tp->rcv_scale;
    if (win < (s32)(tp->rcv_adv - tp->rcv_nxt))
        win = (s32)(tp->rcv_adv - tp->rcv_nxt);
    th->th_win = htons((u16)(win >> tp->rcv_scale));
    if (SEQ_GT(tp->snd_up, tp->snd_nxt)) {
        u32 urp = tp->snd_up - tp->snd_nxt;
        if (urp > IP_MAXPACKET)
            urp = IP_MAXPACKET;
        th->th_urp = htons((u16)urp);
        th->th_flags |= TH_URG;
    } else
        /*
         * If no urgent pointer to send, then we pull
         * the urgent pointer to the left edge of the send window
         * so that it doesn't drift into the send window on sequence
         * number wraparound.
         */
        tp->snd_up = tp->snd_una; /* drag it along */

    /*
     * Put TCP length in extended header, and then
     * checksum extended header and data. Sony: UDPP2P does both itself.
     */
    switch (af) {
    case AF_INET: {
        struct ipovly *ipov = (struct ipovly *)ip;
        if ((tp->t_flags & TF_UDPP2P) == 0) {
            if (len + optlen)
                ipov->ih_len = htons((u16)(sizeof(struct tcphdr) + optlen + len));
            sceNetBzero(ipov->ih_x1, sizeof(ipov->ih_x1));
            th->th_sum = 0;
            th->th_sum = in_cksum(m, (s32)(hdrlen + len));
        }
        break;
    }
    }

    /*
     * In transmit state, time the transmission and arrange for
     * the retransmit.  In persist state, just set snd_max.
     */
    if (tp->t_force == 0 || TCP_TIMER_ISARMED(tp, TCPT_PERSIST) == 0) {
        u32 startseq = tp->snd_nxt;

        /*
         * Advance snd_nxt over sequence space of this segment.
         * There are no states in which we send both a SYN and a FIN,
         * so we collapse the tests for these flags.
         */
        if (flags & (TH_SYN | TH_FIN))
            tp->snd_nxt++;
        tp->snd_nxt += len;
        if (SEQ_GT(tp->snd_nxt, tp->snd_max)) {
            tp->snd_max = tp->snd_nxt;
            /*
             * Time this transmission if not a retransmission and
             * not currently timing anything.
             */
            if (tp->t_rtt == 0) {
                tp->t_rtt = 1;
                tp->t_rtseq = startseq;
                tcpstat.tcps_segstimed++;
            }
        }

        /*
         * Set retransmit timer if not currently set,
         * and not doing an ack or a keep-alive probe.
         * Initial value for retransmit timer is smoothed
         * round-trip time + 2 * round-trip time variance.
         * Initialize shift counter which is used for backoff
         * of retransmit time.
         */
        if (TCP_TIMER_ISARMED(tp, TCPT_REXMT) == 0 && tp->snd_nxt != tp->snd_una) {
            TCP_TIMER_ARM(tp, TCPT_REXMT, tp->t_rxtcur);
            if (TCP_TIMER_ISARMED(tp, TCPT_PERSIST)) {
                TCP_TIMER_DISARM(tp, TCPT_PERSIST);
                tp->t_rxtshift = 0;
            }
        }
    } else if (SEQ_GT(tp->snd_nxt + len, tp->snd_max))
        tp->snd_max = tp->snd_nxt + len;

    /* Sony: what is left of the trace. */
    if (so->so_options & SO_DEBUG) {
        /*
         * need to recover version # field, which was overwritten
         * on ip_cksum computation.
         */
        struct ip *sip;
        sip = mtod(m, struct ip *);
        switch (af) {
        case AF_INET:
            sip->ip_v = 4;
            break;
        }
    }

    /*
     * Fill in IP length and desired time to live and
     * send to IP level.  There should be a better way
     * to handle ttl and tos; we could keep them in
     * the template, but need a way to checksum without them.
     */
    m->m_pkthdr.len = hdrlen + len;

    switch (af) {
    case AF_INET:
        ip->ip_len = m->m_pkthdr.len;
        if (tp->t_inpcb) {
            ip->ip_ttl = tp->t_inpcb->inp_ip.ip_ttl;
            ip->ip_tos = tp->t_inpcb->inp_ip.ip_tos;
        }
        break;
    }

    switch (af) {
    case AF_INET: {
        struct mbuf *opts;

        if (tp->t_inpcb)
            opts = tp->t_inpcb->inp_options;
        else
            opts = NULL;
        if (tp->t_flags & TF_UDPP2P) {
            struct sockaddr_in dst, src;

            src.sin_port = tp->t_udpp2p_sport;
            dst.sin_port = tp->t_udpp2p_dport;
            src.sin_addr = ip->ip_src;
            dst.sin_addr = ip->ip_dst;
            sceNetMAdj(m, sizeof(struct ip));
            error = udpp2p_output(&src, &dst, m, ro, so, tp->t_flags & TF_UDPP2P_CRYPT, tp->t_flags & TF_UDPP2P_SIGN);
        } else
            error = ip_output(m, opts, ro, (tp->t_mtudisc ? IP_MTUDISC : 0) | (so->so_options & SO_DONTROUTE), NULL);
        break;
    }
    default:
        error = EAFNOSUPPORT;
        break;
    }
    if (error) {
out:
        if (error == ENOBUFS) {
            if (tp->t_inpcb)
                tcp_quench(tp->t_inpcb, 0);
            return 0;
        }
        if ((error == EHOSTUNREACH || error == ENETDOWN) && TCPS_HAVERCVDSYN(tp->t_state)) {
            tp->t_softerror = error;
            return 0;
        }
        return error;
    }
    tcpstat.tcps_sndtotal++;
    if (tp->t_flags & TF_DELACK)
        tcpstat.tcps_delack++;

    /*
     * Data sent (as far as we can tell).
     * If this advertises a larger window than any other segment,
     * then remember the size of the advertised window.
     * Any pending ACK has now been sent.
     */
    if (win > 0 && SEQ_GT(tp->rcv_nxt + win, tp->rcv_adv))
        tp->rcv_adv = tp->rcv_nxt + win;
    tp->last_ack_sent = tp->rcv_nxt;
    tp->t_flags &= ~TF_ACKNOW;
    TCP_CLEAR_DELACK(tp);
    if (sendalot && (!tcp_do_newreno || --maxburst))
        goto again;
    return 0;
}

/* Subroutine tcp_setpersist - Address 0x00026000 */
void tcp_setpersist(struct tcpcb *tp)
{
    s32 t = ((tp->t_srtt >> 2) + tp->t_rttvar) >> (1 + 2);
    s32 nticks;

    /*
     * Start/restart persistance timer.
     */
    if (t < tp->t_rttmin)
        t = tp->t_rttmin;
    TCPT_RANGESET(nticks, t * tcp_backoff[tp->t_rxtshift], TCPTV_PERSMIN, TCPTV_PERSMAX);
    TCP_TIMER_ARM(tp, TCPT_PERSIST, nticks);
    if (tp->t_rxtshift < TCP_MAXRXTSHIFT)
        tp->t_rxtshift++;
}
