/*	$NetBSD: route.h,v 1.22.4.2 2002/11/13 00:35:00 itojun Exp $	*/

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
 *	@(#)route.h	8.5 (Berkeley) 2/8/95
 */

/* NetBSD 1.5's sys/net/route.h. */

#ifndef INET_ROUTE_H
#define INET_ROUTE_H

#include <common/types.h>

#include "queue.h"
#include "radix.h"
#include "socket.h"

struct ifaddr;
struct ifnet;

/*
 * A route consists of a destination address and a reference to a routing entry. These are often held by protocols in
 * their control blocks, e.g. inpcb.
 */
struct route {
    struct rtentry *ro_rt; /* 0 */
    struct sockaddr ro_dst; /* 4 */
}; /* size: 20 */

/*
 * These numbers are used by reliable protocols for determining retransmission behavior and are included in the
 * routing structure.
 */
/* The long types are NetBSD's: with other ones GCC does not order the memory accesses like the original. */
struct rt_metrics {
    unsigned long rmx_locks; /* 0: Kernel must leave these values alone */
    unsigned long rmx_mtu; /* 4: MTU for this path */
    unsigned long rmx_hopcount; /* 8: max hops expected */
    unsigned long rmx_expire; /* 12: lifetime for route, e.g. redirect */
    unsigned long rmx_recvpipe; /* 16: inbound delay-bandwith product */
    unsigned long rmx_sendpipe; /* 20: outbound delay-bandwith product */
    unsigned long rmx_ssthresh; /* 24: outbound gateway buffer limit */
    unsigned long rmx_rtt; /* 28: estimated round trip time */
    unsigned long rmx_rttvar; /* 32: estimated rtt variance */
    unsigned long rmx_pksent; /* 36: packets sent using this route */
}; /* size: 40 */

/*
 * We distinguish between routes to hosts and routes to networks, preferring the former if available. For each route we
 * infer the interface to use from the gateway address supplied when the route was entered. Routes that forward packets
 * through gateways are marked so that the output routines know to address the gateway rather than the ultimate
 * destination.
 */
struct rtentry {
    struct radix_node rt_nodes[2]; /* 0: tree glue, and other values */
#define rt_key(r)       ((struct sockaddr *)((r)->rt_nodes->rn_key))
#define rt_mask(r)      ((struct sockaddr *)((r)->rt_nodes->rn_mask))
    struct sockaddr *rt_gateway; /* 48: value */
    s32 rt_flags; /* 52: up/down?, host/net */
    s32 rt_refcnt; /* 56: # held references */
    unsigned long rt_use; /* 60: raw # packets forwarded */
    struct ifnet *rt_ifp; /* 64: the answer: interface to use */
    struct ifaddr *rt_ifa; /* 68: the answer: interface to use */
    struct sockaddr *rt_genmask; /* 72: for generation of cloned routes */
    void *rt_llinfo; /* 76: pointer to link level info cache */
    struct rt_metrics rt_rmx; /* 80: metrics used by rx'ing protocols */
    struct rtentry *rt_gwroute; /* 120: implied entry for gatewayed routes */
    LIST_HEAD(, rttimer) rt_timer; /* 124: queue of timeouts for misc funcs */
    struct rtentry *rt_parent; /* 128: parent of cloned route */
}; /* size: 132 */

#define RTF_UP          0x1 /* route usable */
#define RTF_GATEWAY     0x2 /* destination is a gateway */
#define RTF_HOST        0x4 /* host entry (net otherwise) */
#define RTF_REJECT      0x8 /* host or net unreachable */
#define RTF_DYNAMIC     0x10 /* created dynamically (by redirect) */
#define RTF_MODIFIED    0x20 /* modified dynamically (by redirect) */
#define RTF_DONE        0x40 /* message confirmed */
#define RTF_MASK        0x80 /* subnet mask present */
#define RTF_CLONING     0x100 /* generate new routes on use */
#define RTF_XRESOLVE    0x200 /* external daemon resolves name */
#define RTF_LLINFO      0x400 /* generated by ARP or ESIS */
#define RTF_STATIC      0x800 /* manually added */
#define RTF_BLACKHOLE   0x1000 /* just discard pkts (during updates) */
#define RTF_CLONED      0x2000 /* this is a cloned route */
#define RTF_PROTO2      0x4000 /* protocol specific routing flag */
#define RTF_PROTO1      0x8000 /* protocol specific routing flag */

/* Routing statistics. */
struct rtstat {
    s16 rts_badredirect; /* 0: bogus redirect calls */
    s16 rts_dynamic; /* 2: routes created by redirects */
    s16 rts_newgateway; /* 4: routes modified by redirects */
    s16 rts_unreach; /* 6: lookups which failed */
    s16 rts_wildcard; /* 8: lookups satisfied by a wildcard */
}; /* size: 10 */

/* Message types. */
#define RTM_ADD         0x1 /* Add Route */
#define RTM_DELETE      0x2 /* Delete Route */
#define RTM_CHANGE      0x3 /* Change Metrics or flags */
#define RTM_GET         0x4 /* Report Metrics */
#define RTM_LOSING      0x5 /* Kernel Suspects Partitioning */
#define RTM_REDIRECT    0x6 /* Told to use different route */
#define RTM_MISS        0x7 /* Lookup failed on this address */
#define RTM_LOCK        0x8 /* fix specified metrics */
#define RTM_RESOLVE     0xB /* req to resolve dst to LL addr */
#define RTM_NEWADDR     0xC /* address being added to iface */
#define RTM_DELADDR     0xD /* address being removed from iface */

#define RTV_MTU         0x1 /* init or lock _mtu */

/* Index offsets for sockaddr array for alternate internal encoding. */
#define RTAX_DST        0 /* destination sockaddr present */
#define RTAX_GATEWAY    1 /* gateway sockaddr present */
#define RTAX_NETMASK    2 /* netmask sockaddr present */
#define RTAX_GENMASK    3 /* cloning mask sockaddr present */
#define RTAX_IFP        4 /* interface name sockaddr present */
#define RTAX_IFA        5 /* interface addr sockaddr present */
#define RTAX_AUTHOR     6 /* sockaddr for author of redirect */
#define RTAX_BRD        7 /* for NEWADDR, broadcast or p-p dest addr */
#define RTAX_MAX        8 /* size of array to allocate */

struct rt_addrinfo {
    s32 rti_addrs;
    struct sockaddr *rti_info[RTAX_MAX];
};

struct route_cb {
    s32 ip_count;
    s32 ip6_count;
    s32 ipx_count;
    s32 ns_count;
    s32 iso_count;
    s32 any_count;
};

/*
 * This structure, and the prototypes for the rt_timer_{init,remove_all,add,timer} functions all used with the kind
 * permission of BSDI. These allow functions to be called for routes at specific times.
 */
struct rttimer {
    TAILQ_ENTRY(rttimer) rtt_next; /* 0: entry on timer queue */
    LIST_ENTRY(rttimer) rtt_link; /* 8: multiple timers per rtentry */
    struct rttimer_queue *rtt_queue; /* 16: back pointer to queue */
    struct rtentry *rtt_rt; /* 20: Back pointer to the route */
    void (*rtt_func)(struct rtentry *rt, struct rttimer *r); /* 24 */
    s32 rtt_time; /* 28: When this timer was registered */
}; /* size: 32 */

struct rttimer_queue {
    s32 rtq_timeout; /* 0 */
    TAILQ_HEAD(, rttimer) rtq_head; /* 4 */
    LIST_ENTRY(rttimer_queue) rtq_link; /* 12 */
}; /* size: 20 */

#define RTFREE(rt)                                              \
    do {                                                        \
        if ((rt)->rt_refcnt <= 1)                               \
            rtfree(rt);                                         \
        else                                                    \
            (rt)->rt_refcnt--;                                  \
    } while (0)

/* route.c */
extern struct route_cb route_cb;
extern struct rtstat rtstat;
extern struct radix_node_head *rt_tables[AF_MAX + 1];

void route_init(void);
void rtalloc(struct route *ro);
struct rtentry *rtalloc1(struct sockaddr *dst, s32 report);
void rtfree(struct rtentry *rt);
void rtredirect(struct sockaddr *dst, struct sockaddr *gateway, struct sockaddr *netmask, s32 flags,
    struct sockaddr *src, struct rtentry **rtp);
s32 rtioctl(u32 req, void *data);
struct ifaddr *ifa_ifwithroute(s32 flags, struct sockaddr *dst, struct sockaddr *gateway);
s32 rtrequest(s32 req, struct sockaddr *dst, struct sockaddr *gateway, struct sockaddr *netmask, s32 flags,
    struct rtentry **ret_nrt);
s32 rt_setgate(struct rtentry *rt0, struct sockaddr *dst, struct sockaddr *gate);
void rt_maskedcopy(struct sockaddr *src, struct sockaddr *dst, struct sockaddr *netmask);
s32 rtinit(struct ifaddr *ifa, s32 cmd, s32 flags);
struct rttimer_queue *rt_timer_queue_create(u32 timeout);
void rt_timer_queue_change(struct rttimer_queue *rtq, s32 timeout);
void rt_timer_queue_destroy(struct rttimer_queue *rtq, s32 destroy);
void rt_timer_remove_all(struct rtentry *rt);
s32 rt_timer_add(struct rtentry *rt, void (*func)(struct rtentry *rt, struct rttimer *r), struct rttimer_queue *queue);
void rt_timer_timer(void *arg);

/* rtsock.c */
void rt_missmsg(s32 type, struct rt_addrinfo *rtinfo, s32 flags, s32 error);
void rt_newaddrmsg(s32 cmd, struct ifaddr *ifa, s32 error, struct rtentry *rt);

/*
 * Kernel resident routing tables.
 *
 * The routing tables are initialized when interface addresses
 * are set by making entries for all directly connected interfaces.
 */

/*
 * rmx_rtt and rmx_rttvar are stored as microseconds;
 * RTTTOPRHZ(rtt) converts to a value suitable for use
 * by a protocol slowtimo counter.
 */
#define RTM_RTTUNIT 1000000 /* units for rtt, rttvar, as units per sec */

#define RTTTOPRHZ(r) ((r) / (RTM_RTTUNIT / PR_SLOWHZ))

/*
 * Following structure necessary for 4.3 compatibility;
 * We should eventually move it to a compat file.
 */
struct ortentry {
    u32 rt_hash; /* to speed lookups */
    struct sockaddr rt_dst; /* key */
    struct sockaddr rt_gateway; /* value */
    s16 rt_flags; /* up/down?, host/net */
    s16 rt_refcnt; /* # held references */
    u32 rt_use; /* raw # packets forwarded */
    struct ifnet *rt_ifp; /* the answer: interface to use */
};

/*
 * Structures for routing messages.
 */
struct rt_msghdr {
    u16 rtm_msglen; /* to skip over non-understood messages */
    u8 rtm_version; /* future binary compatibility */
    u8 rtm_type; /* message type */
    u16 rtm_index; /* index for associated ifp */
    s32 rtm_flags; /* flags, incl. kern & message, e.g. DONE */
    s32 rtm_addrs; /* bitmask identifying sockaddrs in msg */
    s32 rtm_pid; /* identify sender */
    s32 rtm_seq; /* for sender to identify action */
    s32 rtm_errno; /* why failed */
    s32 rtm_use; /* from rtentry */
    unsigned long rtm_inits; /* which metrics we are initializing */
    struct rt_metrics rtm_rmx; /* metrics themselves */
};

#define RTM_VERSION 3 /* Up the ante and ignore older versions */
#define RTM_OLDADD 0x9 /* caused by SIOCADDRT */
#define RTM_OLDDEL 0xa /* caused by SIOCDELRT */
#define RTM_OIFINFO 0xe /* Old (pre-1.5) RTM_IFINFO message */
#define RTM_IFINFO 0xf /* iface/link going up/down etc. */
#define RTM_IFANNOUNCE 0x10 /* iface arrival/departure */
#define RTV_HOPCOUNT 0x2 /* init or lock _hopcount */
#define RTV_EXPIRE 0x4 /* init or lock _hopcount */
#define RTV_RPIPE 0x8 /* init or lock _recvpipe */
#define RTV_SPIPE 0x10 /* init or lock _sendpipe */
#define RTV_SSTHRESH 0x20 /* init or lock _ssthresh */
#define RTV_RTT 0x40 /* init or lock _rtt */
#define RTV_RTTVAR 0x80 /* init or lock _rttvar */

/*
 * Bitmask values for rtm_addr.
 */
#define RTA_DST 0x1 /* destination sockaddr present */

#define RTA_GATEWAY 0x2 /* gateway sockaddr present */
#define RTA_NETMASK 0x4 /* netmask sockaddr present */
#define RTA_GENMASK 0x8 /* cloning mask sockaddr present */
#define RTA_IFP 0x10 /* interface name sockaddr present */
#define RTA_IFA 0x20 /* interface addr sockaddr present */
#define RTA_AUTHOR 0x40 /* sockaddr for author of redirect */
#define RTA_BRD 0x80 /* for NEWADDR, broadcast or p-p dest addr */

/*
 * This structure, and the prototypes for the rt_timer_{init,remove_all,
 * add,timer} functions all used with the kind permission of BSDI.
 * These allow functions to be called for routes at specific times.
 */

struct socket;

s32 route_output(struct mbuf *, ...);
s32 route_usrreq(struct socket *, s32, struct mbuf *, struct mbuf *, struct mbuf *);

void rt_ifannouncemsg(struct ifnet *, s32);
void rt_ifmsg(struct ifnet *);
void rt_setmetrics(u32, struct rt_metrics *, struct rt_metrics *);

#endif /* INET_ROUTE_H */
