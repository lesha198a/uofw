/*	$NetBSD: in_proto.c,v 1.39.4.4 2004/04/20 20:25:32 jmc Exp $	*/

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
 *	@(#)in_proto.c	8.2 (Berkeley) 2/9/95
 */

/*
 * This is NetBSD 1.5's sys/netinet/in_proto.c as Sony ships it in pspnet_inet.prx 6.60, changed as follows:
 *  - no IP-in-IP encapsulation and no EON,
 *  - two socket types of Sony: datagrams over UDPP2P and TCP over UDPP2P,
 *  - in_proto_init() sets the variables of TCP and the limit of ICMP errors again, so that the module can be
 *    initialized again.
 */

#include "inet_int.h"

#include "queue.h"
#include "socket.h"
#include "protosw.h"
#include "socketvar.h"
#include "domain.h"
#include "radix.h"
#include "if.h"
#include "route.h"
#include "in.h"
#include "in_var.h"
#include "ip.h"
#include "ip_var.h"
#include "in_pcb.h"
#include "igmp.h"
#include "igmp_var.h"
#include "ip_icmp.h"
#include "tcp.h"
#include "tcp_timer.h"
#include "tcpip.h"
#include "tcp_var.h"
#include "udp.h"
#include "udp_var.h"

#define TCP_SYN_HASH_SIZE 293
#define TCP_SYN_BUCKET_SIZE 35

/*
 * TCP/IP protocol family: IP, ICMP, UDP, TCP.
 */

extern struct domain inetdomain;

struct protosw inetsw[] = {
    { 0, &inetdomain, 0, 0, 0, ip_output, 0, 0, 0, ip_init, 0, ip_slowtimo, ip_drain, ip_sysctl },
    { SOCK_RAW, &inetdomain, IPPROTO_ICMP, PR_ATOMIC | PR_ADDR | PR_LASTHDR, icmp_input, rip_output, 0,
        rip_ctloutput, rip_usrreq, icmp_init, 0, 0, 0, icmp_sysctl },
    { SOCK_DGRAM, &inetdomain, IPPROTO_UDP, PR_ATOMIC | PR_ADDR, udp_input, 0, udp_ctlinput, ip_ctloutput, udp_usrreq,
        udp_init, 0, 0, 0, udp_sysctl },
    { SOCK_STREAM, &inetdomain, IPPROTO_TCP, PR_CONNREQUIRED | PR_WANTRCVD | PR_LISTEN, tcp_input, 0, tcp_ctlinput,
        tcp_ctloutput, tcp_usrreq, tcp_init, tcp_fasttimo, tcp_slowtimo, tcp_drain, tcp_sysctl },
    { SOCK_RAW, &inetdomain, IPPROTO_RAW, PR_ATOMIC | PR_ADDR, rip_input, rip_output, 0, rip_ctloutput, rip_usrreq,
        0, 0, 0, 0, 0 },
    { SOCK_RAW, &inetdomain, IPPROTO_IGMP, PR_ATOMIC | PR_ADDR | PR_LASTHDR, igmp_input, rip_output, 0, rip_ctloutput,
        rip_usrreq, igmp_init, igmp_fasttimo, igmp_slowtimo, 0, 0 },
    /* datagrams over UDPP2P */
    { SOCK_DGRAM_P2P, &inetdomain, 0, PR_ATOMIC | PR_ADDR, udp_input, 0, 0, 0, udpp2p_usrreq, udpp2p_init, 0, 0, 0, 0 },
    /* TCP over UDPP2P */
    { SOCK_STREAM_P2P, &inetdomain, IPPROTO_TCP, PR_CONNREQUIRED | PR_WANTRCVD | PR_LISTEN, tcp_input, 0,
        tcp_ctlinput, tcp_ctloutput, tcp_usrreq, tcp_init, 0, tcp_slowtimo, tcp_drain, 0 },
    /* raw wildcard */
    { SOCK_RAW, &inetdomain, 0, PR_ATOMIC | PR_ADDR | PR_LASTHDR, rip_input, rip_output, 0, rip_ctloutput, rip_usrreq,
        rip_init, 0, 0, 0, 0 },
};

struct domain inetdomain = { PF_INET, "internet", 0, 0, 0, inetsw, &inetsw[sizeof(inetsw) / sizeof(inetsw[0])], 0,
    rn_inithead, 32, sizeof(struct sockaddr_in) };

u8 ip_protox[IPPROTO_MAX];

s32 tcp_syn_cache_size = TCP_SYN_HASH_SIZE;
s32 tcp_syn_cache_limit = TCP_SYN_HASH_SIZE * TCP_SYN_BUCKET_SIZE;
s32 tcp_syn_bucket_limit = 3 * TCP_SYN_BUCKET_SIZE;
struct syn_cache_head tcp_syn_cache[TCP_SYN_HASH_SIZE];
s32 tcp_syn_cache_interval = 1; /* runs timer twice a second */

s32 tcp_rst_ppslim = 100; /* 100pps */
s32 icmperrppslim = 100; /* 100pps */

/* Subroutine in_proto_init - Address 0x00015524 */
void in_proto_init(void)
{
    tcp_syn_cache_size = TCP_SYN_HASH_SIZE;
    tcp_syn_cache_limit = TCP_SYN_HASH_SIZE * TCP_SYN_BUCKET_SIZE;
    tcp_syn_bucket_limit = 3 * TCP_SYN_BUCKET_SIZE;
    sceKernelMemset(tcp_syn_cache, 0, sizeof(tcp_syn_cache));
    tcp_syn_cache_interval = 1;
    tcp_rst_ppslim = 100;
    icmperrppslim = 100;
}
