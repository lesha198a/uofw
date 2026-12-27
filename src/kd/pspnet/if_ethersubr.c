/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * The Ethernet layer.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet), checked against and corrected for the 6.60 module.
 */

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

#include "pspnet_int.h"

static void ether_input(struct ifnet *ifp, struct mbuf *mbuf);
static s32 ether_output(struct ifnet *ifp, struct mbuf *mbuf, struct sockaddr *dst, struct rtentry *rt);

/* The Ethernet functions of pspnet_inet, registered while it is loaded. */
static s32 (*g_etherOutput)(struct ifnet *ifp, struct mbuf *mbuf, struct sockaddr *dst, struct rtentry *rt);
static void (*g_etherInputPre)(struct ifnet *ifp, struct mbuf *mbuf, u16 etype, s32 *handled);
static void (*g_etherInputDispatch)(struct ifnet *ifp, struct mbuf *mbuf, u16 etype, u8 *eh, struct ifqueue **inq,
    s32 *isr, s32 *handled);
static s32 (*g_etherMultiaddr)(struct sockaddr *sa, u8 *addrlo, u8 *addrhi, s32 *handled);
static void (*g_arpIfinit)(struct ifnet *ifp, void *data);
/* The EAPOL input of pspnet_adhoc. */
static s32 (*g_eapolInput)(struct ifnet *ifp, struct mbuf *mbuf, struct ifqueue **inq);
static s32 g_etherHooked;
static s32 g_arpHooked;
static s32 g_eapolHooked;

static u8 g_etherBroadcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

/* Subroutine ether_ifattach - Address 0x000074B4 */
void ether_ifattach(struct ifnet *ifp, const u8 *lla)
{
    ifp->if_data.ifi_type = 6;
    ifp->if_data.ifi_addrlen = 6;
    ifp->if_data.ifi_hdrlen = 14;
    ifp->if_data.ifi_mtu = 1500;
    ifp->if_output = ether_output;
    ifp->if_input = ether_input;
    if (ifp->if_data.ifi_baudrate == 0)
        ifp->if_data.ifi_baudrate = 10000000ULL;
    struct sockaddr_dl *sdl = ifp->if_sadl;
    if (sdl != NULL && sdl->sdl_family == 18) {
        sdl->sdl_type = 6;
        sdl->sdl_alen = ifp->if_data.ifi_addrlen;
        sceNetBcopy(lla, sdl->sdl_data + sdl->sdl_nlen, ifp->if_data.ifi_addrlen);
    }
    ifp->if_broadcastaddr = g_etherBroadcast;
}

/* Subroutine ether_ifdetach - Address 0x00007580 */
void ether_ifdetach(struct ifnet *ifp)
{
    struct sockaddr_dl *sdl = ifp->if_sadl;
    sceKernelMemset(sdl->sdl_data + sdl->sdl_nlen, 0, 6);
    sdl->sdl_alen = 0;
    sdl->sdl_type = 0;
}

/* Subroutine ether_multiaddr - Address 0x000075C0 */
static s32 ether_multiaddr(struct sockaddr *sa, u8 *addrlo, u8 *addrhi)
{
    if (g_etherHooked > 0) {
        s32 handled = 0;
        s32 ret = g_etherMultiaddr(sa, addrlo, addrhi, &handled);
        if (handled > 0)
            return ret;
    }
    if (sa->sa_family != 0)
        return 106;
    sceNetBcopy(sa->sa_data, addrlo, 6);
    sceNetBcopy(addrlo, addrhi, 6);
    return 0;
}

/* Subroutine _sce_pspnet_ifplookup_lladdr - Address 0x00007664 */
struct ifnet *_sce_pspnet_ifplookup_lladdr(const void *mac)
{
    struct ifnet *ifp;

    for (ifp = g_ifnet.tqh_first; ifp != NULL; ifp = ifp->if_next) {
        if (sceNetMemcmp(LLADDR(ifp->if_sadl), mac, 6) == 0)
            break;
    }
    return ifp;
}

/* Subroutine _sce_pspnet_start_of_inet_module_in_if_ethersubr_core - Address 0x000076CC */
s32 _sce_pspnet_start_of_inet_module_in_if_ethersubr_core(
    s32 (*out_cb)(struct ifnet *, struct mbuf *, struct sockaddr *, struct rtentry *),
                        void (*in_pre)(struct ifnet *, struct mbuf *, u16, s32 *),
                        void (*in_disp)(struct ifnet *, struct mbuf *, u16, u8 *, struct ifqueue **, s32 *, s32 *),
                        s32 (*multi_cb)(struct sockaddr *, u8 *, u8 *, s32 *))
{
    g_etherOutput = out_cb;
    g_etherInputPre = in_pre;
    g_etherInputDispatch = in_disp;
    g_etherMultiaddr = multi_cb;
    g_etherHooked = 1;
    return 0;
}

/* Subroutine _sce_pspnet_stop_of_inet_module_in_if_ethersubr_core - Address 0x00007700 */
s32 _sce_pspnet_stop_of_inet_module_in_if_ethersubr_core(void)
{
    g_etherHooked = 0;
    g_etherOutput = NULL;
    g_etherInputPre = NULL;
    g_etherInputDispatch = NULL;
    g_etherMultiaddr = NULL;
    return 0;
}

/* Subroutine _sce_pspnet_start_of_adhoc_module_in_if_ethersubr_core - Address 0x00007730 */
s32 _sce_pspnet_start_of_adhoc_module_in_if_ethersubr_core(s32 (*cb)(struct ifnet *, struct mbuf *, struct ifqueue **))
{
    g_eapolInput = cb;
    g_eapolHooked = 1;
    return 0;
}

/* Subroutine _sce_pspnet_stop_of_adhoc_module_in_if_ethersubr_core - Address 0x0000774C */
s32 _sce_pspnet_stop_of_adhoc_module_in_if_ethersubr_core(void)
{
    g_eapolHooked = 0;
    g_eapolInput = NULL;
    return 0;
}

/* Subroutine ether_input - Address 0x00007764 */
static void ether_input(struct ifnet *ifp, struct mbuf *mbuf)
{
    struct ifqueue *inq = NULL;
    s32 isr = 0;

    if ((ifp->if_flags & 1) == 0) {
        sceNetMFreem(mbuf);
        return;
    }

    u8 *eh = mbuf->m_data;
    u16 etype = (u16)(((u16)eh[12] << 8) | eh[13]);
    u64 max_len = ifp->if_data.ifi_mtu + 14;
    if (mbuf->m_flags & 0x1000)
        max_len += 4;
    if (etype == 0x8100)
        max_len += 4;
    u32 pkthdr_len = mbuf->m_pkthdr.len;
    if ((u64)pkthdr_len > max_len) {
        sceNetMFreem(mbuf);
        return;
    }

    ifp->if_data.ifi_ibytes += mbuf->m_pkthdr.len;
    if (eh[0] & 1) {
        ifp->if_data.ifi_imcasts += 1;
    } else if ((ifp->if_flags & 0x100) != 0) {
        struct sockaddr_dl *sdl = ifp->if_sadl;
        if (sceNetMemcmp(sdl->sdl_data + sdl->sdl_nlen, eh, 6) != 0) {
            sceNetMFreem(mbuf);
            return;
        }
    }

    if (etype == 0x88C8) {
        s32 spl = _sce_pspnet_spllock();
        if (g_eapolHooked > 0) {
            if (g_eapolInput(ifp, mbuf, &inq) >= 0) {
                if (inq->ifq_len < inq->ifq_maxlen) {
                    mbuf->m_nextpkt = NULL;
                    if (inq->ifq_tail != NULL)
                        inq->ifq_tail->m_nextpkt = mbuf;
                    else
                        inq->ifq_head = mbuf;
                    inq->ifq_tail = mbuf;
                    inq->ifq_len++;
                } else {
                    inq->ifq_drops++;
                    sceNetMFreem(mbuf);
                }
                _sce_pspnet_splunlock(spl);
                _sce_pspnet_schednetintr(29);
                return;
            }
            _sce_pspnet_splunlock(spl);
            return;
        }
        _sce_pspnet_splunlock(spl);
    }

    if (g_etherHooked > 0) {
        s32 handled = 0;
        g_etherInputPre(ifp, mbuf, etype, &handled);
        if (handled > 0)
            return;
    }

    sceNetMAdj(mbuf, 14);
    if (mbuf->m_flags & 0x1000)
        sceNetMAdj(mbuf, -4);

    if (g_etherHooked > 0) {
        s32 handled = 0;
        g_etherInputDispatch(ifp, mbuf, etype, eh, &inq, &isr, &handled);
        if (handled > 0)
            return;
    }

    if (inq == NULL) {
        sceNetMFreem(mbuf);
        return;
    }

    s32 spl = _sce_pspnet_spllock();
    if (inq->ifq_len < inq->ifq_maxlen) {
        mbuf->m_nextpkt = NULL;
        if (inq->ifq_tail != NULL)
            inq->ifq_tail->m_nextpkt = mbuf;
        else
            inq->ifq_head = mbuf;
        inq->ifq_tail = mbuf;
        inq->ifq_len++;
        _sce_pspnet_schednetintr(isr);
    } else {
        inq->ifq_drops++;
        sceNetMFreem(mbuf);
    }
    _sce_pspnet_splunlock(spl);
}

/* Subroutine ether_output - Address 0x00007AF8 */
static s32 ether_output(struct ifnet *ifp, struct mbuf *mbuf, struct sockaddr *dst, struct rtentry *rt)
{
    if (g_etherHooked > 0)
        return g_etherOutput(ifp, mbuf, dst, rt);
    return 0;
}

/* Subroutine ether_ioctl - Address 0x00007B2C */
s32 ether_ioctl(struct ifnet *ifp, u32 cmd, void *req_ptr)
{
    struct ifreq *ifr = (struct ifreq *)req_ptr;
    s32 err = 0;
    s32 drvc = 0;

    if (ifp == NULL)
        return 22;

    s32 spl = _sce_pspnet_spllock();

    switch (cmd) {
    case 0x8020690Cu: /* SIOCSIFADDR */ {
        struct ifaddr *ifa = (struct ifaddr *)req_ptr;
        struct sockaddr *sa = ifa->ifa_addr;
        if (sa->sa_family == 2) {
            if (g_arpHooked > 0)
                g_arpIfinit(ifp, req_ptr);
        } else if (sa->sa_family == 18) {
            struct sockaddr_dl *sa_dl = (struct sockaddr_dl *)sa;
            if (sa_dl->sdl_type == 6 && sa_dl->sdl_alen == ifp->if_data.ifi_addrlen) {
                struct sockaddr_dl *sdl = ifp->if_sadl;
                sceKernelMemcpy(sdl->sdl_data + sdl->sdl_nlen,
                                sa_dl->sdl_data + sa_dl->sdl_nlen,
                                sa_dl->sdl_alen);
            } else {
                err = 22;
            }
        }
        ifp->if_ioctl_pending++;
        sceNetIfhandleIfUp((SceNetIfnet *)ifp);
        ifp->if_flags |= 0x41;
        break;
    }
    case 0x80206910u: /* SIOCSIFFLAGS */ {
        u16 flags = ifp->if_flags;
        if ((flags & 0x41) == 0x40) {
            ifp->if_ioctl_pending++;
            sceNetIfhandleIfDown((SceNetIfnet *)ifp);
            ifp->if_flags &= ~0x40u;
        } else if ((flags & 0x41) == 1) {
            ifp->if_ioctl_pending++;
            sceNetIfhandleIfUp((SceNetIfnet *)ifp);
            ifp->if_flags |= 0x40;
        } else if ((flags & 1) && (flags & 0x100)) {
            ifp->if_ioctl_pending++;
            sceNetIfhandleIfIoctl((SceNetIfnet *)ifp, 5, req_ptr);
        }
        break;
    }
    case 0x80206931u: /* SIOCADDMULTI */
    case 0x80206932u: /* SIOCDELMULTI */ {
        u8 lo[6], hi[6];
        err = ether_multiaddr(&ifr->ifr_addr, lo, hi);
        if (err == 0) {
            if ((lo[0] & 1) == 0 || (hi[0] & 1) == 0 || sceNetMemcmp(lo, hi, 6) != 0) {
                err = 22;
            } else {
                ifp->if_ioctl_pending++;
                sceNetIfhandleIfIoctl((SceNetIfnet *)ifp, (cmd == 0x80206931u) ? 2 : 3, req_ptr);
            }
        }
        break;
    }
    case 0x8020697Fu: /* SIOCSIFMTU */
        if ((s32)ifr->ifr_mtu <= 1500) {
            ifp->if_ioctl_pending++;
            sceNetIfhandleIfIoctl((SceNetIfnet *)ifp, 1, req_ptr);
            ifp->if_data.ifi_mtu = (u64)(s64)(s32)ifr->ifr_mtu;
        } else {
            err = 22;
        }
        break;
    case 0xC0206921u: /* SIOCGIFADDR */ {
        struct sockaddr_dl *sdl = ifp->if_sadl;
        sceKernelMemcpy(ifr->ifr_addr.sa_data, sdl->sdl_data + sdl->sdl_nlen, 6);
        break;
    }
    case 0x801669FAu:
    case 0x801669FBu:
        if ((ifr->ifr_value & 1) == 0) {
            err = 22;
        } else {
            drvc = (cmd == 0x801669FAu) ? 6 : 7;
            ifp->if_ioctl_pending++;
            sceNetIfhandleIfIoctl((SceNetIfnet *)ifp, drvc, req_ptr);
        }
        break;
    default:
        switch (cmd) {
        case 0x400069C9u: drvc = 59; break;
        case 0x400069CAu: drvc = 61; break;
        case 0x401469D3u: drvc = 51; break;
        case 0x401469DAu: drvc = 58; break;
        case 0x401469DEu: drvc = 65; break;
        case 0x401469E0u: drvc = 67; break;
        case 0x401869D9u: drvc = 57; break;
        case 0x800069C8u: drvc = 59; break;
        case 0x801469D2u: drvc = 50; break;
        case 0x801469DDu: drvc = 64; break;
        case 0x801469DFu: drvc = 66; break;
        case 0x801469E4u: drvc = 71; break;
        case 0x801C69DBu: drvc = 62; break;
        case 0x8020693Cu: drvc = 4;  break;
        case 0x803069E2u: drvc = 69; break;
        case 0x803069E3u: drvc = 70; break;
        case 0xC01469D7u: drvc = 55; break;
        case 0xC01469D8u: drvc = 56; break;
        case 0xC01869D5u: drvc = 53; break;
        case 0xC01869D6u: drvc = 54; break;
        case 0xC01C69DCu: drvc = 63; break;
        case 0xC01C69E1u: drvc = 68; break;
        case 0xC02069D4u: drvc = 52; break;
        default: err = 22; break;
        }
        if (err == 0) {
            ifp->if_ioctl_pending++;
            sceNetIfhandleIfIoctl((SceNetIfnet *)ifp, drvc, req_ptr);
        }
        break;
    }

    _sce_pspnet_splunlock(spl);
    return err;
}

/* Subroutine ether_start - Address 0x000080B0 */
void ether_start(struct ifnet *ifp)
{
    struct mbuf *mbuf;

    for (;;) {
        /* IF_DEQUEUE(&ifp->if_snd, mbuf) */
        mbuf = ifp->if_snd.ifq_head;
        if (mbuf != NULL) {
            if ((ifp->if_snd.ifq_head = mbuf->m_nextpkt) == NULL)
                ifp->if_snd.ifq_tail = NULL;
            mbuf->m_nextpkt = NULL;
            ifp->if_snd.ifq_len--;
        }
        if (mbuf == NULL)
            break;
        if (ifp->if_bpf != NULL)
            bpf_mtap(ifp->if_bpf, mbuf);
        sceNetIfhandleIfStart((SceNetIfnet *)ifp, mbuf);
    }
}

/* Subroutine _sce_pspnet_start_of_inet_module_in_ifhandle_ether - Address 0x00008134 */
s32 _sce_pspnet_start_of_inet_module_in_ifhandle_ether(void (*cb)(struct ifnet *, void *))
{
    g_arpIfinit = cb;
    g_arpHooked = 1;
    return 0;
}

/* Subroutine _sce_pspnet_stop_of_inet_module_in_ifhandle_ether - Address 0x00008150 */
s32 _sce_pspnet_stop_of_inet_module_in_ifhandle_ether(void)
{
    g_arpHooked = 0;
    g_arpIfinit = NULL;
    return 0;
}
