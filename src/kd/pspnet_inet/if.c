/*	$NetBSD: if.c,v 1.62.4.6 2000/12/31 17:57:40 jhawk Exp $	*/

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
 *	@(#)if.c	8.5 (Berkeley) 1/9/95
 */

/*
 * This is NetBSD 1.5's sys/net/if.c as Sony ships it in pspnet_inet.prx 6.60. Sony's changes:
 * - The interfaces and most of the file live in pspnet.prx. The functions here read the interface lists with
 *   _sce_pspnet_get_if_core_variables(); the null output routine of a dead interface is _sce_pspnet_if_nulloutput().
 * - What pspnet.prx needs from the protocols (routing messages, purging addresses and routes, protocol ioctls) is
 *   split into small functions, registered by ifinit() and removed by ifterm(). link_rtrequest() is one of them.
 */

#include "inet_int.h"

#include "domain.h"
#include "if.h"
#include "if_types.h"
#include "if_dl.h"
#include "protosw.h"
#include "radix.h"
#include "route.h"
#include "socket.h"
#include "socketvar.h"

#define equal(a1, a2)   (sceNetBcmp((a1), (a2), ((struct sockaddr *)(a1))->sa_len) == 0)

/*
 * Network interface utility routines.
 *
 * Routines with ifa_ifwith* names take sockaddr *'s as
 * parameters.
 */

/*
 * Find an interface on a specific network.  If many, choice
 * is most specific found.
 */
/* Subroutine ifa_ifwithnet - Address 0x00009708 */
struct ifaddr *ifa_ifwithnet(struct sockaddr *addr)
{
    struct ifnet *ifp;
    struct ifaddr *ifa;
    struct sockaddr_dl *sdl;
    struct ifaddr *ifa_maybe = NULL;
    u32 af = addr->sa_family;
    char *addr_data = addr->sa_data, *cplim;
    s32 if_index;
    struct ifnet **ifindex2ifnet;
    struct ifaddr **ifnet_addrs;
    struct ifnet_head ifnet;

    _sce_pspnet_get_if_core_variables(&if_index, &ifindex2ifnet, &ifnet_addrs, &ifnet);
    if (af == AF_LINK) {
        sdl = (struct sockaddr_dl *)addr;
        if (sdl->sdl_index && sdl->sdl_index <= if_index && ifindex2ifnet[sdl->sdl_index]->if_output != if_nulloutput)
            return ifnet_addrs[sdl->sdl_index];
    }
    for (ifp = TAILQ_FIRST(&ifnet); ifp != NULL; ifp = TAILQ_NEXT(ifp, if_list)) {
        if (ifp->if_output == if_nulloutput)
            continue;
        for (ifa = TAILQ_FIRST(&ifp->if_addrlist); ifa != NULL; ifa = TAILQ_NEXT(ifa, ifa_list)) {
            char *cp, *cp2, *cp3;

            if (ifa->ifa_addr->sa_family != af || ifa->ifa_netmask == NULL)
next:
                continue;
            cp = addr_data;
            cp2 = ifa->ifa_addr->sa_data;
            cp3 = ifa->ifa_netmask->sa_data;
            cplim = (char *)ifa->ifa_netmask + ifa->ifa_netmask->sa_len;
            while (cp3 < cplim) {
                if ((*cp++ ^ *cp2++) & *cp3++) {
                    /* want to continue for() loop */
                    goto next;
                }
            }
            if (ifa_maybe == NULL || rn_refines(ifa->ifa_netmask, ifa_maybe->ifa_netmask))
                ifa_maybe = ifa;
        }
    }
    return ifa_maybe;
}

/*
 * Find an interface address specific to an interface best matching
 * a given address.
 */
/* Subroutine ifaof_ifpforaddr - Address 0x00009890 */
struct ifaddr *ifaof_ifpforaddr(struct sockaddr *addr, struct ifnet *ifp)
{
    struct ifaddr *ifa;
    char *cp, *cp2, *cp3;
    char *cplim;
    struct ifaddr *ifa_maybe = NULL;
    u32 af = addr->sa_family;

    if (ifp->if_output == if_nulloutput)
        return NULL;

    if (af >= AF_MAX)
        return NULL;

    for (ifa = TAILQ_FIRST(&ifp->if_addrlist); ifa != NULL; ifa = TAILQ_NEXT(ifa, ifa_list)) {
        if (ifa->ifa_addr->sa_family != af)
            continue;
        ifa_maybe = ifa;
        if (ifa->ifa_netmask == NULL) {
            if (equal(addr, ifa->ifa_addr) || (ifa->ifa_dstaddr && equal(addr, ifa->ifa_dstaddr)))
                return ifa;
            continue;
        }
        cp = addr->sa_data;
        cp2 = ifa->ifa_addr->sa_data;
        cp3 = ifa->ifa_netmask->sa_data;
        cplim = ifa->ifa_netmask->sa_len + (char *)ifa->ifa_netmask;
        for (; cp3 < cplim; cp3++) {
            if ((*cp++ ^ *cp2++) & *cp3)
                break;
        }
        if (cp3 == cplim)
            return ifa;
    }
    return ifa_maybe;
}

/*
 * Callback for a radix tree walk to delete all references to an
 * ifnet.
 */
/* Subroutine if_rt_walktree - Address 0x000099C4 */
static s32 if_rt_walktree(struct radix_node *rn, void *v)
{
    struct ifnet *ifp = (struct ifnet *)v;
    struct rtentry *rt = (struct rtentry *)rn;

    if (rt->rt_ifp == ifp) {
        /* Delete the entry. */
        rtrequest(RTM_DELETE, rt_key(rt), rt->rt_gateway, rt_mask(rt), rt->rt_flags, NULL);
    }
    return 0;
}

/*
 * Locate an interface based on a complete address.
 */
/*ARGSUSED*/
/* Subroutine ifa_ifwithaddr - Address 0x00009A0C */
struct ifaddr *ifa_ifwithaddr(struct sockaddr *addr)
{
    struct ifnet *ifp;
    struct ifaddr *ifa;
    struct ifnet_head ifnet;

    _sce_pspnet_get_if_core_variables(NULL, NULL, NULL, &ifnet);
    for (ifp = TAILQ_FIRST(&ifnet); ifp != NULL; ifp = TAILQ_NEXT(ifp, if_list)) {
        if (ifp->if_output == if_nulloutput)
            continue;
        for (ifa = TAILQ_FIRST(&ifp->if_addrlist); ifa != NULL; ifa = TAILQ_NEXT(ifa, ifa_list)) {
            if (ifa->ifa_addr->sa_family != addr->sa_family)
                continue;
            if (equal(addr, ifa->ifa_addr))
                return ifa;
            if ((ifp->if_flags & IFF_BROADCAST) && ifa->ifa_broadaddr &&
                /* IP6 doesn't have broadcast */
                ifa->ifa_broadaddr->sa_len != 0 && equal(ifa->ifa_broadaddr, addr))
                return ifa;
        }
    }
    return NULL;
}

/*
 * Locate the point to point interface with a given destination address.
 */
/*ARGSUSED*/
/* Subroutine ifa_ifwithdstaddr - Address 0x00009B08 */
struct ifaddr *ifa_ifwithdstaddr(struct sockaddr *addr)
{
    struct ifnet *ifp;
    struct ifaddr *ifa;
    struct ifnet_head ifnet;

    _sce_pspnet_get_if_core_variables(NULL, NULL, NULL, &ifnet);
    for (ifp = TAILQ_FIRST(&ifnet); ifp != NULL; ifp = TAILQ_NEXT(ifp, if_list)) {
        if (ifp->if_output == if_nulloutput)
            continue;
        if (ifp->if_flags & IFF_POINTOPOINT) {
            for (ifa = TAILQ_FIRST(&ifp->if_addrlist); ifa != NULL; ifa = TAILQ_NEXT(ifa, ifa_list)) {
                if (ifa->ifa_addr->sa_family != addr->sa_family || ifa->ifa_dstaddr == NULL)
                    continue;
                if (equal(addr, ifa->ifa_dstaddr))
                    return ifa;
            }
        }
    }
    return NULL;
}

/*
 * Find the interface of the address.
 */
/* Subroutine ifa_ifwithladdr - Address 0x00009BE4 */
struct ifaddr *ifa_ifwithladdr(struct sockaddr *addr)
{
    struct ifaddr *ia;

    if ((ia = ifa_ifwithaddr(addr)) || (ia = ifa_ifwithdstaddr(addr)) || (ia = ifa_ifwithnet(addr)))
        return ia;
    return NULL;
}

/* Called for every interface when it is attached. */
/* Subroutine if_attach_notify - Address 0x00009DAC */
static void if_attach_notify(struct ifnet *ifp)
{
    rt_ifannouncemsg(ifp, IFAN_ARRIVAL);
}

/* Removes the route of the link level address of an interface being detached. */
/* Subroutine if_purge_linkaddr - Address 0x00009DC8 */
static void if_purge_linkaddr(struct ifaddr *ifa)
{
    rtinit(ifa, RTM_DELETE, 0);
}

/* Asks every protocol of a family to remove its addresses from an interface being detached. */
/* Subroutine if_purge_addrs - Address 0x00009DE8 */
static void if_purge_addrs(struct ifnet *ifp, s32 family)
{
    struct socket so;
    struct domain *dp;
    struct protosw *pr;

    /*
     * XXX It's kind of lame that we have to have the
     * XXX socket structure...
     */
    sceKernelMemset(&so, 0, sizeof(so));

    dp = pffinddomain(family);
    for (pr = dp->dom_protosw; pr < dp->dom_protoswNPROTOSW; pr++) {
        so.so_proto = pr;
        if (pr->pr_usrreq != NULL)
            (*pr->pr_usrreq)(&so, PRU_PURGEIF, NULL, NULL, (struct mbuf *)ifp);
    }
}

/* Removes the routes through an interface being detached. */
/* Subroutine if_purge_routes - Address 0x00009E8C */
static void if_purge_routes(struct ifnet *ifp)
{
    struct radix_node_head *rnh;
    s32 i;

    /* Walk the routing table looking for straglers. */
    for (i = 0; i <= AF_MAX; i++) {
        if ((rnh = rt_tables[i]) != NULL)
            (*rnh->rnh_walktree)(rnh, if_rt_walktree, ifp);
    }
}

/* Announces that an interface is gone. */
/* Subroutine if_detach_notify - Address 0x00009F04 */
static void if_detach_notify(struct ifnet *ifp)
{
    rt_ifannouncemsg(ifp, IFAN_DEPARTURE);
}

/* Tells the protocols that an interface goes down. */
/* Subroutine if_down_notify - Address 0x00009F20 */
static void if_down_notify(struct ifnet *ifp)
{
    struct ifaddr *ifa;

    for (ifa = TAILQ_FIRST(&ifp->if_addrlist); ifa != NULL; ifa = TAILQ_NEXT(ifa, ifa_list))
        pfctlinput(PRC_IFDOWN, ifa->ifa_addr);
}

/* Sends the routing message for an interface that went down. */
/* Subroutine if_down_msg - Address 0x00009F60 */
static void if_down_msg(struct ifnet *ifp)
{
    rt_ifmsg(ifp);
}

/* Sends the routing message for an interface that went up. */
/* Subroutine if_up_msg - Address 0x00009F7C */
static void if_up_msg(struct ifnet *ifp)
{
    rt_ifmsg(ifp);
}

/* The privilege check of the ioctls that change an interface: everything is allowed. */
/* Subroutine if_ioctl_privcheck - Address 0x00009F98 */
static s32 if_ioctl_privcheck(void)
{
    return 0;
}

/* An ioctl for the protocol needs a socket with one. *done is set if the request ends here. */
/* Subroutine if_ioctl_checkproto - Address 0x00009FA0 */
static s32 if_ioctl_checkproto(struct socket *so, s32 *done)
{
    s32 error = 0;

    /* __builtin_expect() puts the error path out of line, as in the original. */
    if (__builtin_expect(so->so_proto == NULL, 0)) {
        *done = 1;
        error = EOPNOTSUPP;
    }
    return error;
}

/* Hands an interface ioctl to the protocol of the socket. */
/* Subroutine if_ioctl_proto - Address 0x00009FC4 */
static s32 if_ioctl_proto(struct socket *so, u32 cmd, char *data, struct ifnet *ifp)
{
    return (*so->so_proto->pr_usrreq)(so, PRU_CONTROL, (struct mbuf *)cmd, (struct mbuf *)data, (struct mbuf *)ifp);
}

static void if_init_notify(void);

/* Subroutine ifinit - Address 0x00009FF8 */
s32 ifinit(void)
{
    return sceNetEnablePSPWlanReset(link_rtrequest, if_init_notify, if_attach_notify, if_purge_linkaddr,
        if_purge_addrs, if_purge_routes, if_detach_notify, if_down_notify, if_down_msg, if_up_msg,
        if_ioctl_privcheck, if_ioctl_checkproto, if_ioctl_proto);
}

/* Subroutine ifterm - Address 0x0000A08C */
void ifterm(void)
{
    _sce_pspnet_stop_of_inet_module_in_if_core();
}

/*
 * Default action when installing a route with a Link Level gateway.
 * Lookup an appropriate real ifa to point to.
 * This should be moved to /sys/net/link.c eventually.
 */
/* Subroutine link_rtrequest - Address 0x0000A0A8 */
void link_rtrequest(s32 cmd, struct rtentry *rt, struct sockaddr *sa)
{
    struct ifaddr *ifa;
    struct sockaddr *dst;
    struct ifnet *ifp;

    if (cmd != RTM_ADD || ((ifa = rt->rt_ifa) == NULL) || ((ifp = ifa->ifa_ifp) == NULL)
        || ((dst = rt_key(rt)) == NULL))
        return;
    if ((ifa = ifaof_ifpforaddr(dst, ifp)) != NULL) {
        IFAFREE(rt->rt_ifa);
        rt->rt_ifa = ifa;
        IFAREF(ifa);
        /* pspnet.prx stores its function which calls this one, instead of this one */
        if (ifa->ifa_rtrequest && ifa->ifa_rtrequest != _sce_pspnet_link_rtrequest)
            ifa->ifa_rtrequest(cmd, rt, sa);
    }
}

/* Called when pspnet.prx initializes the interface list: nothing to do. */
/* Subroutine if_init_notify - Address 0x0000A178 */
static void if_init_notify(void)
{
}
