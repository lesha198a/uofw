/*	$NetBSD: raw_cb.c,v 1.11 2000/03/30 09:45:40 augustss Exp $	*/

/*
 * Copyright (c) 1980, 1986, 1993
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
 *	@(#)raw_cb.c	8.1 (Berkeley) 6/10/93
 */

/*
 * This is NetBSD 1.5's sys/net/raw_cb.c as Sony ships it in pspnet_inet.prx 6.60. No functional changes: only
 * the common changes (free() is sceNetFreeInternal()).
 */

#include "inet_int.h"

#include "domain.h"
#include "protosw.h"
#include "raw_cb.h"
#include "socket.h"
#include "socketvar.h"

/*
 * Routines to manage the raw protocol control blocks.
 *
 * TODO:
 *	hash lookups by protocol family/protocol + address family
 *	take care of unique address problems per AF?
 *	redo address binding to allow wildcards
 */

u32 raw_sendspace = RAWSNDQ;
u32 raw_recvspace = RAWRCVQ;

/*
 * Allocate a control block and a nominal amount
 * of buffer space for the socket.
 */
/* Subroutine raw_attach - Address 0x0000F3AC */
s32 raw_attach(struct socket *so, s32 proto)
{
    struct rawcb *rp = sotorawcb(so);
    s32 error;

    /*
     * It is assumed that raw_attach is called
     * after space has been allocated for the
     * rawcb.
     */
    if (rp == NULL)
        return ENOBUFS;
    if ((error = soreserve(so, raw_sendspace, raw_recvspace)) != 0)
        return error;
    rp->rcb_socket = so;
    rp->rcb_proto.sp_family = so->so_proto->pr_domain->dom_family;
    rp->rcb_proto.sp_protocol = proto;
    LIST_INSERT_HEAD(&rawcb, rp, rcb_list);
    return 0;
}

/*
 * Detach the raw connection block and discard
 * socket resources.
 */
/* Subroutine raw_detach - Address 0x0000F44C */
void raw_detach(struct rawcb *rp)
{
    struct socket *so = rp->rcb_socket;

    so->so_pcb = NULL;
    sofree(so);
    LIST_REMOVE(rp, rcb_list);
    sceNetFreeInternal(rp);
}

/*
 * Disconnect and possibly release resources.
 */
/* Subroutine raw_disconnect - Address 0x0000F498 */
void raw_disconnect(struct rawcb *rp)
{
    if (rp->rcb_socket->so_state & SS_NOFDREF)
        raw_detach(rp);
}
