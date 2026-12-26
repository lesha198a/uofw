/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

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
 * Copyright (c) 1982, 1986, 1988, 1990, 1993, 1995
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
 *	@(#)udp_usrreq.c	8.6 (Berkeley) 5/23/95
 */

/*
 * UDPP2P: Sony's protocol which carries datagrams and TCP connections of several virtual ports in one UDP port, with
 * optional encryption and signature per peer. It is derived from udp_usrreq.c and in_pcb.c of NetBSD 1.5:
 * - udp_input() gives each datagram to udpp2p_input() and udpp2p_tcp_input() first.
 * - The pcbs are struct inpcb with two virtual ports, kept in one list.
 * - The keys of the peers are set with ioctls on a UDPP2P socket.
 */

#include "inet_int.h"

#include "queue.h"
#include "socket.h"
#include "select.h"
#include "protosw.h"
#include "socketvar.h"
#include "if.h"
#include "route.h"
#include "in.h"
#include "in_var.h"
#include "ip.h"
#include "ip_var.h"
#include "in_pcb.h"
#include "udp.h"
#include "udp_var.h"
#include "tcp.h"
#include "tcp_timer.h"
#include "tcpip.h"
#include "tcp_var.h"
#include "udpp2p.h"

/* Data is encrypted and decrypted in mbufs of at most this size. */
#define UDPP2P_CHUNK    1600

/* The lowest and highest virtual port which is given to a socket without one. */
#define UDPP2P_PORTMIN  0x8000
#define UDPP2P_PORTMAX  39999

/* The protocol control block: an inpcb (of which the hash and queue entries are not used) with virtual ports. */
struct udpp2pcb {
    struct inpcb u_inp; /* 0 */
    LIST_ENTRY(udpp2pcb) u_list; /* 92 */
    u16 u_fvport; /* 100: foreign virtual port */
    u16 u_lvport; /* 102: local virtual port */
    s32 unk104; /* added to the length of a datagram when it is checked, never set */
    u8 unk108[12];
}; /* size: 120 */

#define sotoudpp2pcb(so)    ((struct udpp2pcb *)(so)->so_pcb)

/* The context of the HMAC-SHA1 functions of pspnet.prx. */
struct hmac_sha1_ctx {
    u8 unk0[176];
};

/* pspnet.prx */
void sceNetHmacSha1Init(struct hmac_sha1_ctx *ctx, const u8 *key, s32 keyLen);
#define hmac_sha1_init(ctx, key, len)   sceNetHmacSha1Init(ctx, key, len)
void sceNetHmacSha1Transform(struct hmac_sha1_ctx *ctx, const u8 *data, s32 len);
#define hmac_sha1_update(ctx, data, len)    sceNetHmacSha1Transform(ctx, data, len)
void sceNetHmacSha1Final(u8 *digest, struct hmac_sha1_ctx *ctx);
#define hmac_sha1_final(digest, ctx)    sceNetHmacSha1Final(digest, ctx)

/* udp_usrreq.c: UDPP2P datagrams are summed if UDP's are. */
extern s32 udpcksum;


static s32 udpp2p_dgram_output(struct mbuf *, ...);
static s32 udpp2p_ioctl(struct socket *, u32, u8 *, struct ifnet *);
static void udpp2p_flush_peers(void);
static s32 udpp2p_add_peer(struct udpp2p_peerreq *);
static s32 udpp2p_delete_peer(struct udpp2p_peerreq *);
static s32 udpp2p_encode(struct mbuf **, s32, s32, struct udpp2p_peer *);
static s32 udpp2p_ismyaddr(struct in_addr);
static s32 udpp2p_pcbbind(struct udpp2pcb *, struct mbuf *);
static s32 udpp2p_pcbconnect(struct udpp2pcb *, struct mbuf *);
static void udpp2p_sendup(struct mbuf *, s32, s32, struct sockaddr *, struct socket *, u8);
static struct udpp2pcb *udpp2p_pcblookup_port(struct in_addr, u16, u16, s32);

s32 udpp2p_sendspace = 9216;
s32 udpp2p_recvspace = 3 * 40 * (1024 + sizeof(struct sockaddr_in));

u8 g_Udpp2pUnk35A80[16]; /* cleared by udpp2p_init(), not used otherwise */
LIST_HEAD(, udpp2pcb) g_Udpp2pPcbList;
LIST_HEAD(, udpp2p_peer) g_Udpp2pPeerList;
u16 g_Udpp2pPort;
struct udpp2pstat udpp2pstat;

s32 g_Udpp2pKeySet;
u16 g_Udpp2pLastPort;
u8 g_Udpp2pKey[16];

static inline struct udpp2pcb *udpp2p_pcblookup_any(struct in_addr laddr, u16 lport)
{
    struct udpp2pcb *inp;

    for (inp = g_Udpp2pPcbList.lh_first; inp != NULL; inp = inp->u_list.le_next) {
        if (inp->u_inp.inp_lport == lport
            && (in_hosteq(inp->u_inp.inp_laddr, laddr) || in_hosteq(inp->u_inp.inp_laddr, zeroin_addr)))
            break;
    }
    return inp;
}

static inline struct udpp2pcb *udpp2p_pcblookup_connect(struct in_addr faddr, u16 fport, u16 fvport,
    struct in_addr laddr, u16 lport, u16 lvport)
{
    struct udpp2pcb *inp;

    for (inp = g_Udpp2pPcbList.lh_first; inp != NULL; inp = inp->u_list.le_next) {
        if (in_hosteq(inp->u_inp.inp_faddr, faddr) && inp->u_inp.inp_fport == fport && inp->u_inp.inp_lport == lport
            && in_hosteq(inp->u_inp.inp_laddr, laddr) && inp->u_fvport == fvport && inp->u_lvport == lvport)
            break;
    }
    return inp;
}

static inline struct udpp2pcb *udpp2p_pcblookup_bind(struct in_addr laddr, u16 lport, u16 lvport)
{
    struct udpp2pcb *inp;

    for (inp = g_Udpp2pPcbList.lh_first; inp != NULL; inp = inp->u_list.le_next) {
        if (inp->u_inp.inp_lport == lport
            && (in_hosteq(inp->u_inp.inp_laddr, laddr) || in_hosteq(inp->u_inp.inp_laddr, zeroin_addr))
            && (inp->u_lvport == lvport || lvport == 0))
            break;
    }
    return inp;
}

/* Gives a datagram to the socket of its virtual port; off is the offset of the UDP header. */
/* Subroutine udpp2p_input - Address 0x0001D47C */
s32 udpp2p_input(struct sockaddr_in *src, struct sockaddr_in *dst, struct mbuf *m, s32 off)
{
    struct udpp2p_peer *peer;
    struct udpp2pcb *inp;
    u16 vport[2];
    u8 magic;
    u8 type;
    u8 c;
    u16 len;
    u16 dport;

    off += sizeof(struct udphdr);
    if (src->sin_family != AF_INET || dst->sin_family != AF_INET)
        return 0;

    peer = udpp2p_lookup_peer(src->sin_addr, src->sin_port);
    dport = dst->sin_port;
    if (dport == g_Udpp2pPort || (peer != NULL && peer->vport == dport))
        dport = htons(UDPP2P_DEFAULT_PORT);

    if (udpp2p_pcblookup_any(dst->sin_addr, dport) == NULL)
        return 0;

    if ((u32)m->m_pkthdr.len < off + 2U)
        return 0;
    sceNetMCopydata(m, off, 1, &magic);
    if (magic != UDPP2P_MAGIC)
        return 0;
    off++;
    sceNetMCopydata(m, off, 1, &type);
    off++;
    if (type & UDPP2P_SHORT_LEN)
        len = m->m_pkthdr.len - off;
    else {
        if ((u32)m->m_pkthdr.len < off + 2U)
            return 0;
        sceNetMCopydata(m, off, 2, (u8 *)&len);
        off += 2;
        len = ntohs(len);
        if (m->m_pkthdr.len < off + len) {
            udpp2pstat.udps_badlen++;
            return 0;
        }
    }

    if ((u32)((type & UDPP2P_TYPE_MASK) - UDPP2P_DGRAM) > UDPP2P_DGRAM_CRYPT_SIGN - UDPP2P_DGRAM)
        return 0;
    if ((type & UDPP2P_TYPE_MASK) != UDPP2P_DGRAM && peer == NULL)
        return 0;

    if (type & UDPP2P_SHORT_PORTS) {
        if (len < 2) {
            udpp2pstat.udps_hdrops++;
            return 0;
        }
        sceNetMCopydata(m, off, 1, &c);
        off++;
        vport[0] = htons(c);
        sceNetMCopydata(m, off, 1, &c);
        off++;
        vport[1] = htons(c);
        len -= 2;
    } else {
        if (len < 4) {
            udpp2pstat.udps_hdrops++;
            return 0;
        }
        sceNetMCopydata(m, off, 2, (u8 *)&vport[0]);
        off += 2;
        sceNetMCopydata(m, off, 2, (u8 *)&vport[1]);
        off += 2;
        len -= 4;
    }

    inp = udpp2p_pcblookup_connect(src->sin_addr, src->sin_port, vport[0], dst->sin_addr, dport, vport[1]);
    if (inp == NULL) {
        inp = udpp2p_pcblookup_bind(dst->sin_addr, dport, vport[1]);
        if (inp == NULL)
            return 0;
    }

    SIN_VPORT(src) = vport[0];
    udpp2p_sendup(m, off, len, (struct sockaddr *)src, inp->u_inp.inp_socket, type);
    udpp2pstat.udps_ipackets++;
    return 1;
}

/* Gives a TCP segment to tcp_input(); off is the offset of the UDP header. */
/* Subroutine udpp2p_tcp_input - Address 0x0001D938 */
s32 udpp2p_tcp_input(struct sockaddr_in *src, struct sockaddr_in *dst, struct mbuf *m, s32 off)
{
    u8 magic;
    u8 type;
    u16 len;
    s32 pos;
    s32 ret;

    pos = off + sizeof(struct udphdr) + 2; /* behind the magic and the type */
    if ((u32)m->m_pkthdr.len < (u32)pos)
        return 0;
    sceNetMCopydata(m, off + sizeof(struct udphdr), 1, &magic);
    if (magic != UDPP2P_MAGIC)
        return 0;
    sceNetMCopydata(m, off + sizeof(struct udphdr) + 1, 1, &type);
    if (type & UDPP2P_SHORT_LEN)
        len = m->m_pkthdr.len - pos;
    else {
        if ((u32)m->m_pkthdr.len < pos + 2U)
            return 0;
        sceNetMCopydata(m, pos, 2, (u8 *)&len);
        pos += 2;
        len = ntohs(len);
        if (m->m_pkthdr.len < pos + len) {
            udpp2pstat.udps_badlen++;
            return 0;
        }
    }

    if ((u32)((type & UDPP2P_TYPE_MASK) - UDPP2P_TCP) > UDPP2P_TCP_CRYPT_SIGN - UDPP2P_TCP)
        return 0;

    ret = tcpp2p_input(src, dst, m, pos, len, type);
    if (ret != 0)
        udpp2pstat.udps_tcppackets++;
    return ret;
}

/* Subroutine udpp2p_dgram_output - Address 0x0001DADC */
static s32 udpp2p_dgram_output(struct mbuf *m, ...)
{
    struct udpp2pcb *inp;
    struct socket *so;
    struct udpp2p_peer *peer;
    struct udpp2p_tcphdr *uh;
    struct udpp2p_ports *ports;
    struct udpiphdr *ui;
    s32 len;
    s32 error = 0;
    va_list ap;

    va_start(ap, m);
    inp = va_arg(ap, struct udpp2pcb *);
    va_end(ap);

    so = inp->u_inp.inp_socket;
    if (so == NULL) {
        error = EBADF;
        goto release;
    }
    peer = udpp2p_lookup_peer(inp->u_inp.inp_faddr, inp->u_inp.inp_fport);
    if (so->so_options & (SO_UDPP2P_CRYPT | SO_UDPP2P_SIGN)) {
        if (peer == NULL)
            goto release;
    }
    error = udpp2p_encode(&m, so->so_options & SO_UDPP2P_CRYPT, so->so_options & SO_UDPP2P_SIGN, peer);
    if (error != 0)
        goto release;

    len = m->m_pkthdr.len;
    M_PREPEND(m, sizeof(struct udpp2p_tcphdr) + sizeof(struct udpp2p_ports), M_DONTWAIT);
    if (m == NULL) {
        error = ENOBUFS;
        goto release;
    }
    if (m->m_pkthdr.len + inp->unk104 + sizeof(struct udpiphdr) > IP_MAXPACKET) {
        error = EMSGSIZE;
        goto release;
    }

    uh = mtod(m, struct udpp2p_tcphdr *);
    uh->th_magic = UDPP2P_MAGIC;
    if ((so->so_options & (SO_UDPP2P_CRYPT | SO_UDPP2P_SIGN)) == (SO_UDPP2P_CRYPT | SO_UDPP2P_SIGN))
        uh->th_type = UDPP2P_DGRAM_CRYPT_SIGN;
    else if (so->so_options & SO_UDPP2P_CRYPT)
        uh->th_type = UDPP2P_DGRAM_CRYPT;
    else if (so->so_options & SO_UDPP2P_SIGN)
        uh->th_type = UDPP2P_DGRAM_SIGN;
    else
        uh->th_type = UDPP2P_DGRAM;
    uh->th_len = htons(len + sizeof(struct udpp2p_ports));
    ports = (struct udpp2p_ports *)(mtod(m, u8 *) + sizeof(struct udpp2p_tcphdr));
    ports->pp_sport = inp->u_lvport;
    ports->pp_dport = inp->u_fvport;

    len = m->m_pkthdr.len;
    M_PREPEND(m, sizeof(struct udpiphdr), M_DONTWAIT);
    if (m == NULL) {
        error = ENOBUFS;
        goto release;
    }

    ui = mtod(m, struct udpiphdr *);
    sceNetBzero(ui->ui_x1, sizeof ui->ui_x1);
    ui->ui_pr = IPPROTO_UDP;
    ui->ui_src = inp->u_inp.inp_laddr;
    ui->ui_dst = inp->u_inp.inp_faddr;
    ui->ui_sport = inp->u_inp.inp_lport;
    ui->ui_dport = inp->u_inp.inp_fport;
    if (ui->ui_sport == htons(UDPP2P_DEFAULT_PORT)) {
        if (peer != NULL && peer->vport != 0)
            ui->ui_sport = peer->vport;
        else
            ui->ui_sport = g_Udpp2pPort;
    }
    ui->ui_len = htons((u16)len + sizeof(struct udphdr));
    ui->ui_ulen = ui->ui_len;
    ui->ui_sum = 0;
    if (udpcksum) {
        if ((ui->ui_sum = in_cksum(m, sizeof(struct udpiphdr) + len)) == 0)
            ui->ui_sum = 0xffff;
    }
    ((struct ip *)ui)->ip_len = sizeof(struct udpiphdr) + len;
    ((struct ip *)ui)->ip_ttl = inp->u_inp.inp_ip.ip_ttl;
    ((struct ip *)ui)->ip_tos = inp->u_inp.inp_ip.ip_tos;
    udpp2pstat.udps_opackets++;

    return ip_output(m, inp->u_inp.inp_options, &inp->u_inp.inp_route,
        inp->u_inp.inp_socket->so_options & (SO_DONTROUTE | SO_BROADCAST), inp->u_inp.inp_moptions);

release:
    sceNetMFreem(m);
    return error;
}

/* Subroutine udpp2p_output - Address 0x0001DF34 */
s32 udpp2p_output(struct sockaddr_in *src, struct sockaddr_in *dst, struct mbuf *m, struct route *ro,
    struct socket *so, s32 opt1, s32 opt2)
{
    struct udpp2p_peer *peer;
    struct udpp2p_tcphdr *th;
    struct udpiphdr *ui;
    s32 len;
    s32 error = 0;

    peer = udpp2p_lookup_peer(dst->sin_addr, dst->sin_port);
    if (opt1 != 0 || opt2 != 0) {
        if (peer == NULL)
            goto release;
    }
    error = udpp2p_encode(&m, opt1, opt2, peer);
    if (error != 0)
        goto release;

    len = m->m_pkthdr.len;
    M_PREPEND(m, sizeof(struct udpiphdr) + sizeof(struct udpp2p_tcphdr), M_DONTWAIT);
    if (m == NULL) {
        error = ENOBUFS;
        goto release;
    }

    th = (struct udpp2p_tcphdr *)(mtod(m, u8 *) + sizeof(struct udpiphdr));
    th->th_magic = UDPP2P_MAGIC;
    if (opt1 != 0 && opt2 != 0)
        th->th_type = UDPP2P_TCP_CRYPT_SIGN;
    else if (opt1 != 0)
        th->th_type = UDPP2P_TCP_CRYPT;
    else if (opt2 != 0)
        th->th_type = UDPP2P_TCP_SIGN;
    else
        th->th_type = UDPP2P_TCP;
    th->th_len = htons(len);
    len += sizeof(struct udpp2p_tcphdr);

    ui = mtod(m, struct udpiphdr *);
    sceNetBzero(ui->ui_x1, sizeof ui->ui_x1);
    ui->ui_pr = IPPROTO_UDP;
    ui->ui_src = src->sin_addr;
    ui->ui_dst = dst->sin_addr;
    ui->ui_sport = src->sin_port;
    ui->ui_dport = dst->sin_port;
    if (ui->ui_sport == htons(UDPP2P_DEFAULT_PORT)) {
        if (peer != NULL && peer->vport != 0)
            ui->ui_sport = peer->vport;
        else
            ui->ui_sport = g_Udpp2pPort;
    }
    ui->ui_len = htons((u16)len + sizeof(struct udphdr));
    ui->ui_ulen = ui->ui_len;
    ui->ui_sum = 0;
    if (udpcksum) {
        if ((ui->ui_sum = in_cksum(m, sizeof(struct udpiphdr) + len)) == 0)
            ui->ui_sum = 0xffff;
    }
    ((struct ip *)ui)->ip_len = sizeof(struct udpiphdr) + len;
    ((struct ip *)ui)->ip_ttl = ip_defttl;
    ((struct ip *)ui)->ip_tos = 0;
    udpp2pstat.udps_tcppackets++;

    return ip_output(m, NULL, ro, 0, NULL, so);

release:
    sceNetMFreem(m);
    return error;
}

static inline s32 udpp2p_pcballoc(struct socket *so)
{
    struct udpp2pcb *inp;
    s32 s;

    inp = sceNetMallocInternal(sizeof(*inp));
    if (inp == NULL)
        return ENOBUFS;
    sceKernelMemset(inp, 0, sizeof(*inp));
    inp->u_inp.inp_errormtu = -1;
    inp->u_inp.inp_socket = so;
    so->so_pcb = inp;
    s = _sce_pspnet_spllock();
    LIST_INSERT_HEAD(&g_Udpp2pPcbList, inp, u_list);
    inp->u_inp.inp_state = INP_ATTACHED;
    _sce_pspnet_splunlock(s);
    return 0;
}

static inline void udpp2p_pcbdetach(struct udpp2pcb *inp)
{
    struct socket *so = inp->u_inp.inp_socket;
    s32 s;

    so->so_pcb = NULL;
    sofree(so);
    if (inp->u_inp.inp_options != NULL)
        sceNetMFree(inp->u_inp.inp_options);
    if (inp->u_inp.inp_route.ro_rt != NULL)
        rtfree(inp->u_inp.inp_route.ro_rt);
    ip_freemoptions(inp->u_inp.inp_moptions);
    s = _sce_pspnet_spllock();
    inp->u_inp.inp_state = INP_ATTACHED;
    LIST_REMOVE(inp, u_list);
    _sce_pspnet_splunlock(s);
    sceNetFreeInternal(inp);
}

static inline void udpp2p_pcbdisconnect(struct udpp2pcb *inp)
{
    inp->u_inp.inp_fport = 0;
    inp->u_fvport = 0;
    inp->u_inp.inp_faddr = zeroin_addr;
    inp->u_inp.inp_state = INP_BOUND;
    if (inp->u_inp.inp_socket->so_state & SS_NOFDREF)
        udpp2p_pcbdetach(inp);
}

static inline void udpp2p_setsockaddr(struct udpp2pcb *inp, struct mbuf *nam)
{
    struct sockaddr_in *sin;

    nam->m_len = sizeof(*sin);
    sin = mtod(nam, struct sockaddr_in *);
    sceKernelMemset(sin, 0, sizeof(*sin));
    sin->sin_family = AF_INET;
    sin->sin_len = sizeof(*sin);
    sin->sin_port = inp->u_inp.inp_lport;
    sin->sin_addr = inp->u_inp.inp_laddr;
    SIN_VPORT(sin) = inp->u_lvport;
}

static inline void udpp2p_setpeeraddr(struct udpp2pcb *inp, struct mbuf *nam)
{
    struct sockaddr_in *sin;

    nam->m_len = sizeof(*sin);
    sin = mtod(nam, struct sockaddr_in *);
    sceKernelMemset(sin, 0, sizeof(*sin));
    sin->sin_family = AF_INET;
    sin->sin_len = sizeof(*sin);
    sin->sin_port = inp->u_inp.inp_fport;
    sin->sin_addr = inp->u_inp.inp_faddr;
    SIN_VPORT(sin) = inp->u_fvport;
}

/* Subroutine udpp2p_usrreq - Address 0x0001E294 */
s32 udpp2p_usrreq(struct socket *so, s32 req, struct mbuf *m, struct mbuf *nam, struct mbuf *control)
{
    struct udpp2pcb *inp;
    s32 s;
    s32 error = 0;

    if (req == PRU_CONTROL) {
        switch ((s32)m) {
        case (s32)SIOCFLUSHUDPP2PPEERS:
        case (s32)SIOCSUDPP2PKEY:
        case (s32)SIOCGUDPP2PKEY:
        case (s32)SIOCAUDPP2PPEER:
        case (s32)SIOCDUDPP2PPEER:
        case (s32)SIOCSUDPP2PPORT:
        case (s32)SIOCGUDPP2PPORT:
            return udpp2p_ioctl(so, (u32)m, (u8 *)nam, (struct ifnet *)control);
        default:
            return in_control(so, (u32)m, (char *)nam, (struct ifnet *)control);
        }
    }

    s = _sce_pspnet_spllock();
    inp = sotoudpp2pcb(so);
    if (inp == NULL && req != PRU_ATTACH) {
        error = EINVAL;
        goto release;
    }

    switch (req) {
    case PRU_ATTACH:
        if (inp != NULL) {
            error = EISCONN;
            break;
        }
        if (so->so_snd.sb_hiwat == 0 || so->so_rcv.sb_hiwat == 0) {
            error = soreserve(so, udpp2p_sendspace, udpp2p_recvspace);
            if (error)
                break;
        }
        error = udpp2p_pcballoc(so);
        if (error)
            break;
        inp = sotoudpp2pcb(so);
        inp->u_inp.inp_ip.ip_ttl = ip_defttl;
        break;

    case PRU_DETACH:
        udpp2p_pcbdetach(inp);
        break;

    case PRU_BIND:
        error = udpp2p_pcbbind(inp, nam);
        break;

    case PRU_LISTEN:
        error = EOPNOTSUPP;
        break;

    case PRU_CONNECT:
        error = udpp2p_pcbconnect(inp, nam);
        if (error)
            break;
        soisconnected(so);
        break;

    case PRU_CONNECT2:
        error = EOPNOTSUPP;
        break;

    case PRU_DISCONNECT:
        so->so_state &= ~SS_ISCONNECTED;
        udpp2p_pcbdisconnect(inp);
        inp->u_inp.inp_laddr = zeroin_addr;
        inp->u_inp.inp_state = INP_BOUND;
        break;

    case PRU_SHUTDOWN:
        socantsendmore(so);
        break;

    case PRU_RCVD:
        error = EOPNOTSUPP;
        break;

    case PRU_SEND:
        if (control && control->m_len) {
            sceNetMFreem(control);
            sceNetMFreem(m);
            error = EINVAL;
            break;
        }
        {
            struct in_addr laddr;

            if (nam) {
                laddr = inp->u_inp.inp_laddr;
                if ((so->so_state & SS_ISCONNECTED) != 0) {
                    error = EISCONN;
                    goto die;
                }
                error = udpp2p_pcbconnect(inp, nam);
                if (error)
                    goto die;
            } else {
                if ((so->so_state & SS_ISCONNECTED) == 0) {
                    error = ENOTCONN;
                    goto die;
                }
            }
            /* The third argument is in the original code; it is not read. */
            error = udpp2p_dgram_output(m, inp, req);
            m = NULL;
            if (nam) {
                udpp2p_pcbdisconnect(inp);
                inp->u_inp.inp_laddr = laddr;
                inp->u_inp.inp_state = INP_BOUND;
            }
die:
            if (m)
                sceNetMFreem(m);
        }
        break;

    case PRU_SENSE:
        _sce_pspnet_splunlock(s);
        return 0;

    case PRU_RCVOOB:
        error = EOPNOTSUPP;
        break;

    case PRU_SENDOOB:
        sceNetMFreem(control);
        sceNetMFreem(m);
        error = EOPNOTSUPP;
        break;

    case PRU_SOCKADDR:
        udpp2p_setsockaddr(inp, nam);
        break;

    case PRU_PEERADDR:
        udpp2p_setpeeraddr(inp, nam);
        break;

    default:
        break;
    }

release:
    _sce_pspnet_splunlock(s);
    return error;
}

/* Subroutine udpp2p_ioctl - Address 0x0001E8B0 */
static s32 udpp2p_ioctl(struct socket *so __attribute__((unused)), u32 cmd, u8 *data,
    struct ifnet *ifp __attribute__((unused)))
{
    struct udpp2p_peerreq *req = (struct udpp2p_peerreq *)data;
    s32 s;
    s32 error = 0;

    s = _sce_pspnet_spllock();
    switch (cmd) {
    case SIOCFLUSHUDPP2PPEERS:
        udpp2p_flush_peers();
        break;

    case SIOCSUDPP2PKEY: {
        struct udpp2p_peerreq self;

        /* The key is also used for the datagrams sent to ourself. */
        sceKernelMemcpy(g_Udpp2pKey, req->key, sizeof(g_Udpp2pKey));
        sceKernelMemset(&self, 0, sizeof(self));
        self.addr.sin_addr.s_addr = INADDR_LOOPBACK;
        self.addr.sin_port = htons(UDPP2P_DEFAULT_PORT);
        sceKernelMemcpy(self.key, req->key, sizeof(self.key));
        udpp2p_add_peer(&self);
        g_Udpp2pKeySet = 1;
        break;
    }

    case SIOCGUDPP2PKEY:
        sceKernelMemcpy(req->key, g_Udpp2pKey, sizeof(g_Udpp2pKey));
        break;

    case SIOCAUDPP2PPEER:
        error = udpp2p_add_peer(req);
        break;

    case SIOCDUDPP2PPEER:
        error = udpp2p_delete_peer(req);
        break;

    case SIOCSUDPP2PPORT:
        sceKernelMemcpy(&g_Udpp2pPort, data, sizeof(g_Udpp2pPort));
        break;

    case SIOCGUDPP2PPORT:
        sceKernelMemcpy(data, &g_Udpp2pPort, sizeof(g_Udpp2pPort));
        break;
    }
    _sce_pspnet_splunlock(s);
    return error;
}

/* Subroutine udpp2p_flush_peers - Address 0x0001EA58 */
static void udpp2p_flush_peers(void)
{
    struct udpp2p_peer *peer;

    g_Udpp2pKeySet = 0;
    sceKernelMemset(g_Udpp2pKey, 0, sizeof(g_Udpp2pKey));
    while ((peer = g_Udpp2pPeerList.lh_first) != NULL) {
        LIST_REMOVE(peer, list);
        tcp_udpp2p_reset(&peer->addr);
        sceNetFreeInternal(peer);
    }
    LIST_INIT(&g_Udpp2pPeerList);
}

/* Subroutine udpp2p_lookup_peer - Address 0x0001EAE0 */
struct udpp2p_peer *udpp2p_lookup_peer(struct in_addr addr, u16 port)
{
    struct udpp2p_peer *peer;

    if (udpp2p_ismyaddr(addr)) {
        for (peer = g_Udpp2pPeerList.lh_first; peer != NULL; peer = peer->list.le_next) {
            if (peer->addr.sin_addr.s_addr == INADDR_LOOPBACK && peer->addr.sin_port == port)
                break;
        }
        if (peer != NULL)
            return peer;
    }
    for (peer = g_Udpp2pPeerList.lh_first; peer != NULL; peer = peer->list.le_next) {
        if (in_hosteq(peer->addr.sin_addr, addr) && peer->addr.sin_port == port)
            break;
    }
    return peer;
}

/* Subroutine udpp2p_add_peer - Address 0x0001EB98 */
static s32 udpp2p_add_peer(struct udpp2p_peerreq *req)
{
    struct udpp2p_peer *peer;

    peer = udpp2p_lookup_peer(req->addr.sin_addr, req->addr.sin_port);
    if (peer != NULL) {
        if (sceNetMemcmp(peer->key, req->key, sizeof(peer->key)) == 0)
            peer->refs++;
        else {
            sceKernelMemcpy(peer->key, req->key, sizeof(peer->key));
            peer->refs = 1;
        }
        return 0;
    }

    peer = sceNetMallocInternal(sizeof(*peer));
    if (peer == NULL)
        return ENOMEM;
    sceKernelMemset(peer, 0, sizeof(*peer));
    peer->addr.sin_port = req->addr.sin_port;
    peer->addr.sin_addr.s_addr = req->addr.sin_addr.s_addr;
    peer->vport = req->vport;
    sceKernelMemcpy(peer->key, req->key, sizeof(peer->key));
    peer->refs = 1;
    LIST_INSERT_HEAD(&g_Udpp2pPeerList, peer, list);
    return 0;
}

/* Subroutine udpp2p_delete_peer - Address 0x0001ECBC */
static s32 udpp2p_delete_peer(struct udpp2p_peerreq *req)
{
    struct udpp2p_peer *peer;

    peer = udpp2p_lookup_peer(req->addr.sin_addr, req->addr.sin_port);
    if (peer == NULL)
        return ENOENT;
    /* A wrong key is not an error. */
    if (sceNetMemcmp(peer->key, req->key, sizeof(peer->key)) == 0) {
        if (--peer->refs <= 0) {
            LIST_REMOVE(peer, list);
            tcp_udpp2p_reset(&peer->addr);
            sceNetFreeInternal(peer);
        }
    }
    return 0;
}

/* Encrypts and/or signs the data of a packet: the IV and the signature are put in front of it. */
/* Subroutine udpp2p_encode - Address 0x0001ED68 */
static s32 udpp2p_encode(struct mbuf **mp, s32 encrypt, s32 sign, struct udpp2p_peer *peer)
{
    struct mbuf *m = *mp;
    struct mbuf *top = NULL;
    struct mbuf *last = NULL;
    struct mbuf *n;
    u32 iv[4];
    struct hmac_sha1_ctx ctx;
    u8 digest[20];
    u32 hlen = 0;
    s32 error = 0;
    s32 off;
    s32 len;

    if (encrypt) {
        /* The data is encrypted in place: copy it into mbufs of one piece each. */
        if (m->m_pkthdr.len != m->m_len || m->m_pkthdr.len > UDPP2P_CHUNK) {
            for (off = 0; off < m->m_pkthdr.len; off += len) {
                len = imin(m->m_pkthdr.len - off, UDPP2P_CHUNK);
                if (top == NULL) {
                    MGETHDR(n, M_DONTWAIT, MT_DATA);
                    if (n == NULL) {
                        error = ENOBUFS;
                        goto out;
                    }
                    M_COPY_PKTHDR(n, m);
                    if ((u32)len > MHLEN) {
                        MCLGET(n, M_DONTWAIT);
                        if ((n->m_flags & M_EXT) == 0) {
                            sceNetMFree(n);
                            error = ENOBUFS;
                            goto out;
                        }
                    }
                } else {
                    MGET(n, M_DONTWAIT, MT_DATA);
                    if (n == NULL) {
                        sceNetMFreem(top);
                        error = ENOBUFS;
                        goto out;
                    }
                    if ((u32)len > MLEN) {
                        MCLGET(n, M_DONTWAIT);
                        if ((n->m_flags & M_EXT) == 0) {
                            sceNetMFree(n);
                            sceNetMFreem(top);
                            error = ENOBUFS;
                            goto out;
                        }
                    }
                }
                sceNetMCopydata(m, off, len, mtod(n, u8 *));
                n->m_len = len;
                if (top != NULL)
                    last->m_next = n;
                else
                    top = n;
                last = n;
            }
            sceNetMFreem(m);
            m = top;
        }

        hlen = 8;
        iv[0] = sceNetRand();
        iv[1] = sceNetRand();
        iv[2] = iv[0];
        iv[3] = iv[1];
        for (n = m; n != NULL; n = n->m_next) {
            error = inet_aes_encrypt(mtod(n, u8 *), mtod(n, u8 *), n->m_len, peer->key, 128, iv);
            if (error != 0)
                goto out;
        }
    }

    if (sign) {
        sceKernelMemset(digest, 0, sizeof(digest));
        hmac_sha1_init(&ctx, peer->key, sizeof(peer->key));
        for (n = m; n != NULL; n = n->m_next)
            hmac_sha1_update(&ctx, mtod(n, u8 *), n->m_len);
        hmac_sha1_final(digest, &ctx);
        hlen += 8;
    }

    M_PREPEND(m, hlen, M_DONTWAIT);
    if (m == NULL) {
        error = ENOBUFS;
        goto out;
    }

    if (encrypt && sign) {
        sceKernelMemcpy(mtod(m, u8 *), iv, 8);
        sceKernelMemcpy(mtod(m, u8 *) + 8, digest, 8);
    } else if (encrypt)
        sceKernelMemcpy(mtod(m, u8 *), iv, 8);
    else if (sign)
        sceKernelMemcpy(mtod(m, u8 *), digest, 8);

out:
    *mp = m;
    return error;
}

/*
 * Returns a copy of the len bytes at off of a received packet, checked and decrypted as its type says, or NULL. The
 * peer is not used: a received packet is checked with the key of SIOCSUDPP2PKEY.
 */
/* Subroutine udpp2p_decode - Address 0x0001F1E4 */
struct mbuf *udpp2p_decode(struct mbuf *m, s32 off, s32 len, u8 type)
{
    struct mbuf *top = NULL;
    struct mbuf *last = NULL;
    struct mbuf *n;
    u32 iv[4];
    struct hmac_sha1_ctx ctx;
    u8 sig[16]; /* 8 bytes are used */
    u8 digest[20];
    s32 encrypted = 0;
    s32 sign = 0;
    u32 hlen;
    s32 done;
    s32 n_len;
    u32 t;

    t = type & UDPP2P_TYPE_MASK;
    if (t == UDPP2P_DGRAM_CRYPT || t == UDPP2P_DGRAM_CRYPT_SIGN || t == UDPP2P_TCP_CRYPT
        || t == UDPP2P_TCP_CRYPT_SIGN)
        encrypted = 1;
    if (t == UDPP2P_DGRAM_SIGN || t == UDPP2P_DGRAM_CRYPT_SIGN || t == UDPP2P_TCP_SIGN
        || t == UDPP2P_TCP_CRYPT_SIGN)
        sign = 1;

    if (encrypted) {
        hlen = type & UDPP2P_SHORT_LEN ? 4 : 8;
        if ((u32)len < hlen)
            return NULL;
        /* The IV of the cipher is the one of the packet, repeated. */
        for (done = 0; done < (s32)sizeof(iv); done += hlen)
            sceNetMCopydata(m, off, hlen, (u8 *)iv + done);
        len -= hlen;
        off += hlen;
    }

    if (sign) {
        struct mbuf *mp;
        s32 skip;
        s32 rest;

        hlen = type & UDPP2P_SHORT_LEN ? 4 : 8;
        if ((u32)len < hlen)
            return NULL;
        sceKernelMemset(sig, 0, 8);
        sceNetMCopydata(m, off, hlen, sig);
        off += hlen;
        len -= hlen;
        if (!g_Udpp2pKeySet)
            return NULL;
        sceKernelMemset(digest, 0, sizeof(digest));
        hmac_sha1_init(&ctx, g_Udpp2pKey, sizeof(g_Udpp2pKey));
        for (mp = m, skip = off, rest = len; mp != NULL && rest > 0; mp = mp->m_next) {
            if (skip < mp->m_len) {
                n_len = imin(mp->m_len - skip, rest);
                rest -= n_len;
                hmac_sha1_update(&ctx, mtod(mp, u8 *) + skip, n_len);
                skip = 0;
            } else
                skip -= mp->m_len;
        }
        hmac_sha1_final(digest, &ctx);
        if (sceNetMemcmp(digest, sig, hlen) != 0)
            return NULL;
    }

    if (!encrypted)
        return sceNetIfhandle_lib_E9BF5332(m, off, len, M_DONTWAIT);

    if (!g_Udpp2pKeySet)
        return NULL;
    for (done = 0; done < len; done += n_len) {
        n_len = imin(len - done, UDPP2P_CHUNK);
        if (top == NULL) {
            MGETHDR(n, M_DONTWAIT, MT_DATA);
            if (n == NULL)
                return NULL;
            M_COPY_PKTHDR(n, m);
            if ((u32)n_len > MHLEN) {
                MCLGET(n, M_DONTWAIT);
                if ((n->m_flags & M_EXT) == 0) {
                    sceNetMFree(n);
                    return NULL;
                }
            }
            n->m_pkthdr.len = len;
        } else {
            MGET(n, M_DONTWAIT, MT_DATA);
            if (n == NULL) {
                sceNetMFreem(top);
                return NULL;
            }
            if ((u32)n_len > MLEN) {
                MCLGET(n, M_DONTWAIT);
                if ((n->m_flags & M_EXT) == 0) {
                    sceNetMFree(n);
                    sceNetMFreem(top);
                    return NULL;
                }
            }
        }
        sceNetMCopydata(m, off + done, n_len, mtod(n, u8 *));
        n->m_len = n_len;
        if (inet_aes_decrypt(mtod(n, u8 *), mtod(n, u8 *), n_len, g_Udpp2pKey, 128, iv) != 0) {
            sceNetMFree(n);
            sceNetMFreem(top);
            return NULL;
        }
        if (top != NULL)
            last->m_next = n;
        else
            top = n;
        last = n;
    }
    return top;
}

/* Subroutine udpp2p_ismyaddr - Address 0x0001F694 */
static s32 udpp2p_ismyaddr(struct in_addr addr)
{
    struct in_ifaddr *ia;

    for (ia = in_ifaddr.tqh_first; ia != NULL; ia = ia->ia_list.tqe_next) {
        if (in_hosteq(ia->ia_addr.sin_addr, addr))
            return 1;
    }
    return 0;
}

/* Subroutine udpp2p_init - Address 0x0001F6D4 */
void udpp2p_init(void)
{
    g_Udpp2pPort = htons(UDPP2P_DEFAULT_PORT);
    LIST_INIT(&g_Udpp2pPcbList);
    g_Udpp2pLastPort = sceNetRand() % (UDPP2P_PORTMAX - UDPP2P_PORTMIN + 1) + UDPP2P_PORTMIN;
    sceKernelMemset(&udpp2pstat, 0, sizeof(udpp2pstat));
    LIST_INIT(&g_Udpp2pPeerList);
    sceKernelMemset(g_Udpp2pUnk35A80, 0, sizeof(g_Udpp2pUnk35A80));
}

/* in_pcbbind() for a UDPP2P socket: the virtual port is the one which has to be unique. */
/* Subroutine udpp2p_pcbbind - Address 0x0001F768 */
static s32 udpp2p_pcbbind(struct udpp2pcb *inp, struct mbuf *nam)
{
    struct socket *so = inp->u_inp.inp_socket;
    struct sockaddr_in *sin;
    struct in_addr laddr;
    u16 lport;
    u16 vport = 0;
    s32 wild = 0;
    s32 reuseport = so->so_options & SO_REUSEPORT;

    laddr.s_addr = 0;
    if (inp->u_inp.inp_lport || !in_nullhost(inp->u_inp.inp_laddr) || inp->u_lvport)
        return EINVAL;
    if ((so->so_options & (SO_REUSEADDR | SO_REUSEPORT)) == 0)
        wild = 1;
    if (nam == NULL)
        return EINVAL;
    sin = mtod(nam, struct sockaddr_in *);
    if (nam->m_len != sizeof(*sin))
        return EINVAL;
    if (sin->sin_family != AF_INET)
        return EAFNOSUPPORT;
    lport = sin->sin_port;
    if (lport == 0)
        return EINVAL;
    vport = SIN_VPORT(sin);
    if (IN_MULTICAST(sin->sin_addr.s_addr))
        return EADDRNOTAVAIL;
    if (!in_nullhost(sin->sin_addr)) {
        struct in_ifaddr *ia;

        sin->sin_port = 0;
        SIN_VPORT(sin) = 0;
        INADDR_TO_IA(sin->sin_addr, ia);
        if (ia == NULL && ifa_ifwithaddr(sintosa(sin)) == NULL)
            return EADDRNOTAVAIL;
    }
    laddr = sin->sin_addr;

    if (vport != 0) {
        struct udpp2pcb *t;

        t = udpp2p_pcblookup_port(sin->sin_addr, lport, vport, wild);
        if (t && (reuseport & t->u_inp.inp_socket->so_options) == 0)
            return EADDRINUSE;
    }

    if (vport == 0) {
        u16 min = UDPP2P_PORTMIN;
        u16 max = UDPP2P_PORTMAX;
        u16 port = g_Udpp2pLastPort - 1;
        s32 cnt;

        for (cnt = max - min + 1; cnt; cnt--, port--) {
            if (port < min || port > max)
                port = max;
            if (!udpp2p_pcblookup_port(laddr, lport, htons(port), 1))
                goto found;
        }
        return EAGAIN;
found:
        inp->u_inp.inp_flags |= INP_ANONPORT;
        g_Udpp2pLastPort = port;
        vport = htons(port);
    }

    inp->u_inp.inp_state = INP_BOUND;
    inp->u_inp.inp_laddr = laddr;
    inp->u_inp.inp_lport = lport;
    inp->u_lvport = vport;
    return 0;
}

/* in_pcbconnect() for a UDPP2P socket, which has to be bound. */
/* Subroutine udpp2p_pcbconnect - Address 0x0001F9F8 */
static s32 udpp2p_pcbconnect(struct udpp2pcb *inp, struct mbuf *nam)
{
    struct sockaddr_in *ifaddr = NULL;
    struct sockaddr_in *sin = mtod(nam, struct sockaddr_in *);

    if (nam->m_len != sizeof(*sin))
        return EINVAL;
    if (sin->sin_family != AF_INET)
        return EAFNOSUPPORT;
    if (in_nullhost(sin->sin_addr))
        return EADDRNOTAVAIL;
    if (IN_MULTICAST(sin->sin_addr.s_addr))
        return EADDRNOTAVAIL;
    if (sin->sin_port == 0)
        return EADDRNOTAVAIL;
    if (SIN_VPORT(sin) == 0)
        return EADDRNOTAVAIL;
    if (inp->u_inp.inp_lport == 0)
        return EADDRNOTAVAIL;
    if (inp->u_lvport == 0)
        return EADDRNOTAVAIL;
    if (in_nullhost(inp->u_inp.inp_laddr)) {
        struct in_ifaddr *ia;
        s32 error;

        ifaddr = in_selectsrc(sin, &inp->u_inp.inp_route, inp->u_inp.inp_socket->so_options, inp->u_inp.inp_moptions,
            &error);
        if (ifaddr == NULL) {
            if (error == 0)
                error = EADDRNOTAVAIL;
            return error;
        }
        INADDR_TO_IA(ifaddr->sin_addr, ia);
        if (ia == NULL)
            return EADDRNOTAVAIL;
    }
    if (udpp2p_pcblookup_connect(sin->sin_addr, sin->sin_port, SIN_VPORT(sin),
        !in_nullhost(inp->u_inp.inp_laddr) ? inp->u_inp.inp_laddr : ifaddr->sin_addr, inp->u_inp.inp_lport,
        inp->u_lvport) != NULL)
        return EADDRINUSE;
    if (in_nullhost(inp->u_inp.inp_laddr))
        inp->u_inp.inp_laddr = ifaddr->sin_addr;
    inp->u_inp.inp_fport = sin->sin_port;
    inp->u_inp.inp_faddr = sin->sin_addr;
    inp->u_fvport = SIN_VPORT(sin);
    inp->u_inp.inp_state = INP_CONNECTED;
    return 0;
}

/* Subroutine udpp2p_sendup - Address 0x0001FC94 */
static void udpp2p_sendup(struct mbuf *m, s32 off, s32 len, struct sockaddr *src, struct socket *so, u8 type)
{
    struct mbuf *n;

    n = udpp2p_decode(m, off, len, type);
    if (n == NULL)
        return;
    if (so != NULL) {
        /* A socket which wants encryption or a signature only gets packets which have it. */
        if (so->so_options & SO_UDPP2P_CRYPT && (type & UDPP2P_TYPE_MASK) != UDPP2P_DGRAM_CRYPT_SIGN
            && (type & UDPP2P_TYPE_MASK) != UDPP2P_DGRAM_CRYPT)
            goto drop;
        if (so->so_options & SO_UDPP2P_SIGN && (type & UDPP2P_TYPE_MASK) != UDPP2P_DGRAM_CRYPT_SIGN
            && (type & UDPP2P_TYPE_MASK) != UDPP2P_DGRAM_SIGN)
            goto drop;
        if (sbappendaddr(&so->so_rcv, src, n, NULL) != 0) {
            sorwakeup(so);
            return;
        }
        udpp2pstat.udps_fullsock++;
    }
drop:
    if (n)
        sceNetMFreem(n);
}

/* in_pcblookup_port() on the virtual port, among the pcbs with the UDP port lport. */
/* Subroutine udpp2p_pcblookup_port - Address 0x0001FDAC */
static struct udpp2pcb *udpp2p_pcblookup_port(struct in_addr laddr, u16 lport, u16 vport, s32 lookup_wildcard)
{
    struct udpp2pcb *inp;
    struct udpp2pcb *match = NULL;
    s32 matchwild = 3;
    s32 wildcard;

    for (inp = g_Udpp2pPcbList.lh_first; inp != NULL; inp = inp->u_list.le_next) {
        if (inp->u_inp.inp_lport != lport)
            continue;
        if (inp->u_lvport != vport)
            continue;
        wildcard = 0;
        if (!in_nullhost(inp->u_inp.inp_faddr))
            wildcard++;
        if (in_nullhost(inp->u_inp.inp_laddr)) {
            if (!in_nullhost(laddr))
                wildcard++;
        } else {
            if (in_nullhost(laddr))
                wildcard++;
            else {
                if (!in_hosteq(inp->u_inp.inp_laddr, laddr))
                    continue;
            }
        }
        if (wildcard && !lookup_wildcard)
            continue;
        if (wildcard < matchwild) {
            match = inp;
            matchwild = wildcard;
            if (matchwild == 0)
                break;
        }
    }
    return match;
}
