/*	$NetBSD: igmp.c,v 1.25.2.1 2003/08/04 19:08:11 msaitoh Exp $	*/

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
 * This is NetBSD 1.5's sys/netinet/igmp.c as Sony ships it in pspnet_inet.prx 6.60, changed as follows:
 *  - a multicast address record has the name of its interface, which may be gone,
 *  - the allocations of router information are checked,
 *  - igmp_init() also clears the statistics,
 *  - igmp_purgeif() is gone.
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
#include "igmp.h"
#include "igmp_var.h"

#define IP_MULTICASTOPTS 0

s32 igmp_timers_are_running;
static struct router_info *rti_head;
struct igmpstat igmpstat;

void igmp_sendpkt(struct in_multi *, s32);
static inline s32 rti_fill(struct in_multi *) __attribute__((always_inline));
static inline struct router_info *rti_find(struct ifnet *);

/* Subroutine igmp_init - Address 0x0001B830 */
void igmp_init(void)
{
    /*
     * To avoid byte-swapping the same value over and over again.
     */
    sceKernelMemset(&igmpstat, 0, sizeof(igmpstat));
    igmp_timers_are_running = 0;
    rti_head = 0;
}

static inline s32 rti_fill(struct in_multi *inm)
{
    struct ifnet *ifp = _sce_pspnet_ifunit(inm->inm_ifname);
    struct router_info *rti;

    if (ifp != NULL) {
        for (rti = rti_head; rti != 0; rti = rti->rti_next) {
            if (rti->rti_ifp == ifp) {
                inm->inm_rti = rti;
                if (rti->rti_type == IGMP_v1_ROUTER)
                    return IGMP_v1_HOST_MEMBERSHIP_REPORT;
                else
                    return IGMP_v2_HOST_MEMBERSHIP_REPORT;
            }
        }

        rti = (struct router_info *)sceNetMallocInternal(sizeof(struct router_info));
        if (rti != NULL) {
            rti->rti_ifp = ifp;
            rti->rti_type = IGMP_v2_ROUTER;
            rti->rti_next = rti_head;
            rti_head = rti;
            inm->inm_rti = rti;
        }
    }
    return IGMP_v2_HOST_MEMBERSHIP_REPORT;
}

static inline struct router_info *rti_find(struct ifnet *ifp)
{
    struct router_info *rti;

    for (rti = rti_head; rti != 0; rti = rti->rti_next) {
        if (rti->rti_ifp == ifp)
            return rti;
    }

    rti = (struct router_info *)sceNetMallocInternal(sizeof(struct router_info));
    if (rti == NULL)
        return NULL;
    rti->rti_ifp = ifp;
    rti->rti_type = IGMP_v2_ROUTER;
    rti->rti_next = rti_head;
    rti_head = rti;
    return rti;
}

/* Subroutine igmp_input - Address 0x0001ABB4 */
void igmp_input(struct mbuf *m, ...)
{
    s32 proto;
    s32 iphlen;
    struct ifnet *ifp = m->m_pkthdr.rcvif;
    struct ip *ip = mtod(m, struct ip *);
    struct igmp *igmp;
    s32 minlen;
    struct in_multi *inm;
    struct in_multistep step;
    struct router_info *rti;
    struct in_ifaddr *ia;
    s32 timer;
    va_list ap;

    va_start(ap, m);
    iphlen = va_arg(ap, s32);
    proto = va_arg(ap, s32);
    va_end(ap);

    ++igmpstat.igps_rcv_total;

    /*
     * Validate lengths
     */
    minlen = iphlen + IGMP_MINLEN;
    if (ip->ip_len < minlen) {
        ++igmpstat.igps_rcv_tooshort;
        sceNetMFreem(m);
        return;
    }
    if (((m->m_flags & M_EXT) && (ip->ip_src.s_addr & IN_CLASSA_NET) == 0) || m->m_len < minlen) {
        if ((m = sceNetMPullup(m, minlen)) == 0) {
            ++igmpstat.igps_rcv_tooshort;
            return;
        }
        ip = mtod(m, struct ip *);
    }

    /*
     * Validate checksum
     */
    m->m_data += iphlen;
    m->m_len -= iphlen;
    igmp = mtod(m, struct igmp *);
    if (in_cksum(m, ip->ip_len - iphlen)) {
        ++igmpstat.igps_rcv_badsum;
        sceNetMFreem(m);
        return;
    }
    m->m_data -= iphlen;
    m->m_len += iphlen;

    switch (igmp->igmp_type) {
    case IGMP_HOST_MEMBERSHIP_QUERY:
        ++igmpstat.igps_rcv_queries;

        if (ifp->if_flags & IFF_LOOPBACK)
            break;

        if (igmp->igmp_code == 0) {
            rti = rti_find(ifp);
            if (rti == NULL) {
                sceNetMFreem(m);
                return;
            }
            rti->rti_type = IGMP_v1_ROUTER;
            rti->rti_age = 0;

            if (ip->ip_dst.s_addr != INADDR_ALLHOSTS_GROUP) {
                ++igmpstat.igps_rcv_badqueries;
                sceNetMFreem(m);
                return;
            }

            /*
             * Start the timers in all of our membership records
             * for the interface on which the query arrived,
             * except those that are already running and those
             * that belong to a "local" group (224.0.0.X).
             */
            IN_FIRST_MULTI(step, inm);
            while (inm != NULL) {
                if (sceNetStrncmp(inm->inm_ifname, ifp->if_xname, IFNAMSIZ) == 0 && inm->inm_timer == 0
                    && !IN_LOCAL_GROUP(inm->inm_addr.s_addr)) {
                    inm->inm_state = IGMP_DELAYING_MEMBER;
                    inm->inm_timer = IGMP_RANDOM_DELAY(IGMP_MAX_HOST_REPORT_DELAY * PR_FASTHZ);
                    igmp_timers_are_running = 1;
                }
                IN_NEXT_MULTI(step, inm);
            }
        } else {
            if (!IN_MULTICAST(ip->ip_dst.s_addr)) {
                ++igmpstat.igps_rcv_badqueries;
                sceNetMFreem(m);
                return;
            }

            timer = igmp->igmp_code * PR_FASTHZ / IGMP_TIMER_SCALE;
            if (timer == 0)
                timer = 1;

            /*
             * Start the timers in all of our membership records
             * for the interface on which the query arrived,
             * except those that are already running and those
             * that belong to a "local" group (224.0.0.X).  For
             * timers already running, check if they need to be
             * reset.
             */
            IN_FIRST_MULTI(step, inm);
            while (inm != NULL) {
                if (sceNetStrncmp(inm->inm_ifname, ifp->if_xname, IFNAMSIZ) == 0
                    && !IN_LOCAL_GROUP(inm->inm_addr.s_addr)
                    && (ip->ip_dst.s_addr == INADDR_ALLHOSTS_GROUP || in_hosteq(ip->ip_dst, inm->inm_addr))) {
                    switch (inm->inm_state) {
                    case IGMP_DELAYING_MEMBER:
                        if (inm->inm_timer <= (u32)timer)
                            break;
                        /* FALLTHROUGH */
                    case IGMP_IDLE_MEMBER:
                    case IGMP_LAZY_MEMBER:
                    case IGMP_AWAKENING_MEMBER:
                        inm->inm_state = IGMP_DELAYING_MEMBER;
                        inm->inm_timer = IGMP_RANDOM_DELAY(timer);
                        igmp_timers_are_running = 1;
                        break;
                    case IGMP_SLEEPING_MEMBER:
                        inm->inm_state = IGMP_AWAKENING_MEMBER;
                        break;
                    }
                }
                IN_NEXT_MULTI(step, inm);
            }
        }

        break;

    case IGMP_v1_HOST_MEMBERSHIP_REPORT:
        ++igmpstat.igps_rcv_reports;

        if (ifp->if_flags & IFF_LOOPBACK)
            break;

        if (!IN_MULTICAST(igmp->igmp_group.s_addr) || !in_hosteq(igmp->igmp_group, ip->ip_dst)) {
            ++igmpstat.igps_rcv_badreports;
            sceNetMFreem(m);
            return;
        }

        /*
         * KLUDGE: if the IP source address of the report has an
         * unspecified (i.e., zero) subnet number, as is allowed for
         * a booting host, replace it with the correct subnet number
         * so that a process-level multicast routing daemon can
         * determine which subnet it arrived from.  This is necessary
         * to compensate for the lack of any way for a process to
         * determine the arrival interface of an incoming packet.
         */
        if ((ip->ip_src.s_addr & IN_CLASSA_NET) == 0) {
            IFP_TO_IA(ifp, ia); /* XXX */
            if (ia)
                ip->ip_src.s_addr = ia->ia_subnet;
        }

        /*
         * If we belong to the group being reported, stop
         * our timer for that group.
         */
        IN_LOOKUP_MULTI(igmp->igmp_group, ifp, inm);
        if (inm != NULL) {
            inm->inm_timer = 0;
            ++igmpstat.igps_rcv_ourreports;

            switch (inm->inm_state) {
            case IGMP_IDLE_MEMBER:
            case IGMP_LAZY_MEMBER:
            case IGMP_AWAKENING_MEMBER:
            case IGMP_SLEEPING_MEMBER:
                inm->inm_state = IGMP_SLEEPING_MEMBER;
                break;
            case IGMP_DELAYING_MEMBER:
                if (inm->inm_rti->rti_type == IGMP_v1_ROUTER)
                    inm->inm_state = IGMP_LAZY_MEMBER;
                else
                    inm->inm_state = IGMP_SLEEPING_MEMBER;
                break;
            }
        }

        break;

    case IGMP_v2_HOST_MEMBERSHIP_REPORT:

        ++igmpstat.igps_rcv_reports;

        if (ifp->if_flags & IFF_LOOPBACK)
            break;

        if (!IN_MULTICAST(igmp->igmp_group.s_addr) || !in_hosteq(igmp->igmp_group, ip->ip_dst)) {
            ++igmpstat.igps_rcv_badreports;
            sceNetMFreem(m);
            return;
        }

        /*
         * KLUDGE: if the IP source address of the report has an
         * unspecified (i.e., zero) subnet number, as is allowed for
         * a booting host, replace it with the correct subnet number
         * so that a process-level multicast routing daemon can
         * determine which subnet it arrived from.  This is necessary
         * to compensate for the lack of any way for a process to
         * determine the arrival interface of an incoming packet.
         */
        if ((ip->ip_src.s_addr & IN_CLASSA_NET) == 0) {
            IFP_TO_IA(ifp, ia); /* XXX */
            if (ia)
                ip->ip_src.s_addr = ia->ia_subnet;
        }

        /*
         * If we belong to the group being reported, stop
         * our timer for that group.
         */
        IN_LOOKUP_MULTI(igmp->igmp_group, ifp, inm);
        if (inm != NULL) {
            inm->inm_timer = 0;
            ++igmpstat.igps_rcv_ourreports;

            switch (inm->inm_state) {
            case IGMP_DELAYING_MEMBER:
            case IGMP_IDLE_MEMBER:
            case IGMP_AWAKENING_MEMBER:
                inm->inm_state = IGMP_LAZY_MEMBER;
                break;
            case IGMP_LAZY_MEMBER:
            case IGMP_SLEEPING_MEMBER:
                break;
            }
        }

        break;
    }

    /*
     * Pass all valid IGMP packets up to any process(es) listening
     * on a raw IGMP socket.
     */
    rip_input(m, iphlen, proto);
    return;
}

/* Subroutine igmp_joingroup - Address 0x0001B868 */
void igmp_joingroup(struct in_multi *inm)
{
    s32 s = _sce_pspnet_spllock();
    struct ifnet *ifp = _sce_pspnet_ifunit(inm->inm_ifname);

    if (ifp != NULL) {
        inm->inm_state = IGMP_IDLE_MEMBER;

        if (!IN_LOCAL_GROUP(inm->inm_addr.s_addr) && (ifp->if_flags & IFF_LOOPBACK) == 0) {
            igmp_sendpkt(inm, rti_fill(inm));
            inm->inm_state = IGMP_DELAYING_MEMBER;
            inm->inm_timer = IGMP_RANDOM_DELAY(IGMP_MAX_HOST_REPORT_DELAY * PR_FASTHZ);
            igmp_timers_are_running = 1;
        } else
            inm->inm_timer = 0;
    }
    _sce_pspnet_splunlock(s);
}

/* Subroutine igmp_leavegroup - Address 0x0001B9CC */
void igmp_leavegroup(struct in_multi *inm)
{
    struct ifnet *ifp = _sce_pspnet_ifunit(inm->inm_ifname);

    if (ifp == NULL)
        return;

    switch (inm->inm_state) {
    case IGMP_DELAYING_MEMBER:
    case IGMP_IDLE_MEMBER:
        if (!IN_LOCAL_GROUP(inm->inm_addr.s_addr) && (ifp->if_flags & IFF_LOOPBACK) == 0)
            if (inm->inm_rti->rti_type != IGMP_v1_ROUTER)
                igmp_sendpkt(inm, IGMP_HOST_LEAVE_MESSAGE);
        break;
    case IGMP_LAZY_MEMBER:
    case IGMP_AWAKENING_MEMBER:
    case IGMP_SLEEPING_MEMBER:
        break;
    }
}

/* Subroutine igmp_fasttimo - Address 0x0001B538 */
void igmp_fasttimo(void)
{
    struct in_multi *inm;
    struct in_multistep step;
    s32 s;

    /*
     * Quick check to see if any work needs to be done, in order
     * to minimize the overhead of fasttimo processing.
     */
    if (!igmp_timers_are_running)
        return;

    s = _sce_pspnet_spllock();
    igmp_timers_are_running = 0;
    IN_FIRST_MULTI(step, inm);
    while (inm != NULL) {
        if (inm->inm_timer == 0) {
            /* do nothing */
        } else if (--inm->inm_timer == 0) {
            if (inm->inm_state == IGMP_DELAYING_MEMBER) {
                if (inm->inm_rti->rti_type == IGMP_v1_ROUTER)
                    igmp_sendpkt(inm, IGMP_v1_HOST_MEMBERSHIP_REPORT);
                else
                    igmp_sendpkt(inm, IGMP_v2_HOST_MEMBERSHIP_REPORT);
                inm->inm_state = IGMP_IDLE_MEMBER;
            }
        } else {
            igmp_timers_are_running = 1;
        }
        IN_NEXT_MULTI(step, inm);
    }
    _sce_pspnet_splunlock(s);
}

/* Subroutine igmp_slowtimo - Address 0x0001BA60 */
void igmp_slowtimo(void)
{
    struct router_info *rti;
    s32 s;

    s = _sce_pspnet_spllock();
    for (rti = rti_head; rti != 0; rti = rti->rti_next) {
        if (rti->rti_type == IGMP_v1_ROUTER && ++rti->rti_age >= IGMP_AGE_THRESHOLD) {
            rti->rti_type = IGMP_v2_ROUTER;
        }
    }
    _sce_pspnet_splunlock(s);
}

/* Subroutine igmp_sendpkt - Address 0x0001B684 */
void igmp_sendpkt(struct in_multi *inm, s32 type)
{
    struct mbuf *m;
    struct igmp *igmp;
    struct ip *ip;
    struct ip_moptions imo;
    struct ifnet *ifp = _sce_pspnet_ifunit(inm->inm_ifname);
    s32 linkhdr;

    if (ifp == NULL)
        return;

    MGETHDR(m, M_DONTWAIT, MT_HEADER);
    if (m == NULL)
        return;
    /*
     * Assume max_linkhdr + sizeof(struct ip) + IGMP_MINLEN
     * is smaller than mbuf size returned by MGETHDR.
     */
    _sce_pspnet_get_mbuf_variables(&linkhdr, NULL, NULL, NULL);
    m->m_data += linkhdr;
    m->m_len = sizeof(struct ip) + IGMP_MINLEN;
    m->m_pkthdr.len = sizeof(struct ip) + IGMP_MINLEN;

    ip = mtod(m, struct ip *);
    ip->ip_tos = 0;
    ip->ip_len = sizeof(struct ip) + IGMP_MINLEN;
    ip->ip_off = 0;
    ip->ip_p = IPPROTO_IGMP;
    ip->ip_src = zeroin_addr;
    ip->ip_dst = inm->inm_addr;

    m->m_data += sizeof(struct ip);
    m->m_len -= sizeof(struct ip);
    igmp = mtod(m, struct igmp *);
    igmp->igmp_type = type;
    igmp->igmp_code = 0;
    igmp->igmp_group = inm->inm_addr;
    igmp->igmp_cksum = 0;
    igmp->igmp_cksum = in_cksum(m, IGMP_MINLEN);
    m->m_data -= sizeof(struct ip);
    m->m_len += sizeof(struct ip);

    imo.imo_multicast_ifp = ifp;
    imo.imo_multicast_ttl = 1;
    /*
     * Request loopback of the report if we are acting as a multicast
     * router, so that the process-level routing demon can hear it.
     */
    imo.imo_multicast_loop = 0;

    ip_output(m, (struct mbuf *)0, (struct route *)0, IP_MULTICASTOPTS, &imo);

    ++igmpstat.igps_snd_reports;
}
