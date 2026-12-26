/*	$NetBSD: tcp_var.h,v 1.72.4.3 2004/04/20 20:25:45 jmc Exp $	*/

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
 * Copyright (c) 1997, 1998, 1999 The NetBSD Foundation, Inc.
 * All rights reserved.
 *
 * This code is derived from software contributed to The NetBSD Foundation
 * by Jason R. Thorpe of the Numerical Aerospace Simulation Facility,
 * NASA Ames Research Center.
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
 * Copyright (c) 1982, 1986, 1993, 1994, 1995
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
 *	@(#)tcp_var.h	8.4 (Berkeley) 5/24/95
 */

/* NetBSD 1.5's sys/netinet/tcp_var.h. */

#ifndef INET_TCP_VAR_H
#define INET_TCP_VAR_H

#include <common/types.h>

/*
 * Kernel variables for tcp.
 */

/*
 * Tcp control block, one per tcp; fields:
 */
/* Size 188. */
struct tcpcb {
    s32 t_family; /* 0: address family on the wire */
    struct ipqehead segq; /* 4: sequencing queue */
    u32 t_timer[TCPT_NTIMERS]; /* 8: tcp timers, as values of pfslowtimo_now */
    s16 t_state; /* 24: state of this connection */
    s16 t_rxtshift; /* 26: log(2) of rexmt exp. backoff */
    s16 t_rxtcur; /* 28: current retransmit value */
    s16 t_dupacks; /* 30: consecutive dup acks recd */
    u16 t_peermss; /* 32: peer's maximum segment size */
    u16 t_ourmss; /* 34: our's maximum segment size */
    u16 t_usermss; /* 36: Sony: MSS to advertise, set with a socket option; 0 if not set */
    u16 t_segsz; /* 38: current segment size in use */
    char t_force; /* 40: 1 if forcing out a byte */
    u32 t_flags; /* 44 */
#define TF_ACKNOW 0x0001 /* ack peer immediately */
#define TF_DELACK 0x0002 /* ack, but try to delay it */
#define TF_NODELAY 0x0004 /* don't delay packets to coalesce */
#define TF_NOOPT 0x0008 /* don't use tcp options */
#define TF_REQ_SCALE 0x0020 /* have/will request window scaling */
#define TF_RCVD_SCALE 0x0040 /* other side has requested scaling */
#define TF_REQ_TSTMP 0x0080 /* have/will request timestamps */
#define TF_RCVD_TSTMP 0x0100 /* a timestamp was received in SYN */
#define TF_SACK_PERMIT 0x0200 /* other side said I could SACK */
#define TF_SYN_REXMT 0x0400 /* rexmit timer fired on SYN */
#define TF_WILL_SACK 0x0800 /* try to use SACK */
#define TF_CANT_TXSACK 0x1000 /* other side said I could not SACK */
#define TF_IGNR_RXSACK 0x2000 /* ignore received SACK blocks */
#define TF_REASSEMBLING 0x4000 /* we're busy reassembling */
#define TF_UDPP2P 0x10000 /* Sony: TCP over UDPP2P */
#define TF_UDPP2P_CRYPT 0x20000 /* Sony: SO_UDPP2P_CRYPT, 8 more bytes of UDPP2P header */
#define TF_UDPP2P_SIGN 0x40000 /* Sony: SO_UDPP2P_SIGN, 8 more bytes of UDPP2P header */

    struct mbuf *t_template; /* 48: skeletal packet for transmit */
    struct inpcb *t_inpcb; /* 52: back pointer to internet pcb */
    struct in6pcb *t_in6pcb; /* 56: back pointer to internet pcb */
    LIST_ENTRY(tcpcb) t_delack; /* 60: delayed ACK queue */
    /*
     * The following fields are used as in the protocol specification.
     * See RFC783, Dec. 1981, page 21.
     */
    /* send sequence variables */
    u32 snd_una; /* 68: send unacknowledged */
    u32 snd_nxt; /* 72: send next */
    u32 snd_up; /* 76: send urgent pointer */
    u32 snd_wl1; /* 80: window update seg seq number */
    u32 snd_wl2; /* 84: window update seg ack number */
    u32 iss; /* 88: initial send sequence number */
    u32 snd_wnd; /* 92: send window */
    u32 snd_recover; /* 96: for use in fast recovery */
    /* receive sequence variables */
    u32 rcv_wnd; /* 100: receive window */
    u32 rcv_nxt; /* 104: receive next */
    u32 rcv_up; /* 108: receive urgent pointer */
    u32 irs; /* 112: initial receive sequence number */
    /*
     * Additional variables for this implementation.
     */
    /* receive variables */
    u32 rcv_adv; /* 116: advertised window */
    /* retransmit variables */
    u32 snd_max; /* 120: highest sequence number sent;
                  * used to recognize retransmits
                  */
    /* congestion control (for slow start, source quench, retransmit after loss) */
    u32 snd_cwnd; /* 124: congestion-controlled window */
    u32 snd_ssthresh; /* 128: snd_cwnd size threshhold for
                       * for slow start exponential to
                       * linear switch
                       */
    /*
     * transmit timing stuff.  See below for scale of srtt and rttvar.
     * "Variance" is actually smoothed difference.
     */
    s16 t_idle; /* 132: inactivity time */
    s16 t_rtt; /* 134: round trip time */
    u32 t_rtseq; /* 136: sequence number being timed */
    s16 t_srtt; /* 140: smoothed round-trip time */
    s16 t_rttvar; /* 142: variance in round-trip time */
    s16 t_rttmin; /* 144: minimum rtt allowed */
    u32 max_sndwnd; /* 148: largest window peer has offered */

    /* out-of-band data */
    char t_oobflags; /* 152: have some */
    char t_iobc; /* 153: input character */
#define TCPOOB_HAVEDATA 0x01
#define TCPOOB_HADDATA 0x02
    s16 t_softerror; /* 154: possible error not yet reported */

    /* RFC 1323 variables */
    u8 snd_scale; /* 156: window scaling for send window */
    u8 rcv_scale; /* 157: window scaling for recv window */
    u8 request_r_scale; /* 158: pending window scaling */
    u8 requested_s_scale; /* 159 */
    u32 ts_recent; /* 160: timestamp echo data */
    u32 ts_recent_age; /* 164: when last updated */
    u32 last_ack_sent; /* 168 */

    /* SACK stuff */
    struct ipqehead timeq; /* 172: time sequenced queue (for SACK) */

    u32 t_mtudisc; /* 176: Sony: path MTU discovery on this connection, from ip_mtudisc */

    /* pointer for syn cache entries*/
    LIST_HEAD(, syn_cache) t_sc; /* 180: list of entries by this tcb */

    u16 t_udpp2p_sport; /* 184: Sony: local UDPP2P port */
    u16 t_udpp2p_dport; /* 186: Sony: foreign UDPP2P port */
};

/*
 * TCP reassembly queue locks.
 */
static __inline s32 tcp_reass_lock_try(struct tcpcb *) __attribute__((__unused__));
static __inline void tcp_reass_unlock(struct tcpcb *) __attribute__((__unused__));

static __inline s32 tcp_reass_lock_try(struct tcpcb *tp)
{
    s32 s;

    s = _sce_pspnet_spllock();
    if (tp->t_flags & TF_REASSEMBLING) {
        _sce_pspnet_splunlock(s);
        return 0;
    }
    tp->t_flags |= TF_REASSEMBLING;
    _sce_pspnet_splunlock(s);
    return 1;
}

static __inline void tcp_reass_unlock(struct tcpcb *tp)
{
    s32 s;

    s = _sce_pspnet_spllock();
    tp->t_flags &= ~TF_REASSEMBLING;
    _sce_pspnet_splunlock(s);
}

#define TCP_REASS_LOCK(tp) (void)tcp_reass_lock_try((tp))
#define TCP_REASS_LOCK_CHECK(tp) /* nothing */

#define TCP_REASS_UNLOCK(tp) tcp_reass_unlock((tp))

/*
 * Queue for delayed ACK processing.
 */
LIST_HEAD(tcp_delack_head, tcpcb);
extern struct tcp_delack_head tcp_delacks;

#define TCP_SET_DELACK(tp)                                  \
    do {                                                    \
        if (((tp)->t_flags & TF_DELACK) == 0) {             \
            (tp)->t_flags |= TF_DELACK;                     \
            LIST_INSERT_HEAD(&tcp_delacks, (tp), t_delack); \
        }                                                   \
    } while (0)

#define TCP_CLEAR_DELACK(tp)             \
    do {                                 \
        if ((tp)->t_flags & TF_DELACK) { \
            (tp)->t_flags &= ~TF_DELACK; \
            LIST_REMOVE((tp), t_delack); \
        }                                \
    } while (0)

/*
 * Handy way of passing around TCP option info.
 */
struct tcp_opt_info {
    s32 ts_present;
    u32 ts_val;
    u32 ts_ecr;
    u16 maxseg;
};

/*
 * Data for the TCP compressed state engine.
 */
union syn_cache_sa {
    struct sockaddr sa;
    struct sockaddr_in sin;
};

struct syn_cache {
    LIST_ENTRY(syn_cache) sc_bucketq; /* link on bucket list */
    TAILQ_ENTRY(syn_cache) sc_timeq; /* link on timer queue */
    union { /* cached route */
        struct route route4;
    } sc_route_u;
#define sc_route4 sc_route_u.route4
    s32 sc_win; /* advertised window */
    s32 sc_bucketidx; /* our bucket index */
    u32 sc_hash;
    u32 sc_timestamp; /* timestamp from SYN */
    union syn_cache_sa sc_src;
    union syn_cache_sa sc_dst;
    u32 sc_irs;
    u32 sc_iss;
    u32 sc_rexmt; /* retransmit timer */
    u32 sc_rxtcur; /* current rxt timeout */
    u32 sc_rxttot; /* total time spend on queues */
    u16 sc_rxtshift; /* for computing backoff */
    u16 sc_flags;

#define SCF_UNREACH 0x0001 /* we've had an unreach error */
#define SCF_TIMESTAMP 0x0002 /* peer will do timestamps */

    struct mbuf *sc_ipopts; /* IP options */
    u16 sc_peermaxseg;
    u16 sc_ourmaxseg;
    u8 sc_request_r_scale:4, sc_requested_s_scale:4;

    struct tcpcb *sc_tp; /* tcb for listening socket */
    LIST_ENTRY(syn_cache) sc_tpq; /* list of entries by same tp */
    u16 sc_udpp2p_dport; /* 132: Sony: UDPP2P port of the peer */
};

struct syn_cache_head {
    LIST_HEAD(, syn_cache) sch_bucket; /* bucket entries */
    u16 sch_length; /* # entries in bucket */
};

#define intotcpcb(ip) ((struct tcpcb *)(ip)->inp_ppcb)
#define sototcpcb(so) (intotcpcb(sotoinpcb(so)))

/*
 * The smoothed round-trip time and estimated variance
 * are stored as fixed point numbers scaled by the values below.
 * For convenience, these scales are also used in smoothing the average
 * (smoothed = (1/scale)sample + ((scale-1)/scale)smoothed).
 * With these scales, srtt has 3 bits to the right of the binary point,
 * and thus an "ALPHA" of 0.875.  rttvar has 2 bits to the right of the
 * binary point, and is smoothed with an ALPHA of 0.75.
 */
#define TCP_RTT_SHIFT 3 /* shift for srtt; 3 bits frac. */
#define TCP_RTTVAR_SHIFT 2 /* multiplier for rttvar; 2 bits */

/*
 * The initial retransmission should happen at rtt + 4 * rttvar.
 * Because of the way we do the smoothing, srtt and rttvar
 * will each average +1/2 tick of bias.  When we compute
 * the retransmit timer, we want 1/2 tick of rounding and
 * 1 extra tick because of +-1/2 tick uncertainty in the
 * firing of the timer.  The bias will give us exactly the
 * 1.5 tick we need.  But, because the bias is
 * statistical, we have to test that we don't drop below
 * the minimum feasible timer (which is 2 ticks).
 * This macro assumes that the value of 1<<TCP_RTTVAR_SHIFT
 * is the same as the multiplier for rttvar.
 */
#define TCP_REXMTVAL(tp) ((((tp)->t_srtt >> TCP_RTT_SHIFT) + (tp)->t_rttvar) >> 2)

/*
 * Compute the initial window for slow start.
 */
#define TCP_INITIAL_WINDOW(iw, segsz) (((iw) == 0) ? (min(4 * (segsz), max(2 * (segsz), 4380))) : ((u32)(segsz) * (iw)))

/*
 * TCP statistics.
 * Many of these should be kept per connection,
 * but that's inconvenient at the moment.
 */
struct tcpstat {
    u64 tcps_connattempt; /* connections initiated */
    u64 tcps_accepts; /* connections accepted */
    u64 tcps_connects; /* connections established */
    u64 tcps_drops; /* connections dropped */
    u64 tcps_conndrops; /* embryonic connections dropped */
    u64 tcps_closed; /* conn. closed (includes drops) */
    u64 tcps_segstimed; /* segs where we tried to get rtt */
    u64 tcps_rttupdated; /* times we succeeded */
    u64 tcps_delack; /* delayed acks sent */
    u64 tcps_timeoutdrop; /* conn. dropped in rxmt timeout */
    u64 tcps_rexmttimeo; /* retransmit timeouts */
    u64 tcps_persisttimeo; /* persist timeouts */
    u64 tcps_keeptimeo; /* keepalive timeouts */
    u64 tcps_keepprobe; /* keepalive probes sent */
    u64 tcps_keepdrops; /* connections dropped in keepalive */
    u64 tcps_persistdrops; /* connections dropped in persist */
    u64 tcps_connsdrained; /* connections drained due to memory
					   shortage */
    u64 tcps_mtublackhole; /* Sony: path MTU discovery turned off after retransmits */

    u64 tcps_sndtotal; /* total packets sent */
    u64 tcps_sndpack; /* data packets sent */
    u64 tcps_sndbyte; /* data bytes sent */
    u64 tcps_sndrexmitpack; /* data packets retransmitted */
    u64 tcps_sndrexmitbyte; /* data bytes retransmitted */
    u64 tcps_sndacks; /* ack-only packets sent */
    u64 tcps_sndprobe; /* window probes sent */
    u64 tcps_sndurg; /* packets sent with URG only */
    u64 tcps_sndwinup; /* window update-only packets sent */
    u64 tcps_sndctrl; /* control (SYN|FIN|RST) packets sent */

    u64 tcps_rcvtotal; /* total packets received */
    u64 tcps_rcvpack; /* packets received in sequence */
    u64 tcps_rcvbyte; /* bytes received in sequence */
    u64 tcps_rcvbadsum; /* packets received with ccksum errs */
    u64 tcps_rcvbadoff; /* packets received with bad offset */
    u64 tcps_rcvmemdrop; /* packets dropped for lack of memory */
    u64 tcps_rcvshort; /* packets received too short */
    u64 tcps_rcvduppack; /* duplicate-only packets received */
    u64 tcps_rcvdupbyte; /* duplicate-only bytes received */
    u64 tcps_rcvpartduppack; /* packets with some duplicate data */
    u64 tcps_rcvpartdupbyte; /* dup. bytes in part-dup. packets */
    u64 tcps_rcvoopack; /* out-of-order packets received */
    u64 tcps_rcvoobyte; /* out-of-order bytes received */
    u64 tcps_rcvpackafterwin; /* packets with data after window */
    u64 tcps_rcvbyteafterwin; /* bytes rcvd after window */
    u64 tcps_rcvafterclose; /* packets rcvd after "close" */
    u64 tcps_rcvwinprobe; /* rcvd window probe packets */
    u64 tcps_rcvdupack; /* rcvd duplicate acks */
    u64 tcps_rcvacktoomuch; /* rcvd acks for unsent data */
    u64 tcps_rcvackpack; /* rcvd ack packets */
    u64 tcps_rcvackbyte; /* bytes acked by rcvd acks */
    u64 tcps_rcvwinupd; /* rcvd window update packets */
    u64 tcps_pawsdrop; /* segments dropped due to PAWS */
    u64 tcps_predack; /* times hdr predict ok for acks */
    u64 tcps_preddat; /* times hdr predict ok for data pkts */

    u64 tcps_pcbhashmiss; /* input packets missing pcb hash */
    u64 tcps_noport; /* no socket on port */
    u64 tcps_badsyn; /* received ack for which we have
					   no SYN in compressed state */

    /* These statistics deal with the SYN cache. */
    u64 tcps_sc_added; /* # of entries added */
    u64 tcps_sc_completed; /* # of connections completed */
    u64 tcps_sc_timed_out; /* # of entries timed out */
    u64 tcps_sc_overflowed; /* # dropped due to overflow */
    u64 tcps_sc_reset; /* # dropped due to RST */
    u64 tcps_sc_unreach; /* # dropped due to ICMP unreach */
    u64 tcps_sc_bucketoverflow; /* # dropped due to bucket overflow */
    u64 tcps_sc_aborted; /* # of entries aborted (no mem) */
    u64 tcps_sc_dupesyn; /* # of duplicate SYNs received */
    u64 tcps_sc_dropped; /* # of SYNs dropped (no route/mem) */
    u64 tcps_sc_collisions; /* # of hash collisions */
    u64 tcps_sc_retransmitted; /* # of retransmissions */
};

/*
 * Names for TCP sysctl objects.
 */
#define TCPCTL_RFC1323 1 /* RFC1323 timestamps/scaling */
#define TCPCTL_SENDSPACE 2 /* default send buffer */
#define TCPCTL_RECVSPACE 3 /* default recv buffer */
#define TCPCTL_MSSDFLT 4 /* default seg size */
#define TCPCTL_SYN_CACHE_LIMIT 5 /* max size of comp. state engine */
#define TCPCTL_SYN_BUCKET_LIMIT 6 /* max size of hash bucket */
#define TCPCTL_SYN_CACHE_INTER 7 /* interval of comp. state timer */
#define TCPCTL_INIT_WIN 8 /* initial window */
#define TCPCTL_MSS_IFMTU 9 /* mss from interface, not in_maxmtu */
#define TCPCTL_SACK 10 /* RFC2018 selective acknowledgement */
#define TCPCTL_WSCALE 11 /* RFC1323 window scaling */
#define TCPCTL_TSTAMP 12 /* RFC1323 timestamps */
#define TCPCTL_COMPAT_42 13 /* 4.2BSD TCP bug work-arounds */
#define TCPCTL_CWM 14 /* Congestion Window Monitoring */
#define TCPCTL_CWM_BURSTSIZE 15 /* burst size allowed by CWM */
#define TCPCTL_ACK_ON_PUSH 16 /* ACK immediately on PUSH */
#define TCPCTL_KEEPIDLE 17 /* keepalive idle time */
#define TCPCTL_KEEPINTVL 18 /* keepalive probe interval */
#define TCPCTL_KEEPCNT 19 /* keepalive count */
#define TCPCTL_SLOWHZ 20 /* PR_SLOWHZ (read-only) */
#define TCPCTL_NEWRENO 21 /* NewReno Congestion Control */
#define TCPCTL_LOG_REFUSED 22 /* Log refused connections */
#define TCPCTL_RSTPPSLIMIT 24 /* RST pps limit */
#define TCPCTL_STATS 25 /* Sony: struct tcpstat (read-only) */
#define TCPCTL_MAXID 26

#define TCPCTL_NAMES                           \
    {                                          \
        { 0, 0 },                              \
        { "rfc1323", CTLTYPE_INT },            \
        { "sendspace", CTLTYPE_INT },          \
        { "recvspace", CTLTYPE_INT },          \
        { "mssdflt", CTLTYPE_INT },            \
        { "syn_cache_limit", CTLTYPE_INT },    \
        { "syn_bucket_limit", CTLTYPE_INT },   \
        { "syn_cache_interval", CTLTYPE_INT }, \
        { "init_win", CTLTYPE_INT },           \
        { "mss_ifmtu", CTLTYPE_INT },          \
        { "sack", CTLTYPE_INT },               \
        { "win_scale", CTLTYPE_INT },          \
        { "timestamps", CTLTYPE_INT },         \
        { "compat_42", CTLTYPE_INT },          \
        { "cwm", CTLTYPE_INT },                \
        { "cwm_burstsize", CTLTYPE_INT },      \
        { "ack_on_push", CTLTYPE_INT },        \
        { "keepidle", CTLTYPE_INT },           \
        { "keepintvl", CTLTYPE_INT },          \
        { "keepcnt", CTLTYPE_INT },            \
        { "slowhz", CTLTYPE_INT },             \
        { "newreno", CTLTYPE_INT },            \
        { "log_refused", CTLTYPE_INT },        \
        { 0, 0 },                              \
        { "rstppslimit", CTLTYPE_INT },        \
        { "stats", CTLTYPE_STRUCT },           \
    }

extern struct inpcbtable tcbtable; /* head of queue of active tcpcb's */
extern struct tcpstat tcpstat; /* tcp statistics */
extern u32 tcp_now; /* for RFC 1323 timestamps */
extern s32 tcp_do_rfc1323; /* enabled/disabled? */
extern s32 tcp_do_sack; /* SACK enabled/disabled? */
extern s32 tcp_do_win_scale; /* RFC1323 window scaling enabled/disabled? */
extern s32 tcp_do_timestamps; /* RFC1323 timestamps enabled/disabled? */
extern s32 tcp_do_newreno; /* Use the New Reno algorithms */
extern s32 tcp_mssdflt; /* default seg size */
extern s32 tcp_rttdflt; /* initial round trip time, in seconds */
extern s32 tcprexmtthresh; /* duplicate acks before a fast retransmit */
extern s32 tcbhashsize;
extern s32 tcp_init_win; /* initial window */
extern s32 tcp_mss_ifmtu; /* take MSS from interface, not in_maxmtu */
extern s32 tcp_compat_42; /* work around ancient broken TCP peers */
extern s32 tcp_cwm; /* enable Congestion Window Monitoring */
extern s32 tcp_cwm_burstsize; /* burst size allowed by CWM */
extern s32 tcp_ack_on_push; /* ACK immediately on PUSH */
extern s32 tcp_syn_cache_limit; /* max entries for compressed state engine */
extern s32 tcp_syn_bucket_limit; /* max entries per hash bucket */
extern s32 tcp_syn_cache_interval; /* compressed state timer */
extern s32 tcp_log_refused; /* log refused connections */

extern s32 tcp_rst_ppslim;

extern s32 tcp_syn_cache_size;
extern struct syn_cache_head tcp_syn_cache[];
extern u32 syn_cache_count;

#define TCPCTL_VARIABLES                   \
    {                                      \
        { 0, 0, 0, 0 },                    \
        { 1, 0, &tcp_do_rfc1323, 0 },      \
        { 1, 0, &tcp_sendspace, 0 },       \
        { 1, 0, &tcp_recvspace, 0 },       \
        { 1, 0, &tcp_mssdflt, 0 },         \
        { 1, 0, &tcp_syn_cache_limit, 0 }, \
        { 1, 0, &tcp_syn_bucket_limit, 0 },\
        { 1, 0, &tcp_syn_cache_interval, 0 },\
        { 1, 0, &tcp_init_win, 0 },        \
        { 1, 0, &tcp_mss_ifmtu, 0 },       \
        { 1, 0, &tcp_do_sack, 0 },         \
        { 1, 0, &tcp_do_win_scale, 0 },    \
        { 1, 0, &tcp_do_timestamps, 0 },   \
        { 1, 0, &tcp_compat_42, 0 },       \
        { 1, 0, &tcp_cwm, 0 },             \
        { 1, 0, &tcp_cwm_burstsize, 0 },   \
        { 1, 0, &tcp_ack_on_push, 0 },     \
        { 1, 0, &tcp_keepidle, 0 },        \
        { 1, 0, &tcp_keepintvl, 0 },       \
        { 1, 0, &tcp_keepcnt, 0 },         \
        { 1, 1, 0, PR_SLOWHZ },            \
        { 1, 0, &tcp_do_newreno, 0 },      \
        { 1, 0, &tcp_log_refused, 0 },     \
        { 0, 0, 0, 0 },                    \
        { 1, 0, &tcp_rst_ppslim, 0 },      \
        { 0, 0, 0, 0 },                    \
    }

s32 tcp_attach(struct socket *);
void tcp_canceltimers(struct tcpcb *);
struct tcpcb *tcp_close(struct tcpcb *);
void *tcp_ctlinput(s32, struct sockaddr *, void *);
s32 tcp_ctloutput(s32, struct socket *, s32, s32, struct mbuf **);
struct tcpcb *tcp_disconnect(struct tcpcb *);
struct tcpcb *tcp_drop(struct tcpcb *, s32);
void tcp_dooptions(struct tcpcb *, u8 *, s32, struct tcphdr *, struct tcp_opt_info *);
void tcp_drain(void);
void tcp_established(struct tcpcb *);
void tcp_fasttimo(void);
s32 tcp_freeq(struct tcpcb *);
void tcp_init(void);
void tcp_input(struct mbuf *, ...);
u32 tcp_mss_to_advertise(const struct ifnet *, s32, struct tcpcb *);
void tcp_mss_from_peer(struct tcpcb *, s32);
void tcp_mtudisc(struct inpcb *, s32);
struct tcpcb *tcp_newtcpcb(s32, void *);
void tcp_notify(struct inpcb *, s32);
u32 tcp_optlen(struct tcpcb *);
s32 tcp_output(struct tcpcb *);
void tcp_pulloutofband(struct socket *, struct tcphdr *, struct mbuf *, s32);
void tcp_quench(struct inpcb *, s32);
s32 tcp_reass(struct tcpcb *, struct tcphdr *, struct mbuf *, s32 *);
s32 tcp_respond(struct tcpcb *, struct mbuf *, struct mbuf *, struct tcphdr *, u32, u32, s32);
void tcp_rmx_rtt(struct tcpcb *);
void tcp_segsize(struct tcpcb *, s32 *, s32 *);
void tcp_setpersist(struct tcpcb *);
void tcp_slowtimo(void);
void tcp_timer_init(void);
void tcp_udpp2p_reset(struct sockaddr_in *);
struct mbuf *tcp_template(struct tcpcb *);
struct tcpcb *tcp_timers(struct tcpcb *, s32);
struct tcpcb *tcp_usrclosed(struct tcpcb *);
s32 tcp_sysctl(s32 *, u32, void *, u32 *, void *, u32);
s32 tcp_usrreq(struct socket *, s32, struct mbuf *, struct mbuf *, struct mbuf *);
void tcp_xmit_timer(struct tcpcb *, s32);
u32 tcp_new_iss(void *, u32, u32);

s32 syn_cache_add(struct sockaddr *, struct sockaddr *, struct tcphdr *, u32, struct socket *, struct mbuf *, u8 *, s32,
    struct tcp_opt_info *, u16);
void syn_cache_unreach(struct sockaddr *, struct sockaddr *, struct tcphdr *);
struct socket *syn_cache_get(
    struct sockaddr *, struct sockaddr *, struct tcphdr *, u32, u32, struct socket *so, struct mbuf *);
void syn_cache_init(void);
void syn_cache_insert(struct syn_cache *, struct tcpcb *);
void syn_cache_reset(struct sockaddr *, struct sockaddr *, struct tcphdr *);
s32 syn_cache_respond(struct syn_cache *, struct mbuf *);
void syn_cache_timer(void);
void syn_cache_cleanup(struct tcpcb *);

s32 tcp_newreno(struct tcpcb *, struct tcphdr *);

#endif /* INET_TCP_VAR_H */
