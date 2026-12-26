/*	$NetBSD: ip_var.h,v 1.41.4.1 2000/08/26 16:38:33 tron Exp $	*/

/*
 * Copyright (c) 1982, 1986, 1993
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
 *	@(#)ip_var.h	8.2 (Berkeley) 1/9/95
 */

/* The parts of NetBSD 1.5's sys/netinet/ip_var.h which pspnet_inet uses. */

#ifndef INET_IP_VAR_H
#define INET_IP_VAR_H

#include <common/types.h>

struct ifnet;
struct in_multi;

#define IP_MAX_MEMBERSHIPS  20 /* per socket; must fit in one mbuf */

/* Structure attached to inpcb.inp_moptions and passed to ip_output when IP multicast options are in use. */
struct ip_moptions {
    struct ifnet *imo_multicast_ifp; /* 0: ifp for outgoing multicasts */
    u8 imo_multicast_ttl; /* 4: TTL for outgoing multicasts */
    u8 imo_multicast_loop; /* 5: 1 => hear sends if a member */
    u16 imo_num_memberships; /* 6: no. memberships this socket */
    struct in_multi *imo_membership[IP_MAX_MEMBERSHIPS]; /* 8 */
};

/* ip_output.c */
void ip_freemoptions(struct ip_moptions *imo);

/*
 * Overlay for ip header used by other protocols (tcp, udp).
 */
struct ipovly {
    u8 ih_x1[9]; /* (unused) */
    u8 ih_pr; /* protocol */
    u16 ih_len; /* protocol length */
    struct in_addr ih_src; /* source internet address */
    struct in_addr ih_dst; /* destination internet address */
} __attribute__((__packed__));

/*
 * Ip (reassembly or sequence) queue structures.
 *
 * XXX -- The following explains why the ipqe_m field is here, for TCP's use:
 * We want to avoid doing m_pullup on incoming packets but that
 * means avoiding dtom on the tcp reassembly code.  That in turn means
 * keeping an mbuf pointer in the reassembly queue (since we might
 * have a cluster).  As a quick hack, the source & destination
 * port numbers (which are no longer needed once we've located the
 * tcpcb) are overlayed with an mbuf pointer.
 */
LIST_HEAD(ipqehead, ipqent);

struct ipqent {
    LIST_ENTRY(ipqent) ipqe_q;
    union {
        struct ip *_ip;
        struct tcpiphdr *_tcp;
    } _ipqe_u1;
    struct mbuf *ipqe_m; /* mbuf contains packet */
    u8 ipqe_mff; /* for IP fragmentation */
    /*
     * The following are used in TCP reassembly
     */
    LIST_ENTRY(ipqent) ipqe_timeq;
    u32 ipqe_seq;
    u32 ipqe_len;
    u32 ipqe_flags;
};

#define ipqe_ip _ipqe_u1._ip
#define ipqe_tcp _ipqe_u1._tcp

/*
 * Ip reassembly queue structure.  Each fragment
 * being reassembled is attached to one of these structures.
 * They are timed out after ipq_ttl drops to 0, and may also
 * be reclaimed if memory becomes tight.
 */
struct ipq {
    LIST_ENTRY(ipq) ipq_q; /* to other reass headers */
    u8 ipq_ttl; /* time for reass q to live */
    u8 ipq_p; /* protocol of this fragment */
    u16 ipq_id; /* sequence id for reassembly */
    struct ipqehead ipq_fragq; /* to ip fragment queue */
    struct in_addr ipq_src, ipq_dst;
};

/*
 * Structure stored in mbuf in inpcb.ip_options
 * and passed to ip_output when ip options are in use.
 * The actual length of the options (including ipopt_dst)
 * is in m_len.
 */
#define MAX_IPOPTLEN 40

struct ipoption {
    struct in_addr ipopt_dst; /* first-hop dst if source routed */
    s8 ipopt_list[MAX_IPOPTLEN]; /* options proper */
};

struct ipstat {
    u64 ips_total; /* total packets received */
    u64 ips_badsum; /* checksum bad */
    u64 ips_tooshort; /* packet too short */
    u64 ips_toosmall; /* not enough data */
    u64 ips_badhlen; /* ip header length < data size */
    u64 ips_badlen; /* ip length < ip header length */
    u64 ips_fragments; /* fragments received */
    u64 ips_fragdropped; /* frags dropped (dups, out of space) */
    u64 ips_fragtimeout; /* fragments timed out */
    u64 ips_forward; /* packets forwarded */
    u64 ips_fastforward; /* packets fast forwarded */
    u64 ips_cantforward; /* packets rcvd for unreachable dest */
    u64 ips_redirectsent; /* packets forwarded on same net */
    u64 ips_noproto; /* unknown or unsupported protocol */
    u64 ips_delivered; /* datagrams delivered to upper level*/
    u64 ips_localout; /* total ip packets generated here */
    u64 ips_odropped; /* lost packets due to nobufs, etc. */
    u64 ips_reassembled; /* total packets reassembled ok */
    u64 ips_fragmented; /* datagrams sucessfully fragmented */
    u64 ips_ofragments; /* output fragments created */
    u64 ips_cantfrag; /* don't fragment flag was set, etc. */
    u64 ips_badoptions; /* error in option processing */
    u64 ips_noroute; /* packets discarded due to no route */
    u64 ips_badvers; /* ip version != 4 */
    u64 ips_rawout; /* total raw ip packets generated */
    u64 ips_badfrags; /* malformed fragments (bad length) */
    u64 ips_rcvmemdrop; /* frags dropped for lack of memory */
    u64 ips_toolong; /* ip length > max ip packet size */
    u64 ips_nogif; /* no match gif found */
};

#define IPFLOW_HASHBITS 6 /* should not be a multiple of 8 */

struct ipflow {
    LIST_ENTRY(ipflow) ipf_list; /* next in active list */
    LIST_ENTRY(ipflow) ipf_hash; /* next ipflow in bucket */
    struct in_addr ipf_dst; /* destination address */
    struct in_addr ipf_src; /* source address */
    u8 ipf_tos; /* type-of-service */
    struct route ipf_ro; /* associated route entry */
    u32 ipf_uses; /* number of uses in this period */
    u32 ipf_last_uses; /* number of uses in last period */
    u32 ipf_dropped; /* ENOBUFS returned by if_output */
    u32 ipf_errors; /* other errors returned by if_output */
    u32 ipf_timer; /* lifetime timer */
    s32 ipf_start; /* creation time */
};

/* flags passed to ip_output as last parameter */
#define IP_FORWARDING 0x1 /* most of ip header exists */

#define IP_RAWOUTPUT 0x2 /* raw ip header exists */
#define IP_RETURNMTU 0x4 /* pass back mtu on EMSGSIZE */
#define IP_MTUDISC 0x400 /* pMTU discovery, set DF */
#define IP_ROUTETOIF SO_DONTROUTE /* bypass routing tables */
#define IP_ALLOWBROADCAST SO_BROADCAST /* can send broadcast packets */

extern u16 ip_id; /* ip packet ctr, for ids */
extern s32 ip_defttl; /* default IP ttl */
extern s32 ipforwarding; /* ip forwarding */
extern s32 ip_mtudisc; /* mtu discovery */
extern u32 ip_mtudisc_timeout; /* seconds to timeout mtu discovery */
extern s32 anonportmin; /* minimum ephemeral port */
extern s32 anonportmax; /* maximum ephemeral port */
extern s32 lowportmin; /* minimum reserved port */
extern s32 lowportmax; /* maximum reserved port */
extern struct rttimer_queue *ip_mtudisc_timeout_q;
extern struct pool ipqent_pool;

struct inpcb;

s32 ip_ctloutput(s32, struct socket *, s32, s32, struct mbuf **);
s32 ip_dooptions(struct mbuf *);

void ip_drain(void);
void ip_forward(struct mbuf *, s32);
void ip_freef(struct ipq *);

s32 ip_getmoptions(s32, struct ip_moptions *, struct mbuf **);

void ip_init(void);
void in_proto_init(void); /* Sony, in in_proto.c */

s32 ip_optcopy(struct ip *, struct ip *);

u32 ip_optlen(struct inpcb *);

s32 ip_output(struct mbuf *, ...); /* m0, opt, ro, flags, imo, mtu_p */
s32 ip_pcbopts(struct mbuf **, struct mbuf *);

struct mbuf *ip_reass(struct ipqent *, struct ipq *);
struct in_ifaddr *ip_rtaddr(struct in_addr);

void ip_savecontrol(struct inpcb *, struct mbuf **, struct ip *, struct mbuf *);

s32 ip_setmoptions(s32, struct ip_moptions **, struct mbuf *);

void ip_slowtimo(void);

struct mbuf *ip_srcroute(void);

void ip_stripoptions(struct mbuf *, struct mbuf *);

s32 ip_sysctl(s32 *, u32, void *, u32 *, void *, u32);

void ipintr(void);

s32 rip_ctloutput(s32, struct socket *, s32, s32, struct mbuf **);

void rip_init(void);
void rip_input(struct mbuf *, ...);

s32 rip_output(struct mbuf *, ...);
s32 rip_usrreq(struct socket *, s32, struct mbuf *, struct mbuf *, struct mbuf *);




extern struct ipstat ipstat; /* ip statistics */

extern LIST_HEAD(ipqhead, ipq) ipq; /* ip reass. queue */

#endif /* INET_IP_VAR_H */
