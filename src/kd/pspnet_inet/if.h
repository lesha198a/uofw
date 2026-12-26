/*	$NetBSD: if.h,v 1.50.4.1 2000/12/31 17:57:43 jhawk Exp $	*/

/*-
 * Copyright (c) 1999, 2000 The NetBSD Foundation, Inc.
 * All rights reserved.
 *
 * This code is derived from software contributed to The NetBSD Foundation
 * by William Studnemund and Jason R. Thorpe.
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
 * Copyright (c) 1982, 1986, 1989, 1993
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
 *	@(#)if.h	8.3 (Berkeley) 2/9/95
 */

/* The interface structures of NetBSD 1.5's sys/net/if.h, with Sony's changes. */

#ifndef INET_IF_H
#define INET_IF_H

#include <common/types.h>

#include "queue.h"
#include "socket.h"

struct rtentry;

#define IFNAMSIZ        16

struct mbuf;
struct sockaddr_dl;

/* Statistics and other data about an interface. Without ifi_lastchange of NetBSD. */
struct if_data {
    u8 ifi_type; /* 0: ethernet, tokenring, etc. */
    u8 ifi_addrlen; /* 1: media address length */
    u8 ifi_hdrlen; /* 2: media header length */
    s32 ifi_link_state; /* 4: current link state */
    u64 ifi_mtu; /* 8: maximum transmission unit */
    u64 ifi_metric; /* 16: routing metric (external only) */
    u64 ifi_baudrate; /* 24: linespeed */
    u64 ifi_ipackets; /* 32: packets received on interface */
    u64 ifi_ierrors; /* 40: input errors on interface */
    u64 ifi_opackets; /* 48: packets sent on interface */
    u64 ifi_oerrors; /* 56: output errors on interface */
    u64 ifi_collisions; /* 64: collisions on csma interfaces */
    u64 ifi_ibytes; /* 72: total number of octets received */
    u64 ifi_obytes; /* 80: total number of octets sent */
    u64 ifi_imcasts; /* 88: packets received via multicast */
    u64 ifi_omcasts; /* 96: packets sent via multicast */
    u64 ifi_iqdrops; /* 104: dropped on input, this interface */
    u64 ifi_noproto; /* 112: destined for unsupported protocol */
}; /* size: 120 */

/* Queue of packets. */
struct ifqueue {
    struct mbuf *ifq_head; /* 0 */
    struct mbuf *ifq_tail; /* 4 */
    s32 ifq_len; /* 8 */
    s32 ifq_maxlen; /* 12 */
    s32 ifq_drops; /* 16 */
}; /* size: 20 */

/*
 * The network interface structure, allocated by ifhandle.prx (SceNetIfnet of net/ifhandle.h). What follows if_mtu
 * differs from NetBSD.
 */
struct ifnet {
    void *if_softc; /* 0: lower-level data for this if */
    TAILQ_ENTRY(ifnet) if_list; /* 4: all struct ifnets are chained */
    TAILQ_HEAD(, ifaddr) if_addrlist; /* 12: linked list of addresses per if */
    char if_xname[IFNAMSIZ]; /* 20: external name (name + unit) */
    s32 if_pcount; /* 36: number of promiscuous listeners */
    void *if_bpf; /* 40: packet filter structure */
    u16 if_index; /* 44: numeric abbreviation for this if */
    s16 if_timer; /* 46: time 'til if_watchdog called */
    s16 if_flags; /* 48: up/down, broadcast, etc. */
    s16 if__pad1; /* 50 */
    struct if_data if_data; /* 56: statistics and other data about if */
    /* 176: output routine (enqueue) */
    s32 (*if_output)(struct ifnet *ifp, struct mbuf *m, struct sockaddr *dst, struct rtentry *rt);
    void (*if_input)(struct ifnet *ifp, struct mbuf *m); /* 180: input routine (from h/w driver) */
    void (*if_start)(struct ifnet *ifp); /* 184: initiate output routine */
    s32 (*if_ioctl)(struct ifnet *ifp, u32 cmd, char *data); /* 188: ioctl routine */
    s32 (*if_reset)(struct ifnet *ifp); /* 192: XXX bus reset routine */
    void (*if_watchdog)(struct ifnet *ifp); /* 196: timer routine */
    void (*if_drain)(struct ifnet *ifp); /* 200: routine to release resources */
    struct ifqueue if_snd; /* 204: output queue */
    struct sockaddr_dl *if_sadl; /* 224: pointer to our sockaddr_dl */
    u8 *if_broadcastaddr; /* 228: linklevel broadcast bytestring */
    struct ifprefix *if_prefixlist; /* 232: linked list of prefixes per if */
    u8 if_enaddr[6]; /* 236: ethernet address, not in NetBSD */
    u8 unk242[14]; /* 242: this and the rest is the same as in SceNetIfnet */
    SceUID ioctlSema; /* 256 */
    SceUID ioctlOkSema; /* 260 */
    s32 unk264; /* 264 */
    s32 ioctlResult; /* 268 */
    void *eventHead; /* 272 */
    void **eventTail; /* 276 */
    SceUID eventFlag; /* 280 */
    u32 eventFlagBits; /* 284 */
    u8 unk288[8]; /* 288: the PPP fields of struct sppp follow at 0x128 */
}; /* size: 296 */

#define IFF_UP          0x1 /* interface is up */
#define IFF_BROADCAST   0x2 /* broadcast address valid */
#define IFF_LOOPBACK    0x8 /* is a loopback net */
#define IFF_POINTOPOINT 0x10 /* interface is point-to-point link */

struct ifaddr_data {
    s64 ifad_inbytes;
    s64 ifad_outbytes;
};

/*
 * The ifaddr structure contains information about one address of an interface. They are maintained by the different
 * address families, are allocated and attached when an address is set, and are linked together so all addresses for
 * an interface can be located.
 */
struct ifaddr {
    struct sockaddr *ifa_addr; /* 0: address of interface */
    struct sockaddr *ifa_dstaddr; /* 4: other end of p-to-p link */
#define ifa_broadaddr   ifa_dstaddr /* broadcast address interface */
    struct sockaddr *ifa_netmask; /* 8: used to determine subnet */
    struct ifnet *ifa_ifp; /* 12: back-pointer to interface */
    TAILQ_ENTRY(ifaddr) ifa_list; /* 16: list of addresses for interface */
    struct ifaddr_data ifa_data; /* 24: statistics on the address */
    /* 40: check or clean routes (+ or -)'d */
    void (*ifa_rtrequest)(s32 req, struct rtentry *rt, struct sockaddr *sa);
    u32 ifa_flags; /* 44: mostly rt_flags for cloning */
    s32 ifa_refcnt; /* 48: count of references */
    s32 ifa_metric; /* 52: cost of going out this interface */
}; /* size: 56 */

/* ifafree() of net/route.c is in pspnet.prx. */
#define ifafree(ifa)    _sce_pspnet_ifafree(ifa)

#define IFAREF(ifa)     (ifa)->ifa_refcnt++

#define IFAFREE(ifa)                                            \
    do {                                                        \
        if (--(ifa)->ifa_refcnt == 0)                           \
            ifafree(ifa);                                       \
    } while (0)

/* if.c */
struct ifaddr *ifa_ifwithaddr(struct sockaddr *addr);
struct ifaddr *ifa_ifwithdstaddr(struct sockaddr *addr);
struct ifaddr *ifa_ifwithladdr(struct sockaddr *addr);
struct ifaddr *ifa_ifwithnet(struct sockaddr *addr);
struct ifaddr *ifaof_ifpforaddr(struct sockaddr *addr, struct ifnet *ifp);

/*  XXX fast fix for SNMP, going away soon */

struct proc;
struct socket;
struct ether_header;

#define IF_NAMESIZE IFNAMSIZ

/*
 * Structure describing a `cloning' interface.
 */
struct if_clone {
    LIST_ENTRY(if_clone) ifc_list; /* on list of cloners */
    const char *ifc_name; /* name of device, e.g. `gif' */
    u32 ifc_namelen; /* length of name */

    s32 (*ifc_create)(struct if_clone *, s32);
    void (*ifc_destroy)(struct ifnet *);
};

#define IF_CLONE_INITIALIZER(name, create, destroy) { { 0 }, name, sizeof(name) - 1, create, destroy }

/*
 * Structure used to query names of interface cloners.
 */
struct if_clonereq {
    s32 ifcr_total; /* total cloners (out) */
    s32 ifcr_count; /* room for this many in user buffer */
    char *ifcr_buffer; /* buffer for cloner names */
};

/*
 * Values for if_link_state.
 */
#define LINK_STATE_UNKNOWN 0 /* link invalid/unknown */

#define LINK_STATE_DOWN 1 /* link is down */
#define LINK_STATE_UP 2 /* link is up */

/*
 * Structure defining a queue for a network interface.
 *
 * (Would like to call this struct ``if'', but C isn't PL/1.)
 */
TAILQ_HEAD(ifnet_head, ifnet); /* the actual queue head */

#define if_mtu if_data.ifi_mtu
#define if_type if_data.ifi_type
#define if_addrlen if_data.ifi_addrlen
#define if_hdrlen if_data.ifi_hdrlen
#define if_metric if_data.ifi_metric
#define if_link_state if_data.ifi_link_state
#define if_baudrate if_data.ifi_baudrate
#define if_ipackets if_data.ifi_ipackets
#define if_ierrors if_data.ifi_ierrors
#define if_opackets if_data.ifi_opackets
#define if_oerrors if_data.ifi_oerrors
#define if_collisions if_data.ifi_collisions
#define if_ibytes if_data.ifi_ibytes
#define if_obytes if_data.ifi_obytes
#define if_imcasts if_data.ifi_imcasts
#define if_omcasts if_data.ifi_omcasts
#define if_iqdrops if_data.ifi_iqdrops
#define if_noproto if_data.ifi_noproto
#define IFF_DEBUG 0x4 /* turn on debugging */
#define IFF_NOTRAILERS 0x20 /* avoid use of trailers */
#define IFF_RUNNING 0x40 /* resources allocated */
#define IFF_NOARP 0x80 /* no address resolution protocol */
#define IFF_PROMISC 0x100 /* receive all packets */
#define IFF_ALLMULTI 0x200 /* receive all multicast packets */
#define IFF_OACTIVE 0x400 /* transmission in progress */
#define IFF_SIMPLEX 0x800 /* can't hear own transmissions */
#define IFF_LINK0 0x1000 /* per link layer defined bit */
#define IFF_LINK1 0x2000 /* per link layer defined bit */
#define IFF_LINK2 0x4000 /* per link layer defined bit */
#define IFF_MULTICAST 0x8000 /* supports multicast */

/* flags set internally only: */
#define IFF_CANTCHANGE \
    (IFF_BROADCAST | IFF_POINTOPOINT | IFF_RUNNING | IFF_OACTIVE | IFF_SIMPLEX | IFF_MULTICAST | IFF_ALLMULTI)

/*
 * Some convenience macros used for setting ifi_baudrate.
 * XXX 1000 vs. 1024? --thorpej@netbsd.org
 */
#define IF_Kbps(x) ((x) * 1000) /* kilobits/sec. */

#define IF_Mbps(x) (IF_Kbps((x) * 1000)) /* megabits/sec. */
#define IF_Gbps(x) (IF_Mbps((x) * 1000)) /* gigabits/sec. */

/*
 * Output queues (ifp->if_snd) and internetwork datagram level (pup level 1)
 * input routines have queues of messages stored on ifqueue structures
 * (defined above).  Entries are added to and deleted from these structures
 * by these macros, which should be called with ipl raised to splimp().
 */
#define IF_QFULL(ifq) ((ifq)->ifq_len >= (ifq)->ifq_maxlen)

#define IF_DROP(ifq) ((ifq)->ifq_drops++)

#define IF_ENQUEUE(ifq, m)                  \
    {                                       \
        (m)->m_nextpkt = 0;                 \
        if ((ifq)->ifq_tail == 0)           \
            (ifq)->ifq_head = m;            \
        else                                \
            (ifq)->ifq_tail->m_nextpkt = m; \
        (ifq)->ifq_tail = m;                \
        (ifq)->ifq_len++;                   \
    }

#define IF_PREPEND(ifq, m)                \
    {                                     \
        (m)->m_nextpkt = (ifq)->ifq_head; \
        if ((ifq)->ifq_tail == 0)         \
            (ifq)->ifq_tail = (m);        \
        (ifq)->ifq_head = (m);            \
        (ifq)->ifq_len++;                 \
    }

#define IF_DEQUEUE(ifq, m)                               \
    {                                                    \
        (m) = (ifq)->ifq_head;                           \
        if (m) {                                         \
            if (((ifq)->ifq_head = (m)->m_nextpkt) == 0) \
                (ifq)->ifq_tail = 0;                     \
            (m)->m_nextpkt = 0;                          \
            (ifq)->ifq_len--;                            \
        }                                                \
    }

#define IFQ_MAXLEN 50
#define IFNET_SLOWHZ 1 /* granularity is 1 second */
#define IFA_ROUTE RTF_UP /* route installed */

/*
 * The prefix structure contains information about one prefix
 * of an interface.  They are maintained by the different address families,
 * are allocated and attached when an prefix or an address is set,
 * and are linked together so all prfefixes for an interface can be located.
 */
struct ifprefix {
    struct sockaddr *ifpr_prefix; /* prefix of interface */
    struct ifnet *ifpr_ifp; /* back-pointer to interface */
    struct ifprefix *ifpr_next;
    u8 ifpr_plen; /* prefix length in bits */
    u8 ifpr_type; /* protocol dependent prefix type */
};

/*
 * Message format for use in obtaining information about interfaces
 * from sysctl and the routing socket.
 */
struct if_msghdr {
    u16 ifm_msglen; /* to skip over non-understood messages */
    u8 ifm_version; /* future binary compatability */
    u8 ifm_type; /* message type */
    s32 ifm_addrs; /* like rtm_addrs */
    s32 ifm_flags; /* value of if_flags */
    u16 ifm_index; /* index for associated ifp */
    struct if_data ifm_data; /* statistics and other data about if */
};

/*
 * Message format for use in obtaining information about interface addresses
 * from sysctl and the routing socket.
 */
struct ifa_msghdr {
    u16 ifam_msglen; /* to skip over non-understood messages */
    u8 ifam_version; /* future binary compatability */
    u8 ifam_type; /* message type */
    s32 ifam_addrs; /* like rtm_addrs */
    s32 ifam_flags; /* value of ifa_flags */
    u16 ifam_index; /* index for associated ifp */
    s32 ifam_metric; /* value of ifa_metric */
};

/*
 * Message format announcing the arrival or departure of a network interface.
 */
struct if_announcemsghdr {
    u16 ifan_msglen; /* to skip over non-understood messages */
    u8 ifan_version; /* future binary compatibility */
    u8 ifan_type; /* message type */
    u16 ifan_index; /* index for associated ifp */
    char ifan_name[IFNAMSIZ]; /* if name, e.g. "en0" */
    u16 ifan_what; /* what type of announcement */
};

#define IFAN_ARRIVAL 0 /* interface arrival */
#define IFAN_DEPARTURE 1 /* interface departure */

/*
 * Interface request structure used for socket
 * ioctl's.  All interface ioctl's must have parameter
 * definitions which begin with ifr_name.  The
 * remainder may be interface specific.
 */
struct ifreq {
    char ifr_name[IFNAMSIZ]; /* if name, e.g. "en0" */
    union {
        struct sockaddr ifru_addr;
        struct sockaddr ifru_dstaddr;
        struct sockaddr ifru_broadaddr;
        s16 ifru_flags;
        s32 ifru_metric;
        s32 ifru_mtu;
        u32 ifru_value;
        char *ifru_data;
    } ifr_ifru;
#define ifr_addr ifr_ifru.ifru_addr /* address */
#define ifr_dstaddr ifr_ifru.ifru_dstaddr /* other end of p-to-p link */
#define ifr_broadaddr ifr_ifru.ifru_broadaddr /* broadcast address */
#define ifr_flags ifr_ifru.ifru_flags /* flags */
#define ifr_metric ifr_ifru.ifru_metric /* metric */
#define ifr_mtu ifr_ifru.ifru_mtu /* mtu */
#define ifr_value ifr_ifru.ifru_value /* generic value */
#define ifr_media ifr_ifru.ifru_metric /* media options (overload) */
#define ifr_data ifr_ifru.ifru_data /* for use by interface */
};

struct ifaliasreq {
    char ifra_name[IFNAMSIZ]; /* if name, e.g. "en0" */
    struct sockaddr ifra_addr;
    struct sockaddr ifra_dstaddr;
#define ifra_broadaddr ifra_dstaddr
    struct sockaddr ifra_mask;
};

struct ifmediareq {
    char ifm_name[IFNAMSIZ]; /* if name, e.g. "en0" */
    s32 ifm_current; /* current media options */
    s32 ifm_mask; /* don't care mask */
    s32 ifm_status; /* media status */
    s32 ifm_active; /* active options */
    s32 ifm_count; /* # entries in ifm_ulist
						   array */
    s32 *ifm_ulist; /* media words */
};

struct ifdrv {
    char ifd_name[IFNAMSIZ]; /* if name, e.g. "en0" */
    u32 ifd_cmd;
    u32 ifd_len;
    void *ifd_data;
};

/*
 * Structure used in SIOCGIFCONF request.
 * Used to retrieve interface configuration
 * for machine (useful for programs which
 * must know all networks accessible).
 */
struct ifconf {
    s32 ifc_len; /* size of associated buffer */
    union {
        char *ifcu_buf;
        struct ifreq *ifcu_req;
    } ifc_ifcu;
#define ifc_buf ifc_ifcu.ifcu_buf /* buffer address */
#define ifc_req ifc_ifcu.ifcu_req /* array of structures returned */
};

/*
 * Structure for SIOC[AGD]LIFADDR
 */
struct if_laddrreq {
    char iflr_name[IFNAMSIZ];
    u32 flags;
#define IFLR_PREFIX 0x8000 /* in: prefix given  out: kernel fills id */
    u32 prefixlen; /* in/out */
    struct sockaddr_storage addr; /* in/out */
    struct sockaddr_storage dstaddr; /* out */
};

extern struct ifnet **ifindex2ifnet;

void if_down(struct ifnet *);
void if_up(struct ifnet *);
s32 ifinit(void);
void ifterm(void);


struct ifnet *_sce_pspnet_ifunit(const char *);
struct ifaddr *ifa_ifwithroute(s32, struct sockaddr *, struct sockaddr *);

void link_rtrequest(s32, struct rtentry *, struct sockaddr *);
/* pspnet.prx: calls the link_rtrequest() registered with sceNetEnablePSPWlanReset(). */
void _sce_pspnet_link_rtrequest(s32 cmd, struct rtentry *rt, struct sockaddr *sa);

s32 loioctl(struct ifnet *, u32, char *);

/* The number of loopback interfaces. */
#define NLOOP 1
extern struct ifnet loif[NLOOP];

void loopattach(void);

s32 looutput(struct ifnet *, struct mbuf *, struct sockaddr *, struct rtentry *);

void lortrequest(s32, struct rtentry *, struct sockaddr *);

/*
 * pspnet.prx: the output routine of an interface that is going away (it returns ENXIO), an easy way to tell if it is,
 * and the interface lists (any pointer may be NULL).
 */
s32 _sce_pspnet_if_nulloutput(struct ifnet *, struct mbuf *, struct sockaddr *, struct rtentry *);
#define if_nulloutput   _sce_pspnet_if_nulloutput
s32 _sce_pspnet_get_if_core_variables(s32 *indexp, struct ifnet ***ifindex2ifnetp, struct ifaddr ***ifnet_addrsp,
    struct ifnet_head *headp);

/* pspnet.prx: registers the functions of if.c that it calls, and removes them. */
s32 sceNetEnablePSPWlanReset(void (*linkRtrequest)(s32, struct rtentry *, struct sockaddr *), void (*init)(void),
    void (*attach)(struct ifnet *), void (*purgeLinkAddr)(struct ifaddr *), void (*purgeAddrs)(struct ifnet *, s32),
    void (*purgeRoutes)(struct ifnet *), void (*detach)(struct ifnet *), void (*down)(struct ifnet *),
    void (*downMsg)(struct ifnet *), void (*upMsg)(struct ifnet *), s32 (*ioctlPrivCheck)(void),
    s32 (*ioctlCheckProto)(struct socket *, s32 *),
    s32 (*ioctlProto)(struct socket *, u32, char *, struct ifnet *));
s32 _sce_pspnet_stop_of_inet_module_in_if_core(void);




#endif /* INET_IF_H */
