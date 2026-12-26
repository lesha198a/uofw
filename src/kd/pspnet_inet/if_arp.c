/*	$NetBSD: if_arp.c,v 1.69.4.1 2003/10/01 09:07:47 msaitoh Exp $	*/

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
 * Copyright (c) 1982, 1986, 1988, 1993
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
 *	@(#)if_ether.c	8.2 (Berkeley) 9/26/94
 */

/*
 * This is NetBSD 1.5's sys/netinet/if_arp.c as Sony ships it in pspnet_inet.prx 6.60, changed as follows:
 *  - arp_init(), the dom_init of the ARP domain, clears the variables, so that the module can be initialized again,
 *  - arp_rtrequest() accepts a time of 0,
 *  - revarprequest(), revarpwhoarewe(), arpioctl() and the debugger functions are gone, and nothing is logged,
 *  - the ARP entries are allocated from the heap of the network libraries,
 *  - the spl functions take the lock of the network libraries; no lock is taken to get the time.
 */

/*
 * Ethernet address resolution protocol.
 * TODO:
 *  add "inuse/lock" bit (or ref. count) along with valid bit
 */

#include "inet_int.h"

#include "domain.h"
#include "if.h"
#include "route.h"
#include "socket.h"
#include "protosw.h"
#include "in.h"
#include "in_var.h"
#include "if_dl.h"
#include "if_ether.h"
#include "if_arp.h"
#include "if_inarp.h"
#include "ethertypes.h"

#define SIN(s) ((struct sockaddr_in *)s)
#define SDL(s) ((struct sockaddr_dl *)s)

/*
 * ARP trailer negotiation.  Trailer protocol is not IP specific,
 * but ARP request/response use IP addresses.
 */
#define ETHERTYPE_IPTRAILERS ETHERTYPE_TRAIL

#define rt_expire rt_rmx.rmx_expire

static void arprequest(struct ifnet *, struct in_addr *, struct in_addr *, u8 *);
static void arptimer(void *);
static struct llinfo_arp *arplookup(struct in_addr *, s32, s32);
static void in_arpinput(struct mbuf *);
static void arp_init(void);

/* timer values */
s32 arpt_prune = (5 * 60 * 1); /* 0x31E30: walk list every 5 minutes */
s32 arpt_keep = (20 * 60); /* 0x31E34: once resolved, good for 20 more minutes */
s32 arpt_down = 20; /* 0x31E38: once declared down, don't send for 20 secs */
struct ifqueue arpintrq = { 0, 0, 0, 50, 0 }; /* 0x31E3C */
s32 arp_maxtries = 5; /* 0x31E50 */
s32 useloopback = 1; /* 0x31E54: use loopback interface for local traffic */

LIST_HEAD(, llinfo_arp) llinfo_arp; /* 0x34C9C */
s32 arp_inuse; /* 0x34CA4 */
s32 arp_allocated; /* 0x34C98 */
s32 arp_intimer; /* 0x34CA8 */
s32 arpinit_done; /* 0x32438 */

static SceNetCallout arptimer_ch; /* 0x34CAC */

/* revarp state */
static struct in_addr myip, srv_ip; /* 0x32458, 0x3245C */
static s32 myip_initialized; /* 0x3243C */
static s32 revarp_in_progress; /* 0x32440 */
static struct ifnet *myip_ifp; /* 0x32444 */

struct protosw arpsw[] = { /* 0x31E58 */
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, arp_drain, 0 }
};

struct domain arpdomain = { PF_ARP, "arp", arp_init, 0, 0, arpsw, &arpsw[sizeof(arpsw) / sizeof(arpsw[0])], 0, 0, 0,
    0 }; /* 0x31E8C */

/*
 * ARP table locking.
 *
 * to prevent lossage vs. the arp_drain routine (which may be called at
 * any time, including in a device driver context), we do two things:
 *
 * 1) manipulation of la->la_hold is done at splimp() (for all of
 * about two instructions).
 *
 * 2) manipulation of the arp table's linked list is done under the
 * protection of the ARP_LOCK; if arp_drain() or arptimer is called
 * while the arp table is locked, we punt and try again later.
 */

s32 arp_locked; /* 0x34CA0 */

static inline s32 arp_lock_try(s32 recurse)
{
    s32 s;

    s = _sce_pspnet_spllock();
    if (!recurse && arp_locked) {
        _sce_pspnet_splunlock(s);
        return 0;
    }
    arp_locked++;
    _sce_pspnet_splunlock(s);
    return 1;
}

static inline void arp_unlock(void)
{
    s32 s;

    s = _sce_pspnet_spllock();
    arp_locked--;
    _sce_pspnet_splunlock(s);
}

#define ARP_LOCK(x)     arp_lock_try(x)
#define ARP_UNLOCK()    arp_unlock()

/*
 * ARP protocol drain routine.  Called when memory is in short supply.
 * Called at splimp();
 */
/* Subroutine arp_drain - Address 0x000119B8 */
void arp_drain(void)
{
    struct llinfo_arp *la, *nla;
    struct mbuf *mold;

    if (arp_lock_try(0) == 0)
        return;

    for (la = llinfo_arp.lh_first; la != 0; la = nla) {
        nla = la->la_list.le_next;

        mold = la->la_hold;
        la->la_hold = 0;

        if (mold)
            sceNetMFreem(mold);
    }
    ARP_UNLOCK();
}

/*
 * Free an arp entry.
 */
static inline void arptfree(struct llinfo_arp *la)
{
    struct rtentry *rt = la->la_rt;
    struct sockaddr_dl *sdl;

    if (rt->rt_refcnt > 0 && (sdl = SDL(rt->rt_gateway)) && sdl->sdl_family == AF_LINK) {
        sdl->sdl_alen = 0;
        la->la_asked = 0;
        rt->rt_flags &= ~RTF_REJECT;
        return;
    }
    rtrequest(RTM_DELETE, rt_key(rt), (struct sockaddr *)0, rt_mask(rt), 0, (struct rtentry **)0);
}

/*
 * Timeout routine.  Age arp_tab entries periodically.
 */
/* Subroutine arptimer - Address 0x00011B40 */
static void arptimer(void *arg __attribute__((unused)))
{
    s32 s;
    struct llinfo_arp *la, *nla;

    s = _sce_pspnet_spllock();

    if (arp_lock_try(0) == 0) {
        /* get it later.. */
        _sce_pspnet_splunlock(s);
        return;
    }

    _sce_pspnet_callout_reset(&arptimer_ch, arpt_prune * HZ, arptimer, NULL);
    for (la = llinfo_arp.lh_first; la != 0; la = nla) {
        struct rtentry *rt = la->la_rt;

        nla = la->la_list.le_next;
        if (rt->rt_expire && rt->rt_expire <= sceNetGetSystemClockSec())
            arptfree(la); /* timer has expired; clear */
    }

    ARP_UNLOCK();

    _sce_pspnet_splunlock(s);
}

/*
 * Parallel to llc_rtrequest.
 */
/* Subroutine arp_rtrequest - Address 0x00010A80 */
void arp_rtrequest(s32 req, struct rtentry *rt, struct sockaddr *sa __attribute__((unused)))
{
    struct sockaddr *gate = rt->rt_gateway;
    struct llinfo_arp *la = (struct llinfo_arp *)rt->rt_llinfo;
    static struct sockaddr_dl null_sdl = { sizeof(null_sdl), AF_LINK, 0, 0, 0, 0, 0, { 0 } }; /* 0x31EB8 */
    struct mbuf *mold;
    s32 s;

    if (!arpinit_done) {
        arpinit_done = 1;
        _sce_pspnet_callout_init(&arptimer_ch);
        _sce_pspnet_callout_reset(&arptimer_ch, HZ, arptimer, NULL);
    }
    if (rt->rt_flags & RTF_GATEWAY)
        return;

    ARP_LOCK(1); /* we may already be locked here. */

    switch (req) {
    case RTM_ADD:
        /*
         * XXX: If this is a manually added route to interface
         * such as older version of routed or gated might provide,
         * restore cloning bit.
         */
        if ((rt->rt_flags & RTF_HOST) == 0 && SIN(rt_mask(rt))->sin_addr.s_addr != 0xffffffff)
            rt->rt_flags |= RTF_CLONING;
        if (rt->rt_flags & RTF_CLONING) {
            /*
             * Case 1: This route should come from a route to iface.
             */
            rt_setgate(rt, rt_key(rt), (struct sockaddr *)&null_sdl);
            gate = rt->rt_gateway;
            SDL(gate)->sdl_type = rt->rt_ifp->if_type;
            SDL(gate)->sdl_index = rt->rt_ifp->if_index;
            /*
             * Give this route an expiration time, even though
             * it's a "permanent" route, so that routes cloned
             * from it do not need their expiration time set.
             */
            rt->rt_expire = sceNetGetSystemClockSec();
            break;
        }
        /* Announce a new entry if requested. */
        if (rt->rt_flags & RTF_ANNOUNCE)
            arprequest(rt->rt_ifp, &SIN(rt_key(rt))->sin_addr, &SIN(rt_key(rt))->sin_addr, (u8 *)LLADDR(SDL(gate)));
        /*FALLTHROUGH*/
    case RTM_RESOLVE:
        if (gate->sa_family != AF_LINK || gate->sa_len < sizeof(null_sdl))
            break;
        SDL(gate)->sdl_type = rt->rt_ifp->if_type;
        SDL(gate)->sdl_index = rt->rt_ifp->if_index;
        if (la != 0)
            break; /* This happens on a route change */
        /*
         * Case 2:  This route may come from cloning, or a manual route
         * add with a LL address.
         */
        la = (struct llinfo_arp *)sceNetMallocInternal(sizeof(*la));
        rt->rt_llinfo = (void *)la;
        if (la == 0)
            break;
        arp_inuse++, arp_allocated++;
        sceNetBzero(la, sizeof(*la));
        la->la_rt = rt;
        rt->rt_flags |= RTF_LLINFO;
        LIST_INSERT_HEAD(&llinfo_arp, la, la_list);
        if (in_hosteq(SIN(rt_key(rt))->sin_addr, (IA_SIN(rt->rt_ifa))->sin_addr)) {
            /*
             * This test used to be
             *  if (loif.if_flags & IFF_UP)
             * It allowed local traffic to be forced through
             * the hardware by configuring the loopback down.
             * However, it causes problems during network
             * configuration for boards that can't receive
             * packets they send.  It is now necessary to clear
             * "useloopback" and remove the route to force
             * traffic out to the hardware.
             */
            rt->rt_expire = 0;
            sceNetBcopy(LLADDR(rt->rt_ifp->if_sadl), LLADDR(SDL(gate)),
                SDL(gate)->sdl_alen = rt->rt_ifp->if_data.ifi_addrlen);
            if (useloopback)
                rt->rt_ifp = &loif[0];
        }
        break;

    case RTM_DELETE:
        if (la == 0)
            break;
        arp_inuse--;
        LIST_REMOVE(la, la_list);
        rt->rt_llinfo = 0;
        rt->rt_flags &= ~RTF_LLINFO;

        s = _sce_pspnet_spllock();
        mold = la->la_hold;
        la->la_hold = 0;
        _sce_pspnet_splunlock(s);

        if (mold)
            sceNetMFreem(mold);

        sceNetFreeInternal(la);
    }
    ARP_UNLOCK();
}

/*
 * Broadcast an ARP request. Caller specifies:
 *  - arp header source ip address
 *  - arp header target ip address
 *  - arp header source ethernet address
 */
/* Subroutine arprequest - Address 0x00010DC0 */
static void arprequest(struct ifnet *ifp, struct in_addr *sip, struct in_addr *tip, u8 *enaddr)
{
    struct mbuf *m;
    struct arphdr *ah;
    struct sockaddr sa;

    if ((m = sceNetMGethdr(M_DONTWAIT, MT_DATA)) == NULL)
        return;
    m->m_len = sizeof(*ah) + 2 * sizeof(struct in_addr) + 2 * ifp->if_data.ifi_addrlen;
    m->m_pkthdr.len = m->m_len;
    MH_ALIGN(m, m->m_len);
    ah = mtod(m, struct arphdr *);
    sceNetBzero(ah, m->m_len);
    ah->ar_pro = htons(ETHERTYPE_IP);
    ah->ar_hln = ifp->if_data.ifi_addrlen; /* hardware address length */
    ah->ar_pln = sizeof(struct in_addr); /* protocol address length */
    ah->ar_op = htons(ARPOP_REQUEST);
    sceNetBcopy(enaddr, ar_sha(ah), ah->ar_hln);
    sceNetBcopy(sip, ar_spa(ah), ah->ar_pln);
    sceNetBcopy(tip, ar_tpa(ah), ah->ar_pln);
    sa.sa_family = AF_ARP;
    sa.sa_len = 2;
    m->m_flags |= M_BCAST;
    (*ifp->if_output)(ifp, m, &sa, (struct rtentry *)0);
}

/*
 * Resolve an IP address into an ethernet address.  If success,
 * desten is filled in.  If there is no entry in arptab,
 * set one up and broadcast a request for the IP address.
 * Hold onto this mbuf and resend it once the address
 * is finally resolved.  A return value of 1 indicates
 * that desten has been filled in and the packet should be sent
 * normally; a 0 return indicates that the packet has been
 * taken over here, either now or for later transmission.
 */
/* Subroutine arpresolve - Address 0x00010F20 */
s32 arpresolve(struct ifnet *ifp, struct rtentry *rt, struct mbuf *m, struct sockaddr *dst, u8 *desten)
{
    struct llinfo_arp *la;
    struct sockaddr_dl *sdl;
    struct mbuf *mold;
    s32 s;

    if (rt)
        la = (struct llinfo_arp *)rt->rt_llinfo;
    else {
        if ((la = arplookup(&SIN(dst)->sin_addr, 1, 0)) != NULL)
            rt = la->la_rt;
    }
    if (la == 0 || rt == 0) {
        sceNetMFreem(m);
        return 0;
    }
    sdl = SDL(rt->rt_gateway);
    /*
     * Check the address family and length is valid, the address
     * is resolved; otherwise, try to resolve.
     */
    if ((rt->rt_expire == 0 || rt->rt_expire > sceNetGetSystemClockSec()) && sdl->sdl_family == AF_LINK
        && sdl->sdl_alen != 0) {
        sceNetBcopy(LLADDR(sdl), desten, min(sdl->sdl_alen, ifp->if_data.ifi_addrlen));
        return 1;
    }
    /*
     * There is an arptab entry, but no ethernet address
     * response yet.  Replace the held mbuf with this
     * latest one.
     */

    s = _sce_pspnet_spllock();
    mold = la->la_hold;
    la->la_hold = m;
    _sce_pspnet_splunlock(s);

    if (mold)
        sceNetMFreem(mold);

    /*
     * Re-send the ARP request when appropriate.
     */
    if (rt->rt_expire) {
        rt->rt_flags &= ~RTF_REJECT;
        if (la->la_asked == 0 || rt->rt_expire != sceNetGetSystemClockSec()) {
            rt->rt_expire = sceNetGetSystemClockSec();
            if (la->la_asked++ < arp_maxtries)
                arprequest(ifp, &SIN(rt->rt_ifa->ifa_addr)->sin_addr, &SIN(dst)->sin_addr, (u8 *)LLADDR(ifp->if_sadl));
            else {
                rt->rt_flags |= RTF_REJECT;
                rt->rt_expire += arpt_down;
                la->la_asked = 0;
            }
        }
    }
    return 0;
}

/*
 * Common length and type checks are done here,
 * then the protocol-specific routine is called.
 */
/* Subroutine arpintr - Address 0x00011110 */
void arpintr(void)
{
    struct mbuf *m;
    struct arphdr *ar;
    s32 s;

    while (arpintrq.ifq_head) {
        s = _sce_pspnet_spllock();
        IF_DEQUEUE(&arpintrq, m);
        _sce_pspnet_splunlock(s);

        if (m->m_len >= (s32)sizeof(struct arphdr) && (ar = mtod(m, struct arphdr *)) &&
            /* XXX ntohs(ar->ar_hrd) == ARPHRD_ETHER && */
            m->m_len >= (s32)sizeof(struct arphdr) + 2 * (ar->ar_hln + ar->ar_pln))
            switch (ntohs(ar->ar_pro)) {
            case ETHERTYPE_IP:
            case ETHERTYPE_IPTRAILERS:
                in_arpinput(m);
                continue;
            }
        sceNetMFreem(m);
    }
}

/*
 * ARP for Internet protocols on 10 Mb/s Ethernet.
 * Algorithm is that given in RFC 826.
 * In addition, a sanity check is performed on the sender
 * protocol address, to catch impersonators.
 * We no longer handle negotiations for use of trailer protocol:
 * Formerly, ARP replied for protocol type ETHERTYPE_TRAIL sent
 * along with IP replies if we wanted trailers sent to us,
 * and also sent them in response to IP replies.
 * This allowed either end to announce the desire to receive
 * trailer packets.
 * We no longer reply to requests for ETHERTYPE_TRAIL protocol either,
 * but formerly didn't normally send requests.
 */
/* Subroutine in_arpinput - Address 0x00011228 */
static void in_arpinput(struct mbuf *m)
{
    struct arphdr *ah;
    struct ifnet *ifp = m->m_pkthdr.rcvif;
    struct llinfo_arp *la = 0;
    struct rtentry *rt;
    struct in_ifaddr *ia;
    struct sockaddr_dl *sdl;
    struct sockaddr sa;
    struct in_addr isaddr, itaddr, myaddr;
    s32 op;
    struct mbuf *mold;
    s32 s;

    ah = mtod(m, struct arphdr *);
    op = ntohs(ah->ar_op);
    sceNetBcopy(ar_spa(ah), &isaddr, sizeof(isaddr));
    sceNetBcopy(ar_tpa(ah), &itaddr, sizeof(itaddr));

    /*
     * If the target IP address is zero, ignore the packet.
     * This prevents the code below from tring to answer
     * when we are using IP address zero (booting).
     */
    if (in_nullhost(itaddr))
        goto out;

    /*
     * If the source IP address is zero, this is most likely a
     * confused host trying to use IP address zero. (Windoze?)
     * XXX: Should we bother trying to reply to these?
     */
    if (in_nullhost(isaddr))
        goto out;

    /*
     * Search for a matching interface address
     * or any address on the interface to use
     * as a dummy address in the rest of this function
     */
    INADDR_TO_IA(itaddr, ia)
    while ((ia != NULL) && ia->ia_ifp != m->m_pkthdr.rcvif)
        NEXT_IA_WITH_SAME_ADDR(ia)

    if (ia == NULL) {
        INADDR_TO_IA(isaddr, ia)
        while ((ia != NULL) && ia->ia_ifp != m->m_pkthdr.rcvif)
            NEXT_IA_WITH_SAME_ADDR(ia)

        if (ia == NULL) {
            IFP_TO_IA(ifp, ia);
            if (ia == NULL)
                goto out;
        }
    }

    myaddr = ia->ia_addr.sin_addr;

    if (!sceNetBcmp(ar_sha(ah), LLADDR(ifp->if_sadl), ifp->if_data.ifi_addrlen))
        goto out; /* it's from me, ignore it. */

    if (!sceNetBcmp(ar_sha(ah), ifp->if_broadcastaddr, ifp->if_data.ifi_addrlen))
        goto out;

    if (in_hosteq(isaddr, myaddr)) {
        itaddr = myaddr;
        goto reply;
    }
    la = arplookup(&isaddr, in_hosteq(itaddr, myaddr), 0);
    if (la && (rt = la->la_rt) && (sdl = SDL(rt->rt_gateway))) {
        if (sdl->sdl_alen && sceNetBcmp(ar_sha(ah), LLADDR(sdl), sdl->sdl_alen)) {
            if (rt->rt_flags & RTF_STATIC)
                goto out;
            else if (rt->rt_ifp != ifp)
                goto out;
        }
        if (ifp->if_data.ifi_addrlen != ah->ar_hln)
            goto reply;
        sceNetBcopy(ar_sha(ah), LLADDR(sdl), sdl->sdl_alen = ah->ar_hln);
        if (rt->rt_expire)
            rt->rt_expire = sceNetGetSystemClockSec() + arpt_keep;
        rt->rt_flags &= ~RTF_REJECT;
        la->la_asked = 0;

        s = _sce_pspnet_spllock();
        mold = la->la_hold;
        la->la_hold = 0;
        _sce_pspnet_splunlock(s);

        if (mold)
            (*ifp->if_output)(ifp, mold, rt_key(rt), rt);
    }
reply:
    if (op != ARPOP_REQUEST) {
out:
        sceNetMFreem(m);
        return;
    }
    if (in_hosteq(itaddr, myaddr)) {
        /* I am the target */
        sceNetBcopy(ar_sha(ah), ar_tha(ah), ah->ar_hln);
        sceNetBcopy(LLADDR(ifp->if_sadl), ar_sha(ah), ah->ar_hln);
    } else {
        la = arplookup(&itaddr, 0, SIN_PROXY);
        if (la == 0)
            goto out;
        rt = la->la_rt;
        sceNetBcopy(ar_sha(ah), ar_tha(ah), ah->ar_hln);
        sdl = SDL(rt->rt_gateway);
        sceNetBcopy(LLADDR(sdl), ar_sha(ah), ah->ar_hln);
    }

    sceNetBcopy(ar_spa(ah), ar_tpa(ah), ah->ar_pln);
    sceNetBcopy(&itaddr, ar_spa(ah), ah->ar_pln);
    ah->ar_op = htons(ARPOP_REPLY);
    ah->ar_pro = htons(ETHERTYPE_IP); /* let's be sure! */
    m->m_flags &= ~(M_BCAST | M_MCAST); /* never reply by broadcast */
    m->m_len = sizeof(*ah) + (2 * ah->ar_pln) + (2 * ah->ar_hln);
    m->m_pkthdr.len = m->m_len;
    sa.sa_family = AF_ARP;
    sa.sa_len = 2;
    (*ifp->if_output)(ifp, m, &sa, (struct rtentry *)0);
}

/*
 * Lookup or enter a new address in arptab.
 */
/* Subroutine arplookup - Address 0x0001179C */
static struct llinfo_arp *arplookup(struct in_addr *addr, s32 create, s32 proxy)
{
    struct rtentry *rt;
    static struct sockaddr_inarp sin; /* 0x32448 */

    sin.sin_len = sizeof(sin);
    sin.sin_family = AF_INET;
    sin.sin_addr = *addr;
    sin.sin_other = proxy ? SIN_PROXY : 0;
    rt = rtalloc1(sintosa(&sin), create);
    if (rt == 0)
        return 0;
    rt->rt_refcnt--;

    if ((rt->rt_flags & RTF_GATEWAY) == 0) {
        if (rt->rt_flags & RTF_LLINFO) {
            if (rt->rt_gateway->sa_family == AF_LINK)
                return (struct llinfo_arp *)rt->rt_llinfo;
        }
    }

    if (create) {
        if (rt->rt_refcnt <= 0 && (rt->rt_flags & RTF_CLONED) != 0)
            rtrequest(RTM_DELETE, rt_key(rt), rt->rt_gateway, rt_mask(rt), rt->rt_flags, 0);
    }
    return 0;
}

/* Subroutine arp_ifinit - Address 0x00011A50 */
void arp_ifinit(struct ifnet *ifp, struct ifaddr *ifa)
{
    struct in_addr *ip;

    /*
     * Warn the user if another station has this IP address,
     * but only if the interface IP address is not zero.
     */
    ip = &IA_SIN(ifa)->sin_addr;
    if (!in_nullhost(*ip))
        arprequest(ifp, ip, ip, (u8 *)LLADDR(ifp->if_sadl));

    ifa->ifa_rtrequest = arp_rtrequest;
    ifa->ifa_flags |= RTF_CLONING;
}

/*
 * Called from 10 Mb/s Ethernet interrupt handlers
 * when ether packet type ETHERTYPE_REVARP
 * is received.  Common length and type checks are done here,
 * then the protocol-specific routine is called.
 */
/* Subroutine revarpinput - Address 0x00011AB8 */
void revarpinput(struct mbuf *m)
{
    struct arphdr *ar;

    if (m->m_len < (s32)sizeof(struct arphdr))
        goto out;
    ar = mtod(m, struct arphdr *);
    if (m->m_len < (s32)sizeof(struct arphdr) + 2 * (ar->ar_hln + ar->ar_pln))
        goto out;
    switch (ntohs(ar->ar_pro)) {
    case ETHERTYPE_IP:
    case ETHERTYPE_IPTRAILERS:
        in_revarpinput(m);
        return;

    default:
        break;
    }
out:
    sceNetMFreem(m);
}

/*
 * RARP for Internet protocols on 10 Mb/s Ethernet.
 * Algorithm is that given in RFC 903.
 * We are only using for bootstrap purposes to get an ip address for one of
 * our interfaces.  Thus we support no user-interface.
 *
 * Since the contents of the RARP reply are specific to the interface that
 * sent the request, this code must ensure that they are properly associated.
 *
 * Note: also supports ARP via RARP packets, per the RFC.
 */
/* Subroutine in_revarpinput - Address 0x00011878 */
void in_revarpinput(struct mbuf *m)
{
    struct ifnet *ifp;
    struct arphdr *ah;
    s32 op;

    ah = mtod(m, struct arphdr *);
    op = ntohs(ah->ar_op);
    switch (op) {
    case ARPOP_REQUEST:
    case ARPOP_REPLY: /* per RFC */
        in_arpinput(m);
        return;
    case ARPOP_REVREPLY:
        break;
    case ARPOP_REVREQUEST: /* handled by rarpd(8) */
    default:
        goto out;
    }
    if (!revarp_in_progress)
        goto out;
    ifp = m->m_pkthdr.rcvif;
    if (ifp != myip_ifp) /* !same interface */
        goto out;
    if (myip_initialized)
        goto wake;
    if (sceNetBcmp(ar_tha(ah), LLADDR(ifp->if_sadl), ifp->if_sadl->sdl_alen))
        goto out;
    sceNetBcopy(ar_spa(ah), &srv_ip, sizeof(srv_ip));
    sceNetBcopy(ar_tpa(ah), &myip, sizeof(myip));
    myip_initialized = 1;
wake: /* Do wakeup every time in case it was missed. */
    _sce_pspnet_wakeup(&myip);

out:
    sceNetMFreem(m);
}

/* The dom_init of the ARP domain. */
/* Subroutine arp_init - Address 0x00011C9C */
static void arp_init(void)
{
    arp_intimer = 0;
    arp_inuse = 0;
    arp_allocated = 0;
    arp_locked = 0;
    arpinit_done = 0;
    sceKernelMemset(&arpintrq, 0, sizeof(arpintrq));
    arpintrq.ifq_maxlen = 50;
    LIST_INIT(&llinfo_arp);
    myip_initialized = 0;
    revarp_in_progress = 0;
    myip_ifp = NULL;
}
