/*	$NetBSD: if_spppsubr.c,v 1.46.4.19 2003/07/10 15:40:45 tron Exp $	 */

/*
 * Synchronous PPP/Cisco link level subroutines.
 * Keepalive protocol implemented in both Cisco and PPP modes.
 *
 * Copyright (C) 1994-1996 Cronyx Engineering Ltd.
 * Author: Serge Vakulenko, <vak@cronyx.ru>
 *
 * Heavily revamped to conform to RFC 1661.
 * Copyright (C) 1997, Joerg Wunsch.
 *
 * RFC2472 IPv6CP support.
 * Copyright (C) 2000, Jun-ichiro itojun Hagino <itojun@iijlab.net>.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 * 1. Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright notice,
 *    this list of conditions and the following disclaimer in the documentation
 *    and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE FREEBSD PROJECT ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE FREEBSD PROJECT OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 *
 * From: Version 2.4, Thu Apr 30 17:17:21 MSD 1997
 *
 * From: if_spppsubr.c,v 1.39 1998/04/04 13:26:03 phk Exp
 *
 * From: Id: if_spppsubr.c,v 1.23 1999/02/23 14:47:50 hm Exp
 */

/*
 * This is NetBSD 1.5's sys/net/if_spppsubr.c as Sony ships it in pspnet_inet.prx 6.60. The changes:
 *  - only PPP as a client is left: Cisco HDLC, IPv6CP, being the authenticator, logs and the loopback detection are
 *    gone;
 *  - ifconfig's link0/link1 (passive and auto-dial), the fast queue, the idle timeout and the list of interfaces of the
 *    keepalive are gone, there is only one interface;
 *  - IPCP does not set the addresses of the interface: the user reads them with an ioctl. It also negotiates the DNS
 *    servers and Van Jacobson compression, and LCP the async control character map and the field compressions;
 *  - the lower layer registers the interface functions in pspnet.prx.
 */

#include "inet_int.h"

#include "queue.h"
#include "socket.h"
#include "if.h"
#include "route.h"
#include "in.h"
#include "in_var.h"
#include "ip.h"
#include "if_types.h"
#include "if_ether.h"
#include "slcompress.h"
#include "sockio.h"
#include "if_sppp.h"

#define MAXALIVECNT         3 /* max. missed alive packets */

#define CONF_REQ            1 /* PPP configure request */
#define CONF_ACK            2 /* PPP configure acknowledge */
#define CONF_NAK            3 /* PPP configure negative ack */
#define CONF_REJ            4 /* PPP configure reject */
#define TERM_REQ            5 /* PPP terminate request */
#define TERM_ACK            6 /* PPP terminate acknowledge */
#define CODE_REJ            7 /* PPP code reject */
#define PROTO_REJ           8 /* PPP protocol reject */
#define ECHO_REQ            9 /* PPP echo request */
#define ECHO_REPLY          10 /* PPP echo reply */
#define DISC_REQ            11 /* PPP discard request */

#define LCP_OPT_MRU         1 /* maximum receive unit */
#define LCP_OPT_ASYNC_MAP   2 /* async control character map */
#define LCP_OPT_AUTH_PROTO  3 /* authentication protocol */
#define LCP_OPT_MAGIC       5 /* magic number */
#define LCP_OPT_PROTO_COMP  7 /* protocol field compression */
#define LCP_OPT_ADDR_COMP   8 /* address/control field compression */

#define IPCP_OPT_COMPRESSION 2 /* IP compression protocol */
#define IPCP_OPT_ADDRESS    3 /* local IP address */
#define IPCP_OPT_PRIMDNS    129 /* primary remote dns address */
#define IPCP_OPT_SECDNS     131 /* secondary remote dns address */

/* The bits of the DNS options in ipcp.opts. */
#define IPCP_OPTS_PRIMDNS   0x20000000
#define IPCP_OPTS_SECDNS    0x80000000

#define PAP_REQ             1 /* PAP name/password request */
#define PAP_ACK             2 /* PAP acknowledge */
#define PAP_NAK             3 /* PAP fail */

#define CHAP_CHALLENGE      1 /* CHAP challenge request */
#define CHAP_RESPONSE       2 /* CHAP challenge response */
#define CHAP_SUCCESS        3 /* CHAP response ok */
#define CHAP_FAILURE        4 /* CHAP response failed */

#define CHAP_MD5            5 /* hash algorithm - MD5 */

/* The VJ compression option offered: protocol 0x002D, max slot id 15, compressed slot id. */
#define SPPP_VJ_OPT         0x002D0F01

/* states are named and numbered according to RFC 1661 */
#define STATE_INITIAL       0
#define STATE_STARTING      1
#define STATE_CLOSED        2
#define STATE_STOPPED       3
#define STATE_CLOSING       4
#define STATE_STOPPING      5
#define STATE_REQ_SENT      6
#define STATE_ACK_RCVD      7
#define STATE_ACK_SENT      8
#define STATE_OPENED        9

struct ppp_header {
    u8 address;
    u8 control;
    u16 protocol;
} __attribute__((__packed__));
#define PPP_HEADER_LEN sizeof(struct ppp_header)

struct lcp_header {
    u8 type;
    u8 ident;
    u16 len;
} __attribute__((__packed__));
#define LCP_HEADER_LEN sizeof(struct lcp_header)

/* The big-endian value of a 16-bit field of a header, read byte by byte. */
#define GET_BE16(p)         ((((u8 *)(p))[0] << 8) + ((u8 *)(p))[1])

/* The context of sceKernelUtilsMd5Block*(), its content is not used here. */
typedef struct {
    u32 unk0[24];
} SceKernelUtilsMd5Context;

s32 sceKernelUtilsMd5BlockInit(SceKernelUtilsMd5Context *ctx);
s32 sceKernelUtilsMd5BlockUpdate(SceKernelUtilsMd5Context *ctx, u8 *data, u32 size);
s32 sceKernelUtilsMd5BlockResult(SceKernelUtilsMd5Context *ctx, u8 *digest);

/*
 * We follow the spelling and capitalization of RFC 1661 here, to make it easier comparing with the standard.  Please
 * refer to this RFC in case you can't make sense out of these abbreviation; it will also explain the semantics related
 * to the various events and actions.
 */
struct cp {
    u16 proto; /* PPP control protocol number */
    u8 protoidx; /* index into state table in struct sppp */
    u8 flags;
#define CP_LCP              0x01 /* this is the LCP */
#define CP_AUTH             0x02 /* this is an authentication protocol */
#define CP_NCP              0x04 /* this is a NCP */
#define CP_QUAL             0x08 /* this is a quality reporting protocol */
    const char *name; /* name of this control protocol */
    /* event handlers */
    void (*Up)(struct sppp *sp);
    void (*Down)(struct sppp *sp);
    void (*Open)(struct sppp *sp);
    void (*Close)(struct sppp *sp);
    void (*TO)(void *sp);
    s32 (*RCR)(struct sppp *sp, struct lcp_header *h, s32 len);
    void (*RCN_rej)(struct sppp *sp, struct lcp_header *h, s32 len);
    void (*RCN_nak)(struct sppp *sp, struct lcp_header *h, s32 len);
    /* actions */
    void (*tlu)(struct sppp *sp);
    void (*tld)(struct sppp *sp);
    void (*tls)(struct sppp *sp);
    void (*tlf)(struct sppp *sp);
    void (*scr)(struct sppp *sp);
};

static SceNetCallout keepalive_ch;

static void sppp_cp_input(const struct cp *cp, struct sppp *sp, struct mbuf *m);
static void sppp_cp_send(struct sppp *sp, u16 proto, u8 type, u8 ident, u16 len, void *data);
static void sppp_cp_change_state(const struct cp *cp, struct sppp *sp, s32 newstate);
static void sppp_auth_send(const struct cp *cp, struct sppp *sp, u32 type, u32 id, ...);

static void sppp_to_event(const struct cp *cp, struct sppp *sp);

static void sppp_null(struct sppp *sp);

static void sppp_lcp_up(struct sppp *sp);
static void sppp_lcp_down(struct sppp *sp);
static void sppp_lcp_open(struct sppp *sp);
static void sppp_lcp_close(struct sppp *sp);
static void sppp_lcp_TO(void *sp);
static s32 sppp_lcp_RCR(struct sppp *sp, struct lcp_header *h, s32 len);
static void sppp_lcp_RCN_rej(struct sppp *sp, struct lcp_header *h, s32 len);
static void sppp_lcp_RCN_nak(struct sppp *sp, struct lcp_header *h, s32 len);
static void sppp_lcp_tlu(struct sppp *sp);
static void sppp_lcp_tld(struct sppp *sp);
static void sppp_lcp_tls(struct sppp *sp);
static void sppp_lcp_tlf(struct sppp *sp);
static void sppp_lcp_scr(struct sppp *sp);
static void sppp_lcp_check_and_close(struct sppp *sp);
static s32 sppp_ncp_check(struct sppp *sp);

static void sppp_ipcp_up(struct sppp *sp);
static void sppp_ipcp_down(struct sppp *sp);
static void sppp_ipcp_open(struct sppp *sp);
static void sppp_ipcp_close(struct sppp *sp);
static void sppp_ipcp_TO(void *sp);
static s32 sppp_ipcp_RCR(struct sppp *sp, struct lcp_header *h, s32 len);
static void sppp_ipcp_RCN_rej(struct sppp *sp, struct lcp_header *h, s32 len);
static void sppp_ipcp_RCN_nak(struct sppp *sp, struct lcp_header *h, s32 len);
static void sppp_ipcp_tlu(struct sppp *sp);
static void sppp_ipcp_tld(struct sppp *sp);
static void sppp_ipcp_tls(struct sppp *sp);
static void sppp_ipcp_tlf(struct sppp *sp);
static void sppp_ipcp_scr(struct sppp *sp);

static void sppp_pap_input(struct sppp *sp, struct mbuf *m);
static void sppp_pap_open(struct sppp *sp);
static void sppp_pap_close(struct sppp *sp);
static void sppp_pap_TO(void *sp);
static void sppp_pap_my_TO(void *sp);
static void sppp_pap_tlu(struct sppp *sp);
static void sppp_pap_tld(struct sppp *sp);
static void sppp_pap_scr(struct sppp *sp);

static void sppp_chap_input(struct sppp *sp, struct mbuf *m);
static void sppp_chap_open(struct sppp *sp);
static void sppp_chap_close(struct sppp *sp);
static void sppp_chap_TO(void *sp);
static void sppp_chap_my_TO(void *sp);
static void sppp_chap_tlu(struct sppp *sp);
static void sppp_chap_tld(struct sppp *sp);
static void sppp_chap_scr(struct sppp *sp);

static s32 sppp_params(struct sppp *sp, s32 cmd, void *data);
static void sppp_keepalive(void *sp);
static void sppp_phase_network(struct sppp *sp);
static void sppp_compress_tcp(struct sppp *sp, struct mbuf *m);
static struct mbuf *sppp_uncompress_tcp(struct sppp *sp, struct mbuf *m);
static s32 sppp_strnlen(const char *s, s32 maxlen);

/* our control protocol descriptors */
static const struct cp lcp = { PPP_LCP, IDX_LCP, CP_LCP, "lcp", sppp_lcp_up, sppp_lcp_down, sppp_lcp_open,
    sppp_lcp_close, sppp_lcp_TO, sppp_lcp_RCR, sppp_lcp_RCN_rej, sppp_lcp_RCN_nak, sppp_lcp_tlu, sppp_lcp_tld,
    sppp_lcp_tls, sppp_lcp_tlf, sppp_lcp_scr };

static const struct cp ipcp = { PPP_IPCP, IDX_IPCP, CP_NCP, "ipcp", sppp_ipcp_up, sppp_ipcp_down, sppp_ipcp_open,
    sppp_ipcp_close, sppp_ipcp_TO, sppp_ipcp_RCR, sppp_ipcp_RCN_rej, sppp_ipcp_RCN_nak, sppp_ipcp_tlu, sppp_ipcp_tld,
    sppp_ipcp_tls, sppp_ipcp_tlf, sppp_ipcp_scr };

static const struct cp pap = { PPP_PAP, IDX_PAP, CP_AUTH, "pap", sppp_null, sppp_null, sppp_pap_open, sppp_pap_close,
    sppp_pap_TO, 0, 0, 0, sppp_pap_tlu, sppp_pap_tld, sppp_null, sppp_null, sppp_pap_scr };

static const struct cp chap = { PPP_CHAP, IDX_CHAP, CP_AUTH, "chap", sppp_null, sppp_null, sppp_chap_open,
    sppp_chap_close, sppp_chap_TO, 0, 0, 0, sppp_chap_tlu, sppp_chap_tld, sppp_null, sppp_null, sppp_chap_scr };

static const struct cp *cps[IDX_COUNT] = {
    &lcp, /* IDX_LCP */
    &ipcp, /* IDX_IPCP */
    &pap, /* IDX_PAP */
    &chap, /* IDX_CHAP */
};

/*
 * Exported functions, comprising our interface to the lower layer.
 */

/*
 * Process the received packet.
 */
/* Subroutine sppp_input - Address 0x00028F4C */
void sppp_input(struct ifnet *ifp, struct mbuf *m)
{
    struct ppp_header *h;
    struct ifqueue *inq = NULL;
    u16 protocol;
    s32 s;
    struct sppp *sp = (struct sppp *)ifp;

    if (ifp->if_flags & IFF_UP)
        /* Count received bytes, add hardware framing */
        ifp->if_ibytes += m->m_pkthdr.len + sp->pp_framebytes;

    if (m->m_pkthdr.len <= (s32)PPP_HEADER_LEN)
        /* Too small packet, drop it. */
        goto drop;
    if (sp->peer_comp_opt != 0) {
        m = sppp_uncompress_tcp(sp, m);
        if (m == NULL)
            goto drop;
    }

    if (sp->pp_flags & PP_NOFRAMING) {
        sceKernelMemcpy(&protocol, mtod(m, void *), 2);
        protocol = ntohs(protocol);
        sceNetMAdj(m, 2);
    } else {
        /* Get PPP header. */
        h = mtod(m, struct ppp_header *);
        sceNetMAdj(m, PPP_HEADER_LEN);

        if (h->address != PPP_ALLSTATIONS || h->control != PPP_UI)
            goto drop; /* Invalid PPP packet. */
        protocol = GET_BE16(&h->protocol);
    }

    switch (protocol) {
    default:
        if (sp->state[IDX_LCP] == STATE_OPENED) {
            u16 prot = htons(protocol);

            sppp_cp_send(sp, PPP_LCP, PROTO_REJ, ++sp->pp_seq[IDX_LCP], m->m_pkthdr.len + 2, &prot);
        }
        ++ifp->if_noproto;
        goto drop;
    case PPP_LCP:
        sppp_cp_input(&lcp, sp, m);
        sceNetMFreem(m);
        return;
    case PPP_PAP:
        if (sp->pp_phase >= SPPP_PHASE_AUTHENTICATE)
            sppp_pap_input(sp, m);
        sceNetMFreem(m);
        return;
    case PPP_CHAP:
        if (sp->pp_phase >= SPPP_PHASE_AUTHENTICATE)
            sppp_chap_input(sp, m);
        sceNetMFreem(m);
        return;
    case PPP_IPCP:
        if (sp->pp_phase == SPPP_PHASE_NETWORK)
            sppp_cp_input(&ipcp, sp, m);
        sceNetMFreem(m);
        return;
    case PPP_IP:
        if (sp->state[IDX_IPCP] == STATE_OPENED) {
            _sce_pspnet_schednetintr(NETISR_IP);
            inq = _sce_pspnet_inet_ipintrq();
        }
        break;
    }

    if ((ifp->if_flags & IFF_UP) == 0 || inq == NULL)
        goto drop;

    /* Check queue. */
    s = _sce_pspnet_spllock();
    if (IF_QFULL(inq)) {
        /* Queue overflow. */
        IF_DROP(inq);
        _sce_pspnet_splunlock(s);
        goto drop;
    }
    IF_ENQUEUE(inq, m);
    _sce_pspnet_splunlock(s);
    return;

drop:
    ++ifp->if_ierrors;
    ++ifp->if_iqdrops;
    sceNetMFreem(m);
}

/*
 * Enqueue transmit packet.
 */
/* Subroutine sppp_output - Address 0x00029288 */
s32 sppp_output(struct ifnet *ifp, struct mbuf *m, struct sockaddr *dst, struct rtentry *rt __attribute__((unused)))
{
    struct sppp *sp = (struct sppp *)ifp;
    struct ppp_header *h = NULL;
    s32 s, len, rv = 0;
    u16 protocol;

    s = _sce_pspnet_spllock();

    if ((ifp->if_flags & (IFF_UP | IFF_RUNNING)) != (IFF_UP | IFF_RUNNING)) {
        sceNetMFreem(m);
        _sce_pspnet_splunlock(s);
        return ENETDOWN;
    }

    if (dst->sa_family == AF_INET) {
        struct ip *ip = NULL;

        if (m->m_len >= (s32)sizeof(struct ip))
            ip = mtod(m, struct ip *);

        /*
         * When using dynamic local IP address assignment by using 0.0.0.0 as a local address, the first TCP session
         * will not connect because the local TCP checksum is computed using 0.0.0.0 which will later become our real
         * IP address so the TCP checksum computed at the remote end will become invalid. So we
         * - don't let packets with src ip addr 0 thru
         * - we flag TCP packets with src ip 0 as an error
         */
        if (ip && ip->ip_src.s_addr == 0) {
            u8 proto = ip->ip_p;

            sceNetMFreem(m);
            _sce_pspnet_splunlock(s);
            if (proto == IPPROTO_TCP)
                return EADDRNOTAVAIL;
            else
                return 0;
        }
    }

    if ((sp->pp_flags & PP_NOFRAMING) == 0) {
        /*
         * Prepend general data packet PPP header. For now, IP only.
         */
        M_PREPEND(m, PPP_HEADER_LEN, M_DONTWAIT);
        if (!m) {
            ++ifp->if_oerrors;
            _sce_pspnet_splunlock(s);
            return ENOBUFS;
        }
        /*
         * May want to check size of packet (albeit due to the implementation it's always enough)
         */
        h = mtod(m, struct ppp_header *);
        h->address = PPP_ALLSTATIONS; /* broadcast address */
        h->control = PPP_UI; /* Unnumbered Info */
    }

    switch (dst->sa_family) {
    case AF_INET: /* Internet Protocol */
        /*
         * Don't choke with an ENETDOWN early.  It's possible that we just started dialing out, so don't drop the
         * packet immediately.  If we notice that we run out of buffer space below, we will however remember that we
         * are not ready to carry IP packets, and return ENETDOWN, as opposed to ENOBUFS.
         */
        protocol = htons(PPP_IP);
        if (sp->state[IDX_IPCP] != STATE_OPENED)
            rv = ENETDOWN;
        if (sp->comp_opt != 0)
            sppp_compress_tcp(sp, m);
        break;
    default:
        sceNetMFreem(m);
        ++ifp->if_oerrors;
        _sce_pspnet_splunlock(s);
        return EAFNOSUPPORT;
    }

    if (sp->pp_flags & PP_NOFRAMING) {
        M_PREPEND(m, sizeof(u16), M_DONTWAIT);
        if (m == NULL) {
            ++ifp->if_oerrors;
            _sce_pspnet_splunlock(s);
            return ENOBUFS;
        }
        sceKernelMemcpy(mtod(m, void *), &protocol, 2);
    } else {
        sceKernelMemcpy(&h->protocol, &protocol, 2);
    }

    /*
     * Queue message on interface, and start output if interface not yet active.
     */
    len = m->m_pkthdr.len;
    if (IF_QFULL(&ifp->if_snd)) {
        IF_DROP(&ifp->if_snd);
        sceNetMFreem(m);
        if (rv == 0)
            rv = ENOBUFS;
    } else
        IF_ENQUEUE(&ifp->if_snd, m);
    if (rv != 0) {
        ++ifp->if_oerrors;
        _sce_pspnet_splunlock(s);
        return rv;
    }

    if (!(ifp->if_flags & IFF_OACTIVE))
        (*ifp->if_start)(ifp);

    /*
     * Count output packets and bytes. The packet length includes header + additional hardware framing according to
     * RFC 1333.
     */
    ifp->if_obytes += len + sp->pp_framebytes;
    _sce_pspnet_splunlock(s);
    return 0;
}

/*
 * Flush the interface output queue.
 */
/* Subroutine sppp_flush - Address 0x0002964C */
void sppp_flush(struct ifnet *ifp)
{
    struct sppp *sp = (struct sppp *)ifp;

    IF_PURGE(&sp->pp_if.if_snd);
    IF_PURGE(&sp->pp_cpq);
}

/*
 * Get next packet to send.
 */
/* Subroutine sppp_dequeue - Address 0x000296DC */
struct mbuf *sppp_dequeue(struct ifnet *ifp)
{
    struct sppp *sp = (struct sppp *)ifp;
    struct mbuf *m;
    s32 s;

    s = _sce_pspnet_spllock();
    /*
     * Process only the control protocol queue until we have at least one NCP open.
     */
    IF_DEQUEUE(&sp->pp_cpq, m);
    if (m == NULL && sppp_ncp_check(sp))
        IF_DEQUEUE(&sp->pp_if.if_snd, m);
    _sce_pspnet_splunlock(s);
    return m;
}

/*
 * Process an ioctl request.  Called on low priority level.
 */
/* Subroutine sppp_ioctl - Address 0x0002978C */
s32 sppp_ioctl(struct ifnet *ifp, u32 cmd, void *data)
{
    struct ifreq *ifr = (struct ifreq *)data;
    struct sppp *sp = (struct sppp *)ifp;
    s32 s, error = 0, going_up, going_down;

    s = _sce_pspnet_spllock();
    switch (cmd) {
    case SIOCAIFADDR:
    case SIOCSIFDSTADDR:
        break;

    case SIOCSIFADDR:
        _sce_pspnet_if_up(ifp);
        /* fall through... */

    case SIOCSIFFLAGS:
        going_up = (ifp->if_flags & (IFF_UP | IFF_RUNNING)) == IFF_UP;
        going_down = (ifp->if_flags & (IFF_UP | IFF_RUNNING)) == IFF_RUNNING;

        if (going_up || going_down)
            lcp.Close(sp);
        if (going_up) {
            ifp->if_flags |= IFF_RUNNING;
            lcp.Open(sp);
        } else if (going_down) {
            sppp_flush(ifp);
            ifp->if_flags &= ~IFF_RUNNING;
        }

        break;

    case SIOCADDMULTI:
    case SIOCDELMULTI:
        break;

    case SIOCSIFMTU:
        if (ifr->ifr_mtu < 128 || (u32)ifr->ifr_mtu > sp->lcp.their_mru)
            error = EINVAL;
        else
            ifp->if_mtu = ifr->ifr_mtu;
        break;

    case SIOCGIFMTU:
        ifr->ifr_mtu = ifp->if_mtu;
        break;

    case SPPPGETIPCPCFG:
    case SPPPSETAUTHCFG:
    case SPPPSETLCPCFG:
    case SPPPGETPHASE:
    case SPPPRESET:
    case SPPPGETPROGRESS:
        error = sppp_params(sp, cmd, data);
        break;

    default:
        error = ENOTTY;
    }
    _sce_pspnet_splunlock(s);
    return error;
}

/*
 * PPP protocol implementation.
 */

/*
 * Send PPP control protocol packet.
 */
/* Subroutine sppp_cp_send - Address 0x000299C0 */
static void sppp_cp_send(struct sppp *sp, u16 proto, u8 type, u8 ident, u16 len, void *data)
{
    struct ifnet *ifp = &sp->pp_if;
    struct ppp_header *h;
    struct lcp_header *lh;
    struct mbuf *m;
    u32 pkthdrlen;
    u16 nproto, nlen;

    pkthdrlen = (sp->pp_flags & PP_NOFRAMING) ? 2 : PPP_HEADER_LEN;

    if (len > MHLEN - pkthdrlen - LCP_HEADER_LEN)
        len = MHLEN - pkthdrlen - LCP_HEADER_LEN;
    MGETHDR(m, M_DONTWAIT, MT_DATA);
    if (!m)
        return;
    m->m_pkthdr.len = m->m_len = pkthdrlen + LCP_HEADER_LEN + len;
    m->m_pkthdr.rcvif = 0;

    h = mtod(m, struct ppp_header *);
    nproto = htons(proto);
    if (sp->pp_flags & PP_NOFRAMING) {
        sceKernelMemcpy(h, &nproto, 2);
        lh = (struct lcp_header *)((u8 *)h + 2);
    } else {
        h->address = PPP_ALLSTATIONS; /* broadcast address */
        h->control = PPP_UI; /* Unnumbered Info */
        sceKernelMemcpy(&h->protocol, &nproto, 2); /* Link Control Protocol */
        lh = (struct lcp_header *)(h + 1);
    }
    lh->type = type;
    lh->ident = ident;
    nlen = htons(LCP_HEADER_LEN + len);
    sceKernelMemcpy(&lh->len, &nlen, 2);
    if (len)
        sceNetBcopy(data, lh + 1, len);

    if (IF_QFULL(&sp->pp_cpq)) {
        IF_DROP(&ifp->if_snd);
        sceNetMFreem(m);
        ++ifp->if_oerrors;
        return;
    } else
        IF_ENQUEUE(&sp->pp_cpq, m);
    if (!(ifp->if_flags & IFF_OACTIVE))
        (*ifp->if_start)(ifp);
    ifp->if_obytes += m->m_pkthdr.len + sp->pp_framebytes;
}

/*
 * The generic part of all Up/Down/Open/Close/TO event handlers. Basically, the state transition handling in the
 * automaton.
 */
static void sppp_up_event(const struct cp *cp, struct sppp *sp)
{
    switch (sp->state[cp->protoidx]) {
    case STATE_INITIAL:
        sppp_cp_change_state(cp, sp, STATE_CLOSED);
        break;
    case STATE_STARTING:
        sp->rst_counter[cp->protoidx] = sp->lcp.max_configure;
        (cp->scr)(sp);
        sppp_cp_change_state(cp, sp, STATE_REQ_SENT);
        break;
    }
}

static void sppp_down_event(const struct cp *cp, struct sppp *sp)
{
    switch (sp->state[cp->protoidx]) {
    case STATE_CLOSED:
    case STATE_CLOSING:
        sppp_cp_change_state(cp, sp, STATE_INITIAL);
        break;
    case STATE_STOPPED:
        (cp->tls)(sp);
        /* fall through */
    case STATE_STOPPING:
    case STATE_REQ_SENT:
    case STATE_ACK_RCVD:
    case STATE_ACK_SENT:
        sppp_cp_change_state(cp, sp, STATE_STARTING);
        break;
    case STATE_OPENED:
        (cp->tld)(sp);
        sppp_cp_change_state(cp, sp, STATE_STARTING);
        break;
    }
}

static void sppp_open_event(const struct cp *cp, struct sppp *sp)
{
    switch (sp->state[cp->protoidx]) {
    case STATE_INITIAL:
        (cp->tls)(sp);
        sppp_cp_change_state(cp, sp, STATE_STARTING);
        break;
    case STATE_STARTING:
        break;
    case STATE_CLOSED:
        sp->rst_counter[cp->protoidx] = sp->lcp.max_configure;
        (cp->scr)(sp);
        sppp_cp_change_state(cp, sp, STATE_REQ_SENT);
        break;
    case STATE_STOPPED:
    case STATE_STOPPING:
    case STATE_REQ_SENT:
    case STATE_ACK_RCVD:
    case STATE_ACK_SENT:
    case STATE_OPENED:
        break;
    case STATE_CLOSING:
        sppp_cp_change_state(cp, sp, STATE_STOPPING);
        break;
    }
}

static void sppp_close_event(const struct cp *cp, struct sppp *sp)
{
    switch (sp->state[cp->protoidx]) {
    case STATE_INITIAL:
    case STATE_CLOSED:
    case STATE_CLOSING:
        break;
    case STATE_STARTING:
        (cp->tlf)(sp);
        sppp_cp_change_state(cp, sp, STATE_INITIAL);
        break;
    case STATE_STOPPED:
        sppp_cp_change_state(cp, sp, STATE_CLOSED);
        break;
    case STATE_STOPPING:
        sppp_cp_change_state(cp, sp, STATE_CLOSING);
        break;
    case STATE_OPENED:
        (cp->tld)(sp);
        /* fall through */
    case STATE_REQ_SENT:
    case STATE_ACK_RCVD:
    case STATE_ACK_SENT:
        sp->rst_counter[cp->protoidx] = sp->lcp.max_terminate;
        sppp_cp_send(sp, cp->proto, TERM_REQ, ++sp->pp_seq[cp->protoidx], 0, 0);
        sppp_cp_change_state(cp, sp, STATE_CLOSING);
        break;
    }
}

/*
 * Handle incoming PPP control protocol packets.
 */
/* Subroutine sppp_cp_input - Address 0x00029BF8 */
static void sppp_cp_input(const struct cp *cp, struct sppp *sp, struct mbuf *m)
{
    struct ifnet *ifp = &sp->pp_if;
    struct lcp_header *h;
    s32 len = m->m_pkthdr.len;
    s32 rv;
    u8 *p;
    u32 nmagic;

    if (len < 4)
        return;
    h = mtod(m, struct lcp_header *);
    if (len > GET_BE16(&h->len))
        len = GET_BE16(&h->len);
    p = (u8 *)(h + 1);
    switch (h->type) {
    case CONF_REQ:
        if (len < 4) {
            ++ifp->if_ierrors;
            break;
        }
        /* handle states where RCR doesn't get a SCA/SCN */
        switch (sp->state[cp->protoidx]) {
        case STATE_CLOSING:
        case STATE_STOPPING:
            return;
        case STATE_CLOSED:
            sppp_cp_send(sp, cp->proto, TERM_ACK, h->ident, 0, 0);
            return;
        }
        rv = (cp->RCR)(sp, h, len);
        switch (sp->state[cp->protoidx]) {
        case STATE_OPENED:
            (cp->tld)(sp);
            (cp->scr)(sp);
            /* fall through... */
        case STATE_ACK_SENT:
        case STATE_REQ_SENT:
            sppp_cp_change_state(cp, sp, rv ? STATE_ACK_SENT : STATE_REQ_SENT);
            break;
        case STATE_STOPPED:
            sp->rst_counter[cp->protoidx] = sp->lcp.max_configure;
            (cp->scr)(sp);
            sppp_cp_change_state(cp, sp, rv ? STATE_ACK_SENT : STATE_REQ_SENT);
            break;
        case STATE_ACK_RCVD:
            if (rv) {
                sppp_cp_change_state(cp, sp, STATE_OPENED);
                (cp->tlu)(sp);
            } else
                sppp_cp_change_state(cp, sp, STATE_ACK_RCVD);
            break;
        default:
            ++ifp->if_ierrors;
        }
        break;
    case CONF_ACK:
        if (h->ident != sp->confid[cp->protoidx]) {
            ++ifp->if_ierrors;
            break;
        }
        switch (sp->state[cp->protoidx]) {
        case STATE_CLOSED:
        case STATE_STOPPED:
            sppp_cp_send(sp, cp->proto, TERM_ACK, h->ident, 0, 0);
            break;
        case STATE_CLOSING:
        case STATE_STOPPING:
            break;
        case STATE_REQ_SENT:
            sp->rst_counter[cp->protoidx] = sp->lcp.max_configure;
            sppp_cp_change_state(cp, sp, STATE_ACK_RCVD);
            break;
        case STATE_OPENED:
            (cp->tld)(sp);
            /* fall through */
        case STATE_ACK_RCVD:
            (cp->scr)(sp);
            sppp_cp_change_state(cp, sp, STATE_REQ_SENT);
            break;
        case STATE_ACK_SENT:
            sp->rst_counter[cp->protoidx] = sp->lcp.max_configure;
            sppp_cp_change_state(cp, sp, STATE_OPENED);
            (cp->tlu)(sp);
            break;
        default:
            ++ifp->if_ierrors;
        }
        break;
    case CONF_NAK:
    case CONF_REJ:
        if (h->ident != sp->confid[cp->protoidx]) {
            ++ifp->if_ierrors;
            break;
        }
        if (h->type == CONF_NAK)
            (cp->RCN_nak)(sp, h, len);
        else /* CONF_REJ */
            (cp->RCN_rej)(sp, h, len);

        switch (sp->state[cp->protoidx]) {
        case STATE_CLOSED:
        case STATE_STOPPED:
            sppp_cp_send(sp, cp->proto, TERM_ACK, h->ident, 0, 0);
            break;
        case STATE_REQ_SENT:
        case STATE_ACK_SENT:
            sp->rst_counter[cp->protoidx] = sp->lcp.max_configure;
            (cp->scr)(sp);
            break;
        case STATE_OPENED:
            (cp->tld)(sp);
            /* fall through */
        case STATE_ACK_RCVD:
            sppp_cp_change_state(cp, sp, STATE_ACK_SENT);
            (cp->scr)(sp);
            break;
        case STATE_CLOSING:
        case STATE_STOPPING:
            break;
        default:
            ++ifp->if_ierrors;
        }
        break;

    case TERM_REQ:
        switch (sp->state[cp->protoidx]) {
        case STATE_ACK_RCVD:
        case STATE_ACK_SENT:
            sppp_cp_change_state(cp, sp, STATE_REQ_SENT);
            /* fall through */
        case STATE_CLOSED:
        case STATE_STOPPED:
        case STATE_CLOSING:
        case STATE_STOPPING:
        case STATE_REQ_SENT:
sta:
            /* Send Terminate-Ack packet. */
            sppp_cp_send(sp, cp->proto, TERM_ACK, h->ident, 0, 0);
            break;
        case STATE_OPENED:
            (cp->tld)(sp);
            sp->rst_counter[cp->protoidx] = 0;
            sppp_cp_change_state(cp, sp, STATE_STOPPING);
            goto sta;
        default:
            ++ifp->if_ierrors;
        }
        break;
    case TERM_ACK:
        switch (sp->state[cp->protoidx]) {
        case STATE_CLOSED:
        case STATE_STOPPED:
        case STATE_REQ_SENT:
        case STATE_ACK_SENT:
            break;
        case STATE_CLOSING:
            (cp->tlf)(sp);
            sppp_cp_change_state(cp, sp, STATE_CLOSED);
            sppp_lcp_check_and_close(sp);
            break;
        case STATE_STOPPING:
            (cp->tlf)(sp);
            sppp_cp_change_state(cp, sp, STATE_STOPPED);
            sppp_lcp_check_and_close(sp);
            break;
        case STATE_ACK_RCVD:
            sppp_cp_change_state(cp, sp, STATE_REQ_SENT);
            break;
        case STATE_OPENED:
            (cp->tld)(sp);
            (cp->scr)(sp);
            sppp_cp_change_state(cp, sp, STATE_ACK_RCVD);
            break;
        default:
            ++ifp->if_ierrors;
        }
        break;
    case CODE_REJ:
        /* XXX catastrophic rejects (RXJ-) aren't handled yet. */
        switch (sp->state[cp->protoidx]) {
        case STATE_CLOSED:
        case STATE_STOPPED:
        case STATE_REQ_SENT:
        case STATE_ACK_SENT:
        case STATE_CLOSING:
        case STATE_STOPPING:
        case STATE_OPENED:
            break;
        case STATE_ACK_RCVD:
            sppp_cp_change_state(cp, sp, STATE_REQ_SENT);
            break;
        default:
            ++ifp->if_ierrors;
        }
        break;
    case PROTO_REJ: {
        const struct cp *upper;
        s32 i;
        u16 proto;

        upper = NULL;
        proto = p[0] << 8 | p[1];
        for (i = 0; i < IDX_COUNT; i++) {
            if (cps[i]->proto == proto) {
                upper = cps[i];
                break;
            }
        }

        /*
         * if we got RXJ+ against conf-req, the peer does not implement this particular protocol type.  terminate the
         * protocol.
         */
        if (upper) {
            if (sp->state[upper->protoidx] == STATE_REQ_SENT) {
                upper->Close(sp);
                break;
            }
        }

        /* XXX catastrophic rejects (RXJ-) aren't handled yet. */
        switch (sp->state[cp->protoidx]) {
        case STATE_CLOSED:
        case STATE_STOPPED:
        case STATE_REQ_SENT:
        case STATE_ACK_SENT:
        case STATE_CLOSING:
        case STATE_STOPPING:
        case STATE_OPENED:
            break;
        case STATE_ACK_RCVD:
            sppp_cp_change_state(cp, sp, STATE_REQ_SENT);
            break;
        default:
            ++ifp->if_ierrors;
        }
        break;
    }
    case DISC_REQ:
        if (cp->proto != PPP_LCP)
            goto illegal;
        /* Discard the packet. */
        break;
    case ECHO_REQ:
        if (cp->proto != PPP_LCP)
            goto illegal;
        if (sp->state[cp->protoidx] != STATE_OPENED) {
            ++ifp->if_ierrors;
            break;
        }
        if (len < 8)
            break;
        sceKernelMemcpy(&nmagic, h + 1, sizeof nmagic);
        if (ntohl(nmagic) == sp->lcp.magic)
            break; /* Line loopback mode. */
        nmagic = htonl(sp->lcp.magic);
        sceKernelMemcpy(h + 1, &nmagic, sizeof nmagic);
        sppp_cp_send(sp, PPP_LCP, ECHO_REPLY, h->ident, len - 4, h + 1);
        break;
    case ECHO_REPLY:
        if (cp->proto != PPP_LCP)
            goto illegal;
        if (h->ident != sp->lcp.echoid) {
            ++ifp->if_ierrors;
            break;
        }
        if (len < 8)
            break;
        sceKernelMemcpy(&nmagic, h + 1, sizeof nmagic);
        if (ntohl(nmagic) != sp->lcp.magic)
            sp->pp_alivecnt = 0;
        break;
    default:
        /* Unknown packet type -- send Code-Reject packet. */
illegal:
        sppp_cp_send(sp, cp->proto, CODE_REJ, ++sp->pp_seq[cp->protoidx], m->m_pkthdr.len, h);
        ++ifp->if_ierrors;
    }
}

/*
 * Change the state of a control protocol in the state automaton. Takes care of starting/stopping the restart timer.
 */
/* Subroutine sppp_cp_change_state - Address 0x0002A2A0 */
static void sppp_cp_change_state(const struct cp *cp, struct sppp *sp, s32 newstate)
{
    sp->state[cp->protoidx] = newstate;
    _sce_pspnet_callout_stop(&sp->ch[cp->protoidx]);
    switch (newstate) {
    case STATE_INITIAL:
    case STATE_STARTING:
    case STATE_CLOSED:
    case STATE_STOPPED:
    case STATE_OPENED:
        break;
    case STATE_CLOSING:
    case STATE_STOPPING:
    case STATE_REQ_SENT:
    case STATE_ACK_RCVD:
    case STATE_ACK_SENT:
        _sce_pspnet_callout_reset(&sp->ch[cp->protoidx], sp->lcp.timeout, cp->TO, sp);
        break;
    }
}

/*
 *--------------------------------------------------------------------------*
 *                                                                          *
 *                         The LCP implementation.                          *
 *                                                                          *
 *--------------------------------------------------------------------------*
 */
static void sppp_lcp_init(struct sppp *sp)
{
    sp->lcp.opts = (1 << LCP_OPT_MAGIC);
    sp->lcp.magic = 0;
    sp->state[IDX_LCP] = STATE_INITIAL;
    sp->fail_counter[IDX_LCP] = 0;
    sp->pp_seq[IDX_LCP] = 0;
    sp->pp_rseq[IDX_LCP] = 0;
    sp->lcp.protos = 0;
    sp->lcp.mru = sp->lcp.their_mru = sp->pp_if.if_mtu;
}

/* Subroutine sppp_lcp_open - Address 0x0002A354 */
static void sppp_lcp_open(struct sppp *sp)
{
    sp->pp_flags &= ~PP_NEEDAUTH;
    if (sp->lcp.flags & LCP_CFG_ASYNC_MAP) {
        sp->lcp.accm = 0xFFFFFFFF;
        sp->lcp.opts |= (1 << LCP_OPT_ASYNC_MAP);
    } else {
        sp->lcp.accm = 0;
        sp->lcp.opts &= ~(1 << LCP_OPT_ASYNC_MAP);
    }
    sp->lcp.their_accm = 0xFFFFFFFF;
    sp->lcp.their_pfc = 0;
    if (sp->lcp.flags & LCP_CFG_PROTO_COMP) {
        sp->lcp.pfc = 1;
        sp->lcp.opts |= (1 << LCP_OPT_PROTO_COMP);
    } else {
        sp->lcp.pfc = 0;
        sp->lcp.opts &= ~(1 << LCP_OPT_PROTO_COMP);
    }
    if (sp->lcp.flags & LCP_CFG_ADDR_COMP) {
        sp->lcp.acfc = 1;
        sp->lcp.opts |= (1 << LCP_OPT_ADDR_COMP);
    } else {
        sp->lcp.acfc = 0;
        sp->lcp.opts &= ~(1 << LCP_OPT_ADDR_COMP);
    }
    sp->lcp.their_acfc = 0;
    sppp_open_event(&lcp, sp);
}

/*
 * Analyze a configure request.  Return true if it was agreeable, and caused action sca, false if it has been rejected
 * or nak'ed, and caused action scn.  (The return value is used to make the state transition decision in the state
 * automaton.)
 */
/* Subroutine sppp_lcp_RCR - Address 0x0002A4C4 */
static s32 sppp_lcp_RCR(struct sppp *sp, struct lcp_header *h, s32 len)
{
    u8 *buf, *r, *p;
    s32 origlen, rlen, optlen;
    u32 nmagic;
    u16 authproto;

    len -= 4;
    origlen = len;
    buf = r = sceNetMallocInternal(len);
    if (!buf)
        return 0;

    optlen = 0;

    /* pass 1: check for things that need to be rejected */
    p = (void *)(h + 1);
    for (rlen = 0; len > 1 && p[1]; len -= p[1], p += p[1]) {
        switch (*p) {
        case LCP_OPT_MAGIC:
            /* Magic number. */
            /* fall through, both are same length */
        case LCP_OPT_ASYNC_MAP:
            /* Async control character map. */
            if (len >= 6 && p[1] == 6)
                continue;
            break;
        case LCP_OPT_MRU:
            /* Maximum receive unit. */
            if (len >= 4 && p[1] == 4)
                continue;
            break;
        case LCP_OPT_PROTO_COMP:
        case LCP_OPT_ADDR_COMP:
            if (sp->pp_flags & PP_NOFRAMING)
                break;
            if (len >= 2 && p[1] == 2)
                continue;
            break;
        case LCP_OPT_AUTH_PROTO:
            if (len < 4)
                break;
            authproto = (p[2] << 8) + p[3];
            if (authproto == PPP_PAP && p[1] != 4)
                break;
            if (authproto == PPP_CHAP && p[1] != 5)
                break;
            /*
             * Remote want us to authenticate, remember this, so we stay in SPPP_PHASE_AUTHENTICATE after LCP got up.
             */
            sp->pp_flags |= PP_NEEDAUTH;
            continue;
        }
        /* Add the option to rejected list. */
        sceNetBcopy(p, r, p[1]);
        r += p[1];
        rlen += p[1];
    }
    if (rlen) {
        sppp_cp_send(sp, PPP_LCP, CONF_REJ, h->ident, rlen, buf);
        goto end;
    }

    /*
     * pass 2: check for option values that are unacceptable and thus require to be nak'ed.
     */
    p = (void *)(h + 1);
    len = origlen;
    for (rlen = 0; len > 1 && p[1]; len -= p[1], p += p[1]) {
        switch (*p) {
        case LCP_OPT_MAGIC:
            /* Magic number -- extract. */
            nmagic = (u32)p[2] << 24 | (u32)p[3] << 16 | p[4] << 8 | p[5];
            if (nmagic != sp->lcp.magic)
                continue;
            /*
             * Local and remote magics equal -- loopback? We negate our magic here, and NAK it.  If we see it later in
             * an NAK packet, we suggest a new one.
             */
            nmagic = ~sp->lcp.magic;
            /* Gonna NAK it. */
            optlen = 6;
            r[2] = nmagic >> 24;
            r[3] = nmagic >> 16;
            r[4] = nmagic >> 8;
            r[5] = nmagic;
            break;

        case LCP_OPT_ASYNC_MAP:
            sp->lcp.their_accm = (u32)p[2] << 24 | (u32)p[3] << 16 | p[4] << 8 | p[5];
            continue;

        case LCP_OPT_MRU:
            /*
             * Maximum receive unit.  Always agreeable, but ignored by now.
             */
            sp->lcp.their_mru = p[2] * 256 + p[3];
            continue;

        case LCP_OPT_PROTO_COMP:
            sp->lcp.their_pfc = 1;
            continue;

        case LCP_OPT_ADDR_COMP:
            sp->lcp.their_acfc = 1;
            continue;

        case LCP_OPT_AUTH_PROTO:
            authproto = (p[2] << 8) + p[3];
            if (authproto != PPP_PAP && authproto != PPP_CHAP) {
                /* not agreed, nak */
                sp->myauth.proto = PPP_PAP;
                optlen = 4;
                r[2] = PPP_PAP >> 8;
                r[3] = sp->myauth.proto;
                break;
            }
            if (authproto == PPP_CHAP && p[4] != CHAP_MD5) {
                sp->myauth.proto = PPP_CHAP;
                optlen = 5;
                r[2] = PPP_CHAP >> 8;
                r[3] = sp->myauth.proto;
                r[4] = CHAP_MD5;
                break;
            }
            sp->myauth.proto = authproto;
            continue;
        }
        /* Add the option to nak'ed list. */
        r[0] = *p;
        r[1] = optlen;
        rlen += optlen;
        r += optlen;
    }
    if (rlen) {
        if (++sp->fail_counter[IDX_LCP] >= sp->lcp.max_failure)
            sppp_cp_send(sp, PPP_LCP, CONF_REJ, h->ident, rlen, buf);
        else
            sppp_cp_send(sp, PPP_LCP, CONF_NAK, h->ident, rlen, buf);
    } else {
        sp->fail_counter[IDX_LCP] = 0;
        sppp_cp_send(sp, PPP_LCP, CONF_ACK, h->ident, origlen, h + 1);
    }

end:
    sceNetFreeInternal(buf);
    return rlen == 0;
}

/*
 * Analyze the LCP Configure-Reject option list, and adjust our negotiation.
 */
/* Subroutine sppp_lcp_RCN_rej - Address 0x0002A908 */
static void sppp_lcp_RCN_rej(struct sppp *sp, struct lcp_header *h, s32 len)
{
    u8 *buf, *p;

    len -= 4;
    buf = sceNetMallocInternal(len);
    if (!buf)
        return;

    p = (void *)(h + 1);
    for (; len > 1 && p[1]; len -= p[1], p += p[1]) {
        switch (*p) {
        case LCP_OPT_MAGIC:
            /* Magic number -- can't use it, use 0 */
            sp->lcp.magic = 0;
            sp->lcp.opts &= ~(1 << LCP_OPT_MAGIC);
            break;
        case LCP_OPT_MRU:
            /*
             * Should not be rejected anyway, since we only negotiate a MRU if explicitly requested by peer.
             */
            sp->lcp.opts &= ~(1 << LCP_OPT_MRU);
            break;
        case LCP_OPT_ASYNC_MAP:
            sp->lcp.opts &= ~(1 << LCP_OPT_ASYNC_MAP);
            break;
        case LCP_OPT_PROTO_COMP:
            sp->lcp.pfc = 0;
            sp->lcp.opts &= ~(1 << LCP_OPT_PROTO_COMP);
            break;
        case LCP_OPT_ADDR_COMP:
            sp->lcp.acfc = 0;
            sp->lcp.opts &= ~(1 << LCP_OPT_ADDR_COMP);
            break;
        }
    }
    sceNetFreeInternal(buf);
}

/*
 * Analyze the LCP Configure-NAK option list, and adjust our negotiation.
 */
/* Subroutine sppp_lcp_RCN_nak - Address 0x0002AA08 */
static void sppp_lcp_RCN_nak(struct sppp *sp, struct lcp_header *h, s32 len)
{
    u8 *buf, *p;

    len -= 4;
    buf = sceNetMallocInternal(len);
    if (!buf)
        return;

    p = (void *)(h + 1);
    for (; len > 1 && p[1]; len -= p[1], p += p[1]) {
        switch (*p) {
        case LCP_OPT_ASYNC_MAP:
            if (len >= 6 && p[1] == 6) {
                sp->lcp.accm = (u32)p[2] << 24 | (u32)p[3] << 16 | p[4] << 8 | p[5];
                sp->lcp.opts |= (1 << LCP_OPT_ASYNC_MAP);
            }
            break;
        case LCP_OPT_MRU:
            /*
             * Peer wants to advise us to negotiate an MRU.
             */
            if (len >= 4 && p[1] == 4) {
                sp->lcp.mru = p[2] * 256 + p[3];
                sp->lcp.opts |= (1 << LCP_OPT_MRU);
            }
            break;
        case LCP_OPT_MAGIC:
            /* Magic number -- renegotiate */
            if (len >= 6 && p[1] == 6) {
                sp->lcp.magic = (u32)p[2] << 24 | (u32)p[3] << 16 | p[4] << 8 | p[5];
                sp->lcp.opts |= (1 << LCP_OPT_MAGIC);
            }
            break;
        case LCP_OPT_PROTO_COMP:
            if (len >= 2 && p[1] == 2) {
                sp->lcp.pfc = 0;
                sp->lcp.opts &= ~(1 << LCP_OPT_PROTO_COMP);
            }
            break;
        case LCP_OPT_ADDR_COMP:
            if (len >= 2 && p[1] == 2) {
                sp->lcp.acfc = 0;
                sp->lcp.opts &= ~(1 << LCP_OPT_ADDR_COMP);
            }
            break;
        }
    }
    sceNetFreeInternal(buf);
}

/* Subroutine sppp_lcp_tlu - Address 0x0002AC00 */
static void sppp_lcp_tlu(struct sppp *sp)
{
    s32 i;
    u32 mask;

    for (i = 0; i < IDX_COUNT; i++)
        if ((cps[i])->flags & CP_QUAL)
            (cps[i])->Open(sp);

    if ((sp->lcp.opts & (1 << LCP_OPT_AUTH_PROTO)) != 0 || (sp->pp_flags & PP_NEEDAUTH) != 0)
        sp->pp_phase = SPPP_PHASE_AUTHENTICATE;
    else
        sp->pp_phase = SPPP_PHASE_NETWORK;
    sp->pp_progress = imax(sp->pp_progress, sp->pp_phase);

    if (sp->pp_auth)
        sp->pp_auth(sp);

    /*
     * Open all authentication protocols.  This is even required if we already proceeded to network phase, since it
     * might be that remote wants us to authenticate, so we might have to send a PAP request.  Undesired authentication
     * protocols don't do anything when they get an Open event.
     */
    for (i = 0; i < IDX_COUNT; i++)
        if ((cps[i])->flags & CP_AUTH)
            (cps[i])->Open(sp);

    if (sp->pp_phase == SPPP_PHASE_NETWORK) {
        /* Notify all NCPs. */
        for (i = 0; i < IDX_COUNT; i++)
            if ((cps[i])->flags & CP_NCP)
                (cps[i])->Open(sp);
    }

    /* Send Up events to all started protos. */
    for (i = 0, mask = 1; i < IDX_COUNT; i++, mask <<= 1)
        if ((sp->lcp.protos & mask) && ((cps[i])->flags & CP_LCP) == 0)
            (cps[i])->Up(sp);

    /* notify low-level driver of state change */
    if (sp->pp_chg)
        sp->pp_chg(sp, sp->pp_phase);

    if (sp->pp_phase == SPPP_PHASE_NETWORK)
        /* if no NCP is starting, close down */
        sppp_lcp_check_and_close(sp);
}

/* Subroutine sppp_lcp_scr - Address 0x0002ADFC */
static void sppp_lcp_scr(struct sppp *sp)
{
    char opt[6 /* magicnum */ + 4 /* mru */ + 5 /* chap */];
    s32 i = 0;

    if ((sp->lcp.opts & (1 << LCP_OPT_ASYNC_MAP)) && !(sp->pp_flags & PP_NOFRAMING)) {
        opt[i++] = LCP_OPT_ASYNC_MAP;
        opt[i++] = 6;
        opt[i++] = sp->lcp.accm >> 24;
        opt[i++] = sp->lcp.accm >> 16;
        opt[i++] = sp->lcp.accm >> 8;
        opt[i++] = sp->lcp.accm;
    }

    if ((sp->lcp.opts & (1 << LCP_OPT_PROTO_COMP)) && !(sp->pp_flags & PP_NOFRAMING)) {
        opt[i++] = LCP_OPT_PROTO_COMP;
        opt[i++] = 2;
    }

    if ((sp->lcp.opts & (1 << LCP_OPT_ADDR_COMP)) && !(sp->pp_flags & PP_NOFRAMING)) {
        opt[i++] = LCP_OPT_ADDR_COMP;
        opt[i++] = 2;
    }

    if (sp->lcp.opts & (1 << LCP_OPT_MAGIC)) {
        if (!sp->lcp.magic)
            sp->lcp.magic = sceNetRand();
        opt[i++] = LCP_OPT_MAGIC;
        opt[i++] = 6;
        opt[i++] = sp->lcp.magic >> 24;
        opt[i++] = sp->lcp.magic >> 16;
        opt[i++] = sp->lcp.magic >> 8;
        opt[i++] = sp->lcp.magic;
    }

    if (sp->lcp.opts & (1 << LCP_OPT_MRU)) {
        opt[i++] = LCP_OPT_MRU;
        opt[i++] = 4;
        opt[i++] = sp->lcp.mru >> 8;
        opt[i++] = sp->lcp.mru;
    }

    sp->confid[IDX_LCP] = ++sp->pp_seq[IDX_LCP];
    sppp_cp_send(sp, PPP_LCP, CONF_REQ, sp->confid[IDX_LCP], i, &opt);
}

/*
 * Check the open NCPs, return true if at least one NCP is open.
 */
/* Subroutine sppp_ncp_check - Address 0x0002AFF8 */
static s32 sppp_ncp_check(struct sppp *sp)
{
    s32 i, mask;

    for (i = 0, mask = 1; i < IDX_COUNT; i++, mask <<= 1)
        if ((sp->lcp.protos & mask) && (cps[i])->flags & CP_NCP)
            return 1;
    return 0;
}

/*
 * Re-check the open NCPs and see if we should terminate the link. Called by the NCPs during their tlf action handling.
 */
/* Subroutine sppp_lcp_check_and_close - Address 0x0002B048 */
static void sppp_lcp_check_and_close(struct sppp *sp)
{
    if (sp->pp_phase < SPPP_PHASE_NETWORK)
        /* don't bother, we are already going down */
        return;

    if (sppp_ncp_check(sp))
        return;

    lcp.Close(sp);
}

/*
 *--------------------------------------------------------------------------*
 *                                                                          *
 *                        The IPCP implementation.                          *
 *                                                                          *
 *--------------------------------------------------------------------------*
 */
static void sppp_ipcp_init(struct sppp *sp)
{
    sp->ipcp.opts = 0;
    sp->ipcp.flags = 0;
    sp->state[IDX_IPCP] = STATE_INITIAL;
    sp->fail_counter[IDX_IPCP] = 0;
    sp->pp_seq[IDX_IPCP] = 0;
    sp->pp_rseq[IDX_IPCP] = 0;
}

/*
 * Analyze a configure request.  Return true if it was agreeable, and caused action sca, false if it has been rejected
 * or nak'ed, and caused action scn.  (The return value is used to make the state transition decision in the state
 * automaton.)
 */
/* Subroutine sppp_ipcp_RCR - Address 0x0002B09C */
static s32 sppp_ipcp_RCR(struct sppp *sp, struct lcp_header *h, s32 len)
{
    u8 *buf, *r, *p;
    s32 rlen, origlen;
    u32 addr, comp;
    u8 maxslot;

    len -= 4;
    origlen = len;
    /*
     * Make sure to allocate a buf that can at least hold a conf-nak with an `address' option.
     */
    buf = r = sceNetMallocInternal(imax(len, 6));
    if (!buf)
        return 0;

    /* pass 1: see if we can recognize them */
    p = (void *)(h + 1);
    for (rlen = 0; len > 1 && p[1]; len -= p[1], p += p[1]) {
        switch (*p) {
        case IPCP_OPT_COMPRESSION:
            if (!(sp->vj_flags & SPPP_VJ_ENABLE))
                break;
            /* fall through */
        case IPCP_OPT_ADDRESS:
        case IPCP_OPT_PRIMDNS:
        case IPCP_OPT_SECDNS:
            if (len >= 6 && p[1] == 6) {
                /* correctly formed address option */
                continue;
            }
            break;
        }
        /* Add the option to rejected list. */
        sceNetBcopy(p, r, p[1]);
        r += p[1];
        rlen += p[1];
    }
    if (rlen) {
        sppp_cp_send(sp, PPP_IPCP, CONF_REJ, h->ident, rlen, buf);
        goto end;
    }

    /* pass 2: parse option values */
    p = (void *)(h + 1);
    len = origlen;
    for (rlen = 0; len > 1 && p[1]; len -= p[1], p += p[1]) {
        switch (*p) {
        case IPCP_OPT_ADDRESS:
            addr = (u32)p[2] << 24 | (u32)p[3] << 16 | p[4] << 8 | p[5];
            /* record that we've seen it */
            sp->ipcp.flags |= IPCP_HISADDR_SEEN;
            sp->ipcp.req_hisaddr = addr;
            continue;
        case IPCP_OPT_COMPRESSION:
            comp = p[2] << 8 | p[3];
            maxslot = p[4];
            if (comp == (sp->peer_comp_opt >> 16) && maxslot >= 3 && ((sp->peer_comp_opt >> 8) & 0xFF) >= maxslot) {
                sp->peer_comp_opt = comp << 16 | maxslot << 8 | p[5];
                continue;
            }
            p[2] = sp->peer_comp_opt >> 24;
            p[3] = sp->peer_comp_opt >> 16;
            p[4] = sp->peer_comp_opt >> 8;
            break;
        case IPCP_OPT_PRIMDNS:
            sp->ipcp.flags |= IPCP_PRIMDNS_SEEN;
            sp->dns_addrs[0] = (u32)p[2] << 24 | (u32)p[3] << 16 | p[4] << 8 | p[5];
            continue;
        case IPCP_OPT_SECDNS:
            sp->ipcp.flags |= IPCP_SECDNS_SEEN;
            sp->dns_addrs[1] = (u32)p[2] << 24 | (u32)p[3] << 16 | p[4] << 8 | p[5];
            continue;
        }
        /* Add the option to nak'ed list. */
        sceNetBcopy(p, r, p[1]);
        r += p[1];
        rlen += p[1];
    }

    if (rlen) {
        if (++sp->fail_counter[IDX_IPCP] >= sp->lcp.max_failure)
            sppp_cp_send(sp, PPP_IPCP, CONF_REJ, h->ident, rlen, buf);
        else
            sppp_cp_send(sp, PPP_IPCP, CONF_NAK, h->ident, rlen, buf);
    } else
        sppp_cp_send(sp, PPP_IPCP, CONF_ACK, h->ident, origlen, h + 1);

end:
    sceNetFreeInternal(buf);
    return rlen == 0;
}

/*
 * Analyze the IPCP Configure-NAK option list, and adjust our negotiation.
 */
/* Subroutine sppp_ipcp_RCN_nak - Address 0x0002B440 */
static void sppp_ipcp_RCN_nak(struct sppp *sp, struct lcp_header *h, s32 len)
{
    u8 *p;
    u32 comp;
    u8 maxslot;

    len -= 4;

    p = (void *)(h + 1);
    for (; len > 1 && p[1]; len -= p[1], p += p[1]) {
        switch (*p) {
        case IPCP_OPT_ADDRESS:
            /*
             * Peer doesn't like our local IP address.  We'll take the one he offers.
             */
            if (len >= 6 && p[1] == 6) {
                sp->ipcp.flags |= IPCP_MYADDR_SEEN;
                sp->ipcp.req_myaddr = (u32)p[2] << 24 | (u32)p[3] << 16 | p[4] << 8 | p[5];
            }
            break;
        case IPCP_OPT_COMPRESSION:
            if (len >= 6 && p[1] == 6) {
                comp = p[2] << 8 | p[3];
                maxslot = p[4];
                if (comp != (sp->comp_opt >> 16) || maxslot < 3 || ((sp->comp_opt >> 8) & 0xFF) < maxslot) {
                    sp->comp_opt = 0;
                    sp->ipcp.opts &= ~(1 << IPCP_OPT_COMPRESSION);
                } else
                    sp->comp_opt = comp << 16 | maxslot << 8 | p[5];
            }
            break;
        case IPCP_OPT_PRIMDNS:
            if (len >= 6 && p[1] == 6) {
                sp->ipcp.flags |= IPCP_PRIMDNS_SEEN;
                sp->dns_addrs[0] = (u32)p[2] << 24 | (u32)p[3] << 16 | p[4] << 8 | p[5];
            }
            break;
        case IPCP_OPT_SECDNS:
            if (len >= 6 && p[1] == 6) {
                sp->ipcp.flags |= IPCP_SECDNS_SEEN;
                sp->dns_addrs[1] = (u32)p[2] << 24 | (u32)p[3] << 16 | p[4] << 8 | p[5];
            }
            break;
        }
    }
}

/* Subroutine sppp_ipcp_scr - Address 0x0002B638 */
static void sppp_ipcp_scr(struct sppp *sp)
{
    char opt[6 /* compression */ + 6 /* address */ + 12 /* dns addresses */];
    s32 i = 0;

    if (sp->ipcp.opts & (1 << IPCP_OPT_COMPRESSION)) {
        opt[i++] = IPCP_OPT_COMPRESSION;
        opt[i++] = 6;
        opt[i++] = sp->comp_opt >> 24;
        opt[i++] = sp->comp_opt >> 16;
        opt[i++] = sp->comp_opt >> 8;
        opt[i++] = sp->comp_opt;
    }

    if (sp->ipcp.opts & (1 << IPCP_OPT_ADDRESS)) {
        opt[i++] = IPCP_OPT_ADDRESS;
        opt[i++] = 6;
        opt[i++] = sp->ipcp.req_myaddr >> 24;
        opt[i++] = sp->ipcp.req_myaddr >> 16;
        opt[i++] = sp->ipcp.req_myaddr >> 8;
        opt[i++] = sp->ipcp.req_myaddr;
    }

    /* The secondary DNS server is only asked for together with the primary one. */
    if (sp->ipcp.opts & IPCP_OPTS_PRIMDNS) {
        opt[i++] = IPCP_OPT_PRIMDNS;
        opt[i++] = 6;
        opt[i++] = sp->dns_addrs[0] >> 24;
        opt[i++] = sp->dns_addrs[0] >> 16;
        opt[i++] = sp->dns_addrs[0] >> 8;
        opt[i++] = sp->dns_addrs[0];

        if (sp->ipcp.opts & IPCP_OPTS_SECDNS) {
            opt[i++] = IPCP_OPT_SECDNS;
            opt[i++] = 6;
            opt[i++] = sp->dns_addrs[1] >> 24;
            opt[i++] = sp->dns_addrs[1] >> 16;
            opt[i++] = sp->dns_addrs[1] >> 8;
            opt[i++] = sp->dns_addrs[1];
        }
    }

    sp->confid[IDX_IPCP] = ++sp->pp_seq[IDX_IPCP];
    sppp_cp_send(sp, PPP_IPCP, CONF_REQ, sp->confid[IDX_IPCP], i, &opt);
}

/*
 *--------------------------------------------------------------------------*
 *                                                                          *
 *                        The CHAP implementation.                          *
 *                                                                          *
 *--------------------------------------------------------------------------*
 */
/* Subroutine sppp_chap_input - Address 0x0002B810 */
static void sppp_chap_input(struct sppp *sp, struct mbuf *m)
{
    struct lcp_header *h;
    s32 len, x;
    u8 *value, ident, digest[16], dsize;
    s32 value_len;
    SceKernelUtilsMd5Context ctx;

    len = m->m_pkthdr.len;
    if (len < 4)
        return;
    h = mtod(m, struct lcp_header *);
    ident = h->ident;
    if (len > GET_BE16(&h->len))
        len = GET_BE16(&h->len);

    switch (h->type) {
    /* challenge, failure and success are his authproto */
    case CHAP_CHALLENGE:
        value = 1 + (u8 *)(h + 1);
        value_len = value[-1];
        if (len - value_len - 5 < 0)
            break;

        /* Compute reply value. */
        sceKernelUtilsMd5BlockInit(&ctx);
        sceKernelUtilsMd5BlockUpdate(&ctx, &ident, 1);
        sceKernelUtilsMd5BlockUpdate(&ctx, (u8 *)sp->myauth.secret, sp->myauth.secret_len);
        sceKernelUtilsMd5BlockUpdate(&ctx, value, value_len);
        sceKernelUtilsMd5BlockResult(&ctx, digest);
        dsize = sizeof digest;

        sppp_auth_send(&chap, sp, CHAP_RESPONSE, ident, sizeof dsize, (const char *)&dsize, sizeof digest, digest,
            sp->myauth.name_len, sp->myauth.name, 0);
        _sce_pspnet_callout_reset(&sp->ch[IDX_CHAP], sp->myauth.timeout, sppp_chap_my_TO, sp);
        sp->rst_counter[IDX_CHAP] = sp->myauth.max_retries;
        sp->chap_ident = ident;
        sceKernelMemcpy(sp->chap_challenge, value, value_len);
        sp->chap_challenge_len = value_len;
        break;

    case CHAP_RESPONSE:
        /* we are not the authenticator */
        break;

    case CHAP_SUCCESS:
        _sce_pspnet_callout_stop(&sp->ch[IDX_CHAP]);
        x = _sce_pspnet_spllock();
        sp->pp_flags &= ~PP_NEEDAUTH;
        _sce_pspnet_splunlock(x);
        sppp_phase_network(sp);
        break;

    case CHAP_FAILURE:
        _sce_pspnet_callout_stop(&sp->ch[IDX_CHAP]);
        x = _sce_pspnet_spllock();
        _sce_pspnet_splunlock(x);
        /* await LCP shutdown by authenticator */
        break;
    }
}

/*
 *--------------------------------------------------------------------------*
 *                                                                          *
 *                        The PAP implementation.                           *
 *                                                                          *
 *--------------------------------------------------------------------------*
 */
/* Subroutine sppp_pap_input - Address 0x0002B9EC */
static void sppp_pap_input(struct sppp *sp, struct mbuf *m)
{
    struct lcp_header *h;
    s32 x;

    if (m->m_pkthdr.len < 5)
        return;
    h = mtod(m, struct lcp_header *);

    switch (h->type) {
    case PAP_REQ:
        /* we are not the authenticator */
        break;

    /* ack and nak are his authproto */
    case PAP_ACK:
        _sce_pspnet_callout_stop(&sp->ch[IDX_PAP]);
        x = _sce_pspnet_spllock();
        sp->pp_flags &= ~PP_NEEDAUTH;
        _sce_pspnet_splunlock(x);
        sppp_phase_network(sp);
        break;

    case PAP_NAK:
        _sce_pspnet_callout_stop(&sp->ch[IDX_PAP]);
        /* await LCP shutdown by authenticator */
        break;
    }
}

static void sppp_pap_init(struct sppp *sp)
{
    /* PAP doesn't have STATE_INITIAL at all. */
    sp->state[IDX_PAP] = STATE_CLOSED;
    sp->fail_counter[IDX_PAP] = 0;
    sp->pp_seq[IDX_PAP] = 0;
    sp->pp_rseq[IDX_PAP] = 0;
}

static void sppp_chap_init(struct sppp *sp)
{
    /* CHAP doesn't have STATE_INITIAL at all. */
    sp->state[IDX_CHAP] = STATE_CLOSED;
    sp->fail_counter[IDX_CHAP] = 0;
    sp->pp_seq[IDX_CHAP] = 0;
    sp->pp_rseq[IDX_CHAP] = 0;
}

/*
 * Random miscellaneous functions.
 */

/*
 * Send a PAP or CHAP proto packet.
 *
 * Varadic function, each of the elements for the ellipsis is of type ``u32 mlen, const u_char *msg''. Processing will
 * stop iff mlen == 0.
 */
/* Subroutine sppp_auth_send - Address 0x0002BA88 */
static void sppp_auth_send(const struct cp *cp, struct sppp *sp, u32 type, u32 id, ...)
{
    struct ifnet *ifp = &sp->pp_if;
    struct ppp_header *h;
    struct lcp_header *lh;
    struct mbuf *m;
    u8 *p;
    s32 len;
    u32 pkthdrlen;
    u32 mlen;
    const char *msg;
    u16 nproto, nlen;
    __builtin_va_list ap;

    MGETHDR(m, M_DONTWAIT, MT_DATA);
    if (!m)
        return;
    m->m_pkthdr.rcvif = 0;

    h = mtod(m, struct ppp_header *);
    nproto = htons(cp->proto);
    if (sp->pp_flags & PP_NOFRAMING) {
        sceKernelMemcpy(h, &nproto, 2);
        pkthdrlen = 2;
        lh = (struct lcp_header *)((u8 *)h + pkthdrlen);
    } else {
        h->address = PPP_ALLSTATIONS; /* broadcast address */
        h->control = PPP_UI; /* Unnumbered Info */
        sceKernelMemcpy(&h->protocol, &nproto, 2);
        pkthdrlen = PPP_HEADER_LEN;

        lh = (struct lcp_header *)((u8 *)h + pkthdrlen);
    }

    lh->type = type;
    lh->ident = id;
    p = (u8 *)(lh + 1);

    __builtin_va_start(ap, id);
    len = 0;

    while ((mlen = __builtin_va_arg(ap, u32)) != 0) {
        msg = __builtin_va_arg(ap, const char *);
        len += mlen;
        if (len > (s32)(MHLEN - pkthdrlen - LCP_HEADER_LEN)) {
            __builtin_va_end(ap);
            sceNetMFreem(m);
            return;
        }

        sceNetBcopy(msg, p, mlen);
        p += mlen;
    }
    __builtin_va_end(ap);

    m->m_pkthdr.len = m->m_len = pkthdrlen + LCP_HEADER_LEN + len;
    nlen = htons(LCP_HEADER_LEN + len);
    sceKernelMemcpy(&lh->len, &nlen, 2);

    if (IF_QFULL(&sp->pp_cpq)) {
        IF_DROP(&ifp->if_snd);
        sceNetMFreem(m);
        ++ifp->if_oerrors;
        return;
    } else
        IF_ENQUEUE(&sp->pp_cpq, m);
    if (!(ifp->if_flags & IFF_OACTIVE))
        (*ifp->if_start)(ifp);
    ifp->if_obytes += m->m_pkthdr.len + 3;
}

/*
 * Send keepalive packets, every 10 seconds.
 */
/* Subroutine sppp_keepalive - Address 0x0002BCF4 */
static void sppp_keepalive(void *cookie)
{
    struct sppp *sp = (struct sppp *)cookie;
    struct ifnet *ifp = &sp->pp_if;
    s32 s;

    s = _sce_pspnet_spllock();
    /* Keepalive mode disabled or channel down? No keepalive if LCP not opened yet. */
    if ((sp->pp_flags & PP_KEEPALIVE) && (ifp->if_flags & IFF_RUNNING) && sp->pp_phase >= SPPP_PHASE_AUTHENTICATE) {
        if (sp->pp_alivecnt == MAXALIVECNT) {
            /* No keepalive packets got.  Stop the interface. */
            _sce_pspnet_if_down(ifp);
            IF_PURGE(&sp->pp_cpq);
            sp->pp_alivecnt = 0;

            /* we are down, close all open protocols */
            lcp.Close(sp);

            /* And now prepare LCP to reestablish the link, if configured to do so. */
            sppp_cp_change_state(&lcp, sp, STATE_STOPPED);

            /* Close connection imediatly, completition of this will summon the magic needed to reestablish it. */
            if (sp->pp_tlf)
                sp->pp_tlf(sp);
        } else {
            s32 nmagic;

            if (sp->pp_alivecnt <= MAXALIVECNT)
                ++sp->pp_alivecnt;
            nmagic = htonl(sp->lcp.magic);
            sp->lcp.echoid = ++sp->pp_seq[IDX_LCP];
            sppp_cp_send(sp, PPP_LCP, ECHO_REQ, sp->lcp.echoid, 4, &nmagic);
        }
    }
    _sce_pspnet_splunlock(s);
    _sce_pspnet_callout_reset(&keepalive_ch, HZ * 10, sppp_keepalive, sp);
}

/*
 * Process ioctl requests specific to the PPP interface. Permissions have already been checked.
 */
/* Subroutine sppp_params - Address 0x0002BE58 */
static s32 sppp_params(struct sppp *sp, s32 cmd, void *data)
{
    switch (cmd) {
    case SPPPGETPHASE: {
        struct spppvaluereq *req = (struct spppvaluereq *)data;

        req->value = sp->pp_phase;
        break;
    }
    case SPPPGETPROGRESS: {
        struct spppvaluereq *req = (struct spppvaluereq *)data;

        req->value = sp->pp_progress;
        break;
    }
    case SPPPGETIPCPCFG: {
        struct spppipcpreq *req = (struct spppipcpreq *)data;

        req->flags = sp->ipcp.flags;
        req->req_myaddr = sp->ipcp.req_myaddr;
        req->req_hisaddr = sp->ipcp.req_hisaddr;
        req->dns_addrs[0] = sp->dns_addrs[0];
        req->dns_addrs[1] = sp->dns_addrs[1];
        break;
    }
    case SPPPSETAUTHCFG: {
        struct spppauthreq *req = (struct spppauthreq *)data;

        sceKernelMemcpy(sp->myauth.name, req->name, SPPP_NAME_LEN);
        sp->myauth.name_len = sppp_strnlen(req->name, SPPP_NAME_LEN);
        sceKernelMemcpy(sp->myauth.secret, req->secret, SPPP_NAME_LEN);
        sp->myauth.secret_len = sppp_strnlen(req->secret, SPPP_NAME_LEN);
        sp->myauth.timeout = req->timeout;
        sp->myauth.max_retries = req->max_retries;
        break;
    }
    case SPPPSETLCPCFG: {
        struct sppplcpreq *req = (struct sppplcpreq *)data;

        sp->lcp.timeout = req->timeout;
        sp->lcp.max_terminate = req->max_terminate;
        sp->lcp.max_configure = req->max_configure;
        sp->lcp.max_failure = req->max_failure;
        sp->lcp.flags = req->flags;
        break;
    }
    case SPPPSETVJ: {
        struct spppvaluereq *req = (struct spppvaluereq *)data;

        sp->vj_flags = req->value;
        break;
    }
    case SPPPRESET:
        sp->pp_progress = 0;
        sppp_lcp_init(sp);
        sppp_ipcp_init(sp);
        sppp_pap_init(sp);
        sppp_chap_init(sp);
        break;
    default:
        return EINVAL;
    }
    return 0;
}

/* Subroutine sppp_phase_network - Address 0x0002C050 */
static void sppp_phase_network(struct sppp *sp)
{
    s32 i;
    u32 mask;

    sp->pp_phase = SPPP_PHASE_NETWORK;
    sp->pp_progress = imax(sp->pp_progress, SPPP_PHASE_NETWORK);

    /* Notify NCPs now. */
    for (i = 0; i < IDX_COUNT; i++)
        if ((cps[i])->flags & CP_NCP)
            (cps[i])->Open(sp);

    /* Send Up events to all NCPs. */
    for (i = 0, mask = 1; i < IDX_COUNT; i++, mask <<= 1)
        if ((sp->lcp.protos & mask) && ((cps[i])->flags & CP_NCP))
            (cps[i])->Up(sp);

    /* Notify low-level driver of state change. */
    if (sp->pp_chg)
        sp->pp_chg(sp, sp->pp_phase);

    /* if no NCP is starting, all this was in vain, close down */
    sppp_lcp_check_and_close(sp);
}

/* Compresses the TCP/IP headers of a packet which has a PPP header of 4 bytes (Van Jacobson). */
/* Subroutine sppp_compress_tcp - Address 0x0002C15C */
static void sppp_compress_tcp(struct sppp *sp, struct mbuf *m)
{
    u8 *p = mtod(m, u8 *);
    u8 address = p[0];
    u8 control = p[1];
    u16 protocol = GET_BE16(p + 2);
    struct mbuf *n;
    struct ip *ip;
    s32 len;
    u32 type;

    if (protocol != PPP_IP)
        return;
    n = m;
    ip = (struct ip *)(p + 4);
    if (m->m_len <= 4) {
        n = m->m_next;
        if (n == NULL)
            return;
        ip = mtod(n, struct ip *);
    }
    len = n->m_len;
    if (ip->ip_p != IPPROTO_TCP)
        return;
    type = sl_compress_tcp(n, ip, &sp->comp, (u8)sp->comp_opt);
    if (type == TYPE_UNCOMPRESSED_TCP)
        protocol = PPP_VJC_UNCOMP;
    else if (type == TYPE_COMPRESSED_TCP) {
        p = mtod(m, u8 *);
        protocol = PPP_VJC_COMP;
        p[0] = address;
        p[1] = control;
        p[2] = 0;
        m->m_pkthdr.len -= len - n->m_len;
    }
    p[3] = protocol;
}

/*
 * Restores the TCP/IP headers of a received packet with a PPP header of 4 bytes. Returns the packet, or NULL if it was
 * dropped.
 */
/* Subroutine sppp_uncompress_tcp - Address 0x0002C260 */
static struct mbuf *sppp_uncompress_tcp(struct sppp *sp, struct mbuf *m)
{
    u8 *p = mtod(m, u8 *);
    u32 total = m->m_pkthdr.len;
    u16 protocol = GET_BE16(p + 2);
    u8 address = p[0];
    u8 control = p[1];
    u8 *hdr, *ip;
    u32 hlen;
    s32 vjlen;
    struct mbuf *n;
    u8 *np;

    if (protocol == PPP_VJC_COMP) {
        s32 want = total;

        if (total >= 20)
            want = 20;
        if (m->m_len < want) {
            m = sceNetMPullup(m, want);
            if (m == NULL)
                goto bad;
            p = mtod(m, u8 *);
        }
        vjlen = sl_uncompress_tcp_core(p + 4, m->m_len - 4, total - 4, TYPE_COMPRESSED_TCP, &sp->comp, &hdr, &hlen);
        if (vjlen <= 0)
            goto bad;
        MGETHDR(n, M_DONTWAIT, MT_DATA);
        if (n == NULL)
            goto bad;
        if (hlen + 4 > MHLEN) {
            MCLGET(n, M_DONTWAIT);
            if (M_TRAILINGSPACE(n) < (s32)(hlen + 4)) {
                sceNetMFreem(n);
                goto bad;
            }
        }
        np = mtod(n, u8 *);
        np[0] = address;
        np[1] = control;
        np[3] = PPP_IP;
        np[2] = 0;
        sceNetBcopy(hdr, np + 4, hlen);
        n->m_len = hlen + 4;
        m->m_data += vjlen + 4;
        m->m_len -= vjlen + 4;
        if (M_TRAILINGSPACE(n) - n->m_len < m->m_len)
            n->m_next = m;
        else {
            struct mbuf *next;

            sceNetBcopy(m->m_data, mtod(n, u8 *) + n->m_len, m->m_len);
            n->m_len += m->m_len;
            MFREE(m, next);
            n->m_next = next;
        }
        n->m_pkthdr.rcvif = &sp->pp_if;
        n->m_pkthdr.len = total + (hlen - vjlen);
        return n;
    } else if (protocol == PPP_VJC_UNCOMP) {
        u32 iphlen, hdrlen;

        if ((u32)m->m_len < 24) {
            m = sceNetMPullup(m, 24);
            if (m == NULL)
                goto bad;
            p = mtod(m, u8 *);
        }
        ip = p + 4;
        iphlen = (ip[0] & 0xF) << 2;
        if ((u32)m->m_len < iphlen + 24) {
            m = sceNetMPullup(m, iphlen + 24);
            if (m == NULL)
                goto bad;
        }
        hdrlen = iphlen + ((ip[iphlen + 12] >> 4) << 2) + 4;
        if (m->m_len < (s32)hdrlen) {
            m = sceNetMPullup(m, hdrlen);
            if (m == NULL)
                goto bad;
        }
        vjlen = sl_uncompress_tcp_core(
            mtod(m, u8 *) + 4, m->m_len - 4, total - 4, TYPE_UNCOMPRESSED_TCP, &sp->comp, &hdr, &hlen);
        if (vjlen < 0)
            goto bad;
        p = mtod(m, u8 *);
        p[3] = PPP_IP;
        p[0] = address;
        p[1] = control;
        p[2] = 0;
        return m;
    }
    return m;

bad:
    ++sp->pp_if.if_ierrors;
    sceNetMFreem(m);
    return NULL;
}

/* Subroutine sppp_strnlen - Address 0x0002C69C */
static s32 sppp_strnlen(const char *s, s32 maxlen)
{
    const u8 *p = (const u8 *)s;
    s32 i;

    for (i = 0; i < maxlen && *p != '\0'; i++)
        p++;
    return i;
}

/* Subroutine sppp_attach - Address 0x0002C6D4 */
void sppp_attach(struct ifnet *ifp)
{
    struct sppp *sp = (struct sppp *)ifp;
    s32 i;

    /* Initialize keepalive handler. */
    _sce_pspnet_callout_init(&keepalive_ch);
    _sce_pspnet_callout_reset(&keepalive_ch, HZ * 10, sppp_keepalive, sp);

    sp->pp_cpq.ifq_maxlen = 20;
    sp->pp_alivecnt = 0;
    sceKernelMemset(&sp->pp_seq[0], 0, sizeof(sp->pp_seq));
    sceKernelMemset(&sp->pp_rseq[0], 0, sizeof(sp->pp_rseq));
    sp->pp_phase = SPPP_PHASE_DEAD;
    sp->pp_up = lcp.Up;
    sp->pp_down = lcp.Down;

    sceKernelMemset(&sp->myauth, 0, sizeof sp->myauth);
    sppp_lcp_init(sp);
    sppp_ipcp_init(sp);
    sppp_pap_init(sp);
    sppp_chap_init(sp);
    for (i = 0; i < IDX_COUNT; i++)
        _sce_pspnet_callout_init(&sp->ch[i]);
}

/* Subroutine sppp_detach - Address 0x0002C808 */
void sppp_detach(struct ifnet *ifp)
{
    struct sppp *sp = (struct sppp *)ifp;
    s32 i;

    /* Stop keepalive handler. */
    _sce_pspnet_callout_stop(&keepalive_ch);

    for (i = 0; i < IDX_COUNT; i++)
        _sce_pspnet_callout_stop(&sp->ch[i]);
}

/*
 * Check if the output queue is empty.
 */
/* Subroutine sppp_isempty - Address 0x0002C858 */
s32 sppp_isempty(struct ifnet *ifp)
{
    struct sppp *sp = (struct sppp *)ifp;
    s32 empty, s;

    s = _sce_pspnet_spllock();
    empty = sp->pp_cpq.ifq_len == 0 && sp->pp_if.if_snd.ifq_len == 0;
    _sce_pspnet_splunlock(s);
    return empty;
}

/* Subroutine sppp_register - Address 0x0002C8A8 */
s32 sppp_register(void)
{
    return _sce_pspnet_start_of_inet_module_in_if_ppp(sppp_attach, sppp_detach, sppp_output, sppp_input, sppp_ioctl,
        sppp_dequeue);
}

/* Subroutine sppp_unregister - Address 0x0002C8F0 */
void sppp_unregister(void)
{
    _sce_pspnet_stop_of_inet_module_in_if_ppp();
}

/*
 * A dummy, never to be called.
 */
/* Subroutine sppp_null - Address 0x0002C90C */
static void sppp_null(struct sppp *unused __attribute__((unused)))
{
}

/* Subroutine sppp_lcp_up - Address 0x0002C914 */
static void sppp_lcp_up(struct sppp *sp)
{
    struct ifnet *ifp = &sp->pp_if;

    /*
     * If we are still in Initial state, it means we've got an incoming call.  Activate the interface.
     */
    if (sp->state[IDX_LCP] == STATE_INITIAL) {
        ifp->if_flags |= IFF_RUNNING;
        lcp.Open(sp);
    }

    sppp_up_event(&lcp, sp);
}

/* Subroutine sppp_lcp_down - Address 0x0002C9C4 */
static void sppp_lcp_down(struct sppp *sp)
{
    struct ifnet *ifp = &sp->pp_if;

    sppp_down_event(&lcp, sp);

    /* Simulate an ``ifconfig down'' action. */
    _sce_pspnet_if_down(ifp);
    if (sp->state[IDX_LCP] != STATE_INITIAL)
        lcp.Close(sp);
    else
        lcp.tlf(sp);
    ifp->if_flags &= ~IFF_RUNNING;
}

/* Subroutine sppp_lcp_close - Address 0x0002CAA0 */
static void sppp_lcp_close(struct sppp *sp)
{
    sppp_close_event(&lcp, sp);
}

/* Subroutine sppp_lcp_TO - Address 0x0002CBB4 */
static void sppp_lcp_TO(void *cookie)
{
    sppp_to_event(&lcp, (struct sppp *)cookie);
}

/* Subroutine sppp_lcp_tld - Address 0x0002CBD8 */
static void sppp_lcp_tld(struct sppp *sp)
{
    s32 i;
    u32 mask;

    sp->pp_phase = SPPP_PHASE_TERMINATE;

    /*
     * Take upper layers down.  We send the Down event first and the Close second to prevent the upper layers from
     * sending ``a flurry of terminate-request packets'', as the RFC describes it.
     */
    for (i = 0, mask = 1; i < IDX_COUNT; i++, mask <<= 1)
        if ((sp->lcp.protos & mask) && ((cps[i])->flags & CP_LCP) == 0) {
            (cps[i])->Down(sp);
            (cps[i])->Close(sp);
        }
}

/* Subroutine sppp_lcp_tls - Address 0x0002CC7C */
static void sppp_lcp_tls(struct sppp *sp)
{
    sp->pp_phase = SPPP_PHASE_ESTABLISH;
    sp->pp_progress = imax(sp->pp_progress, SPPP_PHASE_ESTABLISH);

    /* Notify lower layer if desired. */
    if (sp->pp_tls)
        (sp->pp_tls)(sp);
}

/* Subroutine sppp_lcp_tlf - Address 0x0002CCBC */
static void sppp_lcp_tlf(struct sppp *sp)
{
    sp->pp_phase = SPPP_PHASE_DEAD;

    /* Notify lower layer if desired. */
    if (sp->pp_tlf)
        (sp->pp_tlf)(sp);
}

/* Subroutine sppp_ipcp_up - Address 0x0002CCEC */
static void sppp_ipcp_up(struct sppp *sp)
{
    sppp_up_event(&ipcp, sp);
}

/* Subroutine sppp_ipcp_down - Address 0x0002CD74 */
static void sppp_ipcp_down(struct sppp *sp)
{
    sppp_down_event(&ipcp, sp);
}

/* Subroutine sppp_ipcp_open - Address 0x0002CE14 */
static void sppp_ipcp_open(struct sppp *sp)
{
    sp->ipcp.flags = 0;
    sp->ipcp.req_myaddr = 0;
    sp->ipcp.req_hisaddr = 0;
    sp->dns_addrs[0] = 0;
    sp->dns_addrs[1] = 0;
    sp->ipcp.opts |= (1 << IPCP_OPT_ADDRESS) | IPCP_OPTS_PRIMDNS;
    sp->ipcp.opts |= IPCP_OPTS_SECDNS;
    if (sp->vj_flags & SPPP_VJ_ENABLE) {
        sp->ipcp.opts |= (1 << IPCP_OPT_COMPRESSION);
        sp->comp_opt = sp->peer_comp_opt = SPPP_VJ_OPT;
    } else {
        sp->ipcp.opts &= ~(1 << IPCP_OPT_COMPRESSION);
        sp->comp_opt = sp->peer_comp_opt = 0;
    }
    sppp_open_event(&ipcp, sp);
}

/* Subroutine sppp_ipcp_close - Address 0x0002CF4C */
static void sppp_ipcp_close(struct sppp *sp)
{
    struct ifnet *ifp = &sp->pp_if;

    sppp_close_event(&ipcp, sp);

    if (sp->pp_saved_mtu > 0) {
        ifp->if_mtu = sp->pp_saved_mtu;
        sp->pp_saved_mtu = 0;
    }
}

/* Subroutine sppp_ipcp_TO - Address 0x0002D0A0 */
static void sppp_ipcp_TO(void *cookie)
{
    sppp_to_event(&ipcp, (struct sppp *)cookie);
}

/*
 * Analyze the IPCP Configure-Reject option list, and adjust our negotiation.
 */
/* Subroutine sppp_ipcp_RCN_rej - Address 0x0002D0C4 */
static void sppp_ipcp_RCN_rej(struct sppp *sp, struct lcp_header *h, s32 len)
{
    u8 *p;

    len -= 4;

    p = (void *)(h + 1);
    for (; len > 1 && p[1]; len -= p[1], p += p[1]) {
        switch (*p) {
        case IPCP_OPT_COMPRESSION:
            sp->comp_opt = 0;
            sp->ipcp.opts &= ~(1 << IPCP_OPT_COMPRESSION);
            break;
        case IPCP_OPT_ADDRESS:
            /*
             * Peer doesn't grok address option.  This is bad.  XXX  Should we better give up here?
             */
            sp->ipcp.opts &= ~(1 << IPCP_OPT_ADDRESS);
            break;
        case IPCP_OPT_PRIMDNS:
            sp->ipcp.opts &= ~IPCP_OPTS_PRIMDNS;
            break;
        case IPCP_OPT_SECDNS:
            sp->ipcp.opts &= ~IPCP_OPTS_SECDNS;
            break;
        }
    }
}

/* Subroutine sppp_ipcp_tlu - Address 0x0002D178 */
static void sppp_ipcp_tlu(struct sppp *sp)
{
    /* we are up. Notify anyone interested */
    struct ifnet *ifp = &sp->pp_if;

    sp->pp_progress = SPPP_PHASE_TERMINATE;
    sp->ipcp.flags |= IPCP_UP;

    if (ifp->if_mtu > sp->lcp.their_mru) {
        sp->pp_saved_mtu = ifp->if_mtu;
        ifp->if_mtu = sp->lcp.their_mru;
    }

    if (sp->comp_opt != 0)
        sl_compress_setup(&sp->comp, (sp->comp_opt >> 8) & 0xFF);

    if (sp->pp_con)
        sp->pp_con(sp);
}

/* Subroutine sppp_ipcp_tld - Address 0x0002D230 */
static void sppp_ipcp_tld(struct sppp *sp)
{
    sp->ipcp.flags &= ~IPCP_UP;
}

/* Subroutine sppp_ipcp_tls - Address 0x0002D240 */
static void sppp_ipcp_tls(struct sppp *sp)
{
    /* indicate to LCP that it must stay alive */
    sp->lcp.protos |= (1 << IDX_IPCP);
}

/* Subroutine sppp_ipcp_tlf - Address 0x0002D250 */
static void sppp_ipcp_tlf(struct sppp *sp)
{
    /* we no longer need LCP */
    sp->lcp.protos &= ~(1 << IDX_IPCP);
}

/* Subroutine sppp_pap_open - Address 0x0002D260 */
static void sppp_pap_open(struct sppp *sp)
{
    /* indicate to LCP that we need to be opened */
    sp->lcp.protos |= (1 << IDX_PAP);
    if (sp->myauth.proto == PPP_PAP) {
        /* we are peer for PAP, start a timer */
        pap.scr(sp);
        _sce_pspnet_callout_reset(&sp->ch[IDX_PAP], sp->myauth.timeout, sppp_pap_my_TO, sp);
        sp->rst_counter[IDX_PAP] = sp->myauth.max_retries;
    }
}

/* Subroutine sppp_pap_close - Address 0x0002D2CC */
static void sppp_pap_close(struct sppp *sp)
{
    if (sp->state[IDX_PAP] != STATE_CLOSED)
        sppp_cp_change_state(&pap, sp, STATE_CLOSED);
    _sce_pspnet_callout_stop(&sp->ch[IDX_PAP]);
    sp->lcp.protos &= ~(1 << IDX_PAP);
}

/*
 * That's the timeout routine if we are authenticator. There is no authenticator.
 */
/* Subroutine sppp_pap_TO - Address 0x0002D324 */
static void sppp_pap_TO(void *cookie __attribute__((unused)))
{
}

/*
 * That's the timeout handler if we are peer.
 */
/* Subroutine sppp_pap_my_TO - Address 0x0002D32C */
static void sppp_pap_my_TO(void *cookie)
{
    struct sppp *sp = (struct sppp *)cookie;

    if (--sp->rst_counter[IDX_PAP] >= 0) {
        _sce_pspnet_callout_reset(&sp->ch[IDX_PAP], sp->myauth.timeout, sppp_pap_my_TO, sp);
        pap.scr(sp);
    } else {
        pap.tld(sp);
        sppp_cp_change_state(&pap, sp, STATE_CLOSED);
    }
}

/* Subroutine sppp_pap_tlu - Address 0x0002D3BC */
static void sppp_pap_tlu(struct sppp *sp __attribute__((unused)))
{
}

/* Subroutine sppp_pap_tld - Address 0x0002D3C4 */
static void sppp_pap_tld(struct sppp *sp)
{
    _sce_pspnet_callout_stop(&sp->ch[IDX_PAP]);
    sp->lcp.protos &= ~(1 << IDX_PAP);

    lcp.Close(sp);
}

/* Subroutine sppp_pap_scr - Address 0x0002D408 */
static void sppp_pap_scr(struct sppp *sp)
{
    u8 idlen, pwdlen;

    idlen = sp->myauth.name_len;
    pwdlen = sp->myauth.secret_len;
    sp->confid[IDX_PAP] = ++sp->pp_seq[IDX_PAP];
    /* sppp_auth_send() stops at a length of 0, so an empty name or password gets no element of its own */
    if (idlen && pwdlen)
        sppp_auth_send(&pap, sp, PAP_REQ, sp->confid[IDX_PAP], sizeof idlen, (const char *)&idlen, (u32)idlen,
            sp->myauth.name, sizeof pwdlen, (const char *)&pwdlen, (u32)pwdlen, sp->myauth.secret, 0);
    else if (pwdlen)
        sppp_auth_send(&pap, sp, PAP_REQ, sp->confid[IDX_PAP], sizeof idlen, (const char *)&idlen, sizeof pwdlen,
            (const char *)&pwdlen, (u32)pwdlen, sp->myauth.secret, 0);
    else if (idlen)
        sppp_auth_send(&pap, sp, PAP_REQ, sp->confid[IDX_PAP], sizeof idlen, (const char *)&idlen, (u32)idlen,
            sp->myauth.name, sizeof pwdlen, (const char *)&pwdlen, 0);
    else
        sppp_auth_send(&pap, sp, PAP_REQ, sp->confid[IDX_PAP], sizeof idlen, (const char *)&idlen, sizeof pwdlen,
            (const char *)&pwdlen, 0);
}

/* Subroutine sppp_chap_open - Address 0x0002D540 */
static void sppp_chap_open(struct sppp *sp)
{
    /* indicate to LCP that we need to be opened */
    sp->lcp.protos |= (1 << IDX_CHAP);
}

/* Subroutine sppp_chap_close - Address 0x0002D550 */
static void sppp_chap_close(struct sppp *sp)
{
    if (sp->state[IDX_CHAP] != STATE_CLOSED)
        sppp_cp_change_state(&chap, sp, STATE_CLOSED);
    _sce_pspnet_callout_stop(&sp->ch[IDX_CHAP]);
    sp->lcp.protos &= ~(1 << IDX_CHAP);
}

/* Subroutine sppp_chap_TO - Address 0x0002D5A8 */
static void sppp_chap_TO(void *cookie __attribute__((unused)))
{
}

/*
 * Sends the CHAP response again.
 */
/* Subroutine sppp_chap_my_TO - Address 0x0002D5B0 */
static void sppp_chap_my_TO(void *cookie)
{
    struct sppp *sp = (struct sppp *)cookie;
    SceKernelUtilsMd5Context ctx;
    u8 digest[16], dsize;

    if (--sp->rst_counter[IDX_CHAP] >= 0) {
        sceKernelUtilsMd5BlockInit(&ctx);
        sceKernelUtilsMd5BlockUpdate(&ctx, &sp->chap_ident, 1);
        sceKernelUtilsMd5BlockUpdate(&ctx, (u8 *)sp->myauth.secret, sp->myauth.secret_len);
        sceKernelUtilsMd5BlockUpdate(&ctx, sp->chap_challenge, sp->chap_challenge_len);
        sceKernelUtilsMd5BlockResult(&ctx, digest);
        dsize = sizeof digest;

        sppp_auth_send(&chap, sp, CHAP_RESPONSE, sp->chap_ident, sizeof dsize, (const char *)&dsize, sizeof digest,
            digest, sp->myauth.name_len, sp->myauth.name, 0);
        _sce_pspnet_callout_reset(&sp->ch[IDX_CHAP], sp->myauth.timeout, sppp_chap_my_TO, sp);
    } else {
        chap.tld(sp);
        sppp_cp_change_state(&chap, sp, STATE_CLOSED);
    }
}

/* Subroutine sppp_chap_tlu - Address 0x0002D6C0 */
static void sppp_chap_tlu(struct sppp *sp __attribute__((unused)))
{
}

/* Subroutine sppp_chap_tld - Address 0x0002D6C8 */
static void sppp_chap_tld(struct sppp *sp)
{
    _sce_pspnet_callout_stop(&sp->ch[IDX_CHAP]);
    sp->lcp.protos &= ~(1 << IDX_CHAP);

    lcp.Close(sp);
}

/* Subroutine sppp_chap_scr - Address 0x0002D70C */
static void sppp_chap_scr(struct sppp *sp __attribute__((unused)))
{
}

/* Subroutine sppp_to_event - Address 0x0002D714 */
static void sppp_to_event(const struct cp *cp, struct sppp *sp)
{
    s32 s;

    s = _sce_pspnet_spllock();

    if (--sp->rst_counter[cp->protoidx] < 0)
        /* TO- event */
        switch (sp->state[cp->protoidx]) {
        case STATE_CLOSING:
            (cp->tlf)(sp);
            sppp_cp_change_state(cp, sp, STATE_CLOSED);
            sppp_lcp_check_and_close(sp);
            break;
        case STATE_STOPPING:
            (cp->tlf)(sp);
            sppp_cp_change_state(cp, sp, STATE_STOPPED);
            sppp_lcp_check_and_close(sp);
            break;
        case STATE_REQ_SENT:
        case STATE_ACK_RCVD:
        case STATE_ACK_SENT:
            (cp->tlf)(sp);
            sppp_cp_change_state(cp, sp, STATE_STOPPED);
            sppp_lcp_check_and_close(sp);
            break;
        }
    else
        /* TO+ event */
        switch (sp->state[cp->protoidx]) {
        case STATE_CLOSING:
        case STATE_STOPPING:
            sppp_cp_send(sp, cp->proto, TERM_REQ, ++sp->pp_seq[cp->protoidx], 0, 0);
            _sce_pspnet_callout_reset(&sp->ch[cp->protoidx], sp->lcp.timeout, cp->TO, sp);
            break;
        case STATE_REQ_SENT:
        case STATE_ACK_RCVD:
            (cp->scr)(sp);
            /* sppp_cp_change_state() will restart the timer */
            sppp_cp_change_state(cp, sp, STATE_REQ_SENT);
            break;
        case STATE_ACK_SENT:
            (cp->scr)(sp);
            _sce_pspnet_callout_reset(&sp->ch[cp->protoidx], sp->lcp.timeout, cp->TO, sp);
            break;
        }

    _sce_pspnet_splunlock(s);
}
