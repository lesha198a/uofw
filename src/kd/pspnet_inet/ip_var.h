/*	$NetBSD: ip_var.h,v 1.41.4.1 2000/08/26 16:38:33 tron Exp $	*/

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
 *	@(#)ip_var.h	8.2 (Berkeley) 1/9/95
 */

/* The parts of NetBSD 1.5's sys/netinet/ip_var.h which pspnet_inet uses. */

#ifndef INET_IP_VAR_H
#define INET_IP_VAR_H

#include <common/types.h>

struct ifnet;
struct in_multi;

#define IP_MAX_MEMBERSHIPS  20 /* per socket; must fit in one mbuf */

/* Structure attached to inpcb.inp_moptions and passed to ip_output when IP multicast options are in use. */
struct ip_moptions {
    struct ifnet *imo_multicast_ifp; /* 0: ifp for outgoing multicasts */
    u8 imo_multicast_ttl; /* 4: TTL for outgoing multicasts */
    u8 imo_multicast_loop; /* 5: 1 => hear sends if a member */
    u16 imo_num_memberships; /* 6: no. memberships this socket */
    struct in_multi *imo_membership[IP_MAX_MEMBERSHIPS]; /* 8 */
};

/* ip_output.c */
void ip_freemoptions(struct ip_moptions *imo);

#endif /* INET_IP_VAR_H */
