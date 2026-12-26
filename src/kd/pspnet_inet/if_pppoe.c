/* $NetBSD: if_pppoe.c,v 1.24.4.16 2003/08/26 14:41:37 tron Exp $ */

/*-
 * Copyright (c) 2002 The NetBSD Foundation, Inc.
 * All rights reserved.
 *
 * This code is derived from software contributed to The NetBSD Foundation
 * by Martin Husemann <martin@netbsd.org>.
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
 *        This product includes software developed by the NetBSD
 *        Foundation, Inc. and its contributors.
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
 * This is NetBSD 1.5's sys/net/if_pppoe.c as Sony ships it in pspnet_inet.prx 6.60. The changes:
 *  - there is only one interface, "pppoe0", created and destroyed by two functions of sceNetInet_lib instead of being a
 *    cloned one, and only the client side is left;
 *  - the soft interrupt is run by pspnet.prx and the frames come from the input hook of if_ethersubr.c;
 *  - the retries do not back off, PADR is sent twice before a new PADI;
 *  - the relay session id is echoed back, the errors and the progress of the discovery are kept for new ioctls.
 */

#include "inet_int.h"

#include "queue.h"
#include "socket.h"
#include "if.h"
#include "route.h"
#include "in.h"
#include "ip.h"
#include "if_types.h"
#include "if_ether.h"
#include "ethertypes.h"
#include "slcompress.h"
#include "sockio.h"
#include "if_pppoe.h"

struct pppoehdr {
    u8 vertype;
    u8 code;
    u16 session;
    u16 plen;
} __attribute__((__packed__));

struct pppoetag {
    u16 tag;
    u16 len;
} __attribute__((__packed__));

#define PPPOE_HEADERLEN         sizeof(struct pppoehdr)
#define PPPOE_VERTYPE           0x11 /* VER=1, TYPE = 1 */

#define PPPOE_TAG_EOL           0x0000 /* end of list */
#define PPPOE_TAG_SNAME         0x0101 /* service name */
#define PPPOE_TAG_ACNAME        0x0102 /* access concentrator name */
#define PPPOE_TAG_HUNIQUE       0x0103 /* host unique */
#define PPPOE_TAG_ACCOOKIE      0x0104 /* AC cookie */
#define PPPOE_TAG_RELAYSID      0x0110 /* relay session id */
#define PPPOE_TAG_SNAME_ERR     0x0201 /* service name error */
#define PPPOE_TAG_ACSYS_ERR     0x0202 /* AC system error */
#define PPPOE_TAG_GENERIC_ERR   0x0203 /* gerneric error */

#define PPPOE_CODE_PADI         0x09 /* Active Discovery Initiation */
#define PPPOE_CODE_PADO         0x07 /* Active Discovery Offer */
#define PPPOE_CODE_PADR         0x19 /* Active Discovery Request */
#define PPPOE_CODE_PADS         0x65 /* Active Discovery Session confirmation */
#define PPPOE_CODE_PADT         0xA7 /* Active Discovery Terminate */

/* two byte PPP protocol discriminator, then IP data */
#define PPPOE_MAXMTU            (ETHERMTU - PPPOE_HEADERLEN - 2)

/* The big-endian value of a 16-bit field of a header, read byte by byte. */
#define GET_BE16(p)             ((((u8 *)(p))[0] << 8) + ((u8 *)(p))[1])

/* Add a 16 bit unsigned value to a buffer pointed to by PTR */
#define PPPOE_ADD_16(PTR, VAL) \
    *(PTR)++ = (VAL) / 256;    \
    *(PTR)++ = (VAL) % 256

/* Add a complete PPPoE header to the buffer pointed to by PTR */
#define PPPOE_ADD_HEADER(PTR, CODE, SESS, LEN) \
    *(PTR)++ = PPPOE_VERTYPE;                  \
    *(PTR)++ = (CODE);                         \
    PPPOE_ADD_16(PTR, SESS);                   \
    PPPOE_ADD_16(PTR, LEN)

#define PPPOE_DISC_TIMEOUT      (HZ * 5) /* retry interval */
#define PPPOE_DISC_MAXPADR      2 /* retry PADR twice */

/* The soft interrupt of PPPoE. */
#define NETISR_PPPOE            30

static struct ifqueue ppoediscinq;
static struct ifqueue ppoeinq;
static struct pppoe_softc pppoe_softc;

static s32 pppoe_create(const char *ifname);
static void pppoe_destroy(void);
static void pppoe_input(void);
static void pppoe_disc_input(struct mbuf *m);
static void pppoe_data_input(struct mbuf *m);
static s32 pppoe_ioctl(struct ifnet *ifp, u32 cmd, char *data);
static void pppoe_timeout(void *arg);
static s32 pppoe_disconnect(struct pppoe_softc *sc);
static s32 pppoe_send_padr(struct pppoe_softc *sc);
static s32 pppoe_send_padt(struct ifnet *outgoing_if, u32 session, const u8 *dest);
static void pppoe_start(struct ifnet *ifp);
static void pppoe_ether_input(struct mbuf *m, u16 etype, s32 *handled);
static void pppoe_dispatch_disc_pkt(struct mbuf *m, s32 off);
static void pppoe_tls(struct sppp *sp);
static void pppoe_tlf(struct sppp *sp);
static s32 pppoe_send_padi(struct pppoe_softc *sc);
static struct mbuf *pppoe_get_mbuf(u32 len);

/* Sends a PPPoE frame on the ethernet interface; m is freed if there is none. */
static inline s32 pppoe_output(struct pppoe_softc *sc, struct mbuf *m)
{
    struct sockaddr dst;
    struct ether_header *eh;
    u16 etype;

    if (sc->sc_eth_if == NULL) {
        sceNetMFreem(m);
        return EIO;
    }

    sceKernelMemset(&dst, 0, sizeof dst);
    dst.sa_family = AF_UNSPEC;
    etype = sc->sc_state == PPPOE_STATE_SESSION ? ETHERTYPE_PPPOE : ETHERTYPE_PPPOEDISC;
    eh = (struct ether_header *)&dst.sa_data;
    eh->ether_type = htons(etype);
    sceKernelMemcpy(&eh->ether_dhost, &sc->sc_dest, sizeof sc->sc_dest);
    m->m_flags &= ~(M_BCAST | M_MCAST);
    sc->sc_sppp.pp_if.if_opackets++;
    sc->sc_eth_if->if_output(sc->sc_eth_if, m, &dst, NULL);
    return 0;
}

/* Initializes the interface. Returns -1 if there is no ethernet interface of that name. */
/* Subroutine pppoe_create - Address 0x0002D8E0 */
static s32 pppoe_create(const char *ifname)
{
    struct pppoe_softc *sc = &pppoe_softc;
    struct ifnet *ifp = &sc->sc_sppp.pp_if;

    sceKernelMemset(&ppoediscinq, 0, sizeof ppoediscinq);
    ppoediscinq.ifq_maxlen = IFQ_MAXLEN;
    sceKernelMemset(&ppoeinq, 0, sizeof ppoeinq);
    ppoeinq.ifq_maxlen = IFQ_MAXLEN;
    sceKernelMemset(sc, 0, sizeof(*sc));

    sc->sc_eth_if = _sce_pspnet_ifunit(ifname);
    if (sc->sc_eth_if == NULL)
        return -1;

    sceNetStrncpy(ifp->if_xname, "pppoe0", 6);
    ifp->if_softc = sc;
    ifp->if_mtu = PPPOE_MAXMTU;
    ifp->if_flags = IFF_SIMPLEX | IFF_POINTOPOINT | IFF_MULTICAST;
    ifp->if_type = IFT_PPP;
    ifp->if_hdrlen = sizeof(struct ether_header) + PPPOE_HEADERLEN;
    ifp->if_output = sppp_output;
    ifp->if_ioctl = pppoe_ioctl;
    sc->sc_sppp.pp_flags |= PP_KEEPALIVE | /* use LCP keepalive */
                            PP_NOFRAMING; /* no serial encapsulation */
    ifp->if_snd.ifq_maxlen = IFQ_MAXLEN;
    sceKernelMemset(&sc->sc_dest, 0xFF, sizeof(sc->sc_dest));
    _sce_pspnet_callout_init(&sc->sc_timeout);
    ifp->if_start = pppoe_start;
    sc->sc_sppp.pp_tls = pppoe_tls;
    sc->sc_sppp.pp_tlf = pppoe_tlf;
    sc->sc_sppp.pp_framebytes = PPPOE_HEADERLEN;

    _sce_pspnet_if_attach(ifp);
    sppp_attach(ifp);
    return 0;
}

/* Subroutine pppoe_destroy - Address 0x0002DA54 */
static void pppoe_destroy(void)
{
    struct pppoe_softc *sc = &pppoe_softc;
    struct mbuf *m;

    _sce_pspnet_callout_stop(&sc->sc_timeout);

    for (;;) {
        IF_DEQUEUE(&ppoediscinq, m);
        if (m == NULL)
            break;
        sceNetMFreem(m);
    }
    for (;;) {
        IF_DEQUEUE(&ppoeinq, m);
        if (m == NULL)
            break;
        sceNetMFreem(m);
    }

    sppp_detach(&sc->sc_sppp.pp_if);
    _sce_pspnet_if_detach(&sc->sc_sppp.pp_if);
    if (sc->sc_concentrator_name)
        sceNetFreeInternal(sc->sc_concentrator_name);
    if (sc->sc_service_name)
        sceNetFreeInternal(sc->sc_service_name);
    if (sc->sc_ac_cookie)
        sceNetFreeInternal(sc->sc_ac_cookie);
    if (sc->sc_relay_sid)
        sceNetFreeInternal(sc->sc_relay_sid);
}

/*
 * Find the interface handling the specified session.  Note: O(number of sessions open), this is a client-side only,
 * mean and lean implementation, so number of open sessions typically should be 1.
 */
static struct pppoe_softc *pppoe_find_softc_by_session(u32 session, struct ifnet *rcvif)
{
    struct pppoe_softc *sc = &pppoe_softc;

    if (session == 0)
        return NULL;

    if (sc->sc_state == PPPOE_STATE_SESSION && sc->sc_session == session) {
        if (sc->sc_eth_if == rcvif)
            return sc;
    }
    return NULL;
}

/*
 * Check host unique token passed and return appropriate softc pointer, or NULL if token is bogus.
 */
static struct pppoe_softc *pppoe_find_softc_by_hunique(u8 *token, u32 len, struct ifnet *rcvif)
{
    struct pppoe_softc *sc, *t;

    if (len != sizeof sc)
        return NULL;
    sceKernelMemcpy(&t, token, len);

    if (t != &pppoe_softc)
        return NULL;
    sc = &pppoe_softc;

    /* should be safe to access *sc now */
    if (sc->sc_state < PPPOE_STATE_PADI_SENT || sc->sc_state > PPPOE_STATE_PADR_SENT)
        return NULL;
    if (sc->sc_eth_if != rcvif)
        return NULL;
    return sc;
}

/* Interrupt routine for processing the queued packets. */
/* Subroutine pppoe_input - Address 0x0002DBA0 */
static void pppoe_input(void)
{
    struct mbuf *m;
    s32 s;
    s32 disc_done, data_done;

    do {
        disc_done = 0;
        data_done = 0;
        for (;;) {
            s = _sce_pspnet_spllock();
            IF_DEQUEUE(&ppoediscinq, m);
            _sce_pspnet_splunlock(s);
            if (m == NULL)
                break;
            disc_done = 1;
            pppoe_disc_input(m);
        }

        for (;;) {
            s = _sce_pspnet_spllock();
            IF_DEQUEUE(&ppoeinq, m);
            _sce_pspnet_splunlock(s);
            if (m == NULL)
                break;
            data_done = 1;
            pppoe_data_input(m);
        }
    } while (disc_done || data_done);
}

/* Subroutine pppoe_disc_input - Address 0x0002DCC0 */
static void pppoe_disc_input(struct mbuf *m)
{
    pppoe_dispatch_disc_pkt(m, 0);
}

/* Subroutine pppoe_data_input - Address 0x0002DCDC */
static void pppoe_data_input(struct mbuf *m)
{
    u16 session, plen;
    struct pppoe_softc *sc;
    u8 *p;

    sceNetMAdj(m, sizeof(struct ether_header));
    if (m->m_pkthdr.len <= (s32)PPPOE_HEADERLEN)
        goto drop;

    if (m->m_len < (s32)PPPOE_HEADERLEN) {
        m = sceNetMPullup(m, PPPOE_HEADERLEN);
        if (!m)
            return;
    }
    p = mtod(m, u8 *);

    if (*p++ != PPPOE_VERTYPE)
        goto drop;
    if (*p++ != 0) /* code */
        goto drop;

    session = p[0] << 8 | p[1];
    p += 2;
    sc = pppoe_find_softc_by_session(session, m->m_pkthdr.rcvif);
    if (sc == NULL)
        goto drop;

    plen = p[0] << 8 | p[1];
    sceNetMAdj(m, PPPOE_HEADERLEN);

    if (m->m_pkthdr.len < plen)
        goto drop;

    /* fix incoming interface pointer (not the raw ethernet interface anymore) */
    m->m_pkthdr.rcvif = &sc->sc_sppp.pp_if;

    /* pass packet up and account for it */
    sc->sc_sppp.pp_if.if_ipackets++;
    sppp_input(&sc->sc_sppp.pp_if, m);
    return;

drop:
    sceNetMFreem(m);
}

/* Subroutine pppoe_ioctl - Address 0x0002DE28 */
static s32 pppoe_ioctl(struct ifnet *ifp, u32 cmd, char *data)
{
    struct pppoe_softc *sc = (struct pppoe_softc *)ifp;

    switch (cmd) {
    case PPPOERESETPROGRESS:
        sc->sc_progress = 0;
        return 0;
    case PPPOEGETPROGRESS: {
        struct pppoeprogressreq *req = (struct pppoeprogressreq *)data;

        req->progress = sc->sc_progress;
        return 0;
    }
    case PPPOEGETSESSION: {
        struct pppoesessionreq *state = (struct pppoesessionreq *)data;

        state->state = sc->sc_state;
        state->session_id = sc->sc_session;
        state->padi_retry_no = sc->sc_padi_retried;
        state->padr_retry_no = sc->sc_padr_retried;
        return 0;
    }
    case PPPOEGETERROR: {
        struct pppoeerrorreq *req = (struct pppoeerrorreq *)data;

        req->tag = sc->sc_error_tag;
        sceKernelMemcpy(req->msg, sc->sc_error_msg, PPPOE_ERROR_MSG_LEN);
        return 0;
    }
    case SIOCSIFFLAGS: {
        struct ifreq *ifr = (struct ifreq *)data;

        /* stop the discovery if the interface is being taken down */
        if ((ifr->ifr_flags & IFF_UP) == 0 && sc->sc_state > PPPOE_STATE_INITIAL
            && sc->sc_state < PPPOE_STATE_SESSION) {
            _sce_pspnet_callout_stop(&sc->sc_timeout);
            sc->sc_state = PPPOE_STATE_INITIAL;
            sc->sc_padi_retried = 0;
            sceKernelMemset(&sc->sc_dest, 0xFF, sizeof(sc->sc_dest));
            sc->sc_padr_retried = 0;
        }
        return sppp_ioctl(ifp, cmd, data);
    }
    case SIOCSIFMTU: {
        struct ifreq *ifr = (struct ifreq *)data;

        if (ifr->ifr_mtu > (s32)PPPOE_MAXMTU)
            return EINVAL;
        return sppp_ioctl(ifp, cmd, data);
    }
    default:
        return sppp_ioctl(ifp, cmd, data);
    }
}

/* Subroutine pppoe_timeout - Address 0x0002DFA0 */
static void pppoe_timeout(void *arg)
{
    struct pppoe_softc *sc = (struct pppoe_softc *)arg;
    s32 x;

    switch (sc->sc_state) {
    case PPPOE_STATE_PADI_SENT:
        x = _sce_pspnet_spllock();
        sc->sc_padi_retried++;
        if (pppoe_send_padi(sc) != 0)
            sc->sc_padi_retried--;
        _sce_pspnet_callout_reset(&sc->sc_timeout, PPPOE_DISC_TIMEOUT, pppoe_timeout, sc);
        _sce_pspnet_splunlock(x);
        break;

    case PPPOE_STATE_PADR_SENT:
        x = _sce_pspnet_spllock();
        sc->sc_padr_retried++;
        if (sc->sc_padr_retried >= PPPOE_DISC_MAXPADR) {
            sceKernelMemset(&sc->sc_dest, 0xFF, sizeof(sc->sc_dest));
            sc->sc_state = PPPOE_STATE_PADI_SENT;
            sc->sc_padr_retried = 0;
            pppoe_send_padi(sc);
        } else if (pppoe_send_padr(sc) != 0)
            sc->sc_padr_retried--;
        _sce_pspnet_callout_reset(&sc->sc_timeout, PPPOE_DISC_TIMEOUT, pppoe_timeout, sc);
        _sce_pspnet_splunlock(x);
        break;

    case PPPOE_STATE_CLOSING:
        pppoe_disconnect(sc);
        break;
    }
}

/* disconnect */
/* Subroutine pppoe_disconnect - Address 0x0002E0C4 */
static s32 pppoe_disconnect(struct pppoe_softc *sc)
{
    s32 err = EBUSY;
    s32 x;

    x = _sce_pspnet_spllock();

    if (sc->sc_state >= PPPOE_STATE_SESSION)
        err = pppoe_send_padt(sc->sc_eth_if, sc->sc_session, sc->sc_dest);

    /* cleanup softc */
    sc->sc_state = PPPOE_STATE_INITIAL;
    sceKernelMemset(&sc->sc_dest, 0xFF, sizeof(sc->sc_dest));
    if (sc->sc_ac_cookie) {
        sceNetFreeInternal(sc->sc_ac_cookie);
        sc->sc_ac_cookie = NULL;
    }
    sc->sc_ac_cookie_len = 0;
    if (sc->sc_relay_sid) {
        sceNetFreeInternal(sc->sc_relay_sid);
        sc->sc_relay_sid = NULL;
    }
    sc->sc_relay_sid_len = 0;
    sc->sc_session = 0;

    /* notify upper layer */
    sc->sc_sppp.pp_down(&sc->sc_sppp);

    _sce_pspnet_splunlock(x);

    return err;
}

/* Subroutine pppoe_send_padr - Address 0x0002E1A0 */
static s32 pppoe_send_padr(struct pppoe_softc *sc)
{
    struct mbuf *m0;
    u8 *p;
    u32 len, l1 = 0; /* XXX: gcc */

    if (sc->sc_state != PPPOE_STATE_PADR_SENT)
        return EIO;

    len = sizeof(struct pppoetag) + sizeof(struct pppoetag) + sizeof(sc); /* service name, host unique */
    if (sc->sc_service_name != NULL) { /* service name */
        l1 = sceNetStrlen(sc->sc_service_name);
        len += l1;
    }
    if (sc->sc_ac_cookie_len > 0)
        len += sizeof(struct pppoetag) + sc->sc_ac_cookie_len; /* AC cookie */
    if (sc->sc_relay_sid_len > 0)
        len += sizeof(struct pppoetag) + sc->sc_relay_sid_len; /* relay session id */
    m0 = pppoe_get_mbuf(len + PPPOE_HEADERLEN);
    if (!m0)
        return ENOBUFS;
    p = mtod(m0, u8 *);
    PPPOE_ADD_HEADER(p, PPPOE_CODE_PADR, 0, len);
    PPPOE_ADD_16(p, PPPOE_TAG_SNAME);
    if (sc->sc_service_name != NULL) {
        PPPOE_ADD_16(p, l1);
        sceKernelMemcpy(p, sc->sc_service_name, l1);
        p += l1;
    } else {
        PPPOE_ADD_16(p, 0);
    }
    if (sc->sc_ac_cookie_len > 0) {
        PPPOE_ADD_16(p, PPPOE_TAG_ACCOOKIE);
        PPPOE_ADD_16(p, sc->sc_ac_cookie_len);
        sceKernelMemcpy(p, sc->sc_ac_cookie, sc->sc_ac_cookie_len);
        p += sc->sc_ac_cookie_len;
    }
    if (sc->sc_relay_sid_len > 0) {
        PPPOE_ADD_16(p, PPPOE_TAG_RELAYSID);
        PPPOE_ADD_16(p, sc->sc_relay_sid_len);
        sceKernelMemcpy(p, sc->sc_relay_sid, sc->sc_relay_sid_len);
        p += sc->sc_relay_sid_len;
    }
    PPPOE_ADD_16(p, PPPOE_TAG_HUNIQUE);
    PPPOE_ADD_16(p, sizeof(sc));
    sceKernelMemcpy(p, &sc, sizeof sc);

    return pppoe_output(sc, m0);
}

/* send a PADT packet */
/* Subroutine pppoe_send_padt - Address 0x0002E4B4 */
static s32 pppoe_send_padt(struct ifnet *outgoing_if, u32 session, const u8 *dest)
{
    struct ether_header *eh;
    struct sockaddr dst;
    struct mbuf *m0;
    u8 *p;

    m0 = pppoe_get_mbuf(PPPOE_HEADERLEN);
    if (!m0)
        return EIO;
    p = mtod(m0, u8 *);
    PPPOE_ADD_HEADER(p, PPPOE_CODE_PADT, session, 0);

    sceKernelMemset(&dst, 0, sizeof(dst));
    dst.sa_family = AF_UNSPEC;
    eh = (struct ether_header *)&dst.sa_data;
    eh->ether_type = htons(ETHERTYPE_PPPOEDISC);
    sceKernelMemcpy(&eh->ether_dhost, dest, ETHER_ADDR_LEN);

    m0->m_flags &= ~(M_BCAST | M_MCAST);
    return outgoing_if->if_output(outgoing_if, m0, &dst, NULL);
}

/* Subroutine pppoe_start - Address 0x0002E5A0 */
static void pppoe_start(struct ifnet *ifp)
{
    struct pppoe_softc *sc = (struct pppoe_softc *)ifp;
    struct mbuf *m;
    u8 *p;
    u32 len;

    if (sppp_isempty(ifp))
        return;

    /* are we ready to proccess data yet? */
    if (sc->sc_state < PPPOE_STATE_SESSION) {
        sppp_flush(&sc->sc_sppp.pp_if);
        return;
    }

    while ((m = sppp_dequeue(ifp)) != NULL) {
        len = m->m_pkthdr.len;
        M_PREPEND(m, PPPOE_HEADERLEN, M_DONTWAIT);
        if (m == NULL) {
            ifp->if_oerrors++;
            continue;
        }
        p = mtod(m, u8 *);
        PPPOE_ADD_HEADER(p, 0, sc->sc_session, len);
        pppoe_output(sc, m);
    }
}

/* The input hook of the ethernet interfaces: takes the PPPoE frames and asks for the soft interrupt. */
/* Subroutine pppoe_ether_input - Address 0x0002E7A0 */
static void pppoe_ether_input(struct mbuf *m, u16 etype, s32 *handled)
{
    struct ifqueue *inq;
    s32 s;

    switch (etype) {
    case ETHERTYPE_PPPOEDISC:
    case ETHERTYPE_PPPOE:
        inq = etype == ETHERTYPE_PPPOEDISC ? &ppoediscinq : &ppoeinq;
        s = _sce_pspnet_spllock();
        if (IF_QFULL(inq)) {
            IF_DROP(inq);
            sceNetMFreem(m);
        } else
            IF_ENQUEUE(inq, m);
        _sce_pspnet_splunlock(s);
        schednetisr(NETISR_PPPOE);
        *handled = 1;
        break;
    }
}

/* Analyze and handle a single received packet while not in session state. */
/* Subroutine pppoe_dispatch_disc_pkt - Address 0x0002E87C */
static void pppoe_dispatch_disc_pkt(struct mbuf *m, s32 off)
{
    u16 tag, len;
    u16 session, plen;
    struct pppoe_softc *sc;
    u8 *ac_cookie;
    u32 ac_cookie_len;
    u8 *relay_sid;
    u32 relay_sid_len;
    struct pppoehdr *ph;
    struct pppoetag *pt;
    struct mbuf *n;
    s32 noff;
    struct ether_header *eh;
    u32 errortag;
    u8 code;

    if (m->m_len < (s32)sizeof(*eh)) {
        m = sceNetMPullup(m, sizeof(*eh));
        if (!m)
            goto done;
    }
    eh = mtod(m, struct ether_header *);
    off += sizeof(*eh);

    errortag = 0;
    ac_cookie = NULL;
    ac_cookie_len = 0;
    relay_sid = NULL;
    relay_sid_len = 0;
    if (m->m_pkthdr.len - off <= (s32)PPPOE_HEADERLEN)
        goto done;

    n = sceNetMPulldown(m, off, sizeof(*ph), &noff);
    if (!n) {
        m = NULL;
        goto done;
    }
    ph = (struct pppoehdr *)(mtod(n, u8 *) + noff);
    if (ph->vertype != PPPOE_VERTYPE)
        goto done;
    plen = GET_BE16(&ph->plen);
    session = GET_BE16(&ph->session);
    code = ph->code;
    off += sizeof(*ph);

    if (m->m_pkthdr.len < off + plen)
        goto done;

    /* ignore trailing garbage */
    sceNetMAdj(m, off + plen - m->m_pkthdr.len);

    sc = pppoe_find_softc_by_session(session, m->m_pkthdr.rcvif);

    while (off + (s32)sizeof(*pt) <= m->m_pkthdr.len) {
        n = sceNetMPulldown(m, off, sizeof(*pt), &noff);
        if (!n) {
            m = NULL;
            goto done;
        }
        pt = (struct pppoetag *)(mtod(n, u8 *) + noff);
        tag = GET_BE16(&pt->tag);
        len = GET_BE16(&pt->len);
        if (off + len > m->m_pkthdr.len)
            goto done;
        switch (tag) {
        case PPPOE_TAG_EOL:
            goto breakbreak;
        case PPPOE_TAG_SNAME:
        case PPPOE_TAG_ACNAME:
            break; /* ignored */
        case PPPOE_TAG_HUNIQUE:
            if (sc != NULL)
                break;
            n = sceNetMPulldown(m, off + sizeof(*pt), len, &noff);
            if (!n) {
                m = NULL;
                goto done;
            }
            sc = pppoe_find_softc_by_hunique(mtod(n, u8 *) + noff, len, m->m_pkthdr.rcvif);
            break;
        case PPPOE_TAG_ACCOOKIE:
            if (ac_cookie == NULL) {
                n = sceNetMPulldown(m, off + sizeof(*pt), len, &noff);
                if (!n) {
                    m = NULL;
                    goto done;
                }
                ac_cookie = mtod(n, u8 *) + noff;
                ac_cookie_len = len;
            }
            break;
        case PPPOE_TAG_RELAYSID:
            if (relay_sid == NULL) {
                n = sceNetMPulldown(m, off + sizeof(*pt), len, &noff);
                if (!n) {
                    m = NULL;
                    goto done;
                }
                relay_sid = mtod(n, u8 *) + noff;
                relay_sid_len = len;
            }
            break;
        case PPPOE_TAG_SNAME_ERR:
            errortag = PPPOE_TAG_SNAME_ERR;
            break;
        case PPPOE_TAG_ACSYS_ERR:
            errortag = PPPOE_TAG_ACSYS_ERR;
            break;
        case PPPOE_TAG_GENERIC_ERR:
            errortag = PPPOE_TAG_GENERIC_ERR;
            break;
        }
        if (sc != NULL && errortag != 0) {
            sc->sc_error_tag = errortag;
            if (code == PPPOE_CODE_PADO)
                sc->sc_progress = imax(sc->sc_progress, 2);
            else if (code == PPPOE_CODE_PADS)
                sc->sc_progress = imax(sc->sc_progress, 4);
            if (len != 0) {
                n = sceNetMPulldown(m, off + sizeof(*pt), len, &noff);
                if (!n) {
                    m = NULL;
                    goto done;
                }
                if (mtod(n, u8 *)[noff] != '\0') {
                    sceKernelMemset(sc->sc_error_msg, 0, PPPOE_ERROR_MSG_LEN);
                    sceKernelMemcpy(sc->sc_error_msg, mtod(n, u8 *) + noff,
                        len < PPPOE_ERROR_MSG_LEN ? len : PPPOE_ERROR_MSG_LEN);
                }
            }
            goto done;
        }
        off += sizeof(*pt) + len;
    }
breakbreak:
    switch (code) {
    case PPPOE_CODE_PADR:
        /* we are not the concentrator */
        break;
    case PPPOE_CODE_PADO:
        if (sc == NULL)
            goto done;
        if (sc->sc_state != PPPOE_STATE_PADI_SENT)
            goto done;
        if (ac_cookie) {
            if (sc->sc_ac_cookie)
                sceNetFreeInternal(sc->sc_ac_cookie);
            sc->sc_ac_cookie = sceNetMallocInternal(ac_cookie_len);
            if (sc->sc_ac_cookie == NULL)
                goto done;
            sc->sc_ac_cookie_len = ac_cookie_len;
            sceKernelMemcpy(sc->sc_ac_cookie, ac_cookie, ac_cookie_len);
        }
        if (relay_sid) {
            if (sc->sc_relay_sid)
                sceNetFreeInternal(sc->sc_relay_sid);
            sc->sc_relay_sid = sceNetMallocInternal(relay_sid_len);
            if (sc->sc_relay_sid == NULL)
                goto done;
            sc->sc_relay_sid_len = relay_sid_len;
            sceKernelMemcpy(sc->sc_relay_sid, relay_sid, relay_sid_len);
        }
        sceKernelMemcpy(&sc->sc_dest, eh->ether_shost, sizeof sc->sc_dest);
        _sce_pspnet_callout_stop(&sc->sc_timeout);
        sc->sc_state = PPPOE_STATE_PADR_SENT;
        sc->sc_progress = imax(sc->sc_progress, 3);
        sc->sc_padr_retried = 0;
        pppoe_send_padr(sc);
        _sce_pspnet_callout_reset(&sc->sc_timeout, PPPOE_DISC_TIMEOUT, pppoe_timeout, sc);
        break;
    case PPPOE_CODE_PADS:
        if (sc == NULL)
            goto done;
        sc->sc_session = session;
        _sce_pspnet_callout_stop(&sc->sc_timeout);
        sc->sc_state = PPPOE_STATE_SESSION;
        sc->sc_progress = imax(sc->sc_progress, 5);
        sc->sc_sppp.pp_up(&sc->sc_sppp); /* notify upper layers */
        break;
    case PPPOE_CODE_PADT:
        if (sc == NULL)
            goto done;
        /* stop timer (we might be about to transmit a PADT ourself) */
        _sce_pspnet_callout_stop(&sc->sc_timeout);
        sc->sc_state = PPPOE_STATE_INITIAL;
        sc->sc_progress = imax(sc->sc_progress, 6);
        sceKernelMemset(&sc->sc_dest, 0xFF, sizeof(sc->sc_dest));
        if (sc->sc_ac_cookie) {
            sceNetFreeInternal(sc->sc_ac_cookie);
            sc->sc_ac_cookie = NULL;
        }
        sc->sc_ac_cookie_len = 0;
        if (sc->sc_relay_sid) {
            sceNetFreeInternal(sc->sc_relay_sid);
            sc->sc_relay_sid = NULL;
        }
        sc->sc_relay_sid_len = 0;
        sc->sc_session = 0;
        /* signal upper layer */
        sc->sc_sppp.pp_down(&sc->sc_sppp);
        break;
    }

done:
    sceNetMFreem(m);
}

/* Initiate a connection. */
static void pppoe_connect(struct pppoe_softc *sc)
{
    s32 x;

    if (sc->sc_state != PPPOE_STATE_INITIAL)
        return;

    x = _sce_pspnet_spllock();
    sc->sc_progress = imax(1, sc->sc_progress);
    sc->sc_state = PPPOE_STATE_PADI_SENT;
    sc->sc_padr_retried = 0;
    pppoe_send_padi(sc);
    _sce_pspnet_callout_reset(&sc->sc_timeout, PPPOE_DISC_TIMEOUT, pppoe_timeout, sc);
    _sce_pspnet_splunlock(x);
}

/* Subroutine pppoe_tls - Address 0x0002EEC8 */
static void pppoe_tls(struct sppp *sp)
{
    pppoe_connect((struct pppoe_softc *)sp);
}

/* Subroutine pppoe_tlf - Address 0x0002EF5C */
static void pppoe_tlf(struct sppp *sp)
{
    struct pppoe_softc *sc = (struct pppoe_softc *)sp;

    if (sc->sc_state < PPPOE_STATE_SESSION)
        return;
    /*
     * Do not call pppoe_disconnect here, the upper layer state machine gets confused by this. We must return from this
     * function and defer disconnecting to the timeout handler.
     */
    sc->sc_state = PPPOE_STATE_CLOSING;
    _sce_pspnet_callout_reset(&sc->sc_timeout, HZ / 50, pppoe_timeout, sc);
}

/* Subroutine pppoe_send_padi - Address 0x0002EFA8 */
static s32 pppoe_send_padi(struct pppoe_softc *sc)
{
    struct mbuf *m0;
    s32 len, l1 = 0, l2 = 0; /* XXX: gcc */
    u8 *p;

    if (sc->sc_state > PPPOE_STATE_PADI_SENT)
        return 0;

    /* calculate length of frame (excluding ethernet header + pppoe header) */
    len = sizeof(struct pppoetag) + sizeof(struct pppoetag) + sizeof(sc); /* service name tag, host unique */
    if (sc->sc_service_name != NULL) {
        l1 = sceNetStrlen(sc->sc_service_name);
        len += l1;
    }
    if (sc->sc_concentrator_name != NULL) {
        l2 = sceNetStrlen(sc->sc_concentrator_name);
        len += sizeof(struct pppoetag) + l2;
    }

    /* allocate a buffer */
    m0 = pppoe_get_mbuf(len + PPPOE_HEADERLEN); /* header len + payload len */
    if (!m0)
        return ENOBUFS;

    /* fill in pkt */
    p = mtod(m0, u8 *);
    PPPOE_ADD_HEADER(p, PPPOE_CODE_PADI, 0, len);
    PPPOE_ADD_16(p, PPPOE_TAG_SNAME);
    if (sc->sc_service_name != NULL) {
        PPPOE_ADD_16(p, l1);
        sceKernelMemcpy(p, sc->sc_service_name, l1);
        p += l1;
    } else {
        PPPOE_ADD_16(p, 0);
    }
    if (sc->sc_concentrator_name != NULL) {
        PPPOE_ADD_16(p, PPPOE_TAG_ACNAME);
        PPPOE_ADD_16(p, l2);
        sceKernelMemcpy(p, sc->sc_concentrator_name, l2);
        p += l2;
    }
    PPPOE_ADD_16(p, PPPOE_TAG_HUNIQUE);
    PPPOE_ADD_16(p, sizeof(sc));
    sceKernelMemcpy(p, &sc, sizeof sc);

    return pppoe_output(sc, m0);
}

/* Subroutine pppoe_get_mbuf - Address 0x0002F288 */
static struct mbuf *pppoe_get_mbuf(u32 len)
{
    struct mbuf *m;

    MGETHDR(m, M_DONTWAIT, MT_DATA);
    if (m == NULL)
        return NULL;
    if (len + sizeof(struct ether_header) > MHLEN) {
        MCLGET(m, M_DONTWAIT);
        if ((m->m_flags & M_EXT) == 0) {
            sceNetFreeInternal(m);
            return NULL;
        }
    }
    m->m_data += sizeof(struct ether_header);
    m->m_len = len;
    m->m_pkthdr.len = len;
    m->m_pkthdr.rcvif = NULL;

    return m;
}

/* Creates "pppoe0" on an ethernet interface and hooks its input. */
/* Subroutine _sce_pspnet_pppoe_init - Address 0x0002F390 */
s32 _sce_pspnet_pppoe_init(const char *ifname)
{
    s32 s, x, ret;

    s = _sce_pspnet_spllock();
    ret = pppoe_create(ifname);
    if (ret >= 0) {
        ret = _sce_pspnet_start_of_pppoe_module_in_netintr(pppoe_input);
        if (ret >= 0) {
            ret = ether_set_input_hook(pppoe_ether_input);
            if (ret >= 0) {
                _sce_pspnet_splunlock(s);
                return 0;
            }
        }
        x = _sce_pspnet_spllock();
        ether_clear_input_hook();
        _sce_pspnet_stop_of_pppoe_module_in_netintr();
        pppoe_destroy();
        _sce_pspnet_splunlock(x);
    }
    _sce_pspnet_splunlock(s);
    return ret;
}

/* Subroutine _sce_pspnet_pppoe_term - Address 0x0002F450 */
s32 _sce_pspnet_pppoe_term(void)
{
    s32 s;

    s = _sce_pspnet_spllock();
    ether_clear_input_hook();
    _sce_pspnet_stop_of_pppoe_module_in_netintr();
    pppoe_destroy();
    _sce_pspnet_splunlock(s);
    return 0;
}
