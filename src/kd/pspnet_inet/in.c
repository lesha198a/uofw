/*	$NetBSD: in.c,v 1.61.4.6 2003/11/30 19:01:32 he Exp $	*/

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
 * Copyright (c) 1982, 1986, 1991, 1993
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
 *	@(#)in.c	8.4 (Berkeley) 1/9/95
 */

/*
 * This is NetBSD 1.5's sys/netinet/in.c as Sony ships it in pspnet_inet.prx 6.60, changed as follows:
 *  - the ioctls which change something need no privileges,
 *  - a multicast address record has the name of its interface; the ioctls for multicast addresses go through
 *    pspnet.prx,
 *  - in_purgeif() does not call igmp_purgeif(),
 *  - in_getifaddr() and in_init() are new,
 *  - in_fmtaddr() is gone.
 */

#include "inet_int.h"

#include "domain.h"
#include "if.h"
#include "if_ether.h"
#include "in.h"
#include "in_var.h"
#include "igmp_var.h"
#include "route.h"
#include "socket.h"
#include "sockio.h"

static s32 in_mask2len(struct in_addr *);
static void in_len2mask(struct in_addr *, s32);
static s32 in_lifaddr_ioctl(struct socket *, u32, char *, struct ifnet *);
static void in_setmaxmtu(void);
static void in_purgemkludge(struct ifnet *);

#define SUBNETSARELOCAL 1

#define HOSTZEROBROADCAST 1

s32 subnetsarelocal = SUBNETSARELOCAL;
s32 hostzeroisbroadcast = HOSTZEROBROADCAST;

/*
 * This list is used to keep track of in_multi chains which belong to
 * deleted interface addresses.  We use in_ifaddr so that a chain head
 * won't be deallocated until all multicast address record are deleted.
 */
static TAILQ_HEAD(, in_ifaddr) in_mk = TAILQ_HEAD_INITIALIZER(in_mk);

/*
 * Return 1 if an internet address is for a ``local'' host
 * (one to which we have a connection).  If subnetsarelocal
 * is true, this includes other subnets of the local net.
 * Otherwise, it includes only the directly-connected (sub)nets.
 */
/* Subroutine in_localaddr - Address 0x0001389C */
s32 in_localaddr(struct in_addr in)
{
    struct in_ifaddr *ia;

    if (subnetsarelocal) {
        for (ia = in_ifaddr.tqh_first; ia != 0; ia = ia->ia_list.tqe_next)
            if ((in.s_addr & ia->ia_netmask) == ia->ia_net)
                return 1;
    } else {
        for (ia = in_ifaddr.tqh_first; ia != 0; ia = ia->ia_list.tqe_next)
            if ((in.s_addr & ia->ia_subnetmask) == ia->ia_subnet)
                return 1;
    }
    return 0;
}

/*
 * Determine whether an IP address is in a reserved set of addresses
 * that may not be forwarded, or whether datagrams to that destination
 * may be forwarded.
 */
/* Subroutine in_canforward - Address 0x00013930 */
s32 in_canforward(struct in_addr in)
{
    u32 net;

    if (IN_EXPERIMENTAL(in.s_addr) || IN_MULTICAST(in.s_addr))
        return 0;
    if (IN_CLASSA(in.s_addr)) {
        net = in.s_addr & IN_CLASSA_NET;
        if (net == 0 || net == htonl(IN_LOOPBACKNET << IN_CLASSA_NSHIFT))
            return 0;
    }
    return 1;
}

/* Trim a mask in a sockaddr */
static void in_socktrim(struct sockaddr_in *ap)
{
    char *cplim = (char *)&ap->sin_addr;
    char *cp = (char *)(&ap->sin_addr + 1);

    ap->sin_len = 0;
    while (--cp >= cplim)
        if (*cp) {
            (ap)->sin_len = cp - (char *)(ap) + 1;
            break;
        }
}

/*
 * Maintain the "in_maxmtu" variable, which is the largest
 * mtu for non-local interfaces with AF_INET addresses assigned
 * to them that are up.
 */
u32 in_maxmtu;

static void in_setmaxmtu(void)
{
    struct in_ifaddr *ia;
    struct ifnet *ifp;
    u32 maxmtu = 0;

    for (ia = in_ifaddr.tqh_first; ia != 0; ia = ia->ia_list.tqe_next) {
        if ((ifp = ia->ia_ifp) == 0)
            continue;
        if ((ifp->if_flags & (IFF_UP | IFF_LOOPBACK)) != IFF_UP)
            continue;
        if (ifp->if_mtu > maxmtu)
            maxmtu = ifp->if_mtu;
    }
    if (maxmtu)
        in_maxmtu = maxmtu;
}

static s32 in_mask2len(struct in_addr *mask)
{
    s32 x, y;
    u8 *p;

    p = (u8 *)mask;
    for (x = 0; x < (s32)sizeof(*mask); x++) {
        if (p[x] != 0xff)
            break;
    }
    y = 0;
    if (x < (s32)sizeof(*mask)) {
        for (y = 0; y < 8; y++) {
            if ((p[x] & (0x80 >> y)) == 0)
                break;
        }
    }
    return x * 8 + y;
}

static void in_len2mask(struct in_addr *mask, s32 len)
{
    s32 i;
    u8 *p;

    p = (u8 *)mask;
    sceNetBzero(mask, sizeof(*mask));
    for (i = 0; i < len / 8; i++)
        p[i] = 0xff;
    if (len % 8)
        p[i] = (0xff00 >> (len % 8)) & 0xff;
}

/*
 * Generic internet control operations (ioctl's).
 * Ifp is 0 if not an interface-specific ioctl.
 */
/* ARGSUSED */
/* Subroutine in_control - Address 0x00011D20 */
s32 in_control(struct socket *so, u32 cmd, char *data, struct ifnet *ifp)
{
    struct ifreq *ifr = (struct ifreq *)data;
    struct in_ifaddr *ia = 0;
    struct in_aliasreq *ifra = (struct in_aliasreq *)data;
    struct sockaddr_in oldaddr;
    s32 error, hostIsNew, maskIsNew;

    switch (cmd) {
    case SIOCALIFADDR:
    case SIOCDLIFADDR:
    case SIOCGLIFADDR:
        if (!ifp)
            return EINVAL;
        return in_lifaddr_ioctl(so, cmd, data, ifp);
    }

    /*
     * Find address for this interface, if it exists.
     */
    if (ifp)
        IFP_TO_IA(ifp, ia);

    switch (cmd) {
    case SIOCAIFADDR:
    case SIOCDIFADDR:
    case SIOCGIFALIAS:
        if (ifra->ifra_addr.sin_family == AF_INET)
            for (ia = IN_IFADDR_HASH(ifra->ifra_addr.sin_addr.s_addr).lh_first; ia != 0; ia = ia->ia_hash.le_next) {
                if (ia->ia_ifp == ifp && in_hosteq(ia->ia_addr.sin_addr, ifra->ifra_addr.sin_addr))
                    break;
            }
        if (cmd == SIOCDIFADDR) {
            if (ia == 0)
                return EADDRNOTAVAIL;
            if (ifra->ifra_addr.sin_family == AF_UNSPEC)
                ifra->ifra_addr.sin_family = AF_INET;
        }
        /* FALLTHROUGH */
    case SIOCSIFADDR:
    case SIOCSIFDSTADDR:
        if (ifra->ifra_addr.sin_family != AF_INET)
            return EAFNOSUPPORT;
        /* FALLTHROUGH */
    case SIOCSIFNETMASK:
        if (ifp == 0)
            panic();

        if (cmd == SIOCGIFALIAS)
            break;

        if (ia == 0) {
            ia = sceNetMallocInternal(sizeof(*ia));
            if (ia == 0)
                return ENOBUFS;
            sceNetBzero(ia, sizeof *ia);
            TAILQ_INSERT_TAIL(&in_ifaddr, ia, ia_list);
            IFAREF(&ia->ia_ifa);
            TAILQ_INSERT_TAIL(&ifp->if_addrlist, &ia->ia_ifa, ifa_list);
            IFAREF(&ia->ia_ifa);
            ia->ia_ifa.ifa_addr = sintosa(&ia->ia_addr);
            ia->ia_ifa.ifa_dstaddr = sintosa(&ia->ia_dstaddr);
            ia->ia_ifa.ifa_netmask = sintosa(&ia->ia_sockmask);
            ia->ia_sockmask.sin_len = 8;
            if (ifp->if_flags & IFF_BROADCAST) {
                ia->ia_broadaddr.sin_len = sizeof(ia->ia_addr);
                ia->ia_broadaddr.sin_family = AF_INET;
            }
            ia->ia_ifp = ifp;
            LIST_INIT(&ia->ia_multiaddrs);
        }
        break;

    case SIOCSIFBRDADDR:
    case SIOCGIFADDR:
    case SIOCGIFNETMASK:
    case SIOCGIFDSTADDR:
    case SIOCGIFBRDADDR:
        if (ia == 0)
            return EADDRNOTAVAIL;
        break;
    }
    switch (cmd) {
    case SIOCGIFADDR:
        *satosin(&ifr->ifr_addr) = ia->ia_addr;
        break;

    case SIOCGIFBRDADDR:
        if ((ifp->if_flags & IFF_BROADCAST) == 0)
            return EINVAL;
        *satosin(&ifr->ifr_dstaddr) = ia->ia_broadaddr;
        break;

    case SIOCGIFDSTADDR:
        if ((ifp->if_flags & IFF_POINTOPOINT) == 0)
            return EINVAL;
        *satosin(&ifr->ifr_dstaddr) = ia->ia_dstaddr;
        break;

    case SIOCGIFNETMASK:
        *satosin(&ifr->ifr_addr) = ia->ia_sockmask;
        break;

    case SIOCSIFDSTADDR:
        if ((ifp->if_flags & IFF_POINTOPOINT) == 0)
            return EINVAL;
        oldaddr = ia->ia_dstaddr;
        ia->ia_dstaddr = *satosin(&ifr->ifr_dstaddr);
        if (ifp->if_ioctl && (error = (*ifp->if_ioctl)(ifp, SIOCSIFDSTADDR, (char *)ia))) {
            ia->ia_dstaddr = oldaddr;
            return error;
        }
        if (ia->ia_flags & IFA_ROUTE) {
            ia->ia_ifa.ifa_dstaddr = sintosa(&oldaddr);
            rtinit(&(ia->ia_ifa), (s32)RTM_DELETE, RTF_HOST);
            ia->ia_ifa.ifa_dstaddr = sintosa(&ia->ia_dstaddr);
            rtinit(&(ia->ia_ifa), (s32)RTM_ADD, RTF_HOST | RTF_UP);
        }
        break;

    case SIOCSIFBRDADDR:
        if ((ifp->if_flags & IFF_BROADCAST) == 0)
            return EINVAL;
        ia->ia_broadaddr = *satosin(&ifr->ifr_broadaddr);
        break;

    case SIOCSIFADDR:
        error = in_ifinit(ifp, ia, satosin(&ifr->ifr_addr), 1);
        return error;

    case SIOCSIFNETMASK:
        ia->ia_subnetmask = ia->ia_sockmask.sin_addr.s_addr = ifra->ifra_addr.sin_addr.s_addr;
        break;

    case SIOCAIFADDR:
        maskIsNew = 0;
        hostIsNew = 1;
        error = 0;
        if (ia->ia_addr.sin_family == AF_INET) {
            if (ifra->ifra_addr.sin_len == 0) {
                ifra->ifra_addr = ia->ia_addr;
                hostIsNew = 0;
            } else if (in_hosteq(ia->ia_addr.sin_addr, ifra->ifra_addr.sin_addr))
                hostIsNew = 0;
        }
        if (ifra->ifra_mask.sin_len) {
            in_ifscrub(ifp, ia);
            ia->ia_sockmask = ifra->ifra_mask;
            ia->ia_subnetmask = ia->ia_sockmask.sin_addr.s_addr;
            maskIsNew = 1;
        }
        if ((ifp->if_flags & IFF_POINTOPOINT) && (ifra->ifra_dstaddr.sin_family == AF_INET)) {
            in_ifscrub(ifp, ia);
            ia->ia_dstaddr = ifra->ifra_dstaddr;
            maskIsNew = 1; /* We lie; but the effect's the same */
        }
        if (ifra->ifra_addr.sin_family == AF_INET && (hostIsNew || maskIsNew)) {
            error = in_ifinit(ifp, ia, &ifra->ifra_addr, 0);
        }
        if ((ifp->if_flags & IFF_BROADCAST) && (ifra->ifra_broadaddr.sin_family == AF_INET))
            ia->ia_broadaddr = ifra->ifra_broadaddr;
        return error;

    case SIOCGIFALIAS:
        ifra->ifra_mask = ia->ia_sockmask;
        if ((ifp->if_flags & IFF_POINTOPOINT) && (ia->ia_dstaddr.sin_family == AF_INET))
            ifra->ifra_dstaddr = ia->ia_dstaddr;
        else if ((ifp->if_flags & IFF_BROADCAST) && (ia->ia_broadaddr.sin_family == AF_INET))
            ifra->ifra_broadaddr = ia->ia_broadaddr;
        else
            sceNetBzero(&ifra->ifra_broadaddr, sizeof(ifra->ifra_broadaddr));
        return 0;

    case SIOCDIFADDR:
        in_purgeaddr(&ia->ia_ifa, ifp);
        break;

    default:
        if (ifp == 0 || ifp->if_ioctl == 0)
            return EOPNOTSUPP;
        error = (*ifp->if_ioctl)(ifp, cmd, data);
        in_setmaxmtu();
        return error;
    }
    return 0;
}

/* Subroutine in_purgeaddr - Address 0x00012790 */
void in_purgeaddr(struct ifaddr *ifa, struct ifnet *ifp)
{
    struct in_ifaddr *ia = (void *)ifa;

    in_ifscrub(ifp, ia);
    LIST_REMOVE(ia, ia_hash);
    TAILQ_REMOVE(&ifp->if_addrlist, &ia->ia_ifa, ifa_list);
    IFAFREE(&ia->ia_ifa);
    TAILQ_REMOVE(&in_ifaddr, ia, ia_list);
    if (ia->ia_allhosts != NULL)
        in_delmulti(ia->ia_allhosts);
    if (LIST_FIRST(&ia->ia_multiaddrs) != NULL &&
        /*
         * If the interface is going away, don't bother to save
         * the multicast entries.
         */
        ifp->if_output != if_nulloutput)
        in_savemkludge(ia);
    IFAFREE(&ia->ia_ifa);
    in_setmaxmtu();
}

/* Subroutine in_purgeif - Address 0x00013AC4 */
void in_purgeif(struct ifnet *ifp)
{
    struct ifaddr *ifa, *nifa;

    for (ifa = TAILQ_FIRST(&ifp->if_addrlist); ifa != NULL; ifa = nifa) {
        nifa = TAILQ_NEXT(ifa, ifa_list);
        if (ifa->ifa_addr->sa_family != AF_INET)
            continue;
        in_purgeaddr(ifa, ifp);
    }
    in_purgemkludge(ifp);
}

/* Stores an address byte by byte. */
static inline void in_put_addr(struct in_addr *addr, u32 value)
{
    u8 *p = (u8 *)addr;

    p[0] = value;
    p[1] = value >> 8;
    p[2] = value >> 16;
    p[3] = value >> 24;
}

/*
 * Gets the address, the broadcast address and the netmask of the interface of the given name. NULL pointers are
 * skipped; the broadcast address is left unchanged if the interface cannot broadcast.
 */
/* Subroutine in_getifaddr - Address 0x000139AC */
s32 in_getifaddr(const char *name, struct in_addr *addr, struct in_addr *broadaddr, struct in_addr *netmask)
{
    struct ifnet *ifp;
    struct in_ifaddr *ia;

    ifp = _sce_pspnet_ifunit(name);
    if (ifp == NULL)
        return ENXIO;
    IFP_TO_IA(ifp, ia);
    if (ia == NULL)
        return EADDRNOTAVAIL;
    if (addr != NULL)
        in_put_addr(addr, *(u32 *)&ia->ia_addr.sin_addr);
    if (broadaddr != NULL && (ifp->if_flags & IFF_BROADCAST))
        in_put_addr(broadaddr, *(u32 *)&ia->ia_broadaddr.sin_addr);
    if (netmask != NULL)
        in_put_addr(netmask, *(u32 *)&ia->ia_sockmask.sin_addr);
    return 0;
}

/*
 * SIOC[GAD]LIFADDR.
 *	SIOCGLIFADDR: get first address. (???)
 *	SIOCGLIFADDR with IFLR_PREFIX:
 *		get first address that matches the specified prefix.
 *	SIOCALIFADDR: add the specified address.
 *	SIOCALIFADDR with IFLR_PREFIX:
 *		EINVAL since we can't deduce hostid part of the address.
 *	SIOCDLIFADDR: delete the specified address.
 *	SIOCDLIFADDR with IFLR_PREFIX:
 *		delete the first address that matches the specified prefix.
 * return values:
 *	EINVAL on invalid parameters
 *	EADDRNOTAVAIL on prefix match failed/specified address not found
 *	other values may be returned from in_ioctl()
 */
/* Subroutine in_lifaddr_ioctl - Address 0x00012938 */
static s32 in_lifaddr_ioctl(struct socket *so, u32 cmd, char *data, struct ifnet *ifp)
{
    struct if_laddrreq *iflr = (struct if_laddrreq *)data;
    struct ifaddr *ifa;
    struct sockaddr *sa;

    /* sanity checks */
    if (!data || !ifp) {
        panic();
        /*NOTRECHED*/
    }

    switch (cmd) {
    case SIOCGLIFADDR:
        /* address must be specified on GET with IFLR_PREFIX */
        if ((iflr->flags & IFLR_PREFIX) == 0)
            break;
        /*FALLTHROUGH*/
    case SIOCALIFADDR:
    case SIOCDLIFADDR:
        /* address must be specified on ADD and DELETE */
        sa = (struct sockaddr *)&iflr->addr;
        if (sa->sa_family != AF_INET)
            return EINVAL;
        if (sa->sa_len != sizeof(struct sockaddr_in))
            return EINVAL;
        /* XXX need improvement */
        sa = (struct sockaddr *)&iflr->dstaddr;
        if (sa->sa_family && sa->sa_family != AF_INET)
            return EINVAL;
        if (sa->sa_len && sa->sa_len != sizeof(struct sockaddr_in))
            return EINVAL;
        break;
    default: /*shouldn't happen*/
        return EOPNOTSUPP;
    }
    if (sizeof(struct in_addr) * 8 < iflr->prefixlen)
        return EINVAL;

    switch (cmd) {
    case SIOCALIFADDR: {
        struct in_aliasreq ifra;

        if (iflr->flags & IFLR_PREFIX)
            return EINVAL;

        /* copy args to in_aliasreq, perform ioctl(SIOCAIFADDR_IN6). */
        sceNetBzero(&ifra, sizeof(ifra));
        sceNetBcopy(iflr->iflr_name, ifra.ifra_name, sizeof(ifra.ifra_name));

        sceNetBcopy(&iflr->addr, &ifra.ifra_addr, ((struct sockaddr *)&iflr->addr)->sa_len);

        if (((struct sockaddr *)&iflr->dstaddr)->sa_family) { /*XXX*/
            sceNetBcopy(&iflr->dstaddr, &ifra.ifra_dstaddr, ((struct sockaddr *)&iflr->dstaddr)->sa_len);
        }

        ifra.ifra_mask.sin_family = AF_INET;
        ifra.ifra_mask.sin_len = sizeof(struct sockaddr_in);
        in_len2mask(&ifra.ifra_mask.sin_addr, iflr->prefixlen);

        return in_control(so, SIOCAIFADDR, (char *)&ifra, ifp);
    }
    case SIOCGLIFADDR:
    case SIOCDLIFADDR: {
        struct in_ifaddr *ia;
        struct in_addr mask, candidate, match;
        struct sockaddr_in *sin;
        s32 cmp;

        sceNetBzero(&mask, sizeof(mask));
        if (iflr->flags & IFLR_PREFIX) {
            /* lookup a prefix rather than address. */
            in_len2mask(&mask, iflr->prefixlen);

            sin = (struct sockaddr_in *)&iflr->addr;
            match.s_addr = sin->sin_addr.s_addr;
            match.s_addr &= mask.s_addr;

            /* if you set extra bits, that's wrong */
            if (match.s_addr != sin->sin_addr.s_addr)
                return EINVAL;

            cmp = 1;
        } else {
            if (cmd == SIOCGLIFADDR) {
                /* on getting an address, take the 1st match */
                cmp = 0; /*XXX*/
            } else {
                /* on deleting an address, do exact match */
                in_len2mask(&mask, 32);
                sin = (struct sockaddr_in *)&iflr->addr;
                match.s_addr = sin->sin_addr.s_addr;

                cmp = 1;
            }
        }

        for (ifa = ifp->if_addrlist.tqh_first; ifa; ifa = ifa->ifa_list.tqe_next) {
            if (ifa->ifa_addr->sa_family != AF_INET6)
                continue;
            if (!cmp)
                break;
            candidate.s_addr = ((struct sockaddr_in *)&ifa->ifa_addr)->sin_addr.s_addr;
            candidate.s_addr &= mask.s_addr;
            if (candidate.s_addr == match.s_addr)
                break;
        }
        if (!ifa)
            return EADDRNOTAVAIL;
        ia = (struct in_ifaddr *)ifa;

        if (cmd == SIOCGLIFADDR) {
            /* fill in the if_laddrreq structure */
            sceNetBcopy(&ia->ia_addr, &iflr->addr, ia->ia_addr.sin_len);

            if ((ifp->if_flags & IFF_POINTOPOINT) != 0) {
                sceNetBcopy(&ia->ia_dstaddr, &iflr->dstaddr, ia->ia_dstaddr.sin_len);
            } else
                sceNetBzero(&iflr->dstaddr, sizeof(iflr->dstaddr));

            iflr->prefixlen = in_mask2len(&ia->ia_sockmask.sin_addr);

            iflr->flags = 0; /*XXX*/

            return 0;
        } else {
            struct in_aliasreq ifra;

            /* fill in_aliasreq and do ioctl(SIOCDIFADDR_IN6) */
            sceNetBzero(&ifra, sizeof(ifra));
            sceNetBcopy(iflr->iflr_name, ifra.ifra_name, sizeof(ifra.ifra_name));

            sceNetBcopy(&ia->ia_addr, &ifra.ifra_addr, ia->ia_addr.sin_len);
            if ((ifp->if_flags & IFF_POINTOPOINT) != 0) {
                sceNetBcopy(&ia->ia_dstaddr, &ifra.ifra_dstaddr, ia->ia_dstaddr.sin_len);
            }
            sceNetBcopy(&ia->ia_sockmask, &ifra.ifra_dstaddr, ia->ia_sockmask.sin_len);

            return in_control(so, SIOCDIFADDR, (char *)&ifra, ifp);
        }
    }
    }

    return EOPNOTSUPP; /*just for safety*/
}

/*
 * Delete any existing route for an interface.
 */
/* Subroutine in_ifscrub - Address 0x00012E1C */
void in_ifscrub(struct ifnet *ifp, struct in_ifaddr *ia)
{
    if ((ia->ia_flags & IFA_ROUTE) == 0)
        return;
    if (ifp->if_flags & (IFF_LOOPBACK | IFF_POINTOPOINT))
        rtinit(&(ia->ia_ifa), (s32)RTM_DELETE, RTF_HOST);
    else
        rtinit(&(ia->ia_ifa), (s32)RTM_DELETE, 0);
    ia->ia_flags &= ~IFA_ROUTE;
}

/*
 * Initialize an interface's internet address
 * and routing table entry.
 */
/* Subroutine in_ifinit - Address 0x00012E84 */
s32 in_ifinit(struct ifnet *ifp, struct in_ifaddr *ia, struct sockaddr_in *sin, s32 scrub)
{
    u32 i = sin->sin_addr.s_addr;
    struct sockaddr_in oldaddr;
    s32 s = _sce_pspnet_spllock(), flags = RTF_UP, error;

    /*
     * Set up new addresses.
     */
    oldaddr = ia->ia_addr;
    if (ia->ia_addr.sin_family == AF_INET)
        LIST_REMOVE(ia, ia_hash);
    ia->ia_addr = *sin;
    LIST_INSERT_HEAD(&IN_IFADDR_HASH(ia->ia_addr.sin_addr.s_addr), ia, ia_hash);

    /*
     * Give the interface a chance to initialize
     * if this is its first address,
     * and to validate the address if necessary.
     */
    if (ifp->if_ioctl && (error = (*ifp->if_ioctl)(ifp, SIOCSIFADDR, (char *)ia)))
        goto bad;
    _sce_pspnet_splunlock(s);
    if (scrub) {
        ia->ia_ifa.ifa_addr = sintosa(&oldaddr);
        in_ifscrub(ifp, ia);
        ia->ia_ifa.ifa_addr = sintosa(&ia->ia_addr);
    }

    if (IN_CLASSA(i))
        ia->ia_netmask = IN_CLASSA_NET;
    else if (IN_CLASSB(i))
        ia->ia_netmask = IN_CLASSB_NET;
    else
        ia->ia_netmask = IN_CLASSC_NET;
    /*
     * The subnet mask usually includes at least the standard network part,
     * but may may be smaller in the case of supernetting.
     * If it is set, we believe it.
     */
    if (ia->ia_subnetmask == 0) {
        ia->ia_subnetmask = ia->ia_netmask;
        ia->ia_sockmask.sin_addr.s_addr = ia->ia_subnetmask;
    } else
        ia->ia_netmask &= ia->ia_subnetmask;

    ia->ia_net = i & ia->ia_netmask;
    ia->ia_subnet = i & ia->ia_subnetmask;
    in_socktrim(&ia->ia_sockmask);
    /* re-calculate the "in_maxmtu" value */
    in_setmaxmtu();
    /*
     * Add route for the network.
     */
    ia->ia_ifa.ifa_metric = ifp->if_metric;
    if (ifp->if_flags & IFF_BROADCAST) {
        ia->ia_broadaddr.sin_addr.s_addr = ia->ia_subnet | ~ia->ia_subnetmask;
        ia->ia_netbroadcast.s_addr = ia->ia_net | ~ia->ia_netmask;
    } else if (ifp->if_flags & IFF_LOOPBACK) {
        ia->ia_ifa.ifa_dstaddr = ia->ia_ifa.ifa_addr;
        flags |= RTF_HOST;
    } else if (ifp->if_flags & IFF_POINTOPOINT) {
        if (ia->ia_dstaddr.sin_family != AF_INET)
            return 0;
        flags |= RTF_HOST;
    }
    error = rtinit(&ia->ia_ifa, (s32)RTM_ADD, flags);
    if (!error)
        ia->ia_flags |= IFA_ROUTE;
    /* XXX check if the subnet route points to the same interface */
    if (error == EEXIST)
        error = 0;
    /*
     * recover multicast kludge entry, if there is.
     */
    if (ifp->if_flags & IFF_MULTICAST)
        in_restoremkludge(ia, ifp);
    /*
     * If the interface supports multicast, join the "all hosts"
     * multicast group on that interface.
     */
    if ((ifp->if_flags & IFF_MULTICAST) != 0 && ia->ia_allhosts == NULL) {
        struct in_addr addr;

        addr.s_addr = INADDR_ALLHOSTS_GROUP;
        ia->ia_allhosts = in_addmulti(&addr, ifp);
    }
    return error;
bad:
    _sce_pspnet_splunlock(s);
    LIST_REMOVE(ia, ia_hash);
    ia->ia_addr = oldaddr;
    if (ia->ia_addr.sin_family == AF_INET)
        LIST_INSERT_HEAD(&IN_IFADDR_HASH(ia->ia_addr.sin_addr.s_addr), ia, ia_hash);
    return error;
}

/*
 * Return 1 if the address might be a local broadcast address.
 */
/* Subroutine in_broadcast - Address 0x00013B9C */
s32 in_broadcast(struct in_addr in, struct ifnet *ifp)
{
    struct ifaddr *ifa;

    if (in.s_addr == INADDR_BROADCAST || in_nullhost(in))
        return 1;
    if ((ifp->if_flags & IFF_BROADCAST) == 0)
        return 0;
    /*
     * Look through the list of addresses for a match
     * with a broadcast address.
     */
#define ia (ifatoia(ifa))
    for (ifa = ifp->if_addrlist.tqh_first; ifa; ifa = ifa->ifa_list.tqe_next)
        if (ifa->ifa_addr->sa_family == AF_INET && !in_hosteq(in, ia->ia_addr.sin_addr)
            && (in_hosteq(in, ia->ia_broadaddr.sin_addr) || in_hosteq(in, ia->ia_netbroadcast)
                || (hostzeroisbroadcast &&
                    /*
                     * Check for old-style (host 0) broadcast.
                     */
                    (in.s_addr == ia->ia_subnet || in.s_addr == ia->ia_net))))
            return 1;
    return 0;
#undef ia
}

/*
 * Multicast address kludge:
 * If there were any multicast addresses attached to this interface address,
 * either move them to another address on this interface, or save them until
 * such time as this interface is reconfigured for IPv4.
 */
/* Subroutine in_savemkludge - Address 0x00013348 */
void in_savemkludge(struct in_ifaddr *oia)
{
    struct in_ifaddr *ia;
    struct in_multi *inm, *next;

    IFP_TO_IA(oia->ia_ifp, ia);
    if (ia) { /* there is another address */
        for (inm = oia->ia_multiaddrs.lh_first; inm; inm = next) {
            next = inm->inm_list.le_next;
            IFAFREE(&inm->inm_ia->ia_ifa);
            IFAREF(&ia->ia_ifa);
            inm->inm_ia = ia;
            LIST_INSERT_HEAD(&ia->ia_multiaddrs, inm, inm_list);
        }
    } else { /* last address on this if deleted, save */
        TAILQ_INSERT_TAIL(&in_mk, oia, ia_list);
        IFAREF(&oia->ia_ifa);
    }
}

/*
 * Continuation of multicast address hack:
 * If there was a multicast group list previously saved for this interface,
 * then we re-attach it to the first address configured on the i/f.
 */
/* Subroutine in_restoremkludge - Address 0x0001346C */
void in_restoremkludge(struct in_ifaddr *ia, struct ifnet *ifp)
{
    struct in_ifaddr *oia;

    for (oia = TAILQ_FIRST(&in_mk); oia != NULL; oia = TAILQ_NEXT(oia, ia_list)) {
        if (oia->ia_ifp == ifp) {
            struct in_multi *inm, *next;

            for (inm = LIST_FIRST(&oia->ia_multiaddrs); inm != NULL; inm = next) {
                next = LIST_NEXT(inm, inm_list);
                IFAFREE(&inm->inm_ia->ia_ifa);
                IFAREF(&ia->ia_ifa);
                inm->inm_ia = ia;
                LIST_INSERT_HEAD(&ia->ia_multiaddrs, inm, inm_list);
            }
            TAILQ_REMOVE(&in_mk, oia, ia_list);
            IFAFREE(&oia->ia_ifa);
            break;
        }
    }
}

static void in_purgemkludge(struct ifnet *ifp)
{
    struct in_ifaddr *oia;

    for (oia = TAILQ_FIRST(&in_mk); oia != NULL; oia = TAILQ_NEXT(oia, ia_list)) {
        if (oia->ia_ifp != ifp)
            continue;

        /*
         * Leaving from all multicast groups joined through
         * this interface is done via in_pcbpurgeif().
         */

        TAILQ_REMOVE(&in_mk, oia, ia_list);
        IFAFREE(&oia->ia_ifa);
        break;
    }
}

/*
 * Add an address to the list of IP multicast addresses for a given interface.
 */
/* Subroutine in_addmulti - Address 0x00013590 */
struct in_multi *in_addmulti(struct in_addr *ap, struct ifnet *ifp)
{
    struct in_multi *inm;
    struct ifreq ifr;
    struct in_ifaddr *ia;
    s32 s = _sce_pspnet_spllock();

    /*
     * See if address already in list.
     */
    IN_LOOKUP_MULTI(*ap, ifp, inm);
    if (inm != NULL) {
        /*
         * Found it; just increment the reference count.
         */
        ++inm->inm_refcount;
    } else {
        /*
         * New address; allocate a new multicast record
         * and link it into the interface's multicast list.
         */
        inm = (struct in_multi *)sceNetMallocInternal(sizeof(*inm));
        if (inm == NULL) {
            _sce_pspnet_splunlock(s);
            return NULL;
        }
        inm->inm_addr = *ap;
        sceNetStrncpy(inm->inm_ifname, ifp->if_xname, IFNAMSIZ);
        inm->inm_ifname[IFNAMSIZ - 1] = '\0';
        inm->inm_refcount = 1;
        IFP_TO_IA(ifp, ia);
        if (ia == NULL) {
            sceNetFreeInternal(inm);
            _sce_pspnet_splunlock(s);
            return NULL;
        }
        inm->inm_ia = ia;
        IFAREF(&inm->inm_ia->ia_ifa);
        LIST_INSERT_HEAD(&ia->ia_multiaddrs, inm, inm_list);
        /*
         * Ask the network driver to update its multicast reception
         * filter appropriately for the new address.
         */
        satosin(&ifr.ifr_addr)->sin_len = sizeof(struct sockaddr_in);
        satosin(&ifr.ifr_addr)->sin_family = AF_INET;
        satosin(&ifr.ifr_addr)->sin_addr = *ap;
        if (_sce_pspnet_ifp_ifioctl_wait(ifp, SIOCADDMULTI, (char *)&ifr) < 0) {
            LIST_REMOVE(inm, inm_list);
            sceNetFreeInternal(inm);
            _sce_pspnet_splunlock(s);
            return NULL;
        }
        /*
         * Let IGMP know that we have joined a new IP multicast group.
         */
        igmp_joingroup(inm);
    }
    _sce_pspnet_splunlock(s);
    return inm;
}

/*
 * Delete a multicast address record.
 */
/* Subroutine in_delmulti - Address 0x000137AC */
void in_delmulti(struct in_multi *inm)
{
    struct ifreq ifr;
    s32 s = _sce_pspnet_spllock();
    struct ifnet *ifp = _sce_pspnet_ifunit(inm->inm_ifname);

    if (--inm->inm_refcount == 0) {
        /*
         * No remaining claims to this record; let IGMP know that
         * we are leaving the multicast group.
         */
        igmp_leavegroup(inm);
        /*
         * Unlink from list.
         */
        LIST_REMOVE(inm, inm_list);
        IFAFREE(&inm->inm_ia->ia_ifa);
        /*
         * Notify the network driver to update its multicast reception
         * filter.
         */
        satosin(&ifr.ifr_addr)->sin_family = AF_INET;
        satosin(&ifr.ifr_addr)->sin_addr = inm->inm_addr;
        if (ifp != NULL)
            _sce_pspnet_ifp_ifioctl_wait(ifp, SIOCDELMULTI, (char *)&ifr);
        sceNetFreeInternal(inm);
    }
    _sce_pspnet_splunlock(s);
}

/* Sets the variables of this file, so that the module can be initialized again. */
/* Subroutine in_init - Address 0x00013C60 */
void in_init(void)
{
    subnetsarelocal = SUBNETSARELOCAL;
    hostzeroisbroadcast = HOSTZEROBROADCAST;
    in_maxmtu = 0;
    TAILQ_INIT(&in_mk);
}
