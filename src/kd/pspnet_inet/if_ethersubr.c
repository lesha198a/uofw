/*	$NetBSD: if_ethersubr.c,v 1.58.2.2 2001/06/07 17:00:32 he Exp $	*/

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
 * Copyright (c) 1982, 1989, 1993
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
 *	@(#)if_ethersubr.c	8.2 (Berkeley) 4/4/96
 */

/*
 * This is NetBSD 1.5's sys/net/if_ethersubr.c as Sony ships it in pspnet_inet.prx 6.60, changed as follows:
 *  - ether_input() and the multicast list are in pspnet.prx; what is left of them here are functions which pspnet.prx
 *    calls (they are registered by ether_init()): the IP part of ether_multiaddr() and the switch over the ether type
 *    at the end of ether_input(),
 *  - another input function can be set, which sees a packet before the Ethernet header is removed (for PPPoE),
 *  - ether_output() does not record the time of the last change of the interface,
 *  - _sce_pspnet_inet_ipintrq() returns the input queue of IP.
 */

#include "inet_int.h"

#include "if.h"
#include "route.h"
#include "socket.h"
#include "in.h"
#include "in_var.h"
#include "if_types.h"
#include "if_dl.h"
#include "if_ether.h"
#include "if_arp.h"
#include "if_inarp.h"
#include "ethertypes.h"

u8 etherbroadcastaddr[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
u8 ether_ipmulticast_min[6] = { 0x01, 0x00, 0x5e, 0x00, 0x00, 0x00 };
u8 ether_ipmulticast_max[6] = { 0x01, 0x00, 0x5e, 0x7f, 0xff, 0xff };

static ether_input_hook_t g_EtherInputHook; /* 0x3241C */
static s32 g_EtherInputHookSet; /* 0x32420 */

#define senderr(e)   \
    {                \
        error = (e); \
        goto bad;    \
    }

#define SIN(x) ((struct sockaddr_in *)x)

static s32 ether_output(struct ifnet *, struct mbuf *, struct sockaddr *, struct rtentry *);

/*
 * The AF_INET case of NetBSD's ether_multiaddr(): converts a sockaddr into an Ethernet address or range of Ethernet
 * addresses. *handled is set if the family is AF_INET.
 */
/* Subroutine ether_multiaddr_inet - Address 0x0000A180 */
static s32 ether_multiaddr_inet(struct sockaddr *sa, u8 *addrlo, u8 *addrhi, s32 *handled)
{
    struct sockaddr_in *sin;

    if (sa->sa_family == AF_INET) {
        sin = satosin(sa);
        if (sin->sin_addr.s_addr == INADDR_ANY) {
            /*
             * An IP address of INADDR_ANY means listen to or stop listening to all of the Ethernet multicast
             * addresses used for IP. (This is for the sake of IP multicast routers.)
             */
            sceNetBcopy(ether_ipmulticast_min, addrlo, ETHER_ADDR_LEN);
            sceNetBcopy(ether_ipmulticast_max, addrhi, ETHER_ADDR_LEN);
        } else {
            ETHER_MAP_IP_MULTICAST(&sin->sin_addr, addrlo);
            sceNetBcopy(addrlo, addrhi, ETHER_ADDR_LEN);
        }
        *handled = 1;
    }
    return 0;
}

/* Passes a received frame to the input function set with ether_set_input_hook(), which sets *handled. */
/* Subroutine ether_input_call_hook - Address 0x0000A250 */
static void ether_input_call_hook(struct ifnet *ifp __attribute__((unused)), struct mbuf *m, u16 etype,
    s32 *handled)
{
    if (g_EtherInputHookSet > 0)
        g_EtherInputHook(m, etype, handled);
}

/*
 * The end of NetBSD's ether_input(): gives the input queue and the soft interrupt of a packet, or consumes it and
 * sets *handled.
 */
/* Subroutine ether_input_demux - Address 0x0000A294 */
static void ether_input_demux(struct ifnet *ifp __attribute__((unused)), struct mbuf *m, u16 etype,
    struct ether_header *eh __attribute__((unused)), struct ifqueue **inq, s32 *isr, s32 *handled)
{
    switch (etype) {
    case ETHERTYPE_IP:
        *isr = NETISR_IP;
        *inq = &ipintrq;
        return;

    case ETHERTYPE_ARP:
        *isr = NETISR_ARP;
        *inq = &arpintrq;
        return;

    case ETHERTYPE_REVARP:
        revarpinput(m); /* XXX queue? */
        break;

    default:
        sceNetMFreem(m);
        break;
    }
    *handled = 1;
}

/* Subroutine ether_set_input_hook - Address 0x0000A32C */
s32 ether_set_input_hook(ether_input_hook_t hook)
{
    g_EtherInputHook = hook;
    g_EtherInputHookSet = 1;
    return 0;
}

/* Subroutine ether_clear_input_hook - Address 0x0000A348 */
s32 ether_clear_input_hook(void)
{
    g_EtherInputHookSet = 0;
    g_EtherInputHook = NULL;
    return 0;
}

/* Subroutine ether_init - Address 0x0000A360 */
s32 ether_init(void)
{
    return _sce_pspnet_start_of_inet_module_in_if_ethersubr_core(ether_output, ether_input_call_hook, ether_input_demux,
        ether_multiaddr_inet);
}

/* Subroutine ether_term - Address 0x0000A398 */
void ether_term(void)
{
    _sce_pspnet_stop_of_inet_module_in_if_ethersubr_core();
}

/* Subroutine _sce_pspnet_inet_ipintrq - Address 0x0000A3B4 */
struct ifqueue *_sce_pspnet_inet_ipintrq(void)
{
    return &ipintrq;
}

/*
 * Ethernet output routine.
 * Encapsulate a packet of type family for the local net.
 * Assumes that ifp is actually pointer to ethercom structure.
 */
/* Subroutine ether_output - Address 0x0000A3C0 */
static s32 ether_output(struct ifnet *ifp, struct mbuf *m0, struct sockaddr *dst, struct rtentry *rt0)
{
    u16 etype = 0;
    s32 s, error = 0, hdrcmplt = 0;
    u8 esrc[6], edst[6];
    struct mbuf *m;
    struct rtentry *rt;
    struct mbuf *mcopy = (struct mbuf *)0;
    struct ether_header *eh;
    struct arphdr *ah;

    /* Not in the declaration: the registers of the original need the assignment after the others. */
    m = m0;
    if ((ifp->if_flags & (IFF_UP | IFF_RUNNING)) != (IFF_UP | IFF_RUNNING))
        senderr(ENETDOWN);
    if ((rt = rt0) != NULL) {
        if ((rt->rt_flags & RTF_UP) == 0) {
            if ((rt0 = rt = rtalloc1(dst, 1)) != NULL) {
                rt->rt_refcnt--;
                if (rt->rt_ifp != ifp)
                    return (*rt->rt_ifp->if_output)(ifp, m0, dst, rt);
            } else
                senderr(EHOSTUNREACH);
        }
        if ((rt->rt_flags & RTF_GATEWAY) && dst->sa_family != AF_NS) {
            if (rt->rt_gwroute == 0)
                goto lookup;
            if (((rt = rt->rt_gwroute)->rt_flags & RTF_UP) == 0) {
                rtfree(rt);
                rt = rt0;
lookup:
                rt->rt_gwroute = rtalloc1(rt->rt_gateway, 1);
                if ((rt = rt->rt_gwroute) == 0)
                    senderr(EHOSTUNREACH);
                /* the "G" test below also prevents rt == rt0 */
                if ((rt->rt_flags & RTF_GATEWAY) || (rt->rt_ifp != ifp)) {
                    rt->rt_refcnt--;
                    rt0->rt_gwroute = 0;
                    senderr(EHOSTUNREACH);
                }
            }
        }
        if (rt->rt_flags & RTF_REJECT) {
            if (rt->rt_rmx.rmx_expire == 0) {
reject:
                senderr(rt == rt0 ? EHOSTDOWN : EHOSTUNREACH);
            }
            if (sceNetGetSystemClockSec() < rt->rt_rmx.rmx_expire)
                goto reject;
        }
    }
    switch (dst->sa_family) {
    case AF_INET:
        if (m->m_flags & M_BCAST)
            sceNetBcopy(etherbroadcastaddr, edst, sizeof(edst));

        else if (m->m_flags & M_MCAST) {
            ETHER_MAP_IP_MULTICAST(&SIN(dst)->sin_addr, edst)

        } else if (!arpresolve(ifp, rt, m, dst, edst))
            return 0; /* if not yet resolved */
        /* If broadcasting on a simplex interface, loopback a copy */
        if ((m->m_flags & M_BCAST) && (ifp->if_flags & IFF_SIMPLEX))
            mcopy = sceNetMCopym(m, 0, M_COPYALL, M_DONTWAIT);
        etype = htons(ETHERTYPE_IP);
        break;

    case AF_ARP:
        ah = mtod(m, struct arphdr *);
        if (m->m_flags & M_BCAST)
            sceNetBcopy(etherbroadcastaddr, edst, sizeof(edst));
        else
            sceNetBcopy(ar_tha(ah), edst, sizeof(edst));

        ah->ar_hrd = htons(ARPHRD_ETHER);

        switch (ntohs(ah->ar_op)) {
        case ARPOP_REVREQUEST:
        case ARPOP_REVREPLY:
            etype = htons(ETHERTYPE_REVARP);
            break;

        case ARPOP_REQUEST:
        case ARPOP_REPLY:
        default:
            etype = htons(ETHERTYPE_ARP);
        }

        break;

    case pseudo_AF_HDRCMPLT:
        hdrcmplt = 1;
        eh = (struct ether_header *)dst->sa_data;
        sceNetBcopy(eh->ether_shost, esrc, sizeof(esrc));
        /* FALLTHROUGH */

    case AF_UNSPEC:
        eh = (struct ether_header *)dst->sa_data;
        sceNetBcopy(eh->ether_dhost, edst, sizeof(edst));
        /* AF_UNSPEC doesn't swap the byte order of the ether_type. */
        etype = eh->ether_type;
        break;

    default:
        senderr(EAFNOSUPPORT);
    }

    if (mcopy)
        looutput(ifp, mcopy, dst, rt);

    /* If no ether type is set, this must be a 802.2 formatted packet. */
    if (etype == 0)
        etype = htons((u16)m->m_pkthdr.len);
    /* Add local net header. If no space in first mbuf, allocate another. */
    M_PREPEND(m, sizeof(struct ether_header), M_DONTWAIT);
    if (m == 0)
        senderr(ENOBUFS);
    eh = mtod(m, struct ether_header *);
    sceNetBcopy(&etype, &eh->ether_type, sizeof(eh->ether_type));
    sceNetBcopy(edst, eh->ether_dhost, sizeof(edst));
    if (hdrcmplt)
        sceNetBcopy(esrc, eh->ether_shost, sizeof(eh->ether_shost));
    else
        sceNetBcopy(LLADDR(ifp->if_sadl), eh->ether_shost, sizeof(eh->ether_shost));
    s = _sce_pspnet_spllock();
    /* Queue message on interface, and start output if interface not yet active. */
    if (IF_QFULL(&ifp->if_snd)) {
        IF_DROP(&ifp->if_snd);
        _sce_pspnet_splunlock(s);
        senderr(ENOBUFS);
    }
    ifp->if_obytes += m->m_pkthdr.len;
    if (m->m_flags & M_MCAST)
        ifp->if_omcasts++;
    IF_ENQUEUE(&ifp->if_snd, m);
    if ((ifp->if_flags & IFF_OACTIVE) == 0)
        (*ifp->if_start)(ifp);
    _sce_pspnet_splunlock(s);
    return error;

bad:
    if (m)
        sceNetMFreem(m);
    return error;
}
