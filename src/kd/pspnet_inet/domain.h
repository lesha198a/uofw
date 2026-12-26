/*	$NetBSD: domain.h,v 1.11 1997/01/22 07:09:11 mikel Exp $	*/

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
 *	@(#)domain.h	8.1 (Berkeley) 6/2/93
 */

/* NetBSD 1.5's sys/sys/domain.h. */

#ifndef INET_DOMAIN_H
#define INET_DOMAIN_H

#include <common/types.h>

struct mbuf;
struct protosw;

/* Structure per communications domain. */
struct domain {
    s32 dom_family; /* 0: AF_xxx */
    char *dom_name; /* 4 */
    void (*dom_init)(void); /* 8: initialize domain data structures */
    s32 (*dom_externalize)(struct mbuf *m); /* 12: externalize access rights */
    void (*dom_dispose)(struct mbuf *m); /* 16: dispose of internalized rights */
    struct protosw *dom_protosw; /* 20 */
    struct protosw *dom_protoswNPROTOSW; /* 24 */
    struct domain *dom_next; /* 28 */
    s32 (*dom_rtattach)(void **table, s32 offset); /* 32: initialize routing table */
    s32 dom_rtoffset; /* 36: an arg to rtattach, in bits */
    s32 dom_maxrtkey; /* 40: for routing layer */
}; /* size: 44 */

/* uipc_domain.c */
extern struct domain *domains;

/*
 * Structure per communications domain.
 */

s32 domaininit(void);
void domainterm(void);

#endif /* INET_DOMAIN_H */
