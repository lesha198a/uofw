/*	$NetBSD: if_sppp.h $	*/

/*
 * Defines for synchronous PPP link level subroutines.
 *
 * Copyright (C) 1994 Cronyx Ltd.
 * Author: Serge Vakulenko, <vak@cronyx.ru>
 *
 * Heavily revamped to conform to RFC 1661.
 * Copyright (C) 1997, Joerg Wunsch.
 *
 * This software is distributed with NO WARRANTIES, not even the implied
 * warranties for MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 *
 * Authors grant any other persons or organisations permission to use
 * or modify this software as long as this message is kept with the software,
 * all derivative works or modified versions.
 */

/* The structures are not NetBSD's: they were reconstructed from pspnet_inet.prx 6.60, the offsets are in comments. */

#ifndef INET_IF_SPPP_H
#define INET_IF_SPPP_H

#include "if.h"
#include "slcompress.h"

/* PPP protocol numbers */
#define PPP_IP              0x0021 /* Internet Protocol */
#define PPP_VJC_COMP        0x002D /* VJ compressed TCP */
#define PPP_VJC_UNCOMP      0x002F /* VJ uncompressed TCP */
#define PPP_IPCP            0x8021 /* IP Control Protocol */
#define PPP_LCP             0xC021 /* Link Control Protocol */
#define PPP_PAP             0xC023 /* Password Authentication Protocol */
#define PPP_CHAP            0xC223 /* Challenge-Handshake Authentication Protocol */

#define PPP_ALLSTATIONS     0xFF /* All-Stations broadcast address */
#define PPP_UI              0x03 /* Unnumbered Information */

#define IDX_LCP             0 /* idx into state table */
#define IDX_IPCP            1
#define IDX_PAP             2
#define IDX_CHAP            3
#define IDX_COUNT           4

enum ppp_phase {
    SPPP_PHASE_DEAD,
    SPPP_PHASE_ESTABLISH,
    SPPP_PHASE_TERMINATE,
    SPPP_PHASE_AUTHENTICATE,
    SPPP_PHASE_NETWORK
};

/* pp_flags */
#define PP_KEEPALIVE        0x01 /* use keepalive protocol */
#define PP_CALLIN           0x08 /* we are being called */
#define PP_NEEDAUTH         0x10 /* remote requested authentication */
#define PP_NOFRAMING        0x20 /* do not add/expect encapsulation around PPP frames */

/* lcp.flags: the options to negotiate */
#define LCP_CFG_ASYNC_MAP   0x01
#define LCP_CFG_PROTO_COMP  0x02
#define LCP_CFG_ADDR_COMP   0x04

/* ipcp.flags */
#define IPCP_HISADDR_SEEN   0x01 /* have seen his address already */
#define IPCP_MYADDR_SEEN    0x02 /* have seen a local address assigned already */
#define IPCP_PRIMDNS_SEEN   0x04 /* have got the primary DNS server */
#define IPCP_SECDNS_SEEN    0x08 /* have got the secondary DNS server */
#define IPCP_UP             0x10 /* IPCP is opened */

/* vj_flags */
#define SPPP_VJ_ENABLE      0x01 /* negotiate Van Jacobson TCP/IP header compression */

#define SPPP_NAME_LEN       128
#define SPPP_CHALLENGE_LEN  255

/* How to authenticate to the peer. */
struct sauth {
    u16 proto; /* 0: authentication protocol to use */
    u16 flags; /* 2 */
    char name[SPPP_NAME_LEN]; /* 4: system identification name */
    char secret[SPPP_NAME_LEN]; /* 132: secret password */
    u8 name_len; /* 260 */
    u8 secret_len; /* 261 */
    u8 unk262[18]; /* 262 */
    u32 timeout; /* 280: ticks before a request is sent again */
    s32 max_retries; /* 284 */
}; /* size: 288 */

struct slcp {
    u32 opts; /* 0: LCP options to send (bitfield) */
    u32 magic; /* 4: local magic number */
    u32 mru; /* 8: our max receive unit */
    u32 their_mru; /* 12: their max receive unit */
    u32 protos; /* 16: bitmask of protos that are started */
    u8 echoid; /* 20: id of last keepalive echo request */
    /* restart max values, see RFC 1661 */
    s32 timeout; /* 24 */
    s32 max_terminate; /* 28 */
    s32 max_configure; /* 32 */
    s32 max_failure; /* 36 */
    u32 flags; /* 40: LCP_CFG_* */
    u32 accm; /* 44: our async control character map */
    u32 their_accm; /* 48 */
    s32 pfc; /* 52: protocol field compression */
    s32 their_pfc; /* 56 */
    s32 acfc; /* 60: address and control field compression */
    s32 their_acfc; /* 64 */
}; /* size: 68 */

struct sipcp {
    u32 opts; /* 0: IPCP options to send (bitfield) */
    u32 flags; /* 4: IPCP_* */
    u32 req_myaddr; /* 8: local address requested */
    u32 req_hisaddr; /* 12: remote address requested */
}; /* size: 16 */

/* struct ifnet is used up to 0x128 here: there is no fast queue and no keepalive list. */
struct sppp {
    /* NB: pp_if _must_ be first */
    struct ifnet pp_if; /* 0x0: network interface data */
    struct ifqueue pp_cpq; /* 0x128: PPP control protocol queue */
    u32 pp_flags; /* 0x13C: PP_* */
    u32 pp_framebytes; /* 0x140: number of bytes added by (hardware) framing */
    u16 pp_alivecnt; /* 0x144: keepalive counter */
    u32 pp_seq[IDX_COUNT]; /* 0x148: local sequence number */
    u32 pp_rseq[IDX_COUNT]; /* 0x158: remote sequence number */
    u64 pp_saved_mtu; /* 0x168 */
    s32 pp_phase; /* 0x170: phase we're currently in */
    s32 pp_progress; /* 0x174: how far the connection got, for the user */
    u32 dns_addrs[2]; /* 0x178 */
    s32 state[IDX_COUNT]; /* 0x180: state machine */
    u8 confid[IDX_COUNT]; /* 0x190: id of last configuration request */
    s32 rst_counter[IDX_COUNT]; /* 0x194: restart counter */
    s32 fail_counter[IDX_COUNT]; /* 0x1A4: negotiation failure counter */
    SceNetCallout ch[IDX_COUNT]; /* 0x1B4: per-proto callouts */
    struct slcp lcp; /* 0x244: LCP params */
    struct sipcp ipcp; /* 0x288: IPCP params */
    u32 vj_flags; /* 0x298: SPPP_VJ_* */
    u32 comp_opt; /* 0x29C: our VJ compression option (protocol, max slot, compress slot id), 0 if none */
    u32 peer_comp_opt; /* 0x2A0: the peer's one */
    struct slcompress comp; /* 0x2A4 */
    struct sauth myauth; /* 0x214C: auth params, i'm a client */
    u8 chap_ident; /* 0x226C: of the challenge, to answer again */
    u8 chap_challenge[SPPP_CHALLENGE_LEN]; /* 0x226D */
    u32 chap_challenge_len; /* 0x236C */
    /* filled in by the lower layer */
    void (*pp_up)(struct sppp *sp); /* 0x2370 */
    void (*pp_down)(struct sppp *sp); /* 0x2374 */
    void (*pp_tls)(struct sppp *sp); /* 0x2378 */
    void (*pp_tlf)(struct sppp *sp); /* 0x237C */
    void (*pp_con)(struct sppp *sp); /* 0x2380 */
    void (*pp_chg)(struct sppp *sp, s32 new_state); /* 0x2384 */
    void (*pp_auth)(struct sppp *sp); /* 0x2388: called before the authentication protocols are opened */
}; /* size: 0x2390 */

/* The requests of the PPP ioctls. */
struct spppauthreq {
    char ifname[IFNAMSIZ];
    char name[SPPP_NAME_LEN];
    char secret[SPPP_NAME_LEN];
    u32 timeout;
    s32 max_retries;
}; /* size: 280 */

struct sppplcpreq {
    char ifname[IFNAMSIZ];
    s32 timeout;
    s32 max_terminate;
    s32 max_configure;
    s32 max_failure;
    u32 flags; /* LCP_CFG_* */
}; /* size: 36 */

struct spppipcpreq {
    char ifname[IFNAMSIZ];
    u32 flags;
    u32 req_myaddr;
    u32 req_hisaddr;
    u32 dns_addrs[2];
}; /* size: 36 */

struct spppvaluereq {
    char ifname[IFNAMSIZ];
    s32 value;
}; /* size: 20 */

#define SPPPGETIPCPCFG      _IOWR('i', 120, struct spppipcpreq)
#define SPPPSETAUTHCFG      _IOW('i', 121, struct spppauthreq)
#define SPPPSETLCPCFG       _IOW('i', 122, struct sppplcpreq)
#define SPPPGETPHASE        _IOWR('i', 123, struct spppvaluereq)
#define SPPPRESET           _IOW('i', 124, struct spppvaluereq)
#define SPPPGETPROGRESS     _IOWR('i', 125, struct spppvaluereq)
#define SPPPSETVJ           _IOW('i', 128, struct spppvaluereq)

/* NetBSD's IF_PURGE(): frees everything that is queued. */
#define IF_PURGE(ifq)                   \
    do {                                \
        struct mbuf *m0;                \
                                        \
        for (;;) {                      \
            IF_DEQUEUE((ifq), m0);      \
            if (m0 == NULL)             \
                break;                  \
            sceNetMFreem(m0);           \
        }                               \
    } while (0)

void sppp_input(struct ifnet *ifp, struct mbuf *m);
s32 sppp_output(struct ifnet *ifp, struct mbuf *m, struct sockaddr *dst, struct rtentry *rt);
void sppp_flush(struct ifnet *ifp);
struct mbuf *sppp_dequeue(struct ifnet *ifp);
s32 sppp_ioctl(struct ifnet *ifp, u32 cmd, void *data);
void sppp_attach(struct ifnet *ifp);
void sppp_detach(struct ifnet *ifp);
s32 sppp_isempty(struct ifnet *ifp);
s32 sppp_register(void);
void sppp_unregister(void);

#endif /* INET_IF_SPPP_H */
