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
    u8 if_type; /* 52: ethernet, tokenring, etc. */
    u8 if_addrlen; /* 53: media address length */
    u8 if_hdrlen; /* 54: media header length */
    s32 if_link_state; /* 56: current link state */
    u64 if_mtu; /* 64: maximum transmission unit */
    u8 unk72[248]; /* 72 */
}; /* size: 320 */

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
#define ifafree(ifa)    sceNet_lib_EDCC871E(ifa)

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

#endif /* INET_IF_H */
