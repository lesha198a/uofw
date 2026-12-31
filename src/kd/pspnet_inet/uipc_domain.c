/*	$NetBSD: uipc_domain.c,v 1.31 2000/03/30 09:27:14 augustss Exp $	*/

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
 *	@(#)uipc_domain.c	8.3 (Berkeley) 2/14/95
 */

/*
 * This is NetBSD 1.5's sys/kern/uipc_domain.c as Sony ships it in pspnet_inet.prx 6.60, changed as follows:
 *  - the domains are those of the Internet, ARP and routing,
 *  - the maximal header lengths are kept by sceNetIfhandle,
 *  - domaininit() clears the variables, so that the module can be initialized again, and returns 0,
 *  - domainterm() is new, and does nothing.
 */

#include "inet_int.h"

#include "domain.h"
#include "protosw.h"
#include "socket.h"
#include "sysctl.h"

void pffasttimo(void *);
void pfslowtimo(void *);

struct domain *domains; /* 0x323F0 */

static SceNetCallout pffasttimo_ch; /* 0x34A3C */
static SceNetCallout pfslowtimo_ch; /* 0x34A60 */

/*
 * Current time values for fast and slow timeouts.  We can use u_int
 * relatively safely.  The fast timer will roll over in 27 years and
 * the slow timer in 68 years.
 */
u32 pfslowtimo_now; /* 0x34A38 */
u32 pffasttimo_now; /* 0x34A84 */

#define ADDDOMAIN(x)                          \
    {                                         \
        extern struct domain x##domain;       \
        x##domain.dom_next = domains;         \
        domains = &x##domain;                 \
    }

/* Subroutine domaininit - Address 0x00002A1C */
s32 domaininit(void)
{
    struct domain *dp;
    struct protosw *pr;
    s32 linkhdr, protohdr, hdr, datalen;

    pfslowtimo_now = 0;
    pffasttimo_now = 0;
    domains = NULL;

    /*
     * KAME NOTE: ADDDOMAIN(route) is moved to the last part so that
     * it will be initialized as the *first* element.  confusing!
     */
    ADDDOMAIN(inet);
    ADDDOMAIN(arp);
    ADDDOMAIN(route);

    for (dp = domains; dp; dp = dp->dom_next) {
        if (dp->dom_init)
            (*dp->dom_init)();
        for (pr = dp->dom_protosw; pr < dp->dom_protoswNPROTOSW; pr++)
            if (pr->pr_init)
                (*pr->pr_init)();
    }

    _sce_pspnet_get_mbuf_variables(&linkhdr, &protohdr, &hdr, &datalen);
    if (linkhdr < 16) /* XXX */
        linkhdr = 16;
    hdr = linkhdr + protohdr;
    datalen = MHLEN - hdr;
    _sce_pspnet_set_mbuf_variables(linkhdr, protohdr, hdr, datalen);

    _sce_pspnet_callout_init(&pffasttimo_ch);
    _sce_pspnet_callout_init(&pfslowtimo_ch);

    _sce_pspnet_callout_reset(&pffasttimo_ch, 1, pffasttimo, NULL);
    _sce_pspnet_callout_reset(&pfslowtimo_ch, 1, pfslowtimo, NULL);
    return 0;
}

/* Subroutine domainterm - Address 0x00002B90 */
void domainterm(void)
{
}

/* Subroutine pffinddomain - Address 0x00002B98 */
inline struct domain *pffinddomain(s32 family)
{
    struct domain *dp;

    for (dp = domains; dp != NULL; dp = dp->dom_next)
        if (dp->dom_family == family)
            break;
    return dp;
}

/* Subroutine pffindtype - Address 0x00002BC8 */
struct protosw *pffindtype(s32 family, s32 type)
{
    struct domain *dp;
    struct protosw *pr;

    dp = pffinddomain(family);
    if (dp == NULL)
        return NULL;

    for (pr = dp->dom_protosw; pr < dp->dom_protoswNPROTOSW; pr++)
        if (pr->pr_type && pr->pr_type == type)
            return pr;

    return NULL;
}

/* Subroutine pffindproto - Address 0x00002C44 */
struct protosw *pffindproto(s32 family, s32 protocol, s32 type)
{
    struct domain *dp;
    struct protosw *pr;
    struct protosw *maybe = NULL;

    if (family == 0)
        return NULL;

    dp = pffinddomain(family);
    if (dp == NULL)
        return NULL;

    for (pr = dp->dom_protosw; pr < dp->dom_protoswNPROTOSW; pr++) {
        if ((pr->pr_protocol == protocol) && (pr->pr_type == type))
            return pr;

        if (type == SOCK_RAW && pr->pr_type == SOCK_RAW && pr->pr_protocol == 0 && maybe == NULL)
            maybe = pr;
    }
    return maybe;
}

/* Subroutine net_sysctl - Address 0x00002D00 */
s32 net_sysctl(s32 *name, u32 namelen, void *oldp, u32 *oldlenp, void *newp, u32 newlen)
{
    struct domain *dp;
    struct protosw *pr;
    s32 family, protocol;

    /*
     * All sysctl names at this level are nonterminal;
     * next two components are protocol family and protocol number,
     * then at least one additional component.
     */
    if (namelen < 2)
        return EISDIR; /* overloaded */
    family = name[0];

    if (family == 0)
        return 0;
    for (dp = domains; dp; dp = dp->dom_next)
        if (dp->dom_family == family)
            break;
    if (dp == NULL)
        return ENOPROTOOPT;
    if (namelen < 3)
        return EISDIR; /* overloaded */
    protocol = name[1];
    for (pr = dp->dom_protosw; pr < dp->dom_protoswNPROTOSW; pr++)
        if (pr->pr_protocol == protocol && pr->pr_sysctl)
            return (*pr->pr_sysctl)(name + 2, namelen - 2, oldp, oldlenp, newp, newlen);
    return ENOPROTOOPT;
}

/* Subroutine pfctlinput - Address 0x00002DC4 */
void pfctlinput(s32 cmd, struct sockaddr *sa)
{
    struct domain *dp;
    struct protosw *pr;

    for (dp = domains; dp; dp = dp->dom_next)
        for (pr = dp->dom_protosw; pr < dp->dom_protoswNPROTOSW; pr++)
            if (pr->pr_ctlinput)
                (*pr->pr_ctlinput)(cmd, sa, NULL);
}

/* Subroutine pfslowtimo - Address 0x00002E60 */
void pfslowtimo(void *arg __attribute__((unused)))
{
    struct domain *dp;
    struct protosw *pr;

    pfslowtimo_now++;

    for (dp = domains; dp; dp = dp->dom_next)
        for (pr = dp->dom_protosw; pr < dp->dom_protoswNPROTOSW; pr++)
            if (pr->pr_slowtimo)
                (*pr->pr_slowtimo)();
    _sce_pspnet_callout_reset(&pfslowtimo_ch, HZ / 2, pfslowtimo, NULL);
}

/* Subroutine pffasttimo - Address 0x00002F04 */
void pffasttimo(void *arg __attribute__((unused)))
{
    struct domain *dp;
    struct protosw *pr;

    pffasttimo_now++;

    for (dp = domains; dp; dp = dp->dom_next)
        for (pr = dp->dom_protosw; pr < dp->dom_protoswNPROTOSW; pr++)
            if (pr->pr_fasttimo)
                (*pr->pr_fasttimo)();
    _sce_pspnet_callout_reset(&pffasttimo_ch, HZ / 5, pffasttimo, NULL);
}
