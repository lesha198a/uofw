/*	$NetBSD: ip_input.c,v 1.114.4.10 2002/11/13 00:34:59 itojun Exp $	*/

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
 *	@(#)ip_input.c	8.2 (Berkeley) 1/4/94
 */

/*
 * This is NetBSD 1.5's sys/netinet/ip_input.c as Sony ships it in pspnet_inet.prx 6.60, changed as follows:
 *  - ip_init() sets the variables again, so that the module can be initialized again, and calls in_init(),
 *  - path MTU discovery is on by default; net.inet.ip.mtudisc creates and destroys the queue of timers,
 *  - no pools, flows, gif, gre, IPsec, packet filters or securelevel,
 *  - net.inet.ip has no gif_ttl and gre_ttl, and returns the statistics.
 */

#include "inet_int.h"

#include "queue.h"
#include "socket.h"
#include "protosw.h"
#include "socketvar.h"
#include "domain.h"
#include "if.h"
#include "route.h"
#include "in.h"
#include "in_var.h"
#include "ip.h"
#include "ip_var.h"
#include "in_pcb.h"
#include "if_dl.h"
#include "ip_icmp.h"
#include "sysctl.h"

#define M_CANFASTFWD 0x0400 /* packet can be fast-forwarded */

#define IPFORWARDING 0 /* don't forward IP packets not for us */
#define IPSENDREDIRECTS 1
#define IPFORWSRCRT 1 /* forward source-routed packets */
#define IPALLOWSRCRT 1 /* allow source-routed packets */
#define IPMTUDISC 1
#define IPMTUDISCTIMEOUT (10 * 60) /* as per RFC 1191 */

/*
 * Note: DIRECTED_BROADCAST is handled this way so that previous
 * configuration using this option will Just Work.
 */
#define IPDIRECTEDBCAST 0
s32 ipforwarding = IPFORWARDING;
s32 ipsendredirects = IPSENDREDIRECTS;
s32 ip_defttl = IPDEFTTL;
s32 ip_forwsrcrt = IPFORWSRCRT;
s32 ip_directedbcast = IPDIRECTEDBCAST;
s32 ip_allowsrcrt = IPALLOWSRCRT;
s32 ip_mtudisc = IPMTUDISC;
u32 ip_mtudisc_timeout = IPMTUDISCTIMEOUT;

struct rttimer_queue *ip_mtudisc_timeout_q = NULL;

extern struct domain inetdomain;
s32 ipqmaxlen = IFQ_MAXLEN;
struct in_ifaddrhead in_ifaddr;
struct in_ifaddrhashhead *in_ifaddrhashtbl;
u32 in_ifaddrhash; /* size of hash table - 1 */
struct ifqueue ipintrq;
struct ipstat ipstat;
u16 ip_id;

struct ipqhead ipq;
s32 ipq_locked;
s32 ip_nfragpackets = 0;
s32 ip_maxfragpackets = 200;

static __inline s32 ipq_lock_try(void)
{
    s32 s;

    s = _sce_pspnet_spllock();
    if (ipq_locked) {
        _sce_pspnet_splunlock(s);
        return 0;
    }
    ipq_locked = 1;
    _sce_pspnet_splunlock(s);
    return 1;
}

static __inline void ipq_unlock(void)
{
    s32 s;

    s = _sce_pspnet_spllock();
    ipq_locked = 0;
    _sce_pspnet_splunlock(s);
}

/*
 * We need to save the IP options in case a protocol wants to respond
 * to an incoming packet over the same route if the packet got here
 * using IP source routing.  This allows connection establishment and
 * maintenance when the remote end is on a network that is not known
 * to us.
 */
s32 ip_nhops = 0;
static struct ip_srcrt {
    struct in_addr dst; /* final destination */
    char nop; /* one NOP to align */
    char srcopt[IPOPT_OFFSET + 1]; /* OPTVAL, OLEN and OFFSET */
    struct in_addr route[MAX_IPOPTLEN / sizeof(struct in_addr)];
} ip_srcrt;

static void save_rte(u8 *, struct in_addr);

struct sockaddr_in ipaddr = { sizeof(ipaddr), AF_INET, 0, { 0 }, { 0 } };
struct route ipforward_rt;

/*
 * IP initialization: fill in IP protocol switch table.
 * All protocols not implemented in kernel go to raw IP protocol handler.
 */
/* Subroutine ip_init - Address 0x00015590 */
void ip_init(void)
{
    struct protosw *pr;
    s32 i;

    in_init();

    anonportmin = IPPORT_ANONMIN;
    ip_forwsrcrt = IPFORWSRCRT;
    ip_directedbcast = IPDIRECTEDBCAST;
    anonportmax = IPPORT_ANONMAX;
    ipforwarding = IPFORWARDING;
    ip_allowsrcrt = IPALLOWSRCRT;
    lowportmax = IPPORT_RESERVEDMAX;
    ip_defttl = IPDEFTTL;
    lowportmin = IPPORT_RESERVEDMIN;
    ipsendredirects = IPSENDREDIRECTS;
    ip_mtudisc = IPMTUDISC;
    ip_mtudisc_timeout = IPMTUDISCTIMEOUT;
    ip_nfragpackets = 0;
    ip_maxfragpackets = 200;
    ip_nhops = 0;
    ip_mtudisc_timeout_q = NULL;
    sceKernelMemset(&ipforward_rt, 0, sizeof(ipforward_rt));
    sceKernelMemset(&ipintrq, 0, sizeof(ipintrq));
    ipq_locked = 0;
    ipqmaxlen = IFQ_MAXLEN;
    sceKernelMemset(&ipstat, 0, sizeof(ipstat));
    sceKernelMemset(&ip_srcrt, 0, sizeof(ip_srcrt));
    in_proto_init();

    pr = pffindproto(PF_INET, IPPROTO_RAW, SOCK_RAW);
    if (pr == 0)
        panic();
    for (i = 0; i < IPPROTO_MAX; i++)
        ip_protox[i] = pr - inetsw;
    for (pr = inetdomain.dom_protosw; pr < inetdomain.dom_protoswNPROTOSW; pr++)
        if (pr->pr_domain->dom_family == PF_INET && pr->pr_protocol && pr->pr_protocol != IPPROTO_RAW)
            ip_protox[pr->pr_protocol] = pr - inetsw;
    LIST_INIT(&ipq);
    ip_id = sceNetGetSystemClockSec() & 0xffff;
    ipintrq.ifq_maxlen = ipqmaxlen;
    TAILQ_INIT(&in_ifaddr);
    in_ifaddrhashtbl = _sce_pspnet_hashinit(IN_IFADDR_HASH_SIZE, &in_ifaddrhash);
    if (ip_mtudisc != 0)
        ip_mtudisc_timeout_q = rt_timer_queue_create(ip_mtudisc_timeout);
}

/*
 * IP software interrupt routine
 */
/* Subroutine ipintr - Address 0x00017560 */
void ipintr(void)
{
    s32 s;
    struct mbuf *m;

    while (1) {
        s = _sce_pspnet_spllock();
        IF_DEQUEUE(&ipintrq, m);
        _sce_pspnet_splunlock(s);
        if (m == 0)
            return;
        ip_input(m);
    }
}

/*
 * Ip input routine.  Checksum and byte swap header.  If fragmented
 * try to reassemble.  Process options.  Pass to next level.
 */
/* Subroutine ip_input - Address 0x00015808 */
void ip_input(struct mbuf *m)
{
    struct ip *ip = NULL;
    struct ipq *fp;
    struct in_ifaddr *ia;
    struct ifaddr *ifa;
    struct ipqent *ipqe;
    s32 hlen = 0, mff, len;
    s32 downmatch;

    /*
     * If no IP addresses have been set yet but the interfaces
     * are receiving, can't do anything with incoming packets yet.
     */
    if (in_ifaddr.tqh_first == 0)
        goto bad;
    ipstat.ips_total++;
    if (m->m_len < (s32)sizeof(struct ip) && (m = sceNetMPullup(m, sizeof(struct ip))) == 0) {
        ipstat.ips_toosmall++;
        return;
    }
    ip = mtod(m, struct ip *);
    if (ip->ip_v != IPVERSION) {
        ipstat.ips_badvers++;
        goto bad;
    }
    hlen = ip->ip_hl << 2;
    if (hlen < (s32)sizeof(struct ip)) { /* minimum header length */
        ipstat.ips_badhlen++;
        goto bad;
    }
    if (hlen > m->m_len) {
        if ((m = sceNetMPullup(m, hlen)) == 0) {
            ipstat.ips_badhlen++;
            return;
        }
        ip = mtod(m, struct ip *);
    }

    /*
     * RFC1122: packets with a multicast source address are
     * not allowed.
     */
    if (IN_MULTICAST(ip->ip_src.s_addr)) {
        /* XXX stat */
        goto bad;
    }

    if (in_cksum(m, hlen) != 0) {
        ipstat.ips_badsum++;
        goto bad;
    }

    /*
     * Convert fields to host representation.
     */
    NTOHS(ip->ip_len);
    NTOHS(ip->ip_off);
    len = ip->ip_len;

    /*
     * Check for additional length bogosity
     */
    if (len < hlen) {
        ipstat.ips_badlen++;
        goto bad;
    }

    /*
     * Check that the amount of data in the buffers
     * is as at least much as the IP header would have us expect.
     * Trim mbufs if longer than we expect.
     * Drop packet if shorter than we expect.
     */
    if (m->m_pkthdr.len < len) {
        ipstat.ips_tooshort++;
        goto bad;
    }
    if (m->m_pkthdr.len > len) {
        if (m->m_len == m->m_pkthdr.len) {
            m->m_len = len;
            m->m_pkthdr.len = len;
        } else
            sceNetMAdj(m, len - m->m_pkthdr.len);
    }

    /*
     * Assume that we can create a fast-forward IP flow entry
     * based on this packet.
     */
    m->m_flags |= M_CANFASTFWD;

    /*
     * Process options and, if not destined for us,
     * ship it on.  ip_dooptions returns 1 when an
     * error was detected (causing an icmp message
     * to be sent and the original packet to be freed).
     */
    ip_nhops = 0; /* for source routed packets */
    if (hlen > (s32)sizeof(struct ip) && ip_dooptions(m))
        return;

    /*
     * Check our list of addresses, to see if the packet is for us.
     *
     * Traditional 4.4BSD did not consult IFF_UP at all.
     * The behavior here is to treat addresses on !IFF_UP interface
     * as not mine.
     */
    downmatch = 0;
    for (ia = IN_IFADDR_HASH(ip->ip_dst.s_addr).lh_first; ia != NULL; ia = ia->ia_hash.le_next) {
        if (in_hosteq(ia->ia_addr.sin_addr, ip->ip_dst)) {
            if ((ia->ia_ifp->if_flags & IFF_UP) != 0)
                break;
            else
                downmatch++;
        }
    }
    if (ia != NULL)
        goto ours;
    if (((struct ifnet *)m->m_pkthdr.rcvif)->if_flags & IFF_BROADCAST) {
        for (ifa = ((struct ifnet *)m->m_pkthdr.rcvif)->if_addrlist.tqh_first; ifa != NULL;
            ifa = ifa->ifa_list.tqe_next) {
            if (ifa->ifa_addr->sa_family != AF_INET)
                continue;
            ia = ifatoia(ifa);
            if (in_hosteq(ip->ip_dst, ia->ia_broadaddr.sin_addr) || in_hosteq(ip->ip_dst, ia->ia_netbroadcast) ||
                /*
                 * Look for all-0's host part (old broadcast addr),
                 * either for subnet or net.
                 */
                ip->ip_dst.s_addr == ia->ia_subnet || ip->ip_dst.s_addr == ia->ia_net)
                goto ours;
            /*
             * An interface with IP address zero accepts
             * all packets that arrive on that interface.
             */
            if (in_nullhost(ia->ia_addr.sin_addr))
                goto ours;
        }
    }
    if (IN_MULTICAST(ip->ip_dst.s_addr)) {
        struct in_multi *inm;
        /*
         * See if we belong to the destination multicast group on the
         * arrival interface.
         */
        IN_LOOKUP_MULTI(ip->ip_dst, (struct ifnet *)m->m_pkthdr.rcvif, inm);
        if (inm == NULL) {
            ipstat.ips_cantforward++;
            sceNetMFreem(m);
            return;
        }
        goto ours;
    }
    if (ip->ip_dst.s_addr == INADDR_BROADCAST || in_nullhost(ip->ip_dst))
        goto ours;

    /*
     * Not for us; forward if possible and desirable.
     */
    if (ipforwarding == 0) {
        ipstat.ips_cantforward++;
        sceNetMFreem(m);
    } else {
        /*
         * If ip_dst matched any of my address on !IFF_UP interface,
         * and there's no IFF_UP interface that matches ip_dst,
         * send icmp unreach.  Forwarding it will result in in-kernel
         * forwarding loop till TTL goes to 0.
         */
        if (downmatch) {
            icmp_error(m, ICMP_UNREACH, ICMP_UNREACH_HOST, 0, 0);
            ipstat.ips_cantforward++;
            return;
        }

        ip_forward(m, 0);
    }
    return;

ours:
    /*
     * If offset or IP_MF are set, must reassemble.
     * Otherwise, nothing need be done.
     * (We could look in the reassembly queue to see
     * if the packet was previously fragmented,
     * but it's not worth the time; just let them time out.)
     */
    if (ip->ip_off & ~(IP_DF | IP_RF)) {
        /*
         * Look for queue of fragments
         * of this datagram.
         */
        ipq_lock_try();
        for (fp = ipq.lh_first; fp != NULL; fp = fp->ipq_q.le_next)
            if (ip->ip_id == fp->ipq_id && in_hosteq(ip->ip_src, fp->ipq_src) && in_hosteq(ip->ip_dst, fp->ipq_dst)
                && ip->ip_p == fp->ipq_p)
                goto found;
        fp = 0;
found:

        /*
         * Adjust ip_len to not reflect header,
         * set ipqe_mff if more fragments are expected,
         * convert offset of this to bytes.
         */
        ip->ip_len -= hlen;
        mff = (ip->ip_off & IP_MF) != 0;
        if (mff) {
            /*
             * Make sure that fragments have a data length
             * that's a non-zero multiple of 8 bytes.
             */
            if (ip->ip_len == 0 || (ip->ip_len & 0x7) != 0) {
                ipstat.ips_badfrags++;
                ipq_unlock();
                goto bad;
            }
        }
        ip->ip_off <<= 3;

        /*
         * If datagram marked as having more fragments
         * or if this is not the first fragment,
         * attempt reassembly; if it succeeds, proceed.
         */
        if (mff || ip->ip_off) {
            ipstat.ips_fragments++;
            ipqe = sceNetMallocInternal(sizeof(struct ipqent));
            if (ipqe == NULL) {
                ipstat.ips_rcvmemdrop++;
                ipq_unlock();
                goto bad;
            }
            ipqe->ipqe_mff = mff;
            ipqe->ipqe_m = m;
            ipqe->ipqe_ip = ip;
            m = ip_reass(ipqe, fp);
            if (m == 0) {
                ipq_unlock();
                return;
            }
            ipstat.ips_reassembled++;
            ip = mtod(m, struct ip *);
            hlen = ip->ip_hl << 2;
            ip->ip_len += hlen;
        } else if (fp)
            ip_freef(fp);
        ipq_unlock();
    }

    /*
     * Switch out to protocol's input routine.
     */
    ipstat.ips_delivered++;
    {
        s32 off = hlen, nh = ip->ip_p;

        (*inetsw[ip_protox[nh]].pr_input)(m, off, nh);
        return;
    }
bad:
    sceNetMFreem(m);
}

/*
 * Take incoming datagram fragment and try to
 * reassemble it into whole datagram.  If a chain for
 * reassembly of this datagram already exists, then it
 * is given as fp; otherwise have to make a chain.
 */
/* Subroutine ip_reass - Address 0x00016064 */
struct mbuf *ip_reass(struct ipqent *ipqe, struct ipq *fp)
{
    struct mbuf *m = ipqe->ipqe_m;
    struct ipqent *nq, *p, *q;
    struct ip *ip;
    struct mbuf *t;
    s32 hlen = ipqe->ipqe_ip->ip_hl << 2;
    s32 i, next;

    /*
     * Presence of header sizes in mbufs
     * would confuse code below.
     */
    m->m_data += hlen;
    m->m_len -= hlen;

    /*
     * If first fragment to arrive, create a reassembly queue.
     */
    if (fp == 0) {
        /*
         * Enforce upper bound on number of fragmented packets
         * for which we attempt reassembly;
         * If maxfrag is 0, never accept fragments.
         * If maxfrag is -1, accept all fragments without limitation.
         */
        if (ip_maxfragpackets >= 0 && ip_nfragpackets >= ip_maxfragpackets)
            goto dropfrag;
        ip_nfragpackets++;
        fp = sceNetMallocInternal(sizeof(struct ipq));
        if (fp == NULL)
            goto dropfrag;
        LIST_INSERT_HEAD(&ipq, fp, ipq_q);
        fp->ipq_ttl = IPFRAGTTL;
        fp->ipq_p = ipqe->ipqe_ip->ip_p;
        fp->ipq_id = ipqe->ipqe_ip->ip_id;
        LIST_INIT(&fp->ipq_fragq);
        fp->ipq_src = ipqe->ipqe_ip->ip_src;
        fp->ipq_dst = ipqe->ipqe_ip->ip_dst;
        p = NULL;
        goto insert;
    }

    /*
     * Find a segment which begins after this one does.
     */
    for (p = NULL, q = fp->ipq_fragq.lh_first; q != NULL; p = q, q = q->ipqe_q.le_next)
        if (q->ipqe_ip->ip_off > ipqe->ipqe_ip->ip_off)
            break;

    /*
     * If there is a preceding segment, it may provide some of
     * our data already.  If so, drop the data from the incoming
     * segment.  If it provides all of our data, drop us.
     */
    if (p != NULL) {
        i = p->ipqe_ip->ip_off + p->ipqe_ip->ip_len - ipqe->ipqe_ip->ip_off;
        if (i > 0) {
            if (i >= ipqe->ipqe_ip->ip_len)
                goto dropfrag;
            sceNetMAdj(ipqe->ipqe_m, i);
            ipqe->ipqe_ip->ip_off += i;
            ipqe->ipqe_ip->ip_len -= i;
        }
    }

    /*
     * While we overlap succeeding segments trim them or,
     * if they are completely covered, dequeue them.
     */
    for (; q != NULL && ipqe->ipqe_ip->ip_off + ipqe->ipqe_ip->ip_len > q->ipqe_ip->ip_off; q = nq) {
        i = (ipqe->ipqe_ip->ip_off + ipqe->ipqe_ip->ip_len) - q->ipqe_ip->ip_off;
        if (i < q->ipqe_ip->ip_len) {
            q->ipqe_ip->ip_len -= i;
            q->ipqe_ip->ip_off += i;
            sceNetMAdj(q->ipqe_m, i);
            break;
        }
        nq = q->ipqe_q.le_next;
        sceNetMFreem(q->ipqe_m);
        LIST_REMOVE(q, ipqe_q);
        sceNetFreeInternal(q);
    }

insert:
    /*
     * Stick new segment in its place;
     * check for complete reassembly.
     */
    if (p == NULL) {
        LIST_INSERT_HEAD(&fp->ipq_fragq, ipqe, ipqe_q);
    } else {
        LIST_INSERT_AFTER(p, ipqe, ipqe_q);
    }
    next = 0;
    for (p = NULL, q = fp->ipq_fragq.lh_first; q != NULL; p = q, q = q->ipqe_q.le_next) {
        if (q->ipqe_ip->ip_off != next)
            return 0;
        next += q->ipqe_ip->ip_len;
    }
    if (p->ipqe_mff)
        return 0;

    /*
     * Reassembly is complete.  Check for a bogus message size and
     * concatenate fragments.
     */
    q = fp->ipq_fragq.lh_first;
    ip = q->ipqe_ip;
    if ((next + (ip->ip_hl << 2)) > IP_MAXPACKET) {
        ipstat.ips_toolong++;
        ip_freef(fp);
        return 0;
    }
    m = q->ipqe_m;
    t = m->m_next;
    m->m_next = 0;
    sceNetMCat(m, t);
    nq = q->ipqe_q.le_next;
    sceNetFreeInternal(q);
    for (q = nq; q != NULL; q = nq) {
        t = q->ipqe_m;
        nq = q->ipqe_q.le_next;
        sceNetFreeInternal(q);
        sceNetMCat(m, t);
    }

    /*
     * Create header for new ip packet by
     * modifying header of first packet;
     * dequeue and discard fragment reassembly header.
     * Make header visible.
     */
    ip->ip_len = next;
    ip->ip_src = fp->ipq_src;
    ip->ip_dst = fp->ipq_dst;
    LIST_REMOVE(fp, ipq_q);
    sceNetFreeInternal(fp);
    ip_nfragpackets--;
    m->m_len += (ip->ip_hl << 2);
    m->m_data -= (ip->ip_hl << 2);
    /* some debugging cruft by sklower, below, will go away soon */
    if (m->m_flags & M_PKTHDR) { /* XXX this should be done elsewhere */
        s32 plen = 0;
        for (t = m; t; t = t->m_next)
            plen += t->m_len;
        m->m_pkthdr.len = plen;
    }
    return m;

dropfrag:
    ipstat.ips_fragdropped++;
    sceNetMFreem(m);
    sceNetFreeInternal(ipqe);
    return 0;
}

/*
 * Free a fragment reassembly header and all
 * associated datagrams.
 */
/* Subroutine ip_freef - Address 0x000165F0 */
void ip_freef(struct ipq *fp)
{
    struct ipqent *q, *p;

    for (q = fp->ipq_fragq.lh_first; q != NULL; q = p) {
        p = q->ipqe_q.le_next;
        sceNetMFreem(q->ipqe_m);
        LIST_REMOVE(q, ipqe_q);
        sceNetFreeInternal(q);
    }
    LIST_REMOVE(fp, ipq_q);
    sceNetFreeInternal(fp);
    ip_nfragpackets--;
}

/*
 * IP timer processing;
 * if a timer expires on a reassembly
 * queue, discard it.
 */
/* Subroutine ip_slowtimo - Address 0x000175E8 */
void ip_slowtimo(void)
{
    struct ipq *fp, *nfp;
    s32 s = _sce_pspnet_spllock();

    ipq_lock_try();
    for (fp = ipq.lh_first; fp != NULL; fp = nfp) {
        nfp = fp->ipq_q.le_next;
        if (--fp->ipq_ttl == 0) {
            ipstat.ips_fragtimeout++;
            ip_freef(fp);
        }
    }
    /*
     * If we are over the maximum number of fragments
     * (due to the limit being lowered), drain off
     * enough to get down to the new limit.
     */
    if (ip_maxfragpackets >= 0) {
        while (ip_nfragpackets > ip_maxfragpackets && ipq.lh_first)
            ip_freef(ipq.lh_first);
    }
    ipq_unlock();
    _sce_pspnet_splunlock(s);
}

/*
 * Drain off all datagram fragments.
 */
/* Subroutine ip_drain - Address 0x0001772C */
void ip_drain(void)
{
    /*
     * We may be called from a device's interrupt context.  If
     * the ipq is already busy, just bail out now.
     */
    if (ipq_lock_try() == 0)
        return;

    while (ipq.lh_first != NULL) {
        ipstat.ips_fragdropped++;
        ip_freef(ipq.lh_first);
    }

    ipq_unlock();
}

/*
 * Do option processing on a datagram,
 * possibly discarding it if bad options are encountered,
 * or forwarding it if source-routed.
 * Returns 1 if packet has been forwarded/freed,
 * 0 if the packet should be processed further.
 */
/* Subroutine ip_dooptions - Address 0x00016694 */
s32 ip_dooptions(struct mbuf *m)
{
    struct ip *ip = mtod(m, struct ip *);
    u8 *cp, *cp0;
    struct ip_timestamp *ipt;
    struct in_ifaddr *ia;
    s32 opt, optlen, cnt, off, code, type = ICMP_PARAMPROB, forward = 0;
    struct in_addr dst;
    u32 ntime;

    dst = ip->ip_dst;
    cp = (u8 *)(ip + 1);
    cnt = (ip->ip_hl << 2) - sizeof(struct ip);
    for (; cnt > 0; cnt -= optlen, cp += optlen) {
        opt = cp[IPOPT_OPTVAL];
        if (opt == IPOPT_EOL)
            break;
        if (opt == IPOPT_NOP)
            optlen = 1;
        else {
            if (cnt < (s32)(IPOPT_OLEN + sizeof(*cp))) {
                code = &cp[IPOPT_OLEN] - (u8 *)ip;
                goto bad;
            }
            optlen = cp[IPOPT_OLEN];
            if (optlen < (s32)(IPOPT_OLEN + sizeof(*cp)) || optlen > cnt) {
                code = &cp[IPOPT_OLEN] - (u8 *)ip;
                goto bad;
            }
        }
        switch (opt) {
        default:
            break;

        /*
         * Source routing with record.
         * Find interface with current destination address.
         * If none on this machine then drop if strictly routed,
         * or do nothing if loosely routed.
         * Record interface address and bring up next address
         * component.  If strictly routed make sure next
         * address is on directly accessible net.
         */
        case IPOPT_LSRR:
        case IPOPT_SSRR:
            if (ip_allowsrcrt == 0) {
                type = ICMP_UNREACH;
                code = ICMP_UNREACH_NET_PROHIB;
                goto bad;
            }
            if (optlen < (s32)(IPOPT_OFFSET + sizeof(*cp))) {
                code = &cp[IPOPT_OLEN] - (u8 *)ip;
                goto bad;
            }
            if ((off = cp[IPOPT_OFFSET]) < IPOPT_MINOFF) {
                code = &cp[IPOPT_OFFSET] - (u8 *)ip;
                goto bad;
            }
            ipaddr.sin_addr = ip->ip_dst;
            ia = ifatoia(ifa_ifwithaddr(sintosa(&ipaddr)));
            if (ia == 0) {
                if (opt == IPOPT_SSRR) {
                    type = ICMP_UNREACH;
                    code = ICMP_UNREACH_SRCFAIL;
                    goto bad;
                }
                /*
                 * Loose routing, and not at next destination
                 * yet; nothing to do except forward.
                 */
                break;
            }
            off--; /* 0 origin */
            if ((s32)(off + sizeof(struct in_addr)) > optlen) {
                /*
                 * End of source route.  Should be for us.
                 */
                save_rte(cp, ip->ip_src);
                break;
            }
            /*
             * locate outgoing interface
             */
            sceNetBcopy((cp + off), (char *)&ipaddr.sin_addr, sizeof(ipaddr.sin_addr));
            if (opt == IPOPT_SSRR)
                ia = ifatoia(ifa_ifwithaddr(sintosa(&ipaddr)));
            else
                ia = ip_rtaddr(ipaddr.sin_addr);
            if (ia == 0) {
                type = ICMP_UNREACH;
                code = ICMP_UNREACH_SRCFAIL;
                goto bad;
            }
            ip->ip_dst = ipaddr.sin_addr;
            sceNetBcopy((char *)&ia->ia_addr.sin_addr, (char *)(cp + off), sizeof(struct in_addr));
            cp[IPOPT_OFFSET] += sizeof(struct in_addr);
            /*
             * Let ip_intr's mcast routing check handle mcast pkts
             */
            forward = !IN_MULTICAST(ip->ip_dst.s_addr);
            break;

        case IPOPT_RR:
            if (optlen < (s32)(IPOPT_OFFSET + sizeof(*cp))) {
                code = &cp[IPOPT_OLEN] - (u8 *)ip;
                goto bad;
            }
            if ((off = cp[IPOPT_OFFSET]) < IPOPT_MINOFF) {
                code = &cp[IPOPT_OFFSET] - (u8 *)ip;
                goto bad;
            }
            /*
             * If no space remains, ignore.
             */
            off--; /* 0 origin */
            if ((s32)(off + sizeof(struct in_addr)) > optlen)
                break;
            sceNetBcopy((&ip->ip_dst), (char *)&ipaddr.sin_addr, sizeof(ipaddr.sin_addr));
            /*
             * locate outgoing interface; if we're the destination,
             * use the incoming interface (should be same).
             */
            if ((ia = ifatoia(ifa_ifwithaddr(sintosa(&ipaddr)))) == NULL && (ia = ip_rtaddr(ipaddr.sin_addr)) == NULL) {
                type = ICMP_UNREACH;
                code = ICMP_UNREACH_HOST;
                goto bad;
            }
            sceNetBcopy((char *)&ia->ia_addr.sin_addr, (char *)(cp + off), sizeof(struct in_addr));
            cp[IPOPT_OFFSET] += sizeof(struct in_addr);
            break;

        case IPOPT_TS:
            code = cp - (u8 *)ip;
            ipt = (struct ip_timestamp *)cp;
            if (ipt->ipt_len < 4 || ipt->ipt_len > 40) {
                code = (u8 *)&ipt->ipt_len - (u8 *)ip;
                goto bad;
            }
            if (ipt->ipt_ptr < 5) {
                code = (u8 *)&ipt->ipt_ptr - (u8 *)ip;
                goto bad;
            }
            if (ipt->ipt_ptr > ipt->ipt_len - sizeof(s32)) {
                if (++ipt->ipt_oflw == 0) {
                    code = (u8 *)&ipt->ipt_ptr - (u8 *)ip;
                    goto bad;
                }
                break;
            }
            cp0 = (cp + ipt->ipt_ptr - 1);
            switch (ipt->ipt_flg) {
            case IPOPT_TS_TSONLY:
                break;

            case IPOPT_TS_TSANDADDR:
                if (ipt->ipt_ptr - 1 + sizeof(u32) + sizeof(struct in_addr) > ipt->ipt_len) {
                    code = (u8 *)&ipt->ipt_ptr - (u8 *)ip;
                    goto bad;
                }
                ipaddr.sin_addr = dst;
                ia = ifatoia(ifaof_ifpforaddr(sintosa(&ipaddr), (struct ifnet *)m->m_pkthdr.rcvif));
                if (ia == 0)
                    continue;
                sceNetBcopy(&ia->ia_addr.sin_addr, cp0, sizeof(struct in_addr));
                ipt->ipt_ptr += sizeof(struct in_addr);
                break;

            case IPOPT_TS_PRESPEC:
                if (ipt->ipt_ptr - 1 + sizeof(u32) + sizeof(struct in_addr) > ipt->ipt_len) {
                    code = (u8 *)&ipt->ipt_ptr - (u8 *)ip;
                    goto bad;
                }
                sceNetBcopy(cp0, &ipaddr.sin_addr, sizeof(struct in_addr));
                if (ifatoia(ifa_ifwithaddr(sintosa(&ipaddr))) == NULL)
                    continue;
                ipt->ipt_ptr += sizeof(struct in_addr);
                break;

            default:
                /* XXX can't take &ipt->ipt_flg */
                code = (u8 *)&ipt->ipt_ptr - (u8 *)ip + 1;
                goto bad;
            }
            ntime = iptime();
            cp0 = (u8 *)&ntime; /* XXX grumble, GCC... */
            sceNetBcopy(cp0, cp + ipt->ipt_ptr - 1, sizeof(u32));
            ipt->ipt_ptr += sizeof(u32);
        }
    }
    if (forward) {
        if (ip_forwsrcrt == 0) {
            type = ICMP_UNREACH;
            code = ICMP_UNREACH_SRCFAIL;
            goto bad;
        }
        ip_forward(m, 1);
        return 1;
    }
    return 0;
bad:
    icmp_error(m, type, code, 0, 0);
    ipstat.ips_badoptions++;
    return 1;
}

/*
 * Given address of next destination (final or next hop),
 * return internet address info of interface to be used to get there.
 */
/* Subroutine ip_rtaddr - Address 0x00016B7C */
struct in_ifaddr *ip_rtaddr(struct in_addr dst)
{
    struct sockaddr_in *sin;

    sin = satosin(&ipforward_rt.ro_dst);

    if (ipforward_rt.ro_rt == 0 || !in_hosteq(dst, sin->sin_addr)) {
        if (ipforward_rt.ro_rt) {
            RTFREE(ipforward_rt.ro_rt);
            ipforward_rt.ro_rt = 0;
        }
        sin->sin_family = AF_INET;
        sin->sin_len = sizeof(*sin);
        sin->sin_addr = dst;

        rtalloc(&ipforward_rt);
    }
    if (ipforward_rt.ro_rt == 0)
        return (struct in_ifaddr *)0;
    return ifatoia(ipforward_rt.ro_rt->rt_ifa);
}

/*
 * Save incoming source route for use in replies,
 * to be picked up later by ip_srcroute if the receiver is interested.
 */
/* Subroutine save_rte - Address 0x00016C30 */
static void save_rte(u8 *option, struct in_addr dst)
{
    u32 olen;

    olen = option[IPOPT_OLEN];
    if (olen > sizeof(ip_srcrt) - (1 + sizeof(dst)))
        return;
    sceNetBcopy(option, ip_srcrt.srcopt, olen);
    ip_nhops = (olen - IPOPT_OFFSET - 1) / sizeof(struct in_addr);
    ip_srcrt.dst = dst;
}

/*
 * Retrieve incoming source route for use in replies,
 * in the same form used by setsockopt.
 * The first hop is placed before the options, will be removed later.
 */
/* Subroutine ip_srcroute - Address 0x000177D4 */
struct mbuf *ip_srcroute(void)
{
    struct in_addr *p, *q;
    struct mbuf *m;

    if (ip_nhops == 0)
        return (struct mbuf *)0;
    m = sceNetMGet(M_DONTWAIT, MT_SOOPTS);
    if (m == 0)
        return (struct mbuf *)0;

#define OPTSIZ (sizeof(ip_srcrt.nop) + sizeof(ip_srcrt.srcopt))

    /* length is (nhops+1)*sizeof(addr) + sizeof(nop + srcrt header) */
    m->m_len = ip_nhops * sizeof(struct in_addr) + sizeof(struct in_addr) + OPTSIZ;

    /*
     * First save first hop for return route
     */
    p = &ip_srcrt.route[ip_nhops - 1];
    *(mtod(m, struct in_addr *)) = *p--;

    /*
     * Copy option fields and padding (nop) to mbuf.
     */
    ip_srcrt.nop = IPOPT_NOP;
    ip_srcrt.srcopt[IPOPT_OFFSET] = IPOPT_MINOFF;
    sceNetBcopy((char *)&ip_srcrt.nop, mtod(m, char *) + sizeof(struct in_addr), OPTSIZ);
    q = (struct in_addr *)(mtod(m, char *) + sizeof(struct in_addr) + OPTSIZ);
#undef OPTSIZ
    /*
     * Record return path as an IP source route,
     * reversing the path (pointers are now aligned).
     */
    while (p >= ip_srcrt.route) {
        *q++ = *p--;
    }
    /*
     * Last hop goes to final destination.
     */
    *q = ip_srcrt.dst;
    return m;
}

/*
 * Strip out IP options, at higher
 * level protocol in the kernel.
 * Second argument is buffer to which options
 * will be moved, and return value is their length.
 * XXX should be deleted; last arg currently ignored.
 */
/* Subroutine ip_stripoptions - Address 0x000178DC */
void ip_stripoptions(struct mbuf *m, struct mbuf *mopt __attribute__((unused)))
{
    s32 i;
    struct ip *ip = mtod(m, struct ip *);
    char *opts;
    s32 olen;

    olen = (ip->ip_hl << 2) - sizeof(struct ip);
    opts = (char *)(ip + 1);
    i = m->m_len - (sizeof(struct ip) + olen);
    sceNetBcopy(opts + olen, opts, (u32)i);
    m->m_len -= olen;
    if (m->m_flags & M_PKTHDR)
        m->m_pkthdr.len -= olen;
    ip->ip_len -= olen;
    ip->ip_hl = sizeof(struct ip) >> 2;
}

s32 inetctlerrmap[PRC_NCMDS] = { 0, 0, 0, 0, 0, EMSGSIZE, EHOSTDOWN, EHOSTUNREACH, EHOSTUNREACH, EHOSTUNREACH,
    ECONNREFUSED, ECONNREFUSED, EMSGSIZE, EHOSTUNREACH, 0, 0, 0, 0, 0, 0, ENOPROTOOPT };

/*
 * Forward a packet.  If some error occurs return the sender
 * an icmp packet.  Note we can't always generate a meaningful
 * icmp message because icmp doesn't have a large enough repertoire
 * of codes and types.
 *
 * If not forwarding, just drop the packet.  This could be confusing
 * if ipforwarding was zero but some routing protocol was advancing
 * us as a gateway to somewhere.  However, we must let the routing
 * protocol deal with that.
 *
 * The srcrt parameter indicates whether the packet is being forwarded
 * via a source route.
 */
/* Subroutine ip_forward - Address 0x00016CA0 */
void ip_forward(struct mbuf *m, s32 srcrt)
{
    struct ip *ip = mtod(m, struct ip *);
    struct sockaddr_in *sin;
    struct rtentry *rt;
    s32 error, type = 0, code = 0;
    struct mbuf *mcopy;
    u32 dest;
    struct ifnet *destifp;

    dest = 0;
    if (m->m_flags & (M_BCAST | M_MCAST) || in_canforward(ip->ip_dst) == 0) {
        ipstat.ips_cantforward++;
        sceNetMFreem(m);
        return;
    }
    if (ip->ip_ttl <= IPTTLDEC) {
        icmp_error(m, ICMP_TIMXCEED, ICMP_TIMXCEED_INTRANS, dest, 0);
        return;
    }
    ip->ip_ttl -= IPTTLDEC;

    sin = satosin(&ipforward_rt.ro_dst);
    if ((rt = ipforward_rt.ro_rt) == 0 || !in_hosteq(ip->ip_dst, sin->sin_addr)) {
        if (ipforward_rt.ro_rt) {
            RTFREE(ipforward_rt.ro_rt);
            ipforward_rt.ro_rt = 0;
        }
        sin->sin_family = AF_INET;
        sin->sin_len = sizeof(struct sockaddr_in);
        sin->sin_addr = ip->ip_dst;

        rtalloc(&ipforward_rt);
        if (ipforward_rt.ro_rt == 0) {
            icmp_error(m, ICMP_UNREACH, ICMP_UNREACH_HOST, dest, 0);
            return;
        }
        rt = ipforward_rt.ro_rt;
    }

    /*
     * Save at most 68 bytes of the packet in case
     * we need to generate an ICMP message to the src.
     * Pullup to avoid sharing mbuf cluster between m and mcopy.
     */
    mcopy = sceNetMCopym(m, 0, imin((s32)ip->ip_len, 68), M_DONTWAIT);
    if (mcopy)
        mcopy = sceNetMPullup(mcopy, ip->ip_hl << 2);

    /*
     * If forwarding packet using same interface that it came in on,
     * perhaps should send a redirect to sender to shortcut a hop.
     * Only send redirect if source is sending directly to us,
     * and if packet was not source routed (or has any options).
     * Also, don't send redirect if forwarding using a default route
     * or a route modified by a redirect.
     */
    if (rt->rt_ifp == (struct ifnet *)m->m_pkthdr.rcvif && (rt->rt_flags & (RTF_DYNAMIC | RTF_MODIFIED)) == 0
        && !in_nullhost(satosin(rt_key(rt))->sin_addr) && ipsendredirects && !srcrt) {
        if (rt->rt_ifa && (ip->ip_src.s_addr & ifatoia(rt->rt_ifa)->ia_subnetmask) == ifatoia(rt->rt_ifa)->ia_subnet) {
            if (rt->rt_flags & RTF_GATEWAY)
                dest = satosin(rt->rt_gateway)->sin_addr.s_addr;
            else
                dest = ip->ip_dst.s_addr;
            /*
             * Router requirements says to only send host
             * redirects.
             */
            type = ICMP_REDIRECT;
            code = ICMP_REDIRECT_HOST;
        }
    }

    error = ip_output(
        m, (struct mbuf *)0, &ipforward_rt, (IP_FORWARDING | (ip_directedbcast ? IP_ALLOWBROADCAST : 0)), 0);
    if (error)
        ipstat.ips_cantforward++;
    else {
        ipstat.ips_forward++;
        if (type)
            ipstat.ips_redirectsent++;
        else {
            if (mcopy) {
                sceNetMFreem(mcopy);
            }
            return;
        }
    }
    if (mcopy == NULL)
        return;
    destifp = NULL;

    switch (error) {
    case 0: /* forwarded, but need redirect */
        /* type, code set above */
        break;

    case ENETUNREACH: /* shouldn't happen, checked above */
    case EHOSTUNREACH:
    case ENETDOWN:
    case EHOSTDOWN:
    default:
        type = ICMP_UNREACH;
        code = ICMP_UNREACH_HOST;
        break;

    case EMSGSIZE:
        type = ICMP_UNREACH;
        code = ICMP_UNREACH_NEEDFRAG;
        if (ipforward_rt.ro_rt)
            destifp = ipforward_rt.ro_rt->rt_ifp;
        ipstat.ips_cantfrag++;
        break;

    case ENOBUFS:
        type = ICMP_SOURCEQUENCH;
        code = 0;
        break;
    }
    icmp_error(mcopy, type, code, dest, destifp);
}

/* Subroutine ip_savecontrol - Address 0x00017088 */
void ip_savecontrol(struct inpcb *inp, struct mbuf **mp, struct ip *ip, struct mbuf *m)
{
    if (inp->inp_socket->so_options & SO_TIMESTAMP) {
        struct timeval tv;

        _sce_pspnet_microtime(&tv);
        *mp = sbcreatecontrol((char *)&tv, sizeof(tv), SCM_TIMESTAMP, SOL_SOCKET);
        if (*mp)
            mp = &(*mp)->m_next;
    }
    if (inp->inp_flags & INP_RECVDSTADDR) {
        *mp = sbcreatecontrol((char *)&ip->ip_dst, sizeof(struct in_addr), IP_RECVDSTADDR, IPPROTO_IP);
        if (*mp)
            mp = &(*mp)->m_next;
    }
    if (inp->inp_flags & INP_RECVIF) {
        struct sockaddr_dl sdl;

        sdl.sdl_len = offsetof(struct sockaddr_dl, sdl_data[0]);
        sdl.sdl_family = AF_LINK;
        sdl.sdl_index = m->m_pkthdr.rcvif ? ((struct ifnet *)m->m_pkthdr.rcvif)->if_index : 0;
        sdl.sdl_nlen = sdl.sdl_alen = sdl.sdl_slen = 0;
        *mp = sbcreatecontrol((char *)&sdl, sdl.sdl_len, IP_RECVIF, IPPROTO_IP);
        if (*mp)
            mp = &(*mp)->m_next;
    }
}

/* Subroutine ip_sysctl - Address 0x00017194 */
s32 ip_sysctl(s32 *name, u32 namelen, void *oldp, u32 *oldlenp, void *newp, u32 newlen)
{
    extern s32 subnetsarelocal, hostzeroisbroadcast;

    s32 error, old;

    /* All sysctl names at this level are terminal. */
    if (namelen != 1)
        return ENOTDIR;

    switch (name[0]) {
    case IPCTL_FORWARDING:
        return sysctl_int(oldp, oldlenp, newp, newlen, &ipforwarding);
    case IPCTL_SENDREDIRECTS:
        return sysctl_int(oldp, oldlenp, newp, newlen, &ipsendredirects);
    case IPCTL_DEFTTL:
        return sysctl_int(oldp, oldlenp, newp, newlen, &ip_defttl);
    case IPCTL_FORWSRCRT:
        return sysctl_int(oldp, oldlenp, newp, newlen, &ip_forwsrcrt);
    case IPCTL_DIRECTEDBCAST:
        return sysctl_int(oldp, oldlenp, newp, newlen, &ip_directedbcast);
    case IPCTL_ALLOWSRCRT:
        return sysctl_int(oldp, oldlenp, newp, newlen, &ip_allowsrcrt);
    case IPCTL_SUBNETSARELOCAL:
        return sysctl_int(oldp, oldlenp, newp, newlen, &subnetsarelocal);
    case IPCTL_MTUDISC:
        error = sysctl_int(oldp, oldlenp, newp, newlen, &ip_mtudisc);
        if (ip_mtudisc != 0 && ip_mtudisc_timeout_q == NULL) {
            ip_mtudisc_timeout_q = rt_timer_queue_create(ip_mtudisc_timeout);
        } else if (ip_mtudisc == 0 && ip_mtudisc_timeout_q != NULL) {
            rt_timer_queue_destroy(ip_mtudisc_timeout_q, 1);
            ip_mtudisc_timeout_q = NULL;
        }
        return error;
    case IPCTL_ANONPORTMIN:
        old = anonportmin;
        error = sysctl_int(oldp, oldlenp, newp, newlen, &anonportmin);
        if (anonportmin >= anonportmax || anonportmin < 0 || anonportmin > 65535 || anonportmin < IPPORT_RESERVED) {
            anonportmin = old;
            return EINVAL;
        }
        return error;
    case IPCTL_ANONPORTMAX:
        old = anonportmax;
        error = sysctl_int(oldp, oldlenp, newp, newlen, &anonportmax);
        if (anonportmin >= anonportmax || anonportmax < 0 || anonportmax > 65535 || anonportmax < IPPORT_RESERVED) {
            anonportmax = old;
            return EINVAL;
        }
        return error;
    case IPCTL_MTUDISCTIMEOUT:
        error = sysctl_int(oldp, oldlenp, newp, newlen, (s32 *)&ip_mtudisc_timeout);
        if (ip_mtudisc_timeout_q != NULL)
            rt_timer_queue_change(ip_mtudisc_timeout_q, ip_mtudisc_timeout);
        return error;
    case IPCTL_HOSTZEROBROADCAST:
        return sysctl_int(oldp, oldlenp, newp, newlen, &hostzeroisbroadcast);
    case IPCTL_LOWPORTMIN:
        old = lowportmin;
        error = sysctl_int(oldp, oldlenp, newp, newlen, &lowportmin);
        if (lowportmin >= lowportmax || lowportmin > IPPORT_RESERVEDMAX || lowportmin < IPPORT_RESERVEDMIN) {
            lowportmin = old;
            return EINVAL;
        }
        return error;
    case IPCTL_LOWPORTMAX:
        old = lowportmax;
        error = sysctl_int(oldp, oldlenp, newp, newlen, &lowportmax);
        if (lowportmin >= lowportmax || lowportmax > IPPORT_RESERVEDMAX || lowportmax < IPPORT_RESERVEDMIN) {
            lowportmax = old;
            return EINVAL;
        }
        return error;
    case IPCTL_MAXFRAGPACKETS:
        return sysctl_int(oldp, oldlenp, newp, newlen, &ip_maxfragpackets);
    case IPCTL_STATS:
        return sysctl_rdstruct(oldp, oldlenp, newp, &ipstat, sizeof(ipstat));
    default:
        return EOPNOTSUPP;
    }
    /* NOTREACHED */
}
