/*	$NetBSD: if_loop.c,v 1.30 2000/03/30 09:45:36 augustss Exp $	*/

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
 * Copyright (c) 1982, 1986, 1993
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
 *	@(#)if_loop.c	8.2 (Berkeley) 1/9/95
 */

/*
 * This is NetBSD 1.5's sys/net/if_loop.c as Sony ships it in pspnet_inet.prx 6.60, changed as follows:
 *  - there is one loopback interface and loopattach() takes no argument,
 *  - only IPv4 packets are looped back, and the interface does not record the time of its last change,
 *  - the spl functions take the lock of the network libraries, the soft interrupt is raised in pspnet.prx.
 */

#include "inet_int.h"

#include "if.h"
#include "route.h"
#include "socket.h"
#include "in.h"
#include "in_var.h"
#include "if_types.h"
#include "sockio.h"

#define LOMTU (32768 + MHLEN + MLEN)

struct ifnet loif[NLOOP];

/* Subroutine loopattach - Address 0x0000FCCC */
void loopattach(void)
{
    struct ifnet *ifp = &loif[0];

    sceNetSprintf(ifp->if_xname, "lo%d", 0);
    ifp->if_softc = NULL;
    ifp->if_mtu = LOMTU;
    ifp->if_flags = IFF_LOOPBACK | IFF_MULTICAST;
    ifp->if_ioctl = loioctl;
    ifp->if_output = looutput;
    ifp->if_type = IFT_LOOP;
    ifp->if_hdrlen = 0;
    ifp->if_addrlen = 0;
    _sce_pspnet_if_attach(ifp);
}

/* Subroutine looutput - Address 0x0000F910 */
s32 looutput(struct ifnet *ifp, struct mbuf *m, struct sockaddr *dst, struct rtentry *rt)
{
    s32 s, isr;
    struct ifqueue *ifq = 0;

    m->m_pkthdr.rcvif = ifp;

    if (rt && rt->rt_flags & (RTF_REJECT | RTF_BLACKHOLE)) {
        sceNetMFreem(m);
        return rt->rt_flags & RTF_BLACKHOLE ? 0 : rt->rt_flags & RTF_HOST ? EHOSTUNREACH : ENETUNREACH;
    }

    /*
     * KAME requires that the packet to be contiguous on the
     * mbuf.  We need to make that sure.
     * this kind of code should be avoided.
     * XXX other conditions to avoid running this part?
     */
    if (m->m_len != m->m_pkthdr.len) {
        struct mbuf *n = NULL;
        s32 maxlen;

        MGETHDR(n, M_DONTWAIT, MT_HEADER);
        maxlen = MHLEN;
        if (n)
            M_COPY_PKTHDR(n, m);
        if (n && m->m_pkthdr.len > maxlen) {
            MCLGET(n, M_DONTWAIT);
            maxlen = MCLBYTES;
            if ((n->m_flags & M_EXT) == 0) {
                sceNetMFree(n);
                n = NULL;
            }
        }
        if (!n) {
            sceNetMFreem(m);
            return ENOBUFS;
        }

        if (m->m_pkthdr.len <= maxlen) {
            sceNetMCopydata(m, 0, m->m_pkthdr.len, mtod(n, u8 *));
            n->m_len = m->m_pkthdr.len;
            n->m_next = NULL;
            sceNetMFreem(m);
        } else {
            sceNetMCopydata(m, 0, maxlen, mtod(n, u8 *));
            sceNetMAdj(m, maxlen);
            n->m_len = maxlen;
            n->m_next = m;
            m->m_flags &= ~M_PKTHDR;
        }
        m = n;
    }

    ifp->if_opackets++;
    ifp->if_obytes += m->m_pkthdr.len;
    switch (dst->sa_family) {
    case AF_INET:
        ifq = &ipintrq;
        isr = NETISR_IP;
        break;
    default:
        sceNetMFreem(m);
        return EAFNOSUPPORT;
    }
    s = _sce_pspnet_spllock();
    if (IF_QFULL(ifq)) {
        IF_DROP(ifq);
        sceNetMFreem(m);
        _sce_pspnet_splunlock(s);
        return ENOBUFS;
    }
    IF_ENQUEUE(ifq, m);
    schednetisr(isr);
    ifp->if_ipackets++;
    ifp->if_ibytes += m->m_pkthdr.len;
    _sce_pspnet_splunlock(s);
    return 0;
}

/* Subroutine lortrequest - Address 0x0000FD58 */
void lortrequest(s32 cmd __attribute__((unused)), struct rtentry *rt, struct sockaddr *sa __attribute__((unused)))
{
    if (rt)
        rt->rt_rmx.rmx_mtu = LOMTU;
}

/*
 * Process an ioctl request.
 */
/* Subroutine loioctl - Address 0x0000FC58 */
s32 loioctl(struct ifnet *ifp, u32 cmd, char *data)
{
    struct ifaddr *ifa;
    struct ifreq *ifr;
    s32 error = 0;

    switch (cmd) {
    case SIOCSIFADDR:
        ifp->if_flags |= IFF_UP;
        ifa = (struct ifaddr *)data;
        if (ifa != 0)
            ifa->ifa_rtrequest = lortrequest;
        /*
         * Everything else is done at a higher level.
         */
        break;

    case SIOCADDMULTI:
    case SIOCDELMULTI:
        ifr = (struct ifreq *)data;
        if (ifr == 0) {
            error = EAFNOSUPPORT; /* XXX */
            break;
        }
        switch (ifr->ifr_addr.sa_family) {
        case AF_INET:
            break;

        default:
            error = EAFNOSUPPORT;
            break;
        }
        break;

    default:
        error = EINVAL;
    }
    return error;
}
