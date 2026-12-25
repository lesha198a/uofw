/*	$NetBSD: in.h,v 1.47.4.3 2002/02/26 20:57:22 he Exp $	*/

/*
 * Copyright (c) 1982, 1986, 1990, 1993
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
 *	@(#)in.h	8.3 (Berkeley) 1/3/94
 */

/* The parts of NetBSD 1.5's sys/netinet/in.h which pspnet_inet uses. */

#ifndef INET_IN_H
#define INET_IN_H

#include "inet_int.h"

/*
 * Local port number conventions:
 *
 * Ports < IPPORT_RESERVED are reserved for privileged processes (e.g. root), unless a kernel is compiled with
 * IPNOPRIVPORTS defined; Sony's has no such check.
 *
 * When a user does a bind(2) or connect(2) with a port number of zero, a non-conflicting local port address is chosen
 * from the range IPPORT_ANONMIN to IPPORT_ANONMAX, or from IPPORT_RESERVEDMIN to IPPORT_RESERVEDMAX if the option
 * IP_PORTRANGE asks for a low port.
 */
#define IPPORT_RESERVED     1024
#define IPPORT_ANONMIN      49167 /* 49152 in NetBSD */
#define IPPORT_ANONMAX      65535
#define IPPORT_RESERVEDMIN  600
#define IPPORT_RESERVEDMAX  (IPPORT_RESERVED - 1)

/* Internet address, in network byte order. */
struct in_addr {
    u32 s_addr;
} __attribute__((packed));

/* Constants in network byte order. The compiler does not evaluate the byte swap, so the code has it too. */
#define IPADDR(x)           htonl(x)

#define INADDR_ANY          IPADDR(0x00000000)
#define INADDR_BROADCAST    IPADDR(0xFFFFFFFF)

/* Whether an address in network byte order is a multicast address (class D). */
#define IN_MULTICAST(i)     (((i) & IPADDR(0xF0000000)) == IPADDR(0xE0000000))

/* Socket address, internet style. */
struct sockaddr_in {
    u8 sin_len;
    u8 sin_family;
    u16 sin_port;
    struct in_addr sin_addr;
    s8 sin_zero[8];
};

#define in_hosteq(s, t)     ((s).s_addr == (t).s_addr)
#define in_nullhost(x)      ((x).s_addr == INADDR_ANY)

#define satosin(sa)         ((struct sockaddr_in *)(sa))
#define sintosa(sin)        ((struct sockaddr *)(sin))
#define ifatoia(ifa)        ((struct in_ifaddr *)(ifa))

#endif /* INET_IN_H */
