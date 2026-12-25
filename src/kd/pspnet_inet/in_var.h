/*	$NetBSD: in_var.h,v 1.39.4.1 2000/10/17 00:46:09 tv Exp $	*/

/*-
 * Copyright (c) 1998 The NetBSD Foundation, Inc.
 * All rights reserved.
 *
 * This code is derived from software contributed to The NetBSD Foundation
 * by Public Access Networks Corporation ("Panix").  It was developed under
 * contract to Panix by Eric Haszlakiewicz and Thor Lancelot Simon.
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
 * Copyright (c) 1985, 1986, 1993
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
 *	@(#)in_var.h	8.2 (Berkeley) 1/9/95
 */

/* The address structures of NetBSD 1.5's sys/netinet/in_var.h, with Sony's changes. */

#ifndef INET_IN_VAR_H
#define INET_IN_VAR_H

#include <common/types.h>

#include "if.h"
#include "in.h"
#include "queue.h"

struct router_info;

/*
 * Interface address, Internet version. One of these structures is allocated for each interface with an Internet
 * address. The ifaddr structure contains the protocol-independent part of the structure and is assumed to be first.
 */
struct in_ifaddr {
    struct ifaddr ia_ifa; /* 0: protocol-independent info */
#define ia_ifp          ia_ifa.ifa_ifp
#define ia_flags        ia_ifa.ifa_flags
    /* ia_{,sub}net{,mask} in host order */
    u32 ia_net; /* 56: network number of interface */
    u32 ia_netmask; /* 60: mask of net part */
    u32 ia_subnet; /* 64: subnet number, including net */
    u32 ia_subnetmask; /* 68: mask of subnet part */
    struct in_addr ia_netbroadcast; /* 72: to recognize net broadcasts */
    LIST_ENTRY(in_ifaddr) ia_hash; /* 76: entry in bucket of inet addresses */
    TAILQ_ENTRY(in_ifaddr) ia_list; /* 84: list of internet addresses */
    struct sockaddr_in ia_addr; /* 92: reserve space for interface name */
    struct sockaddr_in ia_dstaddr; /* 108: reserve space for broadcast addr */
#define ia_broadaddr    ia_dstaddr
    struct sockaddr_in ia_sockmask; /* 124: reserve space for general netmask */
    LIST_HEAD(, in_multi) ia_multiaddrs; /* 140: list of multicast addresses */
    struct in_multi *ia_allhosts; /* 144: multicast address record for the allhosts multicast group */
};

TAILQ_HEAD(in_ifaddrhead, in_ifaddr);

/* Internet multicast address structure. There is one of these for each IP multicast group to which this host belongs on
 * a given network interface. */
struct in_multi {
    struct in_addr inm_addr; /* 0: IP multicast address */
    char inm_ifname[IFNAMSIZ]; /* 4: name of the interface; NetBSD has a pointer to it instead (inm_ifp) */
    struct in_ifaddr *inm_ia; /* 20: back pointer to in_ifaddr */
    u32 inm_refcount; /* 24: no. membership claims by sockets */
    u32 inm_timer; /* 28: IGMP membership report timer */
    LIST_ENTRY(in_multi) inm_list; /* 32: list of multicast addresses */
    u32 inm_state; /* 40: state of membership */
    struct router_info *inm_rti; /* 44: router version info */
};

/* Finds the internet address structure (in_ifaddr) corresponding to a given interface (ifnet structure). */
#define IFP_TO_IA(ifp, ia)                                      \
    do {                                                        \
        struct ifaddr *ifa;                                     \
        for (ifa = (ifp)->if_addrlist.tqh_first; ifa != NULL && ifa->ifa_addr->sa_family != AF_INET;    \
          ifa = ifa->ifa_list.tqe_next)                         \
            ;                                                   \
        (ia) = ifatoia(ifa);                                    \
    } while (0)

/* ip_input.c */
extern struct in_ifaddrhead in_ifaddr;

/* in.c */
void in_delmulti(struct in_multi *inm);

#endif /* INET_IN_VAR_H */
