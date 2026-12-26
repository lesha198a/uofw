/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * The input of TCP over UDPP2P, Sony's addition. By its address the function belongs to tcp_input.c, between
 * tcp_reass() and tcp_input().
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
#include "ip.h"
#include "ip_var.h"
#include "in_pcb.h"
#include "tcp.h"
#include "tcp_timer.h"
#include "tcpip.h"
#include "tcp_var.h"
#include "udpp2p.h"

/* Puts an IP header in front of the TCP segment of a UDPP2P packet and gives it to tcp_input(). */
/* Subroutine tcpp2p_input - Address 0x00020450 */
s32 tcpp2p_input(struct sockaddr_in *src, struct sockaddr_in *dst, struct mbuf *m, s32 off, s32 len, u8 type)
{
    struct udpp2p_peer *peer;
    struct mbuf *n;
    struct tcphdr *th;
    struct inpcb *inp;
    struct tcpcb *tp;
    struct ip *ip;
    u16 sport;
    u16 dport;
    u16 vport;

    peer = udpp2p_lookup_peer(src->sin_addr, src->sin_port);
    if ((type & UDPP2P_TYPE_MASK) != UDPP2P_TCP && peer == NULL)
        return 0;
    n = udpp2p_decode(m, off, len, type);
    if (n == NULL)
        return 0;
    n = sceNetMPullup(n, sizeof(struct tcphdr));
    if (n == NULL)
        return 0;
    th = mtod(n, struct tcphdr *);
    sport = th->th_sport;
    dport = th->th_dport;

    inp = in_pcblookup_connect(&tcbtable, src->sin_addr, sport, dst->sin_addr, dport);
    if (inp == NULL) {
        inp = in_pcblookup_bind(&tcbtable, dst->sin_addr, dport);
        if (inp == NULL)
            goto drop;
    }
    tp = intotcpcb(inp);
    if (tp == NULL)
        goto drop;

    vport = dst->sin_port;
    if ((peer != NULL && peer->vport == vport) || g_Udpp2pPort == vport)
        vport = htons(UDPP2P_DEFAULT_PORT);
    if ((tp->t_flags & TF_UDPP2P) == 0 || tp->t_udpp2p_sport != vport)
        goto drop;
    if (tp->t_flags & TF_UDPP2P_CRYPT && (type & UDPP2P_TYPE_MASK) != UDPP2P_TCP_CRYPT
        && (type & UDPP2P_TYPE_MASK) != UDPP2P_TCP_CRYPT_SIGN)
        goto drop;
    if (tp->t_flags & TF_UDPP2P_SIGN && (type & UDPP2P_TYPE_MASK) != UDPP2P_TCP_SIGN
        && (type & UDPP2P_TYPE_MASK) != UDPP2P_TCP_CRYPT_SIGN)
        goto drop;

    M_PREPEND(n, sizeof(struct ip), M_DONTWAIT);
    if (n == NULL)
        return 0;
    ip = mtod(n, struct ip *);
    sceKernelMemset(ip, 0, sizeof(*ip));
    ip->ip_v = IPVERSION;
    ip->ip_hl = sizeof(*ip) >> 2;
    ip->ip_len = n->m_pkthdr.len;
    ip->ip_p = IPPROTO_TCP;
    ip->ip_src = src->sin_addr;
    ip->ip_dst = dst->sin_addr;
    tcp_input(n, sizeof(*ip), src->sin_port);
    return 1;

drop:
    if (n)
        sceNetMFreem(n);
    return 0;
}
