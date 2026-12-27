/*	$NetBSD: rtsock.c,v 1.40.4.2 2003/06/25 09:26:12 msaitoh Exp $	*/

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
 * Copyright (c) 1988, 1991, 1993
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
 *	@(#)rtsock.c	8.7 (Berkeley) 10/12/95
 */

/*
 * This is NetBSD 1.5's sys/net/rtsock.c as Sony ships it in pspnet_inet.prx 6.60. Sony's changes:
 * - There are no privilege checks, and rtm_pid is the ID of the calling thread.
 * - route_output() no longer looks up the entry of a given netmask for RTM_CHANGE and RTM_LOCK: it uses the one
 *   found by rnh_lookup().
 * - The panic()s are gone, as is the second mbuf of rt_msg1(), no message being that large.
 * - sysctl copies with sceNetBcopy(). It fails with ENOMEM if the temporary buffer can't be allocated, and with
 *   ENOSPC (NetBSD: ENOMEM) if the buffer given is too small.
 * - The interface list is read from pspnet.prx.
 */

#include "inet_int.h"

#include <threadman_kernel.h>

#include "domain.h"
#include "if.h"
#include "protosw.h"
#include "radix.h"
#include "raw_cb.h"
#include "route.h"
#include "socket.h"
#include "socketvar.h"
#include "sysctl.h"

struct sockaddr route_dst = { 2, PF_ROUTE, { 0 } };
struct sockaddr route_src = { 2, PF_ROUTE, { 0 } };
struct sockproto route_proto = { PF_ROUTE, 0 };

struct walkarg {
    s32 w_op;
    s32 w_arg;
    s32 w_given;
    s32 w_needed;
    char *w_where;
    s32 w_tmemsize;
    s32 w_tmemneeded;
    char *w_tmem;
};

static struct mbuf *rt_msg1(s32, struct rt_addrinfo *, char *, s32);
static s32 rt_msg2(s32, struct rt_addrinfo *, char *, struct walkarg *, s32 *);
static void rt_xaddrs(char *, char *, struct rt_addrinfo *);
static s32 sysctl_dumpentry(struct radix_node *, void *);
static s32 sysctl_iflist(s32, struct walkarg *, s32);
static s32 sysctl_rtable(s32 *, u32, void *, u32 *, void *, u32);
static inline void rt_adjustcount(s32, s32);

/* Sleazy use of local variables throughout file, warning!!!! */
#define dst info.rti_info[RTAX_DST]
#define gate info.rti_info[RTAX_GATEWAY]
#define netmask info.rti_info[RTAX_NETMASK]
#define genmask info.rti_info[RTAX_GENMASK]
#define ifpaddr info.rti_info[RTAX_IFP]
#define ifaaddr info.rti_info[RTAX_IFA]
#define brdaddr info.rti_info[RTAX_BRD]

static inline void rt_adjustcount(s32 af, s32 cnt)
{
    route_cb.any_count += cnt;
    switch (af) {
    case AF_INET:
        route_cb.ip_count += cnt;
        return;
    case AF_IPX:
        route_cb.ipx_count += cnt;
        return;
    case AF_NS:
        route_cb.ns_count += cnt;
        return;
    case AF_ISO:
        route_cb.iso_count += cnt;
        return;
    }
}

/* Subroutine route_usrreq - Address 0x0000DB18 */
s32 route_usrreq(struct socket *so, s32 req, struct mbuf *m, struct mbuf *nam, struct mbuf *control)
{
    s32 error = 0;
    struct rawcb *rp = sotorawcb(so);
    s32 s;

    if (req == PRU_ATTACH) {
        rp = sceNetMallocInternal(sizeof(*rp));
        if ((so->so_pcb = rp) != NULL)
            sceNetBzero(so->so_pcb, sizeof(*rp));
    }
    if (req == PRU_DETACH && rp)
        rt_adjustcount(rp->rcb_proto.sp_protocol, -1);
    s = _sce_pspnet_spllock();

    /*
     * Don't call raw_usrreq() in the attach case, because
     * we want to allow non-privileged processes to listen on
     * and send "safe" commands to the routing socket.
     */
    if (req == PRU_ATTACH) {
        error = raw_attach(so, (s32)nam);
    } else
        error = raw_usrreq(so, req, m, nam, control);

    rp = sotorawcb(so);
    if (req == PRU_ATTACH && rp) {
        if (error) {
            sceNetFreeInternal(rp);
            _sce_pspnet_splunlock(s);
            return error;
        }
        rt_adjustcount(rp->rcb_proto.sp_protocol, 1);
        rp->rcb_laddr = &route_src;
        rp->rcb_faddr = &route_dst;
        soisconnected(so);
        so->so_options |= SO_USELOOPBACK;
    }
    _sce_pspnet_splunlock(s);
    return error;
}

/* Subroutine route_output - Address 0x0000DD64 */
s32 route_output(struct mbuf *m, ...)
{
    struct rt_msghdr *rtm = NULL;
    struct radix_node *rn = NULL;
    struct rtentry *rt = NULL;
    struct rtentry *saved_nrt = NULL;
    struct radix_node_head *rnh;
    struct rt_addrinfo info;
    s32 len, error = 0;
    struct ifnet *ifp = NULL;
    struct ifaddr *ifa = NULL;
    struct socket *so;
    va_list ap;

    va_start(ap, m);
    so = va_arg(ap, struct socket *);
    va_end(ap);

    sceNetBzero(&info, sizeof(info));
#define senderr(e)  \
    do {            \
        error = e;  \
        goto flush; \
    } while (0)
    if (m == NULL || ((m->m_len < (s32)sizeof(s32)) && (m = sceNetMPullup(m, sizeof(s32))) == NULL))
        return ENOBUFS;
    len = m->m_pkthdr.len;
    if (len < (s32)sizeof(*rtm) || len != mtod(m, struct rt_msghdr *)->rtm_msglen) {
        dst = 0;
        senderr(EINVAL);
    }
    rtm = sceNetMallocInternal(len);
    if (rtm == NULL) {
        dst = 0;
        senderr(ENOBUFS);
    }
    sceNetMCopydata(m, 0, len, (u8 *)rtm);
    if (rtm->rtm_version != RTM_VERSION) {
        dst = 0;
        senderr(EPROTONOSUPPORT);
    }
    rtm->rtm_pid = sceKernelGetThreadId();
    info.rti_addrs = rtm->rtm_addrs;
    rt_xaddrs((char *)(rtm + 1), len + (char *)rtm, &info);
    if (dst == NULL || (dst->sa_family >= AF_MAX))
        senderr(EINVAL);
    if (gate != NULL && (gate->sa_family >= AF_MAX))
        senderr(EINVAL);
    if (genmask) {
        struct radix_node *t;
        t = rn_addmask((char *)genmask, 0, 1);
        if (t && sceNetBcmp(genmask, t->rn_key, *(u8 *)genmask) == 0)
            genmask = (struct sockaddr *)(t->rn_key);
        else
            senderr(ENOBUFS);
    }

    switch (rtm->rtm_type) {
    case RTM_ADD:
        if (gate == NULL)
            senderr(EINVAL);
        error = rtrequest(RTM_ADD, dst, gate, netmask, rtm->rtm_flags, &saved_nrt);
        if (error == 0 && saved_nrt) {
            rt_setmetrics(rtm->rtm_inits, &rtm->rtm_rmx, &saved_nrt->rt_rmx);
            saved_nrt->rt_refcnt--;
            saved_nrt->rt_genmask = genmask;
        }
        break;

    case RTM_DELETE:
        error = rtrequest(RTM_DELETE, dst, gate, netmask, rtm->rtm_flags, &saved_nrt);
        if (error == 0) {
            (rt = saved_nrt)->rt_refcnt++;
            goto report;
        }
        break;

    case RTM_GET:
    case RTM_CHANGE:
    case RTM_LOCK:
        if ((rnh = rt_tables[dst->sa_family]) == NULL)
            senderr(EAFNOSUPPORT);
        rn = rnh->rnh_lookup(dst, netmask, rnh);
        if (rn == NULL || (rn->rn_flags & RNF_ROOT) != 0)
            senderr(ESRCH);
        rt = (struct rtentry *)rn;
        rt->rt_refcnt++;
        switch (rtm->rtm_type) {
        case RTM_GET:
report:
            dst = rt_key(rt);
            gate = rt->rt_gateway;
            netmask = rt_mask(rt);
            genmask = rt->rt_genmask;
            if (rtm->rtm_addrs & (RTA_IFP | RTA_IFA)) {
                if ((ifp = rt->rt_ifp) != NULL) {
                    ifpaddr = ifp->if_addrlist.tqh_first->ifa_addr;
                    ifaaddr = rt->rt_ifa->ifa_addr;
                    if (ifp->if_flags & IFF_POINTOPOINT)
                        brdaddr = rt->rt_ifa->ifa_dstaddr;
                    else
                        brdaddr = NULL;
                    rtm->rtm_index = ifp->if_index;
                } else {
                    ifpaddr = NULL;
                    ifaaddr = NULL;
                }
            }
            rt_msg2(rtm->rtm_type, &info, NULL, NULL, &len);
            if (len > rtm->rtm_msglen) {
                struct rt_msghdr *new_rtm;
                new_rtm = sceNetMallocInternal(len);
                if (new_rtm == NULL)
                    senderr(ENOBUFS);
                sceNetBcopy(rtm, new_rtm, rtm->rtm_msglen);
                sceNetFreeInternal(rtm);
                rtm = new_rtm;
            }
            rt_msg2(rtm->rtm_type, &info, (char *)rtm, NULL, NULL);
            rtm->rtm_flags = rt->rt_flags;
            rtm->rtm_rmx = rt->rt_rmx;
            rtm->rtm_addrs = info.rti_addrs;
            break;

        case RTM_CHANGE:
            if (gate && rt_setgate(rt, rt_key(rt), gate))
                senderr(EDQUOT);
            /* new gateway could require new ifaddr, ifp;
			   flags may also be different; ifp may be specified
			   by ll sockaddr when protocol address is ambiguous */
            if (ifpaddr && (ifa = ifa_ifwithnet(ifpaddr)) && (ifp = ifa->ifa_ifp) && (ifaaddr || gate))
                ifa = ifaof_ifpforaddr(ifaaddr ? ifaaddr : gate, ifp);
            else if ((ifaaddr && (ifa = ifa_ifwithaddr(ifaaddr)))
                || (gate && (ifa = ifa_ifwithroute(rt->rt_flags, rt_key(rt), gate))))
                ifp = ifa->ifa_ifp;
            if (ifa) {
                struct ifaddr *oifa = rt->rt_ifa;
                if (oifa != ifa) {
                    if (oifa && oifa->ifa_rtrequest)
                        oifa->ifa_rtrequest(RTM_DELETE, rt, gate);
                    IFAFREE(rt->rt_ifa);
                    rt->rt_ifa = ifa;
                    IFAREF(rt->rt_ifa);
                    rt->rt_ifp = ifp;
                }
            }
            rt_setmetrics(rtm->rtm_inits, &rtm->rtm_rmx, &rt->rt_rmx);
            if (rt->rt_ifa && rt->rt_ifa->ifa_rtrequest)
                rt->rt_ifa->ifa_rtrequest(RTM_ADD, rt, gate);
            if (genmask)
                rt->rt_genmask = genmask;
            /* FALLTHROUGH */
        case RTM_LOCK:
            rt->rt_rmx.rmx_locks &= ~(rtm->rtm_inits);
            rt->rt_rmx.rmx_locks |= (rtm->rtm_inits & rtm->rtm_rmx.rmx_locks);
            break;
        }
        break;

    default:
        senderr(EOPNOTSUPP);
    }

flush:
    if (rtm) {
        if (error)
            rtm->rtm_errno = error;
        else
            rtm->rtm_flags |= RTF_DONE;
    }
    if (rt)
        rtfree(rt);
    {
        struct rawcb *rp = NULL;
        /*
         * Check to see if we don't want our own messages.
         */
        if ((so->so_options & SO_USELOOPBACK) == 0) {
            if (route_cb.any_count <= 1) {
                if (rtm)
                    sceNetFreeInternal(rtm);
                sceNetMFreem(m);
                return error;
            }
            /* There is another listener, so construct message */
            rp = sotorawcb(so);
        }
        if (rtm) {
            sceNetMCopyback(m, 0, rtm->rtm_msglen, (u8 *)rtm);
            sceNetFreeInternal(rtm);
        }
        if (rp)
            rp->rcb_proto.sp_family = 0; /* Avoid us */
        if (dst)
            route_proto.sp_protocol = dst->sa_family;
        raw_input(m, &route_proto, &route_src, &route_dst);
        if (rp)
            rp->rcb_proto.sp_family = PF_ROUTE;
    }
    return error;
}

/* Subroutine rt_setmetrics - Address 0x0000E460 */
void rt_setmetrics(u32 which, struct rt_metrics *in, struct rt_metrics *out)
{
#define metric(f, e) \
    if (which & (f)) \
        out->e = in->e;
    metric(RTV_RPIPE, rmx_recvpipe);
    metric(RTV_SPIPE, rmx_sendpipe);
    metric(RTV_SSTHRESH, rmx_ssthresh);
    metric(RTV_RTT, rmx_rtt);
    metric(RTV_RTTVAR, rmx_rttvar);
    metric(RTV_HOPCOUNT, rmx_hopcount);
    metric(RTV_MTU, rmx_mtu);
    metric(RTV_EXPIRE, rmx_expire);
#undef metric
}

#define ROUNDUP(a) ((a) > 0 ? (1 + (((a) - 1) | (sizeof(s32) - 1))) : sizeof(s32))
#define ADVANCE(x, n) (x += ROUNDUP((n)->sa_len))

/* Subroutine rt_xaddrs - Address 0x0000E4EC */
static void rt_xaddrs(char *cp, char *cplim, struct rt_addrinfo *rtinfo)
{
    struct sockaddr *sa;
    s32 i;

    sceNetBzero(rtinfo->rti_info, sizeof(rtinfo->rti_info));
    for (i = 0; (i < RTAX_MAX) && (cp < cplim); i++) {
        if ((rtinfo->rti_addrs & (1 << i)) == 0)
            continue;
        rtinfo->rti_info[i] = sa = (struct sockaddr *)cp;
        ADVANCE(cp, sa);
    }
}

/* Subroutine rt_msg1 - Address 0x0000EC38 */
static struct mbuf *rt_msg1(s32 type, struct rt_addrinfo *rtinfo, char *data, s32 datalen)
{
    struct rt_msghdr *rtm;
    struct mbuf *m;
    s32 i;
    struct sockaddr *sa;
    s32 len, dlen;

    m = sceNetMGethdr(M_DONTWAIT, MT_DATA);
    if (m == NULL)
        return m;
    switch (type) {
    case RTM_DELADDR:
    case RTM_NEWADDR:
        len = sizeof(struct ifa_msghdr);
        break;

    case RTM_IFINFO:
        len = sizeof(struct if_msghdr);
        break;

    case RTM_IFANNOUNCE:
        len = sizeof(struct if_announcemsghdr);
        break;

    default:
        len = sizeof(struct rt_msghdr);
    }
    m->m_pkthdr.len = m->m_len = len;
    m->m_pkthdr.rcvif = NULL;
    sceNetMCopyback(m, 0, datalen, (u8 *)data);
    rtm = mtod(m, struct rt_msghdr *);
    for (i = 0; i < RTAX_MAX; i++) {
        if ((sa = rtinfo->rti_info[i]) == NULL)
            continue;
        rtinfo->rti_addrs |= (1 << i);
        dlen = ROUNDUP(sa->sa_len);
        sceNetMCopyback(m, len, dlen, (u8 *)sa);
        len += dlen;
    }
    rtm->rtm_msglen = len;
    rtm->rtm_version = RTM_VERSION;
    rtm->rtm_type = type;
    return m;
}

/*
 * rt_msg2
 *
 *	 fills 'cp' or 'w'.w_tmem with the routing socket message and
 *		returns the length of the message in 'lenp'.
 *
 * if walkarg is 0, cp is expected to be 0 or a buffer large enough to hold
 *	the message
 * otherwise walkarg's w_needed is updated and if the user buffer is
 *	specified and w_needed indicates space exists the information is copied
 *	into the temp space (w_tmem). w_tmem is [re]allocated if necessary,
 *	if the allocation fails ENOBUFS is returned.
 */
/* Subroutine rt_msg2 - Address 0x0000E59C */
static s32 rt_msg2(s32 type, struct rt_addrinfo *rtinfo, char *cp, struct walkarg *w, s32 *lenp)
{
    s32 i;
    s32 len, dlen, second_time = 0;
    char *cp0;

    rtinfo->rti_addrs = 0;
again:
    switch (type) {
    case RTM_DELADDR:
    case RTM_NEWADDR:
        len = sizeof(struct ifa_msghdr);
        break;

    case RTM_IFINFO:
        len = sizeof(struct if_msghdr);
        break;

    default:
        len = sizeof(struct rt_msghdr);
    }
    if ((cp0 = cp) != NULL)
        cp += len;
    for (i = 0; i < RTAX_MAX; i++) {
        struct sockaddr *sa;

        if ((sa = rtinfo->rti_info[i]) == NULL)
            continue;
        rtinfo->rti_addrs |= (1 << i);
        dlen = ROUNDUP(sa->sa_len);
        if (cp) {
            sceNetBcopy(sa, cp, dlen);
            cp += dlen;
        }
        len += dlen;
    }
    if (cp == NULL && w != NULL && !second_time) {
        struct walkarg *rw = w;

        rw->w_needed += len;
        if (rw->w_needed <= 0 && rw->w_where) {
            if (rw->w_tmemsize < len) {
                if (rw->w_tmem)
                    sceNetFreeInternal(rw->w_tmem);
                rw->w_tmem = (char *)sceNetMallocInternal(len);
                if (rw->w_tmem)
                    rw->w_tmemsize = len;
            }
            if (rw->w_tmem) {
                cp = rw->w_tmem;
                second_time = 1;
                goto again;
            } else {
                rw->w_tmemneeded = len;
                return ENOBUFS;
            }
        }
    }
    if (cp) {
        struct rt_msghdr *rtm = (struct rt_msghdr *)cp0;

        rtm->rtm_version = RTM_VERSION;
        rtm->rtm_type = type;
        rtm->rtm_msglen = len;
    }
    if (lenp)
        *lenp = len;
    return 0;
}

/*
 * This routine is called to generate a message from the routing
 * socket indicating that a redirect has occured, a routing lookup
 * has failed, or that a protocol has detected timeouts to a particular
 * destination.
 */
/* Subroutine rt_missmsg - Address 0x0000E9AC */
void rt_missmsg(s32 type, struct rt_addrinfo *rtinfo, s32 flags, s32 error)
{
    struct rt_msghdr rtm;
    struct mbuf *m;
    struct sockaddr *sa = rtinfo->rti_info[RTAX_DST];

    if (route_cb.any_count == 0)
        return;
    sceNetBzero(&rtm, sizeof(rtm));
    rtm.rtm_flags = RTF_DONE | flags;
    rtm.rtm_errno = error;
    m = rt_msg1(type, rtinfo, (char *)&rtm, sizeof(rtm));
    if (m == 0)
        return;
    mtod(m, struct rt_msghdr *)->rtm_addrs = rtinfo->rti_addrs;
    route_proto.sp_protocol = sa ? sa->sa_family : 0;
    raw_input(m, &route_proto, &route_src, &route_dst);
}

/*
 * This routine is called to generate a message from the routing
 * socket indicating that the status of a network interface has changed.
 */
/* Subroutine rt_ifmsg - Address 0x0000EA84 */
void rt_ifmsg(struct ifnet *ifp)
{
    struct if_msghdr ifm;
    struct mbuf *m;
    struct rt_addrinfo info;

    if (route_cb.any_count == 0)
        return;
    sceNetBzero(&info, sizeof(info));
    sceNetBzero(&ifm, sizeof(ifm));
    ifm.ifm_index = ifp->if_index;
    ifm.ifm_flags = ifp->if_flags;
    ifm.ifm_data = ifp->if_data;
    ifm.ifm_addrs = 0;
    m = rt_msg1(RTM_IFINFO, &info, (char *)&ifm, sizeof(ifm));
    if (m == 0)
        return;
    route_proto.sp_protocol = 0;
    raw_input(m, &route_proto, &route_src, &route_dst);
}

/*
 * This is called to generate messages from the routing socket
 * indicating a network interface has had addresses associated with it.
 * if we ever reverse the logic and replace messages TO the routing
 * socket indicate a request to configure interfaces, then it will
 * be unnecessary as the routing socket will automatically generate
 * copies of it.
 */
/* Subroutine rt_newaddrmsg - Address 0x0000E780 */
void rt_newaddrmsg(s32 cmd, struct ifaddr *ifa, s32 error, struct rtentry *rt)
{
    struct rt_addrinfo info;
    struct sockaddr *sa = NULL;
    s32 pass;
    struct mbuf *m = NULL;
    struct ifnet *ifp = ifa->ifa_ifp;

    if (route_cb.any_count == 0)
        return;
    for (pass = 1; pass < 3; pass++) {
        sceNetBzero(&info, sizeof(info));
        if ((cmd == RTM_ADD && pass == 1) || (cmd == RTM_DELETE && pass == 2)) {
            struct ifa_msghdr ifam;
            s32 ncmd = cmd == RTM_ADD ? RTM_NEWADDR : RTM_DELADDR;

            ifaaddr = sa = ifa->ifa_addr;
            ifpaddr = ifp->if_addrlist.tqh_first->ifa_addr;
            netmask = ifa->ifa_netmask;
            brdaddr = ifa->ifa_dstaddr;
            sceNetBzero(&ifam, sizeof(ifam));
            ifam.ifam_index = ifp->if_index;
            ifam.ifam_metric = ifa->ifa_metric;
            ifam.ifam_flags = ifa->ifa_flags;
            m = rt_msg1(ncmd, &info, (char *)&ifam, sizeof(ifam));
            if (m == NULL)
                continue;
            mtod(m, struct ifa_msghdr *)->ifam_addrs = info.rti_addrs;
        }
        if ((cmd == RTM_ADD && pass == 2) || (cmd == RTM_DELETE && pass == 1)) {
            struct rt_msghdr rtm;

            if (rt == 0)
                continue;
            netmask = rt_mask(rt);
            dst = sa = rt_key(rt);
            gate = rt->rt_gateway;
            sceNetBzero(&rtm, sizeof(rtm));
            rtm.rtm_index = ifp->if_index;
            rtm.rtm_flags |= rt->rt_flags;
            rtm.rtm_errno = error;
            m = rt_msg1(cmd, &info, (char *)&rtm, sizeof(rtm));
            if (m == NULL)
                continue;
            mtod(m, struct rt_msghdr *)->rtm_addrs = info.rti_addrs;
        }
        route_proto.sp_protocol = sa ? sa->sa_family : 0;
        raw_input(m, &route_proto, &route_src, &route_dst);
    }
}

/*
 * This is called to generate routing socket messages indicating
 * network interface arrival and departure.
 */
/* Subroutine rt_ifannouncemsg - Address 0x0000EB78 */
void rt_ifannouncemsg(struct ifnet *ifp, s32 what)
{
    struct if_announcemsghdr ifan;
    struct mbuf *m;
    struct rt_addrinfo info;

    if (route_cb.any_count == 0)
        return;
    sceNetBzero(&info, sizeof(info));
    sceNetBzero(&ifan, sizeof(ifan));
    ifan.ifan_index = ifp->if_index;
    sceNetStrcpy(ifan.ifan_name, ifp->if_xname);
    ifan.ifan_what = what;
    m = rt_msg1(RTM_IFANNOUNCE, &info, (char *)&ifan, sizeof(ifan));
    if (m == 0)
        return;
    route_proto.sp_protocol = 0;
    raw_input(m, &route_proto, &route_src, &route_dst);
}

/*
 * This is used in dumping the kernel table via sysctl().
 */
/* Subroutine sysctl_dumpentry - Address 0x0000EFBC */
static s32 sysctl_dumpentry(struct radix_node *rn, void *v)
{
    struct walkarg *w = v;
    struct rtentry *rt = (struct rtentry *)rn;
    s32 error = 0, size;
    struct rt_addrinfo info;

    if (w->w_op == NET_RT_FLAGS && !(rt->rt_flags & w->w_arg))
        return 0;
    sceNetBzero(&info, sizeof(info));
    dst = rt_key(rt);
    gate = rt->rt_gateway;
    netmask = rt_mask(rt);
    genmask = rt->rt_genmask;
    if (rt->rt_ifp) {
        ifpaddr = rt->rt_ifp->if_addrlist.tqh_first->ifa_addr;
        ifaaddr = rt->rt_ifa->ifa_addr;
        if (rt->rt_ifp->if_flags & IFF_POINTOPOINT)
            brdaddr = rt->rt_ifa->ifa_dstaddr;
    }
    if ((error = rt_msg2(RTM_GET, &info, NULL, w, &size)))
        return error;
    if (w->w_where && w->w_tmem && w->w_needed <= 0) {
        struct rt_msghdr *rtm = (struct rt_msghdr *)w->w_tmem;

        rtm->rtm_flags = rt->rt_flags;
        rtm->rtm_use = rt->rt_use;
        rtm->rtm_rmx = rt->rt_rmx;
        rtm->rtm_index = rt->rt_ifp->if_index;
        rtm->rtm_errno = rtm->rtm_pid = rtm->rtm_seq = 0;
        rtm->rtm_addrs = info.rti_addrs;
        sceNetBcopy(rtm, w->w_where, size);
        w->w_where += size;
    }
    return error;
}

/* Subroutine sysctl_iflist - Address 0x0000F160 */
static s32 sysctl_iflist(s32 af, struct walkarg *w, s32 type)
{
    struct ifnet *ifp;
    struct ifaddr *ifa;
    struct rt_addrinfo info;
    struct ifnet_head ifnet;
    s32 len, error = 0;

    _sce_pspnet_get_if_core_variables(NULL, NULL, NULL, &ifnet);
    sceNetBzero(&info, sizeof(info));
    for (ifp = TAILQ_FIRST(&ifnet); ifp != NULL; ifp = TAILQ_NEXT(ifp, if_list)) {
        if (w->w_arg && w->w_arg != ifp->if_index)
            continue;
        ifa = TAILQ_FIRST(&ifp->if_addrlist);
        ifpaddr = ifa->ifa_addr;
        switch (type) {
        case NET_RT_IFLIST:
            error = rt_msg2(RTM_IFINFO, &info, NULL, w, &len);
            break;
        }
        if (error)
            return error;
        ifpaddr = NULL;
        if (w->w_where && w->w_tmem && w->w_needed <= 0) {
            switch (type) {
            case NET_RT_IFLIST: {
                struct if_msghdr *ifm;

                ifm = (struct if_msghdr *)w->w_tmem;
                ifm->ifm_index = ifp->if_index;
                ifm->ifm_flags = ifp->if_flags;
                ifm->ifm_data = ifp->if_data;
                ifm->ifm_addrs = info.rti_addrs;
                sceNetBcopy(ifm, w->w_where, len);
                w->w_where += len;
                break;
            }
            }
        }
        /*
         * The addresses after the first one. A loop entered at its increment: with a test at the top written any
         * other way, GCC does not give the code of the original.
         */
        goto next;
        while (ifa != NULL) {
            if (af && af != ifa->ifa_addr->sa_family)
                goto next;
            ifaaddr = ifa->ifa_addr;
            netmask = ifa->ifa_netmask;
            brdaddr = ifa->ifa_dstaddr;
            if ((error = rt_msg2(RTM_NEWADDR, &info, NULL, w, &len)))
                return error;
            if (w->w_where && w->w_tmem && w->w_needed <= 0) {
                struct ifa_msghdr *ifam;

                ifam = (struct ifa_msghdr *)w->w_tmem;
                ifam->ifam_index = ifa->ifa_ifp->if_index;
                ifam->ifam_flags = ifa->ifa_flags;
                ifam->ifam_metric = ifa->ifa_metric;
                ifam->ifam_addrs = info.rti_addrs;
                sceNetBcopy(w->w_tmem, w->w_where, len);
                w->w_where += len;
            }
next:
            ifa = TAILQ_NEXT(ifa, ifa_list);
        }
        ifaaddr = netmask = brdaddr = NULL;
    }
    return 0;
}

/* Subroutine sysctl_rtable - Address 0x0000ED98 */
static s32 sysctl_rtable(s32 *name, u32 namelen, void *where, u32 *given, void *new, u32 newlen __attribute__((unused)))
{
    struct radix_node_head *rnh;
    s32 i, s, error = EINVAL;
    u8 af;
    struct walkarg w;

    if (new)
        return EPERM;
    if (namelen != 3)
        return EINVAL;
    af = name[0];
    w.w_tmemneeded = 0;
    w.w_tmemsize = 0;
    w.w_tmem = NULL;
again:
    /* we may return here if a later [re]alloc of the t_mem buffer fails */
    if (w.w_tmemneeded) {
        w.w_tmem = (char *)sceNetMallocInternal(w.w_tmemneeded);
        if (w.w_tmem == NULL)
            return ENOMEM;
        w.w_tmemsize = w.w_tmemneeded;
        w.w_tmemneeded = 0;
    }
    w.w_op = name[1];
    w.w_arg = name[2];
    w.w_given = *given;
    w.w_needed = 0 - w.w_given;
    w.w_where = where;

    s = _sce_pspnet_spllock();
    switch (w.w_op) {
    case NET_RT_DUMP:
    case NET_RT_FLAGS:
        for (i = 1; i <= AF_MAX; i++)
            if ((rnh = rt_tables[i]) && (af == 0 || af == i)
                && (error = (*rnh->rnh_walktree)(rnh, sysctl_dumpentry, &w)))
                break;
        break;

    case NET_RT_IFLIST:
        error = sysctl_iflist(af, &w, w.w_op);
    }
    _sce_pspnet_splunlock(s);

    /* check to see if we couldn't allocate memory with NOWAIT */
    if (error == ENOBUFS && w.w_tmem == NULL && w.w_tmemneeded)
        goto again;

    if (w.w_tmem)
        sceNetFreeInternal(w.w_tmem);
    w.w_needed += w.w_given;
    if (where) {
        *given = w.w_where - (char *)where;
        if (*given < (u32)w.w_needed)
            return ENOSPC;
    } else {
        *given = (11 * w.w_needed) / 10;
    }
    return error;
}

/*
 * Definitions of protocols supported in the ROUTE domain.
 */

extern struct domain routedomain; /* or at least forward */

struct protosw routesw[] = { {
    SOCK_RAW,
    &routedomain,
    0,
    PR_ATOMIC | PR_ADDR,
    raw_input,
    route_output,
    raw_ctlinput,
    0,
    route_usrreq,
    raw_init,
    0,
    0,
    0,
    sysctl_rtable,
} };

struct domain routedomain
    = { PF_ROUTE, "route", route_init, 0, 0, routesw, &routesw[sizeof(routesw) / sizeof(routesw[0])], 0, 0, 0, 0 };
