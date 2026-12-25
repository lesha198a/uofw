/*	$NetBSD: socketvar.h,v 1.40.4.1 2000/12/15 00:09:27 he Exp $	*/

/*-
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
 *	@(#)socketvar.h	8.3 (Berkeley) 2/19/95
 */

/* struct socket of NetBSD 1.5's sys/sys/socketvar.h, with Sony's changes. Only the start is known so far. */

#ifndef INET_SOCKETVAR_H
#define INET_SOCKETVAR_H

#include <common/types.h>

/* Kernel structure per socket. */
struct socket {
    s16 so_type; /* 0: generic type */
    s16 so_options; /* 2: from socket call, see socket.h */
    s32 so_linger; /* 4: time to linger while closing (short in NetBSD) */
    u16 so_state; /* 8: internal state flags SS_*, below */
    void *so_pcb; /* 12: protocol control block */
};

/* Socket state bits. */
#define SS_NOFDREF              0x001 /* no file table ref any more */
#define SS_ISCONNECTED          0x002 /* socket connected to a peer */
#define SS_ISCONNECTING         0x004 /* in process of connecting to peer */
#define SS_ISDISCONNECTING      0x008 /* in process of disconnecting */
#define SS_CANTSENDMORE         0x010 /* can't send more data to peer */
#define SS_CANTRCVMORE          0x020 /* can't receive more data from peer */
#define SS_RCVATMARK            0x040 /* at mark on input */

/* uipc_socket.c */
void sofree(struct socket *so);

#endif /* INET_SOCKETVAR_H */
