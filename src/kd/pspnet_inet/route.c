/*	$NetBSD: route.c,v 1.36.4.3 2002/11/13 00:35:00 itojun Exp $	*/

/*-
 * Copyright (c) 1998 The NetBSD Foundation, Inc.
 * All rights reserved.
 *
 * This code is derived from software contributed to The NetBSD Foundation
 * by Kevin M. Lahey of the Numerical Aerospace Simulation Facility,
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
 * Copyright (c) 1980, 1986, 1991, 1993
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
 *	@(#)route.c	8.3 (Berkeley) 1/9/95
 */

/*
 * This is NetBSD 1.5's sys/net/route.c as Sony ships it in pspnet_inet.prx 6.60, changed as follows:
 *  - route_init() clears the variables, so that the module can be initialized again,
 *  - ifafree() is in pspnet.prx,
 *  - routes and timers are allocated from the heap of the network libraries,
 *  - the spl functions take the lock of the network libraries; no lock is taken to get the time.
 */

#include "inet_int.h"

#include "domain.h"
#include "if.h"
#include "route.h"
#include "socket.h"

#define equal(a1, a2)   (sceNetBcmp((a1), (a2), (a1)->sa_len) == 0)

/* Rounds the length of a socket address up to a multiple of sizeof(long). */
#define ROUNDUP(a)      ((a) > 0 ? (1 + (((a) - 1) | (sizeof(s32) - 1))) : sizeof(s32))

#define RTTIMER_CALLOUT(r)                                      \
    do {                                                        \
        if ((r)->rtt_func != NULL)                              \
            (*(r)->rtt_func)((r)->rtt_rt, (r));                 \
        else                                                    \
            rtrequest(RTM_DELETE, rt_key((r)->rtt_rt), NULL, NULL, 0, NULL); \
    } while (0)

static s32 rt_init_done = 0; /* 0x32434 */

static s32 rttrash; /* 0x34A9C: routes not in table but not freed */
static LIST_HEAD(, rttimer_queue) rttimer_queue_head; /* 0x34AA0 */
struct radix_node_head *rt_tables[AF_MAX + 1]; /* 0x34AA4 */
static SceNetCallout rt_timer_ch; /* 0x34B24: callout for rt_timer_timer() */
struct rtstat rtstat; /* 0x34B48 */
struct route_cb route_cb; /* 0x34B54 */

static s32 rtdeletemsg(struct rtentry *rt);
static s32 rtflushclone1(struct radix_node *rn, void *arg);

static inline void rtable_init(void **table)
{
    struct domain *dom;

    for (dom = domains; dom; dom = dom->dom_next) {
        if (dom->dom_rtattach)
            dom->dom_rtattach(&table[dom->dom_family], dom->dom_rtoffset);
    }
}

/* Subroutine route_init - Address 0x0000D734 */
void route_init(void)
{
    sceKernelMemset(&route_cb, 0, sizeof(route_cb));
    sceKernelMemset(rt_tables, 0, sizeof(rt_tables));
    sceKernelMemset(&rtstat, 0, sizeof(rtstat));
    rttrash = 0;
    rt_init_done = 0;

    rn_init(); /* initialize all zeroes, all ones, mask table */
    rtable_init((void **)rt_tables);
}

/* Packet routing routines. */

/* Subroutine rtalloc - Address 0x0000D7F0 */
void rtalloc(struct route *ro)
{
    if (ro->ro_rt && ro->ro_rt->rt_ifp && (ro->ro_rt->rt_flags & RTF_UP))
        return; /* XXX */
    ro->ro_rt = rtalloc1(&ro->ro_dst, 1);
}

/* Subroutine rtalloc1 - Address 0x0000C160 */
struct rtentry *rtalloc1(struct sockaddr *dst, s32 report)
{
    struct radix_node_head *rnh = rt_tables[dst->sa_family];
    struct rtentry *rt;
    struct radix_node *rn;
    struct rtentry *newrt = NULL;
    struct rt_addrinfo info;
    s32 s = _sce_pspnet_spllock(), err = 0, msgtype = RTM_MISS;

    if (rnh && (rn = rnh->rnh_matchaddr(dst, rnh)) && ((rn->rn_flags & RNF_ROOT) == 0)) {
        newrt = rt = (struct rtentry *)rn;
        if (report && (rt->rt_flags & RTF_CLONING)) {
            err = rtrequest(RTM_RESOLVE, dst, NULL, NULL, 0, &newrt);
            if (err) {
                newrt = rt;
                rt->rt_refcnt++;
                goto miss;
            }
            if ((rt = newrt) && (rt->rt_flags & RTF_XRESOLVE)) {
                msgtype = RTM_RESOLVE;
                goto miss;
            }
        } else
            rt->rt_refcnt++;
    } else {
        rtstat.rts_unreach++;
    miss:
        if (report) {
            sceNetBzero(&info, sizeof(info));
            info.rti_info[RTAX_DST] = dst;
            rt_missmsg(msgtype, &info, 0, err);
        }
    }
    _sce_pspnet_splunlock(s);
    return newrt;
}

/* Subroutine rtfree - Address 0x0000D848 */
void rtfree(struct rtentry *rt)
{
    struct ifaddr *ifa;

    rt->rt_refcnt--;
    if (rt->rt_refcnt <= 0 && (rt->rt_flags & RTF_UP) == 0) {
        rttrash--;
        if (rt->rt_refcnt < 0)
            return; /* not freed (neg refs) */
        rt_timer_remove_all(rt);
        ifa = rt->rt_ifa;
        IFAFREE(ifa);
        sceNetFreeInternal(rt_key(rt));
        sceNetFreeInternal(rt);
    }
}

/*
 * Force a routing table entry to the specified destination to go through the given gateway. Normally called as a result
 * of a routing redirect message from the network layer.
 *
 * N.B.: must be called at splsoftnet
 */
/* Subroutine rtredirect - Address 0x0000C2CC */
void rtredirect(struct sockaddr *dst, struct sockaddr *gateway, struct sockaddr *netmask, s32 flags,
    struct sockaddr *src, struct rtentry **rtp)
{
    struct rtentry *rt;
    s32 error = 0;
    s16 *stat = NULL;
    struct rt_addrinfo info;
    struct ifaddr *ifa;

    /* verify the gateway is directly reachable */
    if ((ifa = ifa_ifwithnet(gateway)) == NULL) {
        error = ENETUNREACH;
        goto out;
    }
    rt = rtalloc1(dst, 0);
    /*
     * If the redirect isn't from our current router for this dst, it's either old or wrong. If it redirects us to
     * ourselves, we have a routing loop, perhaps as a result of an interface going down recently.
     */
    if (!(flags & RTF_DONE) && rt && (!equal(src, rt->rt_gateway) || rt->rt_ifa != ifa))
        error = EINVAL;
    else if (ifa_ifwithaddr(gateway))
        error = EHOSTUNREACH;
    if (error)
        goto done;
    /*
     * Create a new entry if we just got back a wildcard entry or the lookup failed. This is necessary for hosts which
     * use routing redirects generated by smart gateways to dynamically build the routing tables.
     */
    if ((rt == NULL) || (rt_mask(rt) && rt_mask(rt)->sa_len < 2))
        goto create;
    /* Don't listen to the redirect if it's for a route to an interface. */
    if (rt->rt_flags & RTF_GATEWAY) {
        if (((rt->rt_flags & RTF_HOST) == 0) && (flags & RTF_HOST)) {
            /* Changing from route to net => route to host. Create new route, rather than smashing route to net. */
        create:
            flags |= RTF_GATEWAY | RTF_DYNAMIC;
            error = rtrequest(RTM_ADD, dst, gateway, netmask, flags, NULL);
            stat = &rtstat.rts_dynamic;
        } else {
            /* Smash the current notion of the gateway to this destination. Should check about netmask!!! */
            rt->rt_flags |= RTF_MODIFIED;
            flags |= RTF_MODIFIED;
            stat = &rtstat.rts_newgateway;
            rt_setgate(rt, rt_key(rt), gateway);
        }
    } else
        error = EHOSTUNREACH;
done:
    if (rt) {
        if (rtp && !error)
            *rtp = rt;
        else
            rtfree(rt);
    }
out:
    if (error)
        rtstat.rts_badredirect++;
    else if (stat != NULL)
        (*stat)++;
    sceNetBzero(&info, sizeof(info));
    info.rti_info[RTAX_DST] = dst;
    info.rti_info[RTAX_GATEWAY] = gateway;
    info.rti_info[RTAX_NETMASK] = netmask;
    info.rti_info[RTAX_AUTHOR] = src;
    rt_missmsg(RTM_REDIRECT, &info, flags, error);
}

/* Delete a route and generate a message */
/* Subroutine rtdeletemsg - Address 0x0000DA0C */
static s32 rtdeletemsg(struct rtentry *rt)
{
    s32 error;
    struct rt_addrinfo info;

    /*
     * Request the new route so that the entry is not actually deleted. That will allow the information being reported
     * to be accurate (and consistent with route_output()).
     */
    sceNetBzero(&info, sizeof(info));
    info.rti_info[RTAX_DST] = rt_key(rt);
    info.rti_info[RTAX_NETMASK] = rt_mask(rt);
    info.rti_info[RTAX_GATEWAY] = rt->rt_gateway;
    error = rtrequest(RTM_DELETE, rt_key(rt), rt->rt_gateway, rt_mask(rt), rt->rt_flags, &rt);

    rt_missmsg(RTM_DELETE, &info, rt->rt_flags, error);

    /* Adjust the refcount */
    if (error == 0 && rt->rt_refcnt <= 0) {
        rt->rt_refcnt++;
        rtfree(rt);
    }
    return error;
}

/* Subroutine rtflushclone1 - Address 0x0000D9CC */
static s32 rtflushclone1(struct radix_node *rn, void *arg)
{
    struct rtentry *rt, *parent;

    rt = (struct rtentry *)rn;
    parent = (struct rtentry *)arg;
    if ((rt->rt_flags & RTF_CLONED) != 0 && rt->rt_parent == parent)
        rtdeletemsg(rt);
    return 0;
}

static inline void rtflushclone(struct radix_node_head *rnh, struct rtentry *parent)
{
    rnh->rnh_walktree(rnh, rtflushclone1, parent);
}

/* Routing table ioctl interface. */
/* Subroutine rtioctl - Address 0x0000D8E0 */
s32 rtioctl(u32 req __attribute__((unused)), void *data __attribute__((unused)))
{
    return EOPNOTSUPP;
}

/* Subroutine ifa_ifwithroute - Address 0x0000C550 */
struct ifaddr *ifa_ifwithroute(s32 flags, struct sockaddr *dst, struct sockaddr *gateway)
{
    struct ifaddr *ifa;

    if ((flags & RTF_GATEWAY) == 0) {
        /*
         * If we are adding a route to an interface, and the interface is a pt to pt link we should search for the
         * destination as our clue to the interface. Otherwise we can use the local address.
         */
        ifa = NULL;
        if (flags & RTF_HOST)
            ifa = ifa_ifwithdstaddr(dst);
        if (ifa == NULL)
            ifa = ifa_ifwithaddr(gateway);
    } else {
        /*
         * If we are adding a route to a remote net or host, the gateway may still be on the other end of a pt to pt
         * link.
         */
        ifa = ifa_ifwithdstaddr(gateway);
    }
    if (ifa == NULL)
        ifa = ifa_ifwithnet(gateway);
    if (ifa == NULL) {
        struct rtentry *rt = rtalloc1(dst, 0);
        if (rt == NULL)
            return NULL;
        rt->rt_refcnt--;
        if ((ifa = rt->rt_ifa) == NULL)
            return NULL;
    }
    if (ifa->ifa_addr->sa_family != dst->sa_family) {
        struct ifaddr *oifa = ifa;
        ifa = ifaof_ifpforaddr(dst, ifa->ifa_ifp);
        if (ifa == NULL)
            ifa = oifa;
    }
    return ifa;
}

#define senderr(x)                                              \
    do {                                                        \
        error = (x);                                            \
        goto bad;                                               \
    } while (0)

/* Subroutine rtrequest - Address 0x0000C630 */
s32 rtrequest(s32 req, struct sockaddr *dst, struct sockaddr *gateway, struct sockaddr *netmask, s32 flags,
    struct rtentry **ret_nrt)
{
    s32 s = _sce_pspnet_spllock();
    s32 error = 0;
    struct rtentry *rt, *crt;
    struct radix_node *rn;
    struct radix_node_head *rnh;
    struct ifaddr *ifa;
    struct sockaddr *ndst;

    if ((rnh = rt_tables[dst->sa_family]) == NULL)
        senderr(ESRCH);
    if (flags & RTF_HOST)
        netmask = NULL;
    switch (req) {
    case RTM_DELETE:
        if ((rn = rnh->rnh_lookup(dst, netmask, rnh)) == NULL)
            senderr(ESRCH);
        rt = (struct rtentry *)rn;
        if ((rt->rt_flags & RTF_CLONING) != 0) {
            /* clean up any cloned children */
            rtflushclone(rnh, rt);
        }
        if ((rn = rnh->rnh_deladdr(dst, netmask, rnh)) == NULL)
            senderr(ESRCH);
        rt = (struct rtentry *)rn;
        if (rt->rt_gwroute) {
            rt = rt->rt_gwroute;
            RTFREE(rt);
            (rt = (struct rtentry *)rn)->rt_gwroute = NULL;
        }
        if (rt->rt_parent) {
            rt->rt_parent->rt_refcnt--;
            rt->rt_parent = NULL;
        }
        rt->rt_flags &= ~RTF_UP;
        if ((ifa = rt->rt_ifa) && ifa->ifa_rtrequest)
            ifa->ifa_rtrequest(RTM_DELETE, rt, NULL);
        rttrash++;
        if (ret_nrt)
            *ret_nrt = rt;
        else if (rt->rt_refcnt <= 0) {
            rt->rt_refcnt++;
            rtfree(rt);
        }
        break;

    case RTM_RESOLVE:
        if (ret_nrt == NULL || (rt = *ret_nrt) == NULL)
            senderr(EINVAL);
        if ((rt->rt_flags & RTF_CLONING) == 0)
            senderr(EINVAL);
        ifa = rt->rt_ifa;
        flags = rt->rt_flags & ~(RTF_CLONING | RTF_STATIC);
        flags |= RTF_CLONED;
        gateway = rt->rt_gateway;
        if ((netmask = rt->rt_genmask) == NULL)
            flags |= RTF_HOST;
        goto makeroute;

    case RTM_ADD:
        if ((ifa = ifa_ifwithroute(flags, dst, gateway)) == NULL)
            senderr(ENETUNREACH);
    makeroute:
        rt = sceNetMallocInternal(sizeof(*rt));
        if (rt == NULL)
            senderr(ENOBUFS);
        sceNetBzero(rt, sizeof(*rt));
        rt->rt_flags = RTF_UP | flags;
        LIST_INIT(&rt->rt_timer);
        if (rt_setgate(rt, dst, gateway)) {
            sceNetFreeInternal(rt);
            senderr(ENOBUFS);
        }
        ndst = rt_key(rt);
        if (netmask)
            rt_maskedcopy(dst, ndst, netmask);
        else
            sceNetBcopy(dst, ndst, dst->sa_len);
        IFAREF(ifa);
        rt->rt_ifa = ifa;
        rt->rt_ifp = ifa->ifa_ifp;
        if (req == RTM_RESOLVE) {
            rt->rt_rmx = (*ret_nrt)->rt_rmx; /* copy metrics */
            rt->rt_parent = *ret_nrt;
            (*ret_nrt)->rt_refcnt++;
        } else if (rt->rt_rmx.rmx_mtu == 0 && !(rt->rt_rmx.rmx_locks & RTV_MTU)) { /* XXX */
            if (rt->rt_gwroute != NULL)
                rt->rt_rmx.rmx_mtu = rt->rt_gwroute->rt_rmx.rmx_mtu;
            else
                rt->rt_rmx.rmx_mtu = ifa->ifa_ifp->if_mtu;
        }
        rn = rnh->rnh_addaddr(ndst, netmask, rnh, rt->rt_nodes);
        if (rn == NULL && (crt = rtalloc1(ndst, 0)) != NULL) {
            /* overwrite cloned route */
            if ((crt->rt_flags & RTF_CLONED) != 0) {
                rtdeletemsg(crt);
                rn = rnh->rnh_addaddr(ndst, netmask, rnh, rt->rt_nodes);
            }
            RTFREE(crt);
        }
        if (rn == NULL) {
            IFAFREE(ifa);
            if ((rt->rt_flags & RTF_CLONED) != 0 && rt->rt_parent)
                rtfree(rt->rt_parent);
            if (rt->rt_gwroute)
                rtfree(rt->rt_gwroute);
            sceNetFreeInternal(rt_key(rt));
            sceNetFreeInternal(rt);
            senderr(EEXIST);
        }
        if (ifa->ifa_rtrequest)
            ifa->ifa_rtrequest(req, rt, (struct sockaddr *)(ret_nrt ? *ret_nrt : NULL));
        if (ret_nrt) {
            *ret_nrt = rt;
            rt->rt_refcnt++;
        }
        if ((rt->rt_flags & RTF_CLONING) != 0) {
            /* clean up any cloned children */
            rtflushclone(rnh, rt);
        }
        break;
    }
bad:
    _sce_pspnet_splunlock(s);
    return error;
}

/* Subroutine rt_setgate - Address 0x0000CE24 */
s32 rt_setgate(struct rtentry *rt0, struct sockaddr *dst, struct sockaddr *gate)
{
    u8 *new, *old;
    s32 dlen = ROUNDUP(dst->sa_len), glen = ROUNDUP(gate->sa_len);
    struct rtentry *rt = rt0;

    if (rt->rt_gateway == NULL || (u32)glen > ROUNDUP(rt->rt_gateway->sa_len)) {
        old = (u8 *)rt_key(rt);
        new = sceNetMallocInternal(dlen + glen);
        if (new == NULL)
            return 1;
        sceNetBzero(new, dlen + glen);
        rt->rt_nodes->rn_key = new;
    } else {
        new = rt->rt_nodes->rn_key;
        old = NULL;
    }
    sceNetBcopy(gate, (rt->rt_gateway = (struct sockaddr *)(new + dlen)), glen);
    if (old) {
        sceNetBcopy(dst, new, dlen);
        sceNetFreeInternal(old);
    }
    if (rt->rt_gwroute) {
        rt = rt->rt_gwroute;
        RTFREE(rt);
        rt = rt0;
        rt->rt_gwroute = NULL;
    }
    if (rt->rt_flags & RTF_GATEWAY) {
        rt->rt_gwroute = rtalloc1(gate, 1);
        /*
         * If we switched gateways, grab the MTU from the new gateway route if the current MTU is 0 or greater than the
         * MTU of gateway.
         */
        if (rt->rt_gwroute && !(rt->rt_rmx.rmx_locks & RTV_MTU)
          && (rt->rt_rmx.rmx_mtu == 0 || rt->rt_rmx.rmx_mtu > rt->rt_gwroute->rt_rmx.rmx_mtu)) /* XXX */
            rt->rt_rmx.rmx_mtu = rt->rt_gwroute->rt_rmx.rmx_mtu;
    }
    return 0;
}

/* Subroutine rt_maskedcopy - Address 0x0000D048 */
void rt_maskedcopy(struct sockaddr *src, struct sockaddr *dst, struct sockaddr *netmask)
{
    u8 *cp1 = (u8 *)src;
    u8 *cp2 = (u8 *)dst;
    u8 *cp3 = (u8 *)netmask;
    u8 *cplim = cp2 + *cp3;
    u8 *cplim2 = cp2 + *cp1;

    *cp2++ = *cp1++;
    *cp2++ = *cp1++; /* copies sa_len & sa_family */
    cp3 += 2;
    if (cplim > cplim2)
        cplim = cplim2;
    while (cp2 < cplim)
        *cp2++ = *cp1++ & *cp3++;
    if (cp2 < cplim2)
        sceNetBzero(cp2, cplim2 - cp2);
}

/* Set up or tear down a routing table entry, normally for an interface. */
/* Subroutine rtinit - Address 0x0000D0E8 */
s32 rtinit(struct ifaddr *ifa, s32 cmd, s32 flags)
{
    struct rtentry *rt;
    struct sockaddr *dst, *odst;
    struct sockaddr_storage deldst;
    struct rtentry *nrt = NULL;
    s32 error;

    dst = flags & RTF_HOST ? ifa->ifa_dstaddr : ifa->ifa_addr;
    if (cmd == RTM_DELETE) {
        if ((flags & RTF_HOST) == 0 && ifa->ifa_netmask) {
            /* Delete subnet route for this interface */
            odst = dst;
            dst = (struct sockaddr *)&deldst;
            rt_maskedcopy(odst, dst, ifa->ifa_netmask);
        }
        if ((rt = rtalloc1(dst, 0)) != NULL) {
            rt->rt_refcnt--;
            if (rt->rt_ifa != ifa)
                return flags & RTF_HOST ? EHOSTUNREACH : ENETUNREACH;
        }
    }
    error = rtrequest(cmd, dst, ifa->ifa_addr, ifa->ifa_netmask, flags | ifa->ifa_flags, &nrt);
    if (cmd == RTM_DELETE && error == 0 && (rt = nrt)) {
        rt_newaddrmsg(cmd, ifa, error, nrt);
        if (rt->rt_refcnt <= 0) {
            rt->rt_refcnt++;
            rtfree(rt);
        }
    }
    if (cmd == RTM_ADD && error == 0 && (rt = nrt)) {
        rt->rt_refcnt--;
        if (rt->rt_ifa != ifa) {
            if (rt->rt_ifa->ifa_rtrequest)
                rt->rt_ifa->ifa_rtrequest(RTM_DELETE, rt, NULL);
            IFAFREE(rt->rt_ifa);
            IFAREF(ifa);
            rt->rt_ifa = ifa;
            rt->rt_ifp = ifa->ifa_ifp;
            rt->rt_rmx.rmx_mtu = ifa->ifa_ifp->if_mtu; /* XXX */
            if (ifa->ifa_rtrequest)
                ifa->ifa_rtrequest(RTM_ADD, rt, NULL);
        }
        rt_newaddrmsg(cmd, ifa, error, nrt);
    }
    return error;
}

/*
 * Route timer routines. These routes allow functions to be called for various routes at any time. This is useful in
 * supporting path MTU discovery and redirect route deletion.
 *
 * This is similar to some BSDI internal functions, but it provides for multiple queues for efficiency's sake...
 */

/*
 * Some subtle order problems with domain initialization mean that we cannot count on this being run from rt_init before
 * various protocol initializations are done. Therefore, we make sure that this is run when the first queue is added...
 */
static inline void rt_timer_init(void)
{
    LIST_INIT(&rttimer_queue_head);
    _sce_pspnet_callout_init(&rt_timer_ch);
    _sce_pspnet_callout_reset(&rt_timer_ch, HZ, rt_timer_timer, NULL);
    rt_init_done = 1;
}

/* Subroutine rt_timer_queue_create - Address 0x0000D8E8 */
struct rttimer_queue *rt_timer_queue_create(u32 timeout)
{
    struct rttimer_queue *rtq;

    if (rt_init_done == 0)
        rt_timer_init();

    rtq = sceNetMallocInternal(sizeof(*rtq));
    if (rtq == NULL)
        return NULL;
    sceNetBzero(rtq, sizeof(*rtq));

    rtq->rtq_timeout = timeout;
    TAILQ_INIT(&rtq->rtq_head);
    LIST_INSERT_HEAD(&rttimer_queue_head, rtq, rtq_link);

    return rtq;
}

/* Subroutine rt_timer_queue_change - Address 0x0000D9C4 */
void rt_timer_queue_change(struct rttimer_queue *rtq, s32 timeout)
{
    rtq->rtq_timeout = timeout;
}

/* Subroutine rt_timer_queue_destroy - Address 0x0000D350 */
void rt_timer_queue_destroy(struct rttimer_queue *rtq, s32 destroy)
{
    struct rttimer *r;

    while ((r = TAILQ_FIRST(&rtq->rtq_head)) != NULL) {
        LIST_REMOVE(r, rtt_link);
        TAILQ_REMOVE(&rtq->rtq_head, r, rtt_next);
        if (destroy)
            RTTIMER_CALLOUT(r);
        sceNetFreeInternal(r);
    }

    LIST_REMOVE(rtq, rtq_link);

    /* Caller is responsible for freeing the rttimer_queue structure. */
}

/* Subroutine rt_timer_remove_all - Address 0x0000D438 */
void rt_timer_remove_all(struct rtentry *rt)
{
    struct rttimer *r;

    while ((r = LIST_FIRST(&rt->rt_timer)) != NULL) {
        LIST_REMOVE(r, rtt_link);
        TAILQ_REMOVE(&r->rtt_queue->rtq_head, r, rtt_next);
        sceNetFreeInternal(r);
    }
}

/* Subroutine rt_timer_add - Address 0x0000D4B4 */
s32 rt_timer_add(struct rtentry *rt, void (*func)(struct rtentry *rt, struct rttimer *r), struct rttimer_queue *queue)
{
    struct rttimer *r;
    s32 current_time;

    current_time = sceNetGetSystemClockSec();

    /* If there's already a timer with this action, destroy it before we add a new one. */
    for (r = LIST_FIRST(&rt->rt_timer); r != NULL; r = LIST_NEXT(r, rtt_link)) {
        if (r->rtt_func == func) {
            LIST_REMOVE(r, rtt_link);
            TAILQ_REMOVE(&r->rtt_queue->rtq_head, r, rtt_next);
            sceNetFreeInternal(r);
            break; /* only one per list, so we can quit... */
        }
    }

    r = sceNetMallocInternal(sizeof(*r));
    if (r == NULL)
        return ENOBUFS;
    sceNetBzero(r, sizeof(*r));

    r->rtt_rt = rt;
    r->rtt_time = current_time;
    r->rtt_func = func;
    r->rtt_queue = queue;
    LIST_INSERT_HEAD(&rt->rt_timer, r, rtt_link);
    TAILQ_INSERT_TAIL(&queue->rtq_head, r, rtt_next);

    return 0;
}

/* Subroutine rt_timer_timer - Address 0x0000D5E8 */
void rt_timer_timer(void *arg __attribute__((unused)))
{
    struct rttimer_queue *rtq;
    struct rttimer *r;
    s32 current_time;
    s32 s;

    current_time = sceNetGetSystemClockSec();

    s = _sce_pspnet_spllock();
    for (rtq = LIST_FIRST(&rttimer_queue_head); rtq != NULL; rtq = LIST_NEXT(rtq, rtq_link)) {
        while ((r = TAILQ_FIRST(&rtq->rtq_head)) != NULL && (r->rtt_time + rtq->rtq_timeout) < current_time) {
            LIST_REMOVE(r, rtt_link);
            TAILQ_REMOVE(&rtq->rtq_head, r, rtt_next);
            RTTIMER_CALLOUT(r);
            sceNetFreeInternal(r);
        }
    }
    _sce_pspnet_splunlock(s);

    _sce_pspnet_callout_reset(&rt_timer_ch, HZ, rt_timer_timer, NULL);
}
