/*	$NetBSD: in_pcb.h,v 1.29 2000/02/02 23:28:09 thorpej Exp $	*/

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
 * Copyright (c) 1982, 1986, 1990, 1993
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
 *	@(#)in_pcb.h	8.1 (Berkeley) 6/10/93
 */

/* NetBSD 1.5's sys/netinet/in_pcb.h, without IPSEC. */

#ifndef INET_IN_PCB_H
#define INET_IN_PCB_H

#include <common/types.h>

#include "in.h"
#include "ip.h"
#include "queue.h"
#include "route.h"

struct ifnet;
struct inpcbtable;
struct ip_moptions;
struct mbuf;
struct socket;

/*
 * Common structure pcb for internet protocol implementation. Here are stored pointers to local and foreign host table
 * entries, local and foreign socket numbers, and pointers up (to a socket structure) and down (to a protocol-specific)
 * control block.
 */
struct inpcb {
    LIST_ENTRY(inpcb) inp_hash; /* 0 */
    CIRCLEQ_ENTRY(inpcb) inp_queue; /* 8 */
    void *inp_ppcb; /* 16: pointer to per-protocol pcb */
    s32 inp_state; /* 20: bind/connect state */
    u16 inp_fport; /* 24: foreign port */
    u16 inp_lport; /* 26: local port */
    struct socket *inp_socket; /* 28: back pointer to socket */
    struct route inp_route; /* 32: placeholder for routing entry */
    s32 inp_flags; /* 52: generic IP/datagram flags */
    struct ip inp_ip; /* 56: header prototype; should have more */
#define inp_laddr       inp_ip.ip_src /* 68 */
#define inp_faddr       inp_ip.ip_dst /* 72 */
    struct mbuf *inp_options; /* 76: IP options */
    struct ip_moptions *inp_moptions; /* 80: IP multicast options */
    s32 inp_errormtu; /* 84: MTU of last xmit status = EMSGSIZE */
    struct inpcbtable *inp_table; /* 88 */
}; /* size: 92 */

LIST_HEAD(inpcbhead, inpcb);

struct inpcbtable {
    CIRCLEQ_HEAD(, inpcb) inpt_queue; /* 0 */
    struct inpcbhead *inpt_bindhashtbl; /* 8 */
    struct inpcbhead *inpt_connecthashtbl; /* 12 */
    u32 inpt_bindhash; /* 16: mask */
    u32 inpt_connecthash; /* 20: mask */
    u16 inpt_lastport; /* 24 */
    u16 inpt_lastlow; /* 26 */
}; /* size: 28 */

/* States in inp_state. */
#define INP_ATTACHED        0
#define INP_BOUND           1
#define INP_CONNECTED       2

/* Flags in inp_flags. */
#define INP_RECVOPTS        0x01 /* receive incoming IP options */
#define INP_RECVRETOPTS     0x02 /* receive IP options for reply */
#define INP_RECVDSTADDR     0x04 /* receive IP dst address */
#define INP_HDRINCL         0x08 /* user supplies entire IP header */
#define INP_HIGHPORT        0x10 /* (unused; FreeBSD compat) */
#define INP_LOWPORT         0x20 /* user wants "low" port binding */
#define INP_ANONPORT        0x40 /* port chosen for user */
#define INP_RECVIF          0x80 /* receive incoming interface */

#define sotoinpcb(so)       ((struct inpcb *)(so)->so_pcb)

/* in_pcb.c */
extern struct in_addr zeroin_addr;
extern s32 anonportmin;
extern s32 anonportmax;
extern s32 lowportmin;
extern s32 lowportmax;

void in_pcbinit(struct inpcbtable *table, s32 bindhashsize, s32 connecthashsize);
s32 in_pcballoc(struct socket *so, void *v);
s32 in_pcbbind(void *v, struct mbuf *nam);
s32 in_pcbconnect(void *v, struct mbuf *nam);
void in_pcbdisconnect(void *v);
void in_pcbdetach(void *v);
void in_setsockaddr(struct inpcb *inp, struct mbuf *nam);
void in_setpeeraddr(struct inpcb *inp, struct mbuf *nam);
s32 in_pcbnotify(struct inpcbtable *table, struct in_addr faddr, u32 fport_arg, struct in_addr laddr, u32 lport_arg,
    s32 errno, void (*notify)(struct inpcb *inp, s32 errno));
void in_pcbnotifyall(struct inpcbtable *table, struct in_addr faddr, s32 errno,
    void (*notify)(struct inpcb *inp, s32 errno));
void in_pcbpurgeif(struct inpcbtable *table, struct ifnet *ifp);
void in_losing(struct inpcb *inp);
void in_rtchange(struct inpcb *inp, s32 errno);
struct inpcb *in_pcblookup_port(struct inpcbtable *table, struct in_addr laddr, u32 lport_arg, s32 lookup_wildcard);
struct inpcb *in_pcblookup_connect(struct inpcbtable *table, struct in_addr faddr, u32 fport_arg,
    struct in_addr laddr, u32 lport_arg);
struct inpcb *in_pcblookup_bind(struct inpcbtable *table, struct in_addr laddr, u32 lport_arg);
void in_pcbstate(struct inpcb *inp, s32 state);
struct rtentry *in_pcbrtentry(struct inpcb *inp);
struct sockaddr_in *in_selectsrc(struct sockaddr_in *sin, struct route *ro, s32 soopts, struct ip_moptions *mopts,
    s32 *errorp);

#define inpt_lasthi inpt_lastport
#define INP_CONTROLOPTS (INP_RECVOPTS | INP_RECVRETOPTS | INP_RECVDSTADDR | INP_RECVIF)

#endif /* INET_IN_PCB_H */
