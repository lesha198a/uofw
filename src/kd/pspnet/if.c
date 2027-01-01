/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * The list of the network interfaces and their ioctls.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet), checked against and corrected for the 6.60 module.
 */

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

#include "pspnet_int.h"

#define IFNET_MAX           8
#define IFQ_MAXLEN          50
#define IFF_CANTCHANGE      0x8E52

static void ifq_purge(struct ifqueue *ifq);
static void if_slowtimo(void *arg);
static s32 ifioctl(struct socket *so, u32 cmd, void *data);

/* The functions of pspnet_inet's if.c and route.c, registered while it is loaded. */
static void (*g_linkRtrequest)(s32 cmd, struct rtentry *rt, struct sockaddr *sa);
static void (*g_ifInit)(void);
static void (*g_ifAttach)(struct ifnet *ifp);
static void (*g_ifPurgeLinkAddr)(struct ifaddr *ifa);
static void (*g_ifPurgeAddrs)(struct ifnet *ifp, s32 family);
static void (*g_ifPurgeRoutes)(struct ifnet *ifp);
static void (*g_ifDetach)(struct ifnet *ifp);
static void (*g_ifDown)(struct ifnet *ifp);
static void (*g_ifDownMsg)(struct ifnet *ifp);
static void (*g_ifUpMsg)(struct ifnet *ifp);
static s32 (*g_ifIoctlPrivCheck)(u32 cmd, void *data, void *data2, s32 *handled);
static s32 (*g_ifIoctlCheckProto)(struct socket *so, s32 *handled);
static s32 (*g_ifIoctlProto)(struct socket *so, u32 cmd, void *data, struct ifnet *ifp);
static s32 g_ifHooked;

/* Nothing in the module sets these (not static, or the compiler would drop the call in ifinit()). */
void (*g_ifExtraInit)(void);
s32 g_ifExtraInitSet;

static s32 g_ifIndex;
static struct ifaddr **g_ifnetAddrs;
static struct ifnet **g_ifindex2ifnet;
static struct ifaddr *g_ifnetAddrsTable[IFNET_MAX];
static struct ifnet *g_ifindex2ifnetTable[IFNET_MAX];
struct ifnet_head g_ifnet;
static SceNetCallout g_slowtimoCallout;
static s32 g_ifqMaxlen = IFQ_MAXLEN;

/* ifunit(), inlined in all its callers. */
static inline struct ifnet *ifunit(const char *name)
{
    s32 s = _sce_pspnet_spllock();
    struct ifnet *ifp;

    for (ifp = g_ifnet.tqh_first; ifp != NULL; ifp = ifp->if_next) {
        if (ifp->if_output != _sce_pspnet_if_nulloutput && sceNetStrcmp(ifp->if_xname, name) == 0) {
            _sce_pspnet_splunlock(s);
            return ifp;
        }
    }

    _sce_pspnet_splunlock(s);
    return NULL;
}

/* if_slowtimo() of NetBSD, also inlined in ifinit(). */
static inline void slowtimo(void)
{
    s32 s = _sce_pspnet_spllock();
    struct ifnet *ifp;

    for (ifp = g_ifnet.tqh_first; ifp != NULL; ifp = ifp->if_next) {
        if (ifp->if_timer == 0 || --ifp->if_timer)
            continue;

        if (ifp->if_watchdog != NULL)
            ifp->if_watchdog(ifp);
    }

    _sce_pspnet_splunlock(s);
    _sce_pspnet_callout_reset(&g_slowtimoCallout, 100, if_slowtimo, NULL);
}

/* Subroutine _sce_pspnet_if_attach - Address 0x00005FE4 */
void _sce_pspnet_if_attach(struct ifnet *ifp)
{
    s32 index;
    struct ifnet *cur;
    struct ifaddr *ifa;
    struct sockaddr_dl *sdl;
    s32 namelen;
    s32 masklen;
    u32 socksize;
    u32 ifasize;

    ifp->if_addrhead = NULL;
    ifp->if_addrtail = &ifp->if_addrhead;

    /* The smallest free index. */
    for (index = 1; index < IFNET_MAX; index++) {
        for (cur = g_ifnet.tqh_first; cur != NULL; cur = cur->if_next) {
            if (cur->if_index == index)
                break;
        }
        if (cur == NULL)
            break;
    }

    if (g_ifIndex < index)
        g_ifIndex = index;

    /* TAILQ_INSERT_TAIL(&ifnet, ifp, if_list) */
    ifp->if_next = NULL;
    ifp->if_prev = g_ifnet.tqh_last;
    *g_ifnet.tqh_last = ifp;
    g_ifnet.tqh_last = &ifp->if_next;
    ifp->if_index = index;
    g_ifindex2ifnet[ifp->if_index] = ifp;

    namelen = sceNetStrlen(ifp->if_xname);
    masklen = 8 + namelen;
    socksize = masklen + ifp->if_data.ifi_addrlen;
    if (socksize < sizeof(struct sockaddr_dl))
        socksize = sizeof(struct sockaddr_dl);
    socksize = ((socksize - 1) | (sizeof(long) - 1)) + 1;
    ifasize = sizeof(struct ifaddr) + 2 * socksize;
    ifa = sceNetMallocInternal(ifasize);
    sceNetBzero(ifa, ifasize);

    sdl = (struct sockaddr_dl *)(ifa + 1);
    sdl->sdl_len = socksize;
    sdl->sdl_family = AF_LINK;
    sceNetBcopy(ifp->if_xname, sdl->sdl_data, namelen);
    sdl->sdl_nlen = namelen;
    sdl->sdl_index = ifp->if_index;
    sdl->sdl_type = ifp->if_data.ifi_type;

    g_ifnetAddrs[ifp->if_index] = ifa;
    ifa->ifa_refcnt++;
    ifa->ifa_ifp = ifp;
    ifa->ifa_rtrequest = _sce_pspnet_link_rtrequest;

    /* TAILQ_INSERT_HEAD(&ifp->if_addrlist, ifa, ifa_list) */
    if ((ifa->ifa_next = ifp->if_addrhead) != NULL)
        ifp->if_addrhead->ifa_prev = &ifa->ifa_next;
    else
        ifp->if_addrtail = &ifa->ifa_next;
    ifp->if_addrhead = ifa;
    ifa->ifa_prev = &ifp->if_addrhead;

    ifa->ifa_refcnt++;
    ifa->ifa_addr = (struct sockaddr *)sdl;
    ifp->if_sadl = sdl;

    sdl = (struct sockaddr_dl *)(socksize + (u8 *)sdl);
    ifa->ifa_netmask = (struct sockaddr *)sdl;
    sdl->sdl_len = masklen;
    while (namelen != 0)
        sdl->sdl_data[--namelen] = 0xFF;

    if (ifp->if_snd.ifq_maxlen == 0)
        ifp->if_snd.ifq_maxlen = g_ifqMaxlen;
    ifp->if_broadcastaddr = NULL;
    ifp->if_data.ifi_link_state = 0;

    if (g_ifHooked > 0)
        g_ifAttach(ifp);
}

/* Subroutine _sce_pspnet_if_detach - Address 0x00006238 */
void _sce_pspnet_if_detach(struct ifnet *ifp)
{
    struct ifaddr *ifa;
    struct ifnet *next;
    s32 family;
    s32 s;

    s = _sce_pspnet_spllock();
    _sce_pspnet_if_down(ifp);

    /* Rip all the addresses off the interface. */
    for (ifa = ifp->if_addrhead; ifa != NULL; ifa = ifp->if_addrhead) {
        family = ifa->ifa_addr->sa_family;
        if (family == AF_LINK) {
            if (g_ifHooked > 0)
                g_ifPurgeLinkAddr(ifa);
            if (ifa->ifa_next != NULL)
                ifa->ifa_next->ifa_prev = ifa->ifa_prev;
            else
                ifp->if_addrtail = ifa->ifa_prev;
            *ifa->ifa_prev = ifa->ifa_next;
            if (--ifa->ifa_refcnt == 0)
                sceNetFreeInternal(ifa);
            continue;
        }
        if (g_ifHooked > 0)
            g_ifPurgeAddrs(ifp, family);
    }

    if (g_ifHooked > 0)
        g_ifPurgeRoutes(ifp);

    if (--g_ifnetAddrs[ifp->if_index]->ifa_refcnt == 0)
        sceNetFreeInternal(g_ifnetAddrs[ifp->if_index]);
    g_ifnetAddrs[ifp->if_index] = NULL;

    if (g_ifHooked > 0)
        g_ifDetach(ifp);

    /* TAILQ_REMOVE(&ifnet, ifp, if_list) */
    next = ifp->if_next;
    if (next != NULL)
        next->if_prev = ifp->if_prev;
    else
        g_ifnet.tqh_last = ifp->if_prev;
    *ifp->if_prev = next;

    _sce_pspnet_splunlock(s);
}

/* Subroutine _sce_pspnet_if_down - Address 0x000063EC */
void _sce_pspnet_if_down(struct ifnet *ifp)
{
    ifp->if_flags &= ~IFF_UP;
    if (g_ifHooked > 0)
        g_ifDown(ifp);
    ifq_purge(&ifp->if_snd);
    if (g_ifHooked > 0)
        g_ifDownMsg(ifp);
}

/* Subroutine ifq_purge - Address 0x00006460 */
static void ifq_purge(struct ifqueue *ifq)
{
    struct mbuf *m = ifq->ifq_head;
    struct mbuf *next = m;

    while (next != NULL) {
        next = next->m_nextpkt;
        sceNetMFreem(m);
        m = next;
    }
    ifq->ifq_head = NULL;
    ifq->ifq_tail = NULL;
    ifq->ifq_len = 0;
}

/* Subroutine _sce_pspnet_ifioctl - Address 0x000064B0 */
s32 _sce_pspnet_ifioctl(struct socket *so, u32 cmd, void *data, s32 wait)
{
    struct ifnet *ifp;
    s32 ret = 0;
    s32 error;

    ifp = ifunit(data);
    if (ifp == NULL)
        return SCE_NET_CORE_ERROR_NO_INTERFACE;

    if (wait > 0) {
        sceKernelWaitSema(ifp->if_ioctl_lock_sema, 1, NULL);
    } else {
        if (sceKernelPollSema(ifp->if_ioctl_lock_sema, 1) < 0)
            return SCE_NET_CORE_ERROR_INTERFACE_BUSY;
    }

    ifp->if_ioctl_result = 0;
    error = ifioctl(so, cmd, data);
    if (error != 0) {
        if (error == NET_ECANCELED)
            ret = SCE_NET_CORE_ERROR_IOCTL_CANCELED;
        else
            ret = (error == NET_ENOENT) ? SCE_NET_CORE_ERROR_IOCTL_NOT_FOUND : SCE_NET_CORE_ERROR_IOCTL_FAILED;
        goto done;
    }
    if (wait > 0) {
        while (ifp->if_ioctl_pending > 0) {
            sceKernelWaitSema(ifp->if_ioctl_done_sema, 1, NULL);
            ifp->if_ioctl_pending--;
        }
        ret = ifp->if_ioctl_result;
    }

done:
    if ((wait > 0) | (error != 0))
        sceKernelSignalSema(ifp->if_ioctl_lock_sema, 1);
    return ret;
}

/* Subroutine ifinit - Address 0x00006668 */
void ifinit(void)
{
    g_ifIndex = 0;
    if (g_ifHooked > 0)
        g_ifInit();

    g_ifnet.tqh_first = NULL;
    g_ifnet.tqh_last = &g_ifnet.tqh_first;
    sceKernelMemset(g_ifindex2ifnetTable, 0, sizeof(g_ifindex2ifnetTable));
    g_ifindex2ifnet = g_ifindex2ifnetTable;
    sceKernelMemset(g_ifnetAddrsTable, 0, sizeof(g_ifnetAddrsTable));
    g_ifnetAddrs = g_ifnetAddrsTable;
    if (g_ifExtraInitSet > 0)
        g_ifExtraInit();

    _sce_pspnet_callout_init(&g_slowtimoCallout);
    slowtimo();
}

/* Subroutine _sce_pspnet_if_nulloutput - Address 0x000067AC */
s32 _sce_pspnet_if_nulloutput(struct ifnet *ifp __attribute__((unused)), struct mbuf *m __attribute__((unused)),
    struct sockaddr *dst __attribute__((unused)), struct rtentry *rt __attribute__((unused)))
{
    return NET_ENXIO;
}

/* Subroutine _sce_pspnet_ifafree - Address 0x000067B4 */
void _sce_pspnet_ifafree(void *ifa)
{
    sceNetFreeInternal(ifa);
}

/* Subroutine _sce_pspnet_link_rtrequest - Address 0x000067D0 */
void _sce_pspnet_link_rtrequest(s32 cmd, struct rtentry *rt, struct sockaddr *sa)
{
    if (g_ifHooked > 0)
        g_linkRtrequest(cmd, rt, sa);
}

/* Subroutine _sce_pspnet_if_up - Address 0x00006800 */
void _sce_pspnet_if_up(struct ifnet *ifp)
{
    ifp->if_flags |= IFF_UP;
    if (g_ifHooked > 0)
        g_ifUpMsg(ifp);
}

/* Subroutine if_slowtimo - Address 0x0000683C */
static void if_slowtimo(void *arg __attribute__((unused)))
{
    slowtimo();
}

/* Subroutine _sce_pspnet_ifunit - Address 0x000068DC */
struct ifnet *_sce_pspnet_ifunit(const char *name)
{
    return ifunit(name);
}

/* Subroutine _sce_pspnet_if_exist - Address 0x00006978 */
s32 _sce_pspnet_if_exist(const char *name)
{
    struct ifnet *ifp;
    s32 s;

    s = _sce_pspnet_spllock();
    for (ifp = g_ifnet.tqh_first; ifp != NULL; ifp = ifp->if_next) {
        if (ifp->if_output == _sce_pspnet_if_nulloutput)
            continue;
        if (sceNetStrcmp(ifp->if_xname, name) == 0) {
            _sce_pspnet_splunlock(s);
            return 1;
        }
    }
    _sce_pspnet_splunlock(s);
    return 0;
}

/* Subroutine _sce_pspnet_ifioctl_sync - Address 0x00006A14 */
s32 _sce_pspnet_ifioctl_sync(const char *name, s32 *result)
{
    struct ifnet *ifp;

    if (result == NULL)
        return SCE_NET_CORE_ERROR_INVALID_ARG;

    ifp = ifunit(name);
    if (ifp == NULL)
        return SCE_NET_CORE_ERROR_NO_INTERFACE;

    while (ifp->if_ioctl_pending > 0) {
        if (sceKernelPollSema(ifp->if_ioctl_done_sema, 1) < 0)
            return SCE_NET_CORE_ERROR_INTERFACE_BUSY;
        ifp->if_ioctl_pending--;
    }

    *result = ifp->if_ioctl_result;
    sceKernelSignalSema(ifp->if_ioctl_lock_sema, 1);
    return 0;
}

/* Subroutine _sce_pspnet_ifp_ifioctl_wait - Address 0x00006B28 */
s32 _sce_pspnet_ifp_ifioctl_wait(struct ifnet *ifp, u32 cmd, void *data)
{
    s32 ret;

    if (ifp->if_ioctl == NULL) {
    failed:
        ret = -1;
        goto end;
    }

    while (ifp->if_ioctl_pending > 0) {
        sceKernelWaitSema(ifp->if_ioctl_done_sema, 1, NULL);
        ifp->if_ioctl_pending--;
    }

    ifp->if_ioctl_result = 0;
    if (ifp->if_ioctl(ifp, cmd, data) != 0)
        goto failed;

    sceKernelWaitSema(ifp->if_ioctl_done_sema, 1, NULL);
    ret = ifp->if_ioctl_result;
    ifp->if_ioctl_pending--;
end:
    return ret;
}

/* Subroutine _sce_pspnet_get_ifindex - Address 0x00006BDC */
s32 _sce_pspnet_get_ifindex(const char *name)
{
    s32 index = -1;
    s32 s = _sce_pspnet_spllock();
    struct ifnet *ifp;

    for (ifp = g_ifnet.tqh_first; ifp != NULL; ifp = ifp->if_next) {
        if (sceNetStrncmp(name, ifp->if_xname, IFNAMSIZ) == 0) {
            index = ifp->if_index;
            break;
        }
    }

    _sce_pspnet_splunlock(s);
    return index;
}

/* Subroutine _sce_pspnet_ifplookup_index - Address 0x00006C5C */
struct ifnet *_sce_pspnet_ifplookup_index(u32 index)
{
    s32 s = _sce_pspnet_spllock();
    struct ifnet *ifp;

    for (ifp = g_ifnet.tqh_first; ifp != NULL; ifp = ifp->if_next) {
        if (ifp->if_index == index)
            break;
    }

    _sce_pspnet_splunlock(s);
    return ifp;
}

/* Subroutine _sce_pspnet_get_if_core_variables - Address 0x00006CBC */
s32 _sce_pspnet_get_if_core_variables(s32 *indexp, struct ifnet ***ifindex2ifnetp, struct ifaddr ***ifnet_addrsp,
    struct ifnet_head *headp)
{
    if (indexp != NULL)
        *indexp = g_ifIndex;
    if (ifindex2ifnetp != NULL)
        *ifindex2ifnetp = g_ifindex2ifnet;
    if (ifnet_addrsp != NULL)
        *ifnet_addrsp = g_ifnetAddrs;
    if (headp != NULL)
        sceKernelMemcpy(headp, &g_ifnet, sizeof(struct ifnet_head));
    return 0;
}

/* Subroutine _sce_pspnet_start_of_inet_module_in_if_core - Address 0x00006D30 */
s32 _sce_pspnet_start_of_inet_module_in_if_core(
    void (*linkRtrequest)(s32 cmd, struct rtentry *rt, struct sockaddr *sa), void (*init)(void),
    void (*attach)(struct ifnet *ifp), void (*purgeLinkAddr)(struct ifaddr *ifa),
    void (*purgeAddrs)(struct ifnet *ifp, s32 family), void (*purgeRoutes)(struct ifnet *ifp),
    void (*detach)(struct ifnet *ifp), void (*down)(struct ifnet *ifp), void (*downMsg)(struct ifnet *ifp),
    void (*upMsg)(struct ifnet *ifp), s32 (*ioctlPrivCheck)(u32 cmd, void *data, void *data2, s32 *handled),
    s32 (*ioctlCheckProto)(struct socket *so, s32 *handled),
    s32 (*ioctlProto)(struct socket *so, u32 cmd, void *data, struct ifnet *ifp))
{
    struct ifnet *ifp;

    g_linkRtrequest = linkRtrequest;
    g_ifInit = init;
    g_ifAttach = attach;
    g_ifPurgeLinkAddr = purgeLinkAddr;
    g_ifPurgeAddrs = purgeAddrs;
    g_ifPurgeRoutes = purgeRoutes;
    g_ifDetach = detach;
    g_ifDown = down;
    g_ifDownMsg = downMsg;
    g_ifUpMsg = upMsg;
    g_ifIoctlPrivCheck = ioctlPrivCheck;
    g_ifIoctlCheckProto = ioctlCheckProto;
    g_ifIoctlProto = ioctlProto;

    for (ifp = g_ifnet.tqh_first; ifp != NULL; ifp = ifp->if_next) {
        attach(ifp);
        if (ifp->if_flags & IFF_UP)
            upMsg(ifp);
    }

    g_ifHooked = 1;
    return 0;
}

/* Subroutine _sce_pspnet_stop_of_inet_module_in_if_core - Address 0x00006E2C */
s32 _sce_pspnet_stop_of_inet_module_in_if_core(void)
{
    struct ifnet *ifp;
    struct ifaddr *ifa;
    s32 family;
    s32 s;

    g_ifHooked = 0;
    for (ifp = g_ifnet.tqh_first; ifp != NULL; ifp = ifp->if_next) {
        s = _sce_pspnet_spllock();
        _sce_pspnet_if_down(ifp);

        ifa = ifp->if_addrhead;
        while (ifa != NULL) {
            family = ifa->ifa_addr->sa_family;
            if (family == AF_LINK) {
                g_ifPurgeLinkAddr(ifa);
                ifa = ifa->ifa_next;
                continue;
            }
            g_ifPurgeAddrs(ifp, family);
            ifa = ifp->if_addrhead;
        }

        g_ifPurgeRoutes(ifp);
        g_ifDetach(ifp);
        _sce_pspnet_splunlock(s);
    }

    g_linkRtrequest = NULL;
    g_ifInit = NULL;
    g_ifAttach = NULL;
    g_ifPurgeLinkAddr = NULL;
    g_ifPurgeAddrs = NULL;
    g_ifPurgeRoutes = NULL;
    g_ifDetach = NULL;
    g_ifDown = NULL;
    g_ifDownMsg = NULL;
    g_ifUpMsg = NULL;
    g_ifIoctlPrivCheck = NULL;
    g_ifIoctlCheckProto = NULL;
    g_ifIoctlProto = NULL;
    return 0;
}

/* Subroutine ifioctl - Address 0x00006FA4 */
static s32 ifioctl(struct socket *so, u32 cmd, void *data)
{
    struct ifreq *ifr = data;
    struct ifnet *ifp = ifunit(data);
    SceNetIfEvent *ev;
    u32 *args;
    s32 handled;
    s32 ret;
    s32 s;

    if (ifp == NULL)
        return NET_ENXIO;

    s = _sce_pspnet_spllock();
    ifp->if_ioctl_pending = 0;
    _sce_pspnet_splunlock(s);

    if (g_ifHooked > 0) {
        handled = 0;
        ret = g_ifIoctlPrivCheck(cmd, data, data, &handled);
        if (handled > 0)
            return ret;
    }

    switch (cmd) {
    case 0xC0206911: /* SIOCGIFFLAGS */
        ifr->ifr_flags = ifp->if_flags;
        break;

    case 0x80206910: /* SIOCSIFFLAGS */
        if ((ifp->if_flags & IFF_UP) && !(ifr->ifr_flags & IFF_UP)) {
            s = _sce_pspnet_spllock();
            _sce_pspnet_if_down(ifp);
            _sce_pspnet_splunlock(s);
        }
        if ((ifr->ifr_flags & IFF_UP) && !(ifp->if_flags & IFF_UP)) {
            s = _sce_pspnet_spllock();
            _sce_pspnet_if_up(ifp);
            _sce_pspnet_splunlock(s);
        }
        ifp->if_flags = (ifp->if_flags & IFF_CANTCHANGE) | (ifr->ifr_flags & ~IFF_CANTCHANGE);
        if (ifp->if_ioctl != NULL)
            ifp->if_ioctl(ifp, cmd, data);
        break;

    case 0x80206918: /* SIOCSIFMETRIC */
        ifp->if_data.ifi_metric = ifr->ifr_metric;
        break;

    case 0xC0206917: /* SIOCGIFMETRIC */
        ifr->ifr_metric = ifp->if_data.ifi_metric;
        break;

    case 0xC020697E: /* SIOCGIFMTU */
        ifr->ifr_mtu = ifp->if_data.ifi_mtu;
        break;

    case 0xC020693B: /* SIOCGIFDATA */
        sceKernelMemcpy(ifr->ifr_data, &ifp->if_data, sizeof(struct if_data));
        break;

    case 0xC020693D: /* the oldest event of the interface */
        args = ifr->ifr_data;
        s = sceKernelCpuSuspendIntr();
        ev = ifp->if_ev_head;
        if (ev == NULL) {
            sceKernelCpuResumeIntr(s);
            return NET_ENOENT;
        }
        if (ev->next != NULL)
            ev->next->prev = ev->prev;
        else
            ifp->if_ev_tail = ev->prev;
        *ev->prev = ev->next;
        sceKernelCpuResumeIntr(s);
        args[0] = ev->event;
        args[1] = ev->arg;
        sceNetFreeInternal(ev);
        break;

    case 0x8020693E: /* sets the event flag of the interface */
        args = ifr->ifr_data;
        s = sceKernelCpuSuspendIntr();
        ifp->if_ev_flag = args[0];
        ifp->if_ev_bits = args[1];
        if (ifp->if_ev_flag == 0 || ifp->if_ev_bits == 0)
            if_free_events(ifp);
        sceKernelCpuResumeIntr(s);
        break;

    case 0xC020693E: /* gets the event flag of the interface */
        args = ifr->ifr_data;
        args[0] = ifp->if_ev_flag;
        args[1] = ifp->if_ev_bits;
        break;

    case 0x80206931: /* SIOCADDMULTI */
    case 0x80206932: /* SIOCDELMULTI */
    case 0x80206949:
    case 0x80406946:
    case 0xC0206935:
    case 0xC0206947:
    case 0xC0206948:
    case 0xC0286936:
        if (ifp->if_ioctl == NULL)
            return NET_EOPNOTSUPP;
        return ifp->if_ioctl(ifp, cmd, data);

    case 0x8020697F: /* SIOCSIFMTU */
        if (ifp->if_ioctl == NULL)
            return NET_EOPNOTSUPP;
        return ifp->if_ioctl(ifp, 0x8020697F, data);

    default:
        if (so != NULL && g_ifHooked > 0) {
            handled = 0;
            ret = g_ifIoctlCheckProto(so, &handled);
            if (handled > 0)
                return ret;
        }
        if (so != NULL && g_ifHooked > 0)
            return g_ifIoctlProto(so, cmd, data, ifp);

        if (ifp->if_ioctl == NULL)
            return NET_EOPNOTSUPP;
        return ifp->if_ioctl(ifp, cmd, data);
    }

    return 0;
}
