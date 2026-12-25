/*	$NetBSD: in_pcb.c,v 1.65.4.1 2000/08/26 16:38:32 tron Exp $	*/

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
 * Copyright (c) 1982, 1986, 1991, 1993, 1995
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
 *	@(#)in_pcb.c	8.4 (Berkeley) 5/24/95
 */

/*
 * This is NetBSD 1.5's sys/netinet/in_pcb.c as Sony ships it in pspnet_inet.prx 6.60, changed as follows:
 *  - there are no processes and users: any port can be bound,
 *  - the first automatic port is a random one, and the range starts at 49167,
 *  - with the option SO_ONESBCAST, INADDR_BROADCAST is not replaced by the broadcast address of an interface,
 *  - multicast memberships refer to their interface by name,
 *  - the PCBs are allocated from the heap of the network libraries,
 *  - the spl functions take the lock of the network libraries.
 */

#include "inet_int.h"

#include "if.h"
#include "in.h"
#include "in_pcb.h"
#include "in_var.h"
#include "ip_var.h"
#include "route.h"
#include "socket.h"
#include "socketvar.h"

#define INPCBHASH_BIND(table, laddr, lport)                     \
    &(table)->inpt_bindhashtbl[(ntohl((laddr).s_addr) + ntohs(lport)) & (table)->inpt_bindhash]

#define INPCBHASH_CONNECT(table, faddr, fport, laddr, lport)    \
    &(table)->inpt_connecthashtbl[((ntohl((faddr).s_addr) + ntohs(fport)) + (ntohl((laddr).s_addr) + ntohs(lport))) \
        & (table)->inpt_connecthash]

struct in_addr zeroin_addr; /* 0x34CDC */

s32 anonportmin = IPPORT_ANONMIN; /* 0x31EDC */
s32 anonportmax = IPPORT_ANONMAX; /* 0x31EE0 */
s32 lowportmin = IPPORT_RESERVEDMIN; /* 0x31EE4 */
s32 lowportmax = IPPORT_RESERVEDMAX; /* 0x31EE8 */

/* Subroutine in_pcbinit - Address 0x00014E70 */
void in_pcbinit(struct inpcbtable *table, s32 bindhashsize, s32 connecthashsize)
{
    CIRCLEQ_INIT(&table->inpt_queue);
    table->inpt_bindhashtbl = _sce_pspnet_hashinit(bindhashsize, &table->inpt_bindhash);
    table->inpt_connecthashtbl = _sce_pspnet_hashinit(connecthashsize, &table->inpt_connecthash);
    table->inpt_lastlow = IPPORT_RESERVEDMAX;
    table->inpt_lastport = anonportmin + sceNetRand() % (anonportmax - anonportmin + 1);
}

/* Subroutine in_pcballoc - Address 0x00014F04 */
s32 in_pcballoc(struct socket *so, void *v)
{
    struct inpcbtable *table = v;
    struct inpcb *inp;
    s32 s;

    inp = sceNetMallocInternal(sizeof(*inp));
    if (inp == NULL)
        return ENOBUFS;
    sceNetBzero(inp, sizeof(*inp));
    inp->inp_table = table;
    inp->inp_socket = so;
    inp->inp_errormtu = -1;
    so->so_pcb = inp;
    s = _sce_pspnet_spllock();
    CIRCLEQ_INSERT_HEAD(&table->inpt_queue, inp, inp_queue);
    in_pcbstate(inp, INP_ATTACHED);
    _sce_pspnet_splunlock(s);
    return 0;
}

/* Subroutine in_pcbbind - Address 0x000142BC */
s32 in_pcbbind(void *v, struct mbuf *nam)
{
    struct inpcb *inp = v;
    struct socket *so = inp->inp_socket;
    struct inpcbtable *table = inp->inp_table;
    struct sockaddr_in *sin;
    u16 lport = 0;
    s32 wild = 0;
    s32 reuseport = so->so_options & SO_REUSEPORT;

    if (in_ifaddr.tqh_first == NULL)
        return EADDRNOTAVAIL;
    if (inp->inp_lport || !in_nullhost(inp->inp_laddr))
        return EINVAL;
    if ((so->so_options & (SO_REUSEADDR | SO_REUSEPORT)) == 0)
        wild = 1;
    if (nam == NULL)
        goto noname;
    sin = mtod(nam, struct sockaddr_in *);
    if (nam->m_len != sizeof(*sin))
        return EINVAL;
    lport = sin->sin_port;
    if (IN_MULTICAST(sin->sin_addr.s_addr)) {
        /*
         * Treat SO_REUSEADDR as SO_REUSEPORT for multicast; allow complete duplication of binding if SO_REUSEPORT is
         * set, or if SO_REUSEADDR is set and a multicast address is bound on both new and duplicated sockets.
         */
        if (so->so_options & SO_REUSEADDR)
            reuseport = SO_REUSEADDR | SO_REUSEPORT;
    } else if (!in_nullhost(sin->sin_addr)) {
        sin->sin_port = 0; /* yech... */
        if (ifa_ifwithaddr(sintosa(sin)) == NULL)
            return EADDRNOTAVAIL;
    }
    if (lport) {
        struct inpcb *t;

        t = in_pcblookup_port(table, sin->sin_addr, lport, wild);
        if (t && (reuseport & t->inp_socket->so_options) == 0)
            return EADDRINUSE;
    }
    inp->inp_laddr = sin->sin_addr;

noname:
    if (lport == 0) {
        s32 cnt;
        u16 min, max;
        u16 *lastport;

        if (inp->inp_flags & INP_LOWPORT) {
            min = lowportmin;
            max = lowportmax;
            lastport = &table->inpt_lastlow;
        } else {
            min = anonportmin;
            max = anonportmax;
            lastport = &table->inpt_lastport;
        }
        if (min > max) { /* sanity check */
            u16 swp;

            swp = min;
            min = max;
            max = swp;
        }

        lport = *lastport - 1;
        for (cnt = max - min + 1; cnt; cnt--, lport--) {
            if (lport < min || lport > max)
                lport = max;
            if (!in_pcblookup_port(table, inp->inp_laddr, htons(lport), 1))
                goto found;
        }
        if (!in_nullhost(inp->inp_laddr))
            inp->inp_laddr.s_addr = INADDR_ANY;
        return EAGAIN;
    found:
        inp->inp_flags |= INP_ANONPORT;
        *lastport = lport;
        lport = htons(lport);
    }
    inp->inp_lport = lport;
    in_pcbstate(inp, INP_BOUND);
    return 0;
}

/*
 * Connect from a socket to a specified address. Both address and port must be specified in argument sin. If don't have
 * a local address for this socket yet, then pick one.
 */
/* Subroutine in_pcbconnect - Address 0x00014510 */
s32 in_pcbconnect(void *v, struct mbuf *nam)
{
    struct inpcb *inp = v;
    struct in_ifaddr *ia;
    struct sockaddr_in *ifaddr = NULL;
    struct sockaddr_in *sin = mtod(nam, struct sockaddr_in *);
    s32 error;

    if (nam->m_len != sizeof(*sin))
        return EINVAL;
    if (sin->sin_family != AF_INET)
        return EAFNOSUPPORT;
    if (sin->sin_port == 0)
        return EADDRNOTAVAIL;
    if (in_ifaddr.tqh_first != NULL) {
        /*
         * If the destination address is INADDR_ANY, use any local address (likely loopback). If the supplied address
         * is INADDR_BROADCAST, use the broadcast address of an interface which supports broadcast. (loopback does not)
         */
        if (in_nullhost(sin->sin_addr))
            sin->sin_addr = in_ifaddr.tqh_first->ia_addr.sin_addr;
        else if (sin->sin_addr.s_addr == INADDR_BROADCAST && (inp->inp_socket->so_options & SO_ONESBCAST) == 0) {
            for (ia = in_ifaddr.tqh_first; ia != NULL; ia = ia->ia_list.tqe_next) {
                if (ia->ia_ifp->if_flags & IFF_BROADCAST) {
                    sin->sin_addr = ia->ia_broadaddr.sin_addr;
                    break;
                }
            }
        }
    }
    /*
     * If we haven't bound which network number to use as ours, we will use the number of the outgoing interface. This
     * depends on having done a routing lookup, which we will probably have to do anyway, so we might as well do it now.
     * On the other hand if we are sending to multiple destinations we may have already done the lookup, so see if we
     * can use the route from before. In any case, we only chose a port number once, even if sending to multiple
     * destinations.
     */
    if (in_nullhost(inp->inp_laddr)) {
        s32 srcError;

        ifaddr = in_selectsrc(sin, &inp->inp_route, inp->inp_socket->so_options, inp->inp_moptions, &srcError);
        if (ifaddr == NULL) {
            if (srcError == 0)
                srcError = EADDRNOTAVAIL;
            return srcError;
        }
    }
    if (in_pcblookup_connect(inp->inp_table, sin->sin_addr, sin->sin_port,
      !in_nullhost(inp->inp_laddr) ? inp->inp_laddr : ifaddr->sin_addr, inp->inp_lport) != NULL)
        return EADDRINUSE;
    if (in_nullhost(inp->inp_laddr)) {
        if (inp->inp_lport == 0) {
            error = in_pcbbind(inp, NULL);
            /*
             * This used to ignore the return value completely, but we need to check for ephemeral port shortage.
             * XXX Should we check for other errors, too?
             */
            if (error == EAGAIN)
                return error;
        }
        inp->inp_laddr = ifaddr->sin_addr;
    }
    inp->inp_faddr = sin->sin_addr;
    inp->inp_fport = sin->sin_port;
    in_pcbstate(inp, INP_CONNECTED);
    return 0;
}

/* Subroutine in_pcbdisconnect - Address 0x00014FB4 */
void in_pcbdisconnect(void *v)
{
    struct inpcb *inp = v;

    inp->inp_faddr = zeroin_addr;
    inp->inp_fport = 0;
    in_pcbstate(inp, INP_BOUND);
    if (inp->inp_socket->so_state & SS_NOFDREF)
        in_pcbdetach(inp);
}

/* Subroutine in_pcbdetach - Address 0x000150BC */
void in_pcbdetach(void *v)
{
    struct inpcb *inp = v;
    struct socket *so = inp->inp_socket;
    s32 s;

    so->so_pcb = NULL;
    sofree(so);
    if (inp->inp_options)
        sceNetMFree(inp->inp_options);
    if (inp->inp_route.ro_rt)
        rtfree(inp->inp_route.ro_rt);
    ip_freemoptions(inp->inp_moptions);
    s = _sce_pspnet_spllock();
    in_pcbstate(inp, INP_ATTACHED);
    CIRCLEQ_REMOVE(&inp->inp_table->inpt_queue, inp, inp_queue);
    _sce_pspnet_splunlock(s);
    sceNetFreeInternal(inp);
}

/* Subroutine in_setsockaddr - Address 0x00015188 */
void in_setsockaddr(struct inpcb *inp, struct mbuf *nam)
{
    struct sockaddr_in *sin;

    nam->m_len = sizeof(*sin);
    sin = mtod(nam, struct sockaddr_in *);
    sceNetBzero(sin, sizeof(*sin));
    sin->sin_family = AF_INET;
    sin->sin_len = sizeof(*sin);
    sin->sin_port = inp->inp_lport;
    sin->sin_addr = inp->inp_laddr;
}

/* Subroutine in_setpeeraddr - Address 0x000151F4 */
void in_setpeeraddr(struct inpcb *inp, struct mbuf *nam)
{
    struct sockaddr_in *sin;

    nam->m_len = sizeof(*sin);
    sin = mtod(nam, struct sockaddr_in *);
    sceNetBzero(sin, sizeof(*sin));
    sin->sin_family = AF_INET;
    sin->sin_len = sizeof(*sin);
    sin->sin_port = inp->inp_fport;
    sin->sin_addr = inp->inp_faddr;
}

/*
 * Pass some notification to all connections of a protocol associated with address dst. The local address and/or port
 * numbers may be specified to limit the search. The "usual action" will be taken, depending on the ctlinput cmd. The
 * caller must filter any cmds that are uninteresting (e.g., no error in the map). Call the protocol specific routine
 * (if any) to report any errors for each matching socket.
 *
 * Must be called at splsoftnet.
 */
/* Subroutine in_pcbnotify - Address 0x00015260 */
s32 in_pcbnotify(struct inpcbtable *table, struct in_addr faddr, u32 fport_arg, struct in_addr laddr, u32 lport_arg,
    s32 errno, void (*notify)(struct inpcb *inp, s32 errno))
{
    struct inpcbhead *head;
    struct inpcb *inp, *ninp;
    u16 fport = fport_arg, lport = lport_arg;
    s32 nmatch;

    if (in_nullhost(faddr) || notify == NULL)
        return 0;

    nmatch = 0;
    head = INPCBHASH_CONNECT(table, faddr, fport, laddr, lport);
    for (inp = head->lh_first; inp != NULL; inp = ninp) {
        ninp = inp->inp_hash.le_next;
        if (in_hosteq(inp->inp_faddr, faddr) && inp->inp_fport == fport && inp->inp_lport == lport
          && in_hosteq(inp->inp_laddr, laddr)) {
            (*notify)(inp, errno);
            nmatch++;
        }
    }
    return nmatch;
}

/* Subroutine in_pcbnotifyall - Address 0x0001537C */
void in_pcbnotifyall(struct inpcbtable *table, struct in_addr faddr, s32 errno,
    void (*notify)(struct inpcb *inp, s32 errno))
{
    struct inpcb *inp, *ninp;

    if (in_nullhost(faddr) || notify == NULL)
        return;

    for (inp = table->inpt_queue.cqh_first; inp != (void *)&table->inpt_queue; inp = ninp) {
        ninp = inp->inp_queue.cqe_next;
        if (in_hosteq(inp->inp_faddr, faddr))
            (*notify)(inp, errno);
    }
}

/* Subroutine in_pcbpurgeif - Address 0x00014730 */
void in_pcbpurgeif(struct inpcbtable *table, struct ifnet *ifp)
{
    struct inpcb *inp, *ninp;
    struct ip_moptions *imo;
    s32 i, gap;

    for (inp = table->inpt_queue.cqh_first; inp != (void *)&table->inpt_queue; inp = ninp) {
        ninp = inp->inp_queue.cqe_next;
        if (inp->inp_route.ro_rt != NULL && inp->inp_route.ro_rt->rt_ifp == ifp)
            in_rtchange(inp, 0);
        imo = inp->inp_moptions;
        if (imo != NULL) {
            /* Unselect the outgoing interface if it is being detached. */
            if (imo->imo_multicast_ifp == ifp)
                imo->imo_multicast_ifp = NULL;

            /* Drop multicast group membership if we joined through the interface being detached. */
            for (i = 0, gap = 0; i < imo->imo_num_memberships; i++) {
                if (ifp != NULL && sceNetStrncmp(imo->imo_membership[i]->inm_ifname, ifp->if_xname, IFNAMSIZ) == 0) {
                    in_delmulti(imo->imo_membership[i]);
                    gap++;
                } else if (gap != 0)
                    imo->imo_membership[i - gap] = imo->imo_membership[i];
            }
            imo->imo_num_memberships -= gap;
        }
    }
}

/*
 * Check for alternatives when higher level complains about service problems. For now, invalidate cached routing
 * information. If the route was created dynamically (by a redirect), time to try a default gateway again.
 */
/* Subroutine in_losing - Address 0x0001541C */
void in_losing(struct inpcb *inp)
{
    struct rtentry *rt;
    struct rt_addrinfo info;

    if ((rt = inp->inp_route.ro_rt)) {
        inp->inp_route.ro_rt = NULL;
        sceNetBzero(&info, sizeof(info));
        info.rti_info[RTAX_DST] = &inp->inp_route.ro_dst;
        info.rti_info[RTAX_GATEWAY] = rt->rt_gateway;
        info.rti_info[RTAX_NETMASK] = rt_mask(rt);
        rt_missmsg(RTM_LOSING, &info, rt->rt_flags, 0);
        if (rt->rt_flags & RTF_DYNAMIC)
            rtrequest(RTM_DELETE, rt_key(rt), rt->rt_gateway, rt_mask(rt), rt->rt_flags, NULL);
        else {
            /* A new route can be allocated the next time output is attempted. */
            rtfree(rt);
        }
    }
}

/* After a routing change, flush old routing and allocate a (hopefully) better one. */
/* Subroutine in_rtchange - Address 0x00014850 */
void in_rtchange(struct inpcb *inp, s32 errno __attribute__((unused)))
{
    if (inp->inp_route.ro_rt) {
        rtfree(inp->inp_route.ro_rt);
        inp->inp_route.ro_rt = NULL;
        /* A new route can be allocated the next time output is attempted. */
    }
    /* XXX SHOULD NOTIFY HIGHER-LEVEL PROTOCOLS */
}

/* Subroutine in_pcblookup_port - Address 0x0001488C */
struct inpcb *in_pcblookup_port(struct inpcbtable *table, struct in_addr laddr, u32 lport_arg, s32 lookup_wildcard)
{
    struct inpcb *inp, *match = NULL;
    s32 matchwild = 3, wildcard;
    u16 lport = lport_arg;

    for (inp = table->inpt_queue.cqh_first; inp != (void *)&table->inpt_queue; inp = inp->inp_queue.cqe_next) {
        if (inp->inp_lport != lport)
            continue;
        wildcard = 0;
        if (!in_nullhost(inp->inp_faddr))
            wildcard++;
        if (in_nullhost(inp->inp_laddr)) {
            if (!in_nullhost(laddr))
                wildcard++;
        } else {
            if (in_nullhost(laddr))
                wildcard++;
            else {
                if (!in_hosteq(inp->inp_laddr, laddr))
                    continue;
            }
        }
        if (wildcard && !lookup_wildcard)
            continue;
        if (wildcard < matchwild) {
            match = inp;
            matchwild = wildcard;
            if (matchwild == 0)
                break;
        }
    }
    return match;
}

/* Subroutine in_pcblookup_connect - Address 0x00014944 */
struct inpcb *in_pcblookup_connect(struct inpcbtable *table, struct in_addr faddr, u32 fport_arg,
    struct in_addr laddr, u32 lport_arg)
{
    struct inpcbhead *head;
    struct inpcb *inp;
    u16 fport = fport_arg, lport = lport_arg;

    head = INPCBHASH_CONNECT(table, faddr, fport, laddr, lport);
    for (inp = head->lh_first; inp != NULL; inp = inp->inp_hash.le_next) {
        if (in_hosteq(inp->inp_faddr, faddr) && inp->inp_fport == fport && inp->inp_lport == lport
          && in_hosteq(inp->inp_laddr, laddr))
            goto out;
    }
    return NULL;

out:
    /* Move this PCB to the head of hash chain. */
    if (inp != head->lh_first) {
        LIST_REMOVE(inp, inp_hash);
        LIST_INSERT_HEAD(head, inp, inp_hash);
    }
    return inp;
}

/* Subroutine in_pcblookup_bind - Address 0x00014A30 */
struct inpcb *in_pcblookup_bind(struct inpcbtable *table, struct in_addr laddr, u32 lport_arg)
{
    struct inpcbhead *head;
    struct inpcb *inp;
    u16 lport = lport_arg;

    head = INPCBHASH_BIND(table, laddr, lport);
    for (inp = head->lh_first; inp != NULL; inp = inp->inp_hash.le_next) {
        if (inp->inp_lport == lport && in_hosteq(inp->inp_laddr, laddr))
            goto out;
    }
    head = INPCBHASH_BIND(table, zeroin_addr, lport);
    for (inp = head->lh_first; inp != NULL; inp = inp->inp_hash.le_next) {
        if (inp->inp_lport == lport && in_hosteq(inp->inp_laddr, zeroin_addr))
            goto out;
    }
    return NULL;

out:
    /* Move this PCB to the head of hash chain. */
    if (inp != head->lh_first) {
        LIST_REMOVE(inp, inp_hash);
        LIST_INSERT_HEAD(head, inp, inp_hash);
    }
    return inp;
}

/* Subroutine in_pcbstate - Address 0x00014B48 */
void in_pcbstate(struct inpcb *inp, s32 state)
{
    if (inp->inp_state > INP_ATTACHED)
        LIST_REMOVE(inp, inp_hash);

    switch (state) {
    case INP_BOUND:
        LIST_INSERT_HEAD(INPCBHASH_BIND(inp->inp_table, inp->inp_laddr, inp->inp_lport), inp, inp_hash);
        break;
    case INP_CONNECTED:
        LIST_INSERT_HEAD(INPCBHASH_CONNECT(inp->inp_table, inp->inp_faddr, inp->inp_fport, inp->inp_laddr,
            inp->inp_lport), inp, inp_hash);
        break;
    }

    inp->inp_state = state;
}

/* Subroutine in_pcbrtentry - Address 0x000154C0 */
struct rtentry *in_pcbrtentry(struct inpcb *inp)
{
    struct route *ro;

    ro = &inp->inp_route;

    if (ro->ro_rt == NULL) {
        /* No route yet, so try to acquire one. */
        if (!in_nullhost(inp->inp_faddr)) {
            ro->ro_dst.sa_family = AF_INET;
            ro->ro_dst.sa_len = sizeof(ro->ro_dst);
            satosin(&ro->ro_dst)->sin_addr = inp->inp_faddr;
            rtalloc(ro);
        }
    }
    return ro->ro_rt;
}

/* Subroutine in_selectsrc - Address 0x00014C60 */
struct sockaddr_in *in_selectsrc(struct sockaddr_in *sin, struct route *ro, s32 soopts, struct ip_moptions *mopts,
    s32 *errorp)
{
    struct in_ifaddr *ia;

    ia = NULL;
    /* If route is known or can be allocated now, our src addr is taken from the i/f, else punt. */
    if (ro->ro_rt && (!in_hosteq(satosin(&ro->ro_dst)->sin_addr, sin->sin_addr) || soopts & SO_DONTROUTE)) {
        RTFREE(ro->ro_rt);
        ro->ro_rt = NULL;
    }
    if ((soopts & SO_DONTROUTE) == 0 /* XXX */ && (ro->ro_rt == NULL || ro->ro_rt->rt_ifp == NULL)) {
        /* No route yet, so try to acquire one */
        ro->ro_dst.sa_family = AF_INET;
        ro->ro_dst.sa_len = sizeof(struct sockaddr_in);
        satosin(&ro->ro_dst)->sin_addr = sin->sin_addr;
        rtalloc(ro);
    }
    /*
     * If we found a route, use the address corresponding to the outgoing interface unless it is the loopback (in case
     * a route to our address on another net goes to loopback).
     *
     * XXX Is this still true?  Do we care?
     */
    if (ro->ro_rt && !(ro->ro_rt->rt_ifp->if_flags & IFF_LOOPBACK))
        ia = ifatoia(ro->ro_rt->rt_ifa);
    if (ia == NULL) {
        u16 fport = sin->sin_port;

        sin->sin_port = 0;
        ia = ifatoia(ifa_ifwithladdr(sintosa(sin)));
        sin->sin_port = fport;
        if (ia == NULL) {
            /* Find 1st non-loopback AF_INET address */
            for (ia = in_ifaddr.tqh_first; ia != NULL; ia = ia->ia_list.tqe_next) {
                if (!(ia->ia_ifp->if_flags & IFF_LOOPBACK))
                    break;
            }
        }
        if (ia == NULL) {
            *errorp = EADDRNOTAVAIL;
            return NULL;
        }
    }
    /*
     * If the destination address is multicast and an outgoing interface has been set as a multicast option, use the
     * address of that interface as our source address.
     */
    if (IN_MULTICAST(sin->sin_addr.s_addr) && mopts != NULL) {
        struct ip_moptions *imo;
        struct ifnet *ifp;

        imo = mopts;
        if (imo->imo_multicast_ifp != NULL) {
            ifp = imo->imo_multicast_ifp;
            IFP_TO_IA(ifp, ia); /* XXX */
            if (ia == NULL) {
                *errorp = EADDRNOTAVAIL;
                return NULL;
            }
        }
    }
    return satosin(&ia->ia_addr);
}
