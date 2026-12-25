/*	$NetBSD: uipc_mbuf2.c,v 1.4.4.1 2000/07/14 06:14:33 itojun Exp $	*/
/*	$KAME: uipc_mbuf2.c,v 1.15 2000/02/22 14:01:37 itojun Exp $	*/

/*
 * Copyright (C) 1999 WIDE Project.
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
 * Copyright (c) 1982, 1986, 1988, 1991, 1993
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
 *	@(#)uipc_mbuf.c	8.4 (Berkeley) 2/14/95
 */

/*
 * This is NetBSD 1.5's sys/kern/uipc_mbuf2.c as Sony ships it in ifhandle.prx 6.60, changed as follows:
 *  - the functions are exported to user mode, so they shift K1; pointers into kernel memory make them return early
 *    (without releasing anything, even if they do so on other errors),
 *  - mbufs and clusters are allocated from the heap of the network libraries, there is no m_reclaim(),
 *  - pkthdr.aux chains and clusters with an ext_free function get no special treatment when freed,
 *  - panic() prints the function name and hangs.
 */

#include <common_imp.h>
#include <net/mbuf.h>
#include <net/pspnet.h>
#include <sysmem_kdebug.h>
#include <sysmem_sysclib.h>

#include "mbuf_int.h"

/*
 * Ensures that [off, off + len) is contiguous in the chain; the packet before "off" is kept untouched. The target
 * starts at <return value, *offp>, or at <return value, 0> if offp is NULL. Frees the chain on error (m_pulldown).
 */
/* Subroutine sceNetMPulldown - Address 0x00002BCC */
struct mbuf *sceNetMPulldown(struct mbuf *m, s32 off, s32 len, s32 *offp)
{
    struct mbuf *n, *o;
    s32 hlen, tlen, olen;
    SceBool sharedcluster;
    s32 oldK1 = pspShiftK1();

    if (m == NULL || isKernelPtr(m)) {
        pspSetK1(oldK1);
        return NULL;
    }
    if (offp != NULL && !pspK1PtrOk(offp)) {
        pspSetK1(oldK1);
        return NULL;
    }
    if (m == NULL)
        panic();
    if (len > MCLBYTES) {
        sceNetMFreem(m);
        pspSetK1(oldK1);
        return NULL;
    }
    n = m;
    while (n != NULL && off > 0) {
        if (isKernelPtr(n)) {
            pspSetK1(oldK1);
            return NULL;
        }
        if (n->m_len > off)
            break;
        off -= n->m_len;
        n = n->m_next;
    }
    while (n != NULL && n->m_len == 0) {
        if (isKernelPtr(n)) {
            pspSetK1(oldK1);
            return NULL;
        }
        n = n->m_next;
    }
    if (!n) {
        sceNetMFreem(m);
        pspSetK1(oldK1);
        return NULL;
    }
    if ((off == 0 || offp) && len <= n->m_len - off)
        goto ok;
    if (len < n->m_len - off) {
        o = sceNetMCopym(n, off, n->m_len - off, 1);
        if (o == NULL) {
            sceNetMFreem(m);
            pspSetK1(oldK1);
            return NULL;
        }
        n->m_len = off;
        o->m_next = n->m_next;
        n->m_next = o;
        n = n->m_next;
        if (isKernelPtr(n)) {
            pspSetK1(oldK1);
            return NULL;
        }
        off = 0;
        goto ok;
    }
    hlen = n->m_len - off;
    tlen = len - hlen;
    olen = 0;
    for (o = n->m_next; o != NULL; o = o->m_next) {
        if (isKernelPtr(o)) {
            pspSetK1(oldK1);
            return NULL;
        }
        olen += o->m_len;
    }
    if (hlen + olen < len) {
        sceNetMFreem(m);
        pspSetK1(oldK1);
        return NULL;
    }
    if ((n->m_flags & M_EXT) == 0)
        sharedcluster = SCE_FALSE;
    else {
        if (n->m_ext.ext_free)
            sharedcluster = SCE_TRUE;
        else if (MCLISREFERENCED(n))
            sharedcluster = SCE_TRUE;
        else
            sharedcluster = SCE_FALSE;
    }
    if ((off == 0 || offp) && M_TRAILINGSPACE(n) >= tlen && !sharedcluster) {
        sceNetMCopydata(n->m_next, 0, tlen, mtod(n, u8 *) + n->m_len);
        n->m_len += tlen;
        sceNetMAdj(n->m_next, tlen);
        goto ok;
    }
    if ((off == 0 || offp) && M_LEADINGSPACE(n->m_next) >= hlen && !sharedcluster) {
        if (isKernelPtr(n->m_next)) {
            pspSetK1(oldK1);
            return NULL;
        }
        n->m_next->m_data -= hlen;
        n->m_next->m_len += hlen;
        if (isKernelBuf(mtod(n->m_next, u8 *), hlen) || isKernelBuf(mtod(n, u8 *) + off, hlen)) {
            pspSetK1(oldK1);
            return NULL;
        }
        memcpy(mtod(n->m_next, u8 *), mtod(n, u8 *) + off, hlen);
        n->m_len -= hlen;
        n = n->m_next;
        if (isKernelPtr(n)) {
            pspSetK1(oldK1);
            return NULL;
        }
        off = 0;
        goto ok;
    }
    MGET(o, m->m_type);
    if (o == NULL) {
        sceNetMFreem(m);
        pspSetK1(oldK1);
        return NULL;
    }
    if ((u32)len > MHLEN) {
        MCLGET(o);
        if ((o->m_flags & M_EXT) == 0) {
            sceNetMFreem(m);
            sceNetMFree(o);
            pspSetK1(oldK1);
            return NULL;
        }
    }
    o->m_len = hlen;
    if (isKernelBuf(mtod(o, u8 *), hlen) || isKernelBuf(mtod(n, u8 *) + off, hlen)) {
        pspSetK1(oldK1);
        return NULL;
    }
    memcpy(mtod(o, u8 *), mtod(n, u8 *) + off, hlen);
    n->m_len -= hlen;
    sceNetMCopydata(n->m_next, 0, tlen, mtod(o, u8 *) + o->m_len);
    o->m_len += tlen;
    sceNetMAdj(n->m_next, tlen);
    o->m_next = n->m_next;
    n->m_next = o;
    n = o;
    off = 0;
ok:
    if (offp)
        *offp = off;
    pspSetK1(oldK1);
    return n;
}
