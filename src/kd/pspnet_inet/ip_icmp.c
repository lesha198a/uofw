/*	$NetBSD: ip_icmp.c,v 1.47.2.5 2001/04/06 00:24:30 he Exp $	*/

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
 *	@(#)ip_icmp.c	8.2 (Berkeley) 1/4/94
 */

/*
 * This is NetBSD 1.5's sys/netinet/ip_icmp.c as Sony ships it in pspnet_inet.prx 6.60, changed as follows:
 *  - icmp_ratelimit() allows everything (there is no ppsratecheck()),
 *  - icmp_input() does not start the path MTU discovery: icmp_mtudisc() is called by the protocols and calls the
 *    functions registered with icmp_mtudisc_callback_register() (as in NetBSD 1.5.1),
 *  - icmp_init() is new and clears the variables, so that the module can be initialized again,
 *  - the statistics are read with sysctl (ICMPCTL_STATS),
 *  - ip_next_mtu() is gone.
 */

#include "inet_int.h"

#include "queue.h"
#include "socket.h"
#include "protosw.h"
#include "if.h"
#include "route.h"
#include "in.h"
#include "in_var.h"
#include "ip.h"
#include "ip_var.h"
#include "in_pcb.h"
#include "ip_icmp.h"
#include "icmp_var.h"
#include "sysctl.h"

/*
 * ICMP routines: error generation, receive packet processing, and
 * routines to turnaround packets back to the originator, and
 * host table maintenance routines.
 */

s32 icmpmaskrepl = 0;
s32 icmpreturndatabytes = 8;

struct icmpstat icmpstat;

/* Functions to call when the MTU of a path has changed. */
struct icmp_mtudisc_callback {
    LIST_ENTRY(icmp_mtudisc_callback) mc_list; /* 0 */
    void (*mc_func)(struct in_addr); /* 8 */
};

static LIST_HEAD(, icmp_mtudisc_callback) icmp_mtudisc_callbacks;

static void icmp_mtudisc_timeout(struct rtentry *, struct rttimer *);
static s32 icmp_ratelimit(const struct in_addr *, const s32, const s32);

extern s32 icmperrppslim; /* in_proto.c */

/*
 * Generate an error packet of type error
 * in response to bad packet ip.
 */
/* Subroutine icmp_error - Address 0x000195F8 */
void icmp_error(struct mbuf *n, s32 type, s32 code, u32 dest, struct ifnet *destifp)
{
    struct ip *oip = mtod(n, struct ip *), *nip;
    u32 oiplen = oip->ip_hl << 2;
    struct icmp *icp;
    struct mbuf *m;
    u32 icmplen, mblen;

    if (type != ICMP_REDIRECT)
        icmpstat.icps_error++;
    /*
     * Don't send error if the original packet was encrypted.
     * Don't send error if not the first fragment of message.
     * Don't error if the old packet protocol was ICMP
     * error message, only known informational types.
     */
    if (n->m_flags & M_DECRYPTED)
        goto freeit;
    if (oip->ip_off & ~(IP_MF | IP_DF))
        goto freeit;
    if (oip->ip_p == IPPROTO_ICMP && type != ICMP_REDIRECT && n->m_len >= (s32)(oiplen + ICMP_MINLEN)
        && !ICMP_INFOTYPE(((struct icmp *)((char *)oip + oiplen))->icmp_type)) {
        icmpstat.icps_oldicmp++;
        goto freeit;
    }
    /* Don't send error in response to a multicast or broadcast packet */
    if (n->m_flags & (M_BCAST | M_MCAST))
        goto freeit;

    /*
     * First, do a rate limitation check.
     */
    if (icmp_ratelimit(&oip->ip_src, type, code)) {
        /* XXX stat */
        goto freeit;
    }

    /*
     * Now, formulate icmp message
     */
    icmplen = oiplen + min(icmpreturndatabytes, oip->ip_len - oiplen);
    /*
     * Defend against mbuf chains shorter than oip->ip_len:
     */
    mblen = 0;
    for (m = n; m && (mblen < icmplen); m = m->m_next)
        mblen += m->m_len;
    icmplen = min(mblen, icmplen);

    /*
     * As we are not required to return everything we have,
     * we return whatever we can return at ease.
     *
     * Note that ICMP datagrams longer than 576 octets are out of spec
     * according to RFC1812; the limit on icmpreturndatabytes below in
     * icmp_sysctl will keep things below that limit.
     */

    if (icmplen + ICMP_MINLEN > MCLBYTES)
        icmplen = MCLBYTES - ICMP_MINLEN;

    m = sceNetMGethdr(M_DONTWAIT, MT_HEADER);
    if (m && (icmplen + ICMP_MINLEN > MHLEN)) {
        MCLGET(m, M_DONTWAIT);
        if ((m->m_flags & M_EXT) == 0) {
            sceNetMFreem(m);
            m = NULL;
        }
    }
    if (m == NULL)
        goto freeit;
    m->m_len = icmplen + ICMP_MINLEN;
    if ((m->m_flags & M_EXT) == 0)
        MH_ALIGN(m, m->m_len);
    icp = mtod(m, struct icmp *);
    if ((u32)type > ICMP_MAXTYPE)
        panic();
    icmpstat.icps_outhist[type]++;
    icp->icmp_type = type;
    if (type == ICMP_REDIRECT)
        icp->icmp_gwaddr.s_addr = dest;
    else {
        icp->icmp_void = 0;
        /*
         * The following assignments assume an overlay with the
         * zeroed icmp_void field.
         */
        if (type == ICMP_PARAMPROB) {
            icp->icmp_pptr = code;
            code = 0;
        } else if (type == ICMP_UNREACH && code == ICMP_UNREACH_NEEDFRAG && destifp)
            icp->icmp_nextmtu = htons((u16)destifp->if_mtu);
    }

    HTONS(oip->ip_off);
    HTONS(oip->ip_len);
    icp->icmp_code = code;
    sceNetMCopydata(n, 0, icmplen, (u8 *)&icp->icmp_ip);
    nip = &icp->icmp_ip;

    /*
     * Now, copy old ip header (without options)
     * in front of icmp message.
     */
    if (m->m_data - sizeof(struct ip) < m->m_pktdat)
        panic();
    m->m_data -= sizeof(struct ip);
    m->m_len += sizeof(struct ip);
    m->m_pkthdr.len = m->m_len;
    m->m_pkthdr.rcvif = n->m_pkthdr.rcvif;
    nip = mtod(m, struct ip *);
    /* ip_v set in ip_output */
    nip->ip_hl = sizeof(struct ip) >> 2;
    nip->ip_tos = 0;
    nip->ip_len = m->m_len;
    /* ip_id set in ip_output */
    nip->ip_off = 0;
    /* ip_ttl set in icmp_reflect */
    nip->ip_p = IPPROTO_ICMP;
    nip->ip_src = oip->ip_src;
    nip->ip_dst = oip->ip_dst;
    icmp_reflect(m);

freeit:
    sceNetMFreem(n);
}

static struct sockaddr_in icmpsrc = { .sin_len = sizeof(struct sockaddr_in), .sin_family = AF_INET };
static struct sockaddr_in icmpdst = { .sin_len = sizeof(struct sockaddr_in), .sin_family = AF_INET };
static struct sockaddr_in icmpgw = { .sin_len = sizeof(struct sockaddr_in), .sin_family = AF_INET };

/*
 * Process a received ICMP message.
 */
/* Subroutine icmp_input - Address 0x00019A60 */
void icmp_input(struct mbuf *m, ...)
{
    s32 proto;
    struct icmp *icp;
    struct ip *ip = mtod(m, struct ip *);
    s32 icmplen;
    s32 i;
    struct in_ifaddr *ia;
    void *(*ctlfunc)(s32, struct sockaddr *, void *);
    s32 code;
    s32 hlen;
    va_list ap;

    va_start(ap, m);
    hlen = va_arg(ap, s32);
    proto = va_arg(ap, s32);
    va_end(ap);

    /*
     * Locate icmp structure in mbuf, and check
     * that not corrupted and of at least minimum length.
     */
    icmplen = ip->ip_len - hlen;
    if (icmplen < ICMP_MINLEN) {
        icmpstat.icps_tooshort++;
        goto freeit;
    }
    i = hlen + min(icmplen, ICMP_ADVLENMIN);
    if (m->m_len < i && (m = sceNetMPullup(m, i)) == 0) {
        icmpstat.icps_tooshort++;
        return;
    }
    ip = mtod(m, struct ip *);
    m->m_len -= hlen;
    m->m_data += hlen;
    icp = mtod(m, struct icmp *);
    if (in_cksum(m, icmplen)) {
        icmpstat.icps_checksum++;
        goto freeit;
    }
    m->m_len += hlen;
    m->m_data -= hlen;

    if (icp->icmp_type > ICMP_MAXTYPE)
        goto raw;
    icmpstat.icps_inhist[icp->icmp_type]++;
    code = icp->icmp_code;
    switch (icp->icmp_type) {
    case ICMP_UNREACH:
        switch (code) {
        case ICMP_UNREACH_NET:
        case ICMP_UNREACH_HOST:
        case ICMP_UNREACH_PROTOCOL:
        case ICMP_UNREACH_PORT:
        case ICMP_UNREACH_SRCFAIL:
            code += PRC_UNREACH_NET;
            break;

        case ICMP_UNREACH_NEEDFRAG:
            code = PRC_MSGSIZE;
            break;

        case ICMP_UNREACH_NET_UNKNOWN:
        case ICMP_UNREACH_NET_PROHIB:
        case ICMP_UNREACH_TOSNET:
            code = PRC_UNREACH_NET;
            break;

        case ICMP_UNREACH_HOST_UNKNOWN:
        case ICMP_UNREACH_ISOLATED:
        case ICMP_UNREACH_HOST_PROHIB:
        case ICMP_UNREACH_TOSHOST:
            code = PRC_UNREACH_HOST;
            break;

        default:
            goto badcode;
        }
        goto deliver;

    case ICMP_TIMXCEED:
        if (code > 1)
            goto badcode;
        code += PRC_TIMXCEED_INTRANS;
        goto deliver;

    case ICMP_PARAMPROB:
        if (code > 1)
            goto badcode;
        code = PRC_PARAMPROB;
        goto deliver;

    case ICMP_SOURCEQUENCH:
        if (code)
            goto badcode;
        code = PRC_QUENCH;
        goto deliver;

deliver:
        /*
         * Problem with datagram; advise higher level routines.
         */
        if (icmplen < (s32)ICMP_ADVLENMIN || icmplen < ICMP_ADVLEN(icp)
            || icp->icmp_ip.ip_hl < (sizeof(struct ip) >> 2)) {
            icmpstat.icps_badlen++;
            goto freeit;
        }
        if (IN_MULTICAST(icp->icmp_ip.ip_dst.s_addr))
            goto badcode;
        NTOHS(icp->icmp_ip.ip_len);
        icmpsrc.sin_addr = icp->icmp_ip.ip_dst;
        /*
         * XXX if the packet contains [IPv4 AH TCP], we can't make a
         * notification to TCP layer.
         */
        ctlfunc = inetsw[ip_protox[icp->icmp_ip.ip_p]].pr_ctlinput;
        if (ctlfunc)
            (*ctlfunc)(code, sintosa(&icmpsrc), &icp->icmp_ip);
        break;

badcode:
        icmpstat.icps_badcode++;
        break;

    case ICMP_ECHO:
        icp->icmp_type = ICMP_ECHOREPLY;
        goto reflect;

    case ICMP_TSTAMP:
        if (icmplen < (s32)ICMP_TSLEN) {
            icmpstat.icps_badlen++;
            break;
        }
        icp->icmp_type = ICMP_TSTAMPREPLY;
        icp->icmp_rtime = iptime();
        icp->icmp_ttime = icp->icmp_rtime; /* bogus, do later! */
        goto reflect;

    case ICMP_MASKREQ:
        if (icmpmaskrepl == 0)
            break;
        /*
         * We are not able to respond with all ones broadcast
         * unless we receive it over a point-to-point interface.
         */
        if (icmplen < ICMP_MASKLEN) {
            icmpstat.icps_badlen++;
            break;
        }
        if (ip->ip_dst.s_addr == INADDR_BROADCAST || in_nullhost(ip->ip_dst))
            icmpdst.sin_addr = ip->ip_src;
        else
            icmpdst.sin_addr = ip->ip_dst;
        ia = ifatoia(ifaof_ifpforaddr(sintosa(&icmpdst), m->m_pkthdr.rcvif));
        if (ia == 0)
            break;
        icp->icmp_type = ICMP_MASKREPLY;
        icp->icmp_mask = ia->ia_sockmask.sin_addr.s_addr;
        if (in_nullhost(ip->ip_src)) {
            if (ia->ia_ifp->if_flags & IFF_BROADCAST)
                ip->ip_src = ia->ia_broadaddr.sin_addr;
            else if (ia->ia_ifp->if_flags & IFF_POINTOPOINT)
                ip->ip_src = ia->ia_dstaddr.sin_addr;
        }
reflect:
        icmpstat.icps_reflect++;
        icmpstat.icps_outhist[icp->icmp_type]++;
        icmp_reflect(m);
        return;

    case ICMP_REDIRECT:
        if (code > 3)
            goto badcode;
        if (icmplen < (s32)ICMP_ADVLENMIN || icmplen < ICMP_ADVLEN(icp)
            || icp->icmp_ip.ip_hl < (sizeof(struct ip) >> 2)) {
            icmpstat.icps_badlen++;
            break;
        }
        /*
         * Short circuit routing redirects to force
         * immediate change in the kernel's routing
         * tables.  The message is also handed to anyone
         * listening on a raw socket (e.g. the routing
         * daemon for use in updating its tables).
         */
        icmpgw.sin_addr = ip->ip_src;
        icmpdst.sin_addr = icp->icmp_gwaddr;
        icmpsrc.sin_addr = icp->icmp_ip.ip_dst;
        rtredirect(sintosa(&icmpsrc), sintosa(&icmpdst), (struct sockaddr *)0, RTF_GATEWAY | RTF_HOST, sintosa(&icmpgw),
            (struct rtentry **)0);
        pfctlinput(PRC_REDIRECT_HOST, sintosa(&icmpsrc));
        break;

    /*
     * No kernel processing for the following;
     * just fall through to send to raw listener.
     */
    case ICMP_ECHOREPLY:
    case ICMP_ROUTERADVERT:
    case ICMP_ROUTERSOLICIT:
    case ICMP_TSTAMPREPLY:
    case ICMP_IREQREPLY:
    case ICMP_MASKREPLY:
    default:
        break;
    }

raw:
    rip_input(m, hlen, proto);
    return;

freeit:
    sceNetMFreem(m);
    return;
}

/*
 * Reflect the ip packet back to the source
 */
/* Subroutine icmp_reflect - Address 0x0001A004 */
void icmp_reflect(struct mbuf *m)
{
    struct ip *ip = mtod(m, struct ip *);
    struct in_ifaddr *ia;
    struct ifaddr *ifa;
    struct sockaddr_in *sin = 0;
    struct in_addr t;
    struct mbuf *opts = 0;
    s32 optlen = (ip->ip_hl << 2) - sizeof(struct ip);

    if (!in_canforward(ip->ip_src)
        && ((ip->ip_src.s_addr & IN_CLASSA_NET) != htonl(IN_LOOPBACKNET << IN_CLASSA_NSHIFT))) {
        sceNetMFreem(m); /* Bad return address */
        goto done; /* ip_output() will check for broadcast */
    }
    t = ip->ip_dst;
    ip->ip_dst = ip->ip_src;
    /*
     * If the incoming packet was addressed directly to us, use
     * dst as the src for the reply.  Otherwise (broadcast or
     * anonymous), use an address which corresponds to the
     * incoming interface, with a preference for the address which
     * corresponds to the route to the destination of the ICMP.
     */

    /* Look for packet addressed to us */
    INADDR_TO_IA(t, ia);

    /* look for packet sent to broadcast address */
    if (ia == NULL && (((struct ifnet *)m->m_pkthdr.rcvif)->if_flags & IFF_BROADCAST)) {
        for (ifa = ((struct ifnet *)m->m_pkthdr.rcvif)->if_addrlist.tqh_first;
            ifa != NULL; ifa = ifa->ifa_list.tqe_next) {
            if (ifa->ifa_addr->sa_family != AF_INET)
                continue;
            if (in_hosteq(t, ifatoia(ifa)->ia_broadaddr.sin_addr)) {
                ia = ifatoia(ifa);
                break;
            }
        }
    }

    if (ia)
        sin = &ia->ia_addr;

    icmpdst.sin_addr = t;

    /* if the packet is addressed somewhere else, compute the
	   source address for packets routed back to the source, and
	   use that, if it's an address on the interface which
	   received the packet */
    if (sin == (struct sockaddr_in *)0) {
        struct sockaddr_in sin_dst;
        struct route icmproute;
        s32 errornum;

        sin_dst.sin_family = AF_INET;
        sin_dst.sin_len = sizeof(struct sockaddr_in);
        sin_dst.sin_addr = ip->ip_dst;
        sceNetBzero(&icmproute, sizeof(icmproute));
        errornum = 0;
        sin = in_selectsrc(&sin_dst, &icmproute, 0, NULL, &errornum);
        /* errornum is never used */
        if (icmproute.ro_rt)
            RTFREE(icmproute.ro_rt);
        /* check to make sure sin is a source address on rcvif */
        if (sin) {
            t = sin->sin_addr;
            sin = (struct sockaddr_in *)0;
            INADDR_TO_IA(t, ia);
            while (ia) {
                if (ia->ia_ifp == m->m_pkthdr.rcvif) {
                    sin = &ia->ia_addr;
                    break;
                }
                NEXT_IA_WITH_SAME_ADDR(ia);
            }
        }
    }

    /* if it was not addressed to us, but the route doesn't go out
	   the source interface, pick an address on the source
	   interface.  This can happen when routing is asymmetric, or
	   when the incoming packet was encapsulated */
    if (sin == (struct sockaddr_in *)0) {
        for (ifa = ((struct ifnet *)m->m_pkthdr.rcvif)->if_addrlist.tqh_first;
            ifa != NULL; ifa = ifa->ifa_list.tqe_next) {
            if (ifa->ifa_addr->sa_family != AF_INET)
                continue;
            sin = &(ifatoia(ifa)->ia_addr);
            break;
        }
    }

    /*
     * The following happens if the packet was not addressed to us,
     * and was received on an interface with no IP address:
     * We find the first AF_INET address on the first non-loopback
     * interface.
     */
    if (sin == (struct sockaddr_in *)0)
        for (ia = in_ifaddr.tqh_first; ia != NULL; ia = ia->ia_list.tqe_next) {
            if (ia->ia_ifp->if_flags & IFF_LOOPBACK)
                continue;
            sin = &ia->ia_addr;
            break;
        }

    /*
     * If we still didn't find an address, punt.  We could have an
     * interface up (and receiving packets) with no address.
     */
    if (sin == (struct sockaddr_in *)0) {
        sceNetMFreem(m);
        goto done;
    }

    ip->ip_src = sin->sin_addr;
    ip->ip_ttl = MAXTTL;

    if (optlen > 0) {
        u8 *cp;
        s32 opt, cnt;
        u32 len;

        /*
         * Retrieve any source routing from the incoming packet;
         * add on any record-route or timestamp options.
         */
        cp = (u8 *)(ip + 1);
        if ((opts = ip_srcroute()) == 0 && (opts = sceNetMGethdr(M_DONTWAIT, MT_HEADER))) {
            opts->m_len = sizeof(struct in_addr);
            *mtod(opts, struct in_addr *) = zeroin_addr;
        }
        if (opts) {
            for (cnt = optlen; cnt > 0; cnt -= len, cp += len) {
                opt = cp[IPOPT_OPTVAL];
                if (opt == IPOPT_EOL)
                    break;
                if (opt == IPOPT_NOP)
                    len = 1;
                else {
                    if (cnt < (s32)(IPOPT_OLEN + sizeof(*cp)))
                        break;
                    len = cp[IPOPT_OLEN];
                    if (len < IPOPT_OLEN + sizeof(*cp) || (s32)len > cnt)
                        break;
                }
                /*
                 * Should check for overflow, but it "can't happen"
                 */
                if (opt == IPOPT_RR || opt == IPOPT_TS || opt == IPOPT_SECURITY) {
                    sceNetBcopy(cp, mtod(opts, char *) + opts->m_len, len);
                    opts->m_len += len;
                }
            }
            /* Terminate & pad, if necessary */
            if ((cnt = opts->m_len % 4) != 0) {
                for (; cnt < 4; cnt++) {
                    *(mtod(opts, char *) + opts->m_len) = IPOPT_EOL;
                    opts->m_len++;
                }
            }
        }
        /*
         * Now strip out original options by copying rest of first
         * mbuf's data back, and adjust the IP length.
         */
        ip->ip_len -= optlen;
        ip->ip_hl = sizeof(struct ip) >> 2;
        m->m_len -= optlen;
        if (m->m_flags & M_PKTHDR)
            m->m_pkthdr.len -= optlen;
        optlen += sizeof(struct ip);
        sceNetBcopy((u8 *)ip + optlen, ip + 1, (u32)(m->m_len - sizeof(struct ip)));
    }
    m->m_flags &= ~(M_BCAST | M_MCAST);
    icmp_send(m, opts);
done:
    if (opts)
        sceNetMFree(opts);
}

/*
 * Send an icmp packet back to the ip level,
 * after supplying a checksum.
 */
/* Subroutine icmp_send - Address 0x0001A588 */
void icmp_send(struct mbuf *m, struct mbuf *opts)
{
    struct ip *ip = mtod(m, struct ip *);
    s32 hlen;
    struct icmp *icp;

    hlen = ip->ip_hl << 2;
    m->m_data += hlen;
    m->m_len -= hlen;
    icp = mtod(m, struct icmp *);
    icp->icmp_cksum = 0;
    icp->icmp_cksum = in_cksum(m, ip->ip_len - hlen);
    m->m_data -= hlen;
    m->m_len += hlen;
    ip_output(m, opts, NULL, 0, NULL);
}

/* Subroutine iptime - Address 0x0001A638 */
u32 iptime(void)
{
    struct timeval atv;
    u32 t;

    _sce_pspnet_microtime(&atv);
    t = ((u32)atv.tv_sec % (24 * 60 * 60)) * 1000 + (u32)atv.tv_usec / 1000;
    return htonl(t);
}

/* Subroutine icmp_sysctl - Address 0x0001A6AC */
s32 icmp_sysctl(s32 *name, u32 namelen, void *oldp, u32 *oldlenp, void *newp, u32 newlen)
{
    s32 arg, error;

    /* All sysctl names at this level are terminal. */
    if (namelen != 1)
        return ENOTDIR;

    switch (name[0]) {
    case ICMPCTL_MASKREPL:
        error = sysctl_int(oldp, oldlenp, newp, newlen, &icmpmaskrepl);
        break;
    case ICMPCTL_RETURNDATABYTES:
        arg = icmpreturndatabytes;
        error = sysctl_int(oldp, oldlenp, newp, newlen, &arg);
        if (error)
            break;
        if ((arg >= 8) || (arg <= 512))
            icmpreturndatabytes = arg;
        else
            error = EINVAL;
        break;
    case ICMPCTL_ERRPPSLIMIT:
        error = sysctl_int(oldp, oldlenp, newp, newlen, &icmperrppslim);
        break;
    case ICMPCTL_STATS:
        error = sysctl_rdstruct(oldp, oldlenp, newp, &icmpstat, sizeof(icmpstat));
        break;
    default:
        error = ENOPROTOOPT;
        break;
    }
    return error;
}

/* Subroutine icmp_mtudisc - Address 0x0001A7A4 */
void icmp_mtudisc(struct icmp *icp, struct in_addr faddr)
{
    struct icmp_mtudisc_callback *mc;
    struct rtentry *rt;
    struct sockaddr *dst = sintosa(&icmpsrc);
    u32 mtu = ntohs(icp->icmp_nextmtu); /* Why a long?  IPv6 */
    s32 error;

    /* Table of common MTUs: */

    static u32 mtu_table[] = { 65535, 65280, 32000, 17914, 9180, 8166, 4352, 2002, 1492, 1006, 508, 296, 68, 0 };

    rt = rtalloc1(dst, 1);
    if (rt == 0)
        return;

    /* If we didn't get a host route, allocate one */

    if ((rt->rt_flags & RTF_HOST) == 0) {
        struct rtentry *nrt;

        error = rtrequest((s32)RTM_ADD, dst, (struct sockaddr *)rt->rt_gateway, (struct sockaddr *)0,
            RTF_GATEWAY | RTF_HOST | RTF_DYNAMIC, &nrt);
        if (error) {
            rtfree(rt);
            rtfree(nrt);
            return;
        }
        nrt->rt_rmx = rt->rt_rmx;
        rtfree(rt);
        rt = nrt;
    }
    error = rt_timer_add(rt, icmp_mtudisc_timeout, ip_mtudisc_timeout_q);
    if (error) {
        rtfree(rt);
        return;
    }

    if (mtu == 0) {
        s32 i = 0;

        mtu = icp->icmp_ip.ip_len; /* NTOHS happened in deliver: */
        /* Some 4.2BSD-based routers incorrectly adjust the ip_len */
        if (mtu > rt->rt_rmx.rmx_mtu && rt->rt_rmx.rmx_mtu != 0)
            mtu -= (icp->icmp_ip.ip_hl << 2);

        /* If we still can't guess a value, try the route */

        if (mtu == 0) {
            mtu = rt->rt_rmx.rmx_mtu;

            /* If no route mtu, default to the interface mtu */

            if (mtu == 0)
                mtu = rt->rt_ifp->if_mtu;
        }

        for (i = 0; i < (s32)(sizeof(mtu_table) / sizeof(mtu_table[0])); i++)
            if (mtu > mtu_table[i]) {
                mtu = mtu_table[i];
                break;
            }
    }

    /*
     * XXX:   RTV_MTU is overloaded, since the admin can set it
     *	  to turn off PMTU for a route, and the kernel can
     *	  set it to indicate a serious problem with PMTU
     *	  on a route.  We should be using a separate flag
     *	  for the kernel to indicate this.
     */

    if ((rt->rt_rmx.rmx_locks & RTV_MTU) == 0) {
        if (mtu < 296 || mtu > rt->rt_ifp->if_mtu)
            rt->rt_rmx.rmx_locks |= RTV_MTU;
        else if (rt->rt_rmx.rmx_mtu > mtu || rt->rt_rmx.rmx_mtu == 0)
            rt->rt_rmx.rmx_mtu = mtu;
    }

    if (rt)
        rtfree(rt);

    /* Notify protocols that the MTU for this destination has changed. */
    for (mc = LIST_FIRST(&icmp_mtudisc_callbacks); mc != NULL; mc = LIST_NEXT(mc, mc_list))
        (*mc->mc_func)(faddr);
}

/* Adds a function to call when the MTU of a path has changed. */
/* Subroutine icmp_mtudisc_callback_register - Address 0x0001A9F8 */
void icmp_mtudisc_callback_register(void (*func)(struct in_addr))
{
    struct icmp_mtudisc_callback *mc;

    for (mc = LIST_FIRST(&icmp_mtudisc_callbacks); mc != NULL; mc = LIST_NEXT(mc, mc_list))
        if (mc->mc_func == func)
            return;

    mc = sceNetMallocInternal(sizeof(*mc));
    if (mc == NULL)
        return;

    mc->mc_func = func;
    LIST_INSERT_HEAD(&icmp_mtudisc_callbacks, mc, mc_list);
}

/* Subroutine icmp_init - Address 0x0001AA7C */
void icmp_init(void)
{
    icmpreturndatabytes = 8;
    icmpmaskrepl = 0;
    sceKernelMemset(&icmpstat, 0, sizeof(icmpstat));

    sceKernelMemset(&icmpsrc, 0, sizeof(icmpsrc));
    sceKernelMemset(&icmpdst, 0, sizeof(icmpdst));
    sceKernelMemset(&icmpgw, 0, sizeof(icmpgw));
    icmpsrc.sin_len = sizeof(struct sockaddr_in);
    icmpsrc.sin_family = AF_INET;
    icmpdst.sin_len = sizeof(struct sockaddr_in);
    icmpdst.sin_family = AF_INET;
    icmpgw.sin_len = sizeof(struct sockaddr_in);
    icmpgw.sin_family = AF_INET;

    LIST_INIT(&icmp_mtudisc_callbacks);
}

/* Subroutine icmp_mtudisc_timeout - Address 0x0001AB58 */
static void icmp_mtudisc_timeout(struct rtentry *rt, struct rttimer *r __attribute__((unused)))
{
    if (rt == NULL)
        panic();
    if ((rt->rt_flags & (RTF_DYNAMIC | RTF_HOST)) == (RTF_DYNAMIC | RTF_HOST)) {
        rtrequest((s32)RTM_DELETE, (struct sockaddr *)rt_key(rt), rt->rt_gateway, rt_mask(rt), rt->rt_flags, 0);
    } else {
        if ((rt->rt_rmx.rmx_locks & RTV_MTU) == 0) {
            rt->rt_rmx.rmx_mtu = 0;
        }
    }
}

/*
 * Perform rate limit check.
 * Returns 0 if it is okay to send the icmp packet.
 * Returns 1 if the router SHOULD NOT send this icmp packet due to rate
 * limitation.
 *
 * XXX per-destination/type check necessary?
 */
/* Subroutine icmp_ratelimit - Address 0x0001A9F0 */
static s32 icmp_ratelimit(const struct in_addr *dst __attribute__((unused)), const s32 type __attribute__((unused)),
    const s32 code __attribute__((unused)))
{
    /* okay to send */
    return 0;
}
