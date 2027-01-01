/*	$NetBSD: uipc_mbuf.c,v 1.45.4.2 2001/02/04 19:18:12 he Exp $	*/

/*-
 * Copyright (c) 1999 The NetBSD Foundation, Inc.
 * All rights reserved.
 *
 * This code is derived from software contributed to The NetBSD Foundation
 * by Jason R. Thorpe of the Numerical Aerospace Simulation Facility,
 * NASA Ames Research Center.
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
 *	This product includes software developed by the NetBSD
 *	Foundation, Inc. and its contributors.
 * 4. Neither the name of The NetBSD Foundation nor the names of its
 *    contributors may be used to endorse or promote products derived
 *    from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE NETBSD FOUNDATION, INC. AND CONTRIBUTORS
 * ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
 * TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE FOUNDATION OR CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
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
 * This is NetBSD 1.5's sys/kern/uipc_mbuf.c as Sony ships it in ifhandle.prx 6.60, changed as follows:
 *  - the functions are exported to user mode, so they shift K1; pointers into kernel memory make them return early
 *    (without releasing anything, even if they do so on other errors),
 *  - mbufs and clusters are allocated from the heap of the network libraries, there is no m_reclaim(),
 *  - pkthdr.aux chains and clusters with an ext_free function get no special treatment when freed,
 *  - panic() prints the function name and hangs.
 */

#include <common_imp.h>
#include <net/mbuf.h>
#include <net/psp_net_error.h>
#include <net/pspnet.h>
#include <sysmem_kdebug.h>
#include <sysmem_sysclib.h>

#include "mbuf_int.h"

static s32 max_linkhdr; /* Largest link-level header. 0x3D5C */
static s32 max_protohdr; /* Largest protocol header. 0x3D60 */
static s32 max_hdr; /* Largest link + protocol header. 0x3D64 */
static s32 max_datalen; /* MHLEN - max_hdr. 0x3D68 */
static s32 MCFail; /* Number of failed copies. 0x3D6C */
static s32 MPFail; /* Number of failed pullups. 0x3D70 */

static struct mbuf *m_copym0(struct mbuf *m, s32 off0, s32 len, s32 wait, s32 deep, s32 hdr);

/* Allocates an mbuf with zeroed data (m_getclr). */
/* Subroutine sceNetMGetclr - Address 0x000019B4 */
struct mbuf *sceNetMGetclr(s32 nowait __attribute__((unused)), s32 type)
{
    struct mbuf *m;
    s32 oldK1 = pspShiftK1();

    MGET(m, type);
    if (m == NULL) {
        pspSetK1(oldK1);
        return NULL;
    }
    if (isKernelPtr(m->m_data)) {
        pspSetK1(oldK1);
        return NULL;
    }
    memset(mtod(m, u8 *), 0, MLEN);
    pspSetK1(oldK1);
    return m;
}

/* Frees one mbuf and returns its successor (m_free). */
/* Subroutine sceNetMFree - Address 0x00001A44 */
struct mbuf *sceNetMFree(struct mbuf *m)
{
    struct mbuf *n;
    s32 oldK1 = pspShiftK1();

    if (m == NULL || isKernelPtr(m)) {
        pspSetK1(oldK1);
        return NULL;
    }
    if (isKernelExt(m->m_flags, m->m_ext.ext_nextref, m->m_ext.ext_prevref, m->m_ext.ext_buf)) {
        pspSetK1(oldK1);
        return NULL;
    }
    MFREE(m, n);
    if (isKernelPtr(n)) {
        pspSetK1(oldK1);
        return NULL;
    }
    pspSetK1(oldK1);
    return n;
}

/* Frees an mbuf chain (m_freem). */
/* Subroutine sceNetMFreem - Address 0x00001B18 */
void sceNetMFreem(struct mbuf *m)
{
    struct mbuf *n;
    s32 oldK1 = pspShiftK1();

    if (m == NULL) {
        pspSetK1(oldK1);
        return;
    }
    do {
        if (isKernelPtr(m)) {
            pspSetK1(oldK1);
            return;
        }
        if (isKernelExt(m->m_flags, m->m_ext.ext_nextref, m->m_ext.ext_prevref, m->m_ext.ext_buf)) {
            pspSetK1(oldK1);
            return;
        }
        MFREE(m, n);
        m = n;
    } while (m);

    pspSetK1(oldK1);
}

/* Allocates a new mbuf in front of the chain and moves the packet header to it (m_prepend). */
/* Subroutine sceNetMPrepend - Address 0x00001BEC */
struct mbuf *sceNetMPrepend(struct mbuf *m, s32 len, s32 how __attribute__((unused)))
{
    struct mbuf *mn;
    s32 oldK1 = pspShiftK1();

    if (m == NULL) {
        pspSetK1(oldK1);
        return NULL;
    }
    if (isKernelPtr(m)) {
        pspSetK1(oldK1);
        return NULL;
    }
    MGET(mn, m->m_type);
    if (mn == NULL) {
        sceNetMFreem(m);
        pspSetK1(oldK1);
        return NULL;
    }
    if (m->m_flags & M_PKTHDR) {
        M_COPY_PKTHDR(mn, m);
        m->m_flags &= ~M_PKTHDR;
    }
    mn->m_next = m;
    m = mn;
    if ((u32)len < MHLEN)
        MH_ALIGN(m, len);
    m->m_len = len;
    pspSetK1(oldK1);
    return m;
}

/* Copies data of a chain, starting "off" bytes from the beginning, to a buffer (m_copydata). */
/* Subroutine sceNetMCopydata - Address 0x00001D04 */
void sceNetMCopydata(struct mbuf *m, s32 off, s32 len, u8 *cp)
{
    u32 count;
    s32 oldK1 = pspShiftK1();

    if (cp == NULL || !pspK1DynBufOk(cp, len)) {
        pspSetK1(oldK1);
        return;
    }
    if (off < 0 || len < 0)
        panic();
    while (off > 0) {
        if (m == NULL)
            panic();
        if (isKernelPtr(m)) {
            pspSetK1(oldK1);
            return;
        }
        if (off < m->m_len)
            break;
        off -= m->m_len;
        m = m->m_next;
    }
    while (len > 0) {
        if (m == NULL)
            panic();
        if (isKernelPtr(m)) {
            pspSetK1(oldK1);
            return;
        }
        count = min(m->m_len - off, len);
        if (isKernelBuf(mtod(m, u8 *) + off, count)) {
            pspSetK1(oldK1);
            return;
        }
        memcpy(cp, mtod(m, u8 *) + off, count);
        len -= count;
        cp += count;
        off = 0;
        m = m->m_next;
    }

    pspSetK1(oldK1);
}

/* Appends chain n to chain m, both of the same type. The packet header is not updated (m_cat). */
/* Subroutine sceNetMCat - Address 0x00001E78 */
void sceNetMCat(struct mbuf *m, struct mbuf *n)
{
    s32 oldK1 = pspShiftK1();

    if (m == NULL || isKernelPtr(m)) {
        pspSetK1(oldK1);
        return;
    }
    while (m->m_next) {
        m = m->m_next;
        if (isKernelPtr(m)) {
            pspSetK1(oldK1);
            return;
        }
    }
    while (n) {
        if (isKernelPtr(n)) {
            pspSetK1(oldK1);
            return;
        }
        if ((m->m_flags & M_EXT) || m->m_data + m->m_len + n->m_len >= &m->m_dat[MLEN]) {
            m->m_next = n;
            pspSetK1(oldK1);
            return;
        }
        if (isKernelBuf(mtod(m, u8 *) + m->m_len, n->m_len) || isKernelBuf(mtod(n, u8 *), n->m_len)) {
            pspSetK1(oldK1);
            return;
        }
        memcpy(mtod(m, u8 *) + m->m_len, mtod(n, u8 *), n->m_len);
        m->m_len += n->m_len;
        n = sceNetMFree(n);
    }

    pspSetK1(oldK1);
}

/* Trims req_len bytes from the head of a chain, or -req_len bytes from its tail (m_adj). */
/* Subroutine sceNetMAdj - Address 0x00001F8C */
void sceNetMAdj(struct mbuf *mp, s32 req_len)
{
    s32 len = req_len;
    struct mbuf *m;
    s32 count;
    s32 oldK1 = pspShiftK1();

    if ((m = mp) == NULL || isKernelPtr(m)) {
        pspSetK1(oldK1);
        return;
    }
    if (len >= 0) {
        while (m != NULL && len > 0) {
            if (isKernelPtr(m)) {
                pspSetK1(oldK1);
                return;
            }
            if (m->m_len <= len) {
                len -= m->m_len;
                m->m_len = 0;
                m = m->m_next;
            } else {
                m->m_len -= len;
                m->m_data += len;
                len = 0;
            }
        }
        m = mp;
        if (mp->m_flags & M_PKTHDR)
            m->m_pkthdr.len -= (req_len - len);
    } else {
        len = -len;
        count = 0;
        for (;;) {
            if (isKernelPtr(m)) {
                pspSetK1(oldK1);
                return;
            }
            count += m->m_len;
            if (m->m_next == NULL)
                break;
            m = m->m_next;
        }
        if (m->m_len >= len) {
            m->m_len -= len;
            if (mp->m_flags & M_PKTHDR)
                mp->m_pkthdr.len -= len;
            pspSetK1(oldK1);
            return;
        }
        count -= len;
        if (count < 0)
            count = 0;
        m = mp;
        if (m->m_flags & M_PKTHDR)
            m->m_pkthdr.len = count;
        for (; m; m = m->m_next) {
            if (isKernelPtr(m)) {
                pspSetK1(oldK1);
                return;
            }
            if (m->m_len >= count) {
                m->m_len = count;
                break;
            }
            count -= m->m_len;
        }
        while (m->m_next) {
            m = m->m_next;
            if (isKernelPtr(m)) {
                pspSetK1(oldK1);
                return;
            }
            m->m_len = 0;
        }
    }

    pspSetK1(oldK1);
}

/*
 * Rearranges a chain so that its first len bytes are contiguous and in the data area of an mbuf. Returns the
 * resulting chain, on failure frees it and returns NULL. If there is room, up to max_protohdr - len extra bytes are
 * added to the contiguous region, to avoid being called next time (m_pullup).
 */
/* Subroutine sceNetMPullup - Address 0x0000210C */
struct mbuf *sceNetMPullup(struct mbuf *n, s32 len)
{
    struct mbuf *m;
    s32 count;
    s32 space;
    s32 oldK1 = pspShiftK1();

    if (n == NULL || isKernelPtr(n)) {
        pspSetK1(oldK1);
        return NULL;
    }
    if ((n->m_flags & M_EXT) == 0 && n->m_data + len < &n->m_dat[MLEN] && n->m_next) {
        if (n->m_len >= len) {
            pspSetK1(oldK1);
            return n;
        }
        m = n;
        n = n->m_next;
        if (isKernelPtr(n)) {
            pspSetK1(oldK1);
            return NULL;
        }
        len -= m->m_len;
    } else {
        if ((u32)len > MHLEN)
            goto bad;
        MGET(m, n->m_type);
        if (m == NULL)
            goto bad;
        m->m_len = 0;
        if (n->m_flags & M_PKTHDR) {
            M_COPY_PKTHDR(m, n);
            n->m_flags &= ~M_PKTHDR;
        }
    }
    space = &m->m_dat[MLEN] - (m->m_data + m->m_len);
    do {
        if (isKernelPtr(n)) {
            pspSetK1(oldK1);
            return NULL;
        }
        count = min(min(max(len, max_protohdr), space), n->m_len);
        if (isKernelBuf(mtod(m, u8 *) + m->m_len, count) || isKernelBuf(mtod(n, u8 *), count)) {
            pspSetK1(oldK1);
            return NULL;
        }
        memcpy(mtod(m, u8 *) + m->m_len, mtod(n, u8 *), count);
        len -= count;
        m->m_len += count;
        n->m_len -= count;
        space -= count;
        if (n->m_len)
            n->m_data += count;
        else
            n = sceNetMFree(n);
    } while (len > 0 && n);
    if (len > 0) {
        sceNetMFree(m);
        goto bad;
    }
    m->m_next = n;
    pspSetK1(oldK1);
    return m;
bad:
    sceNetMFreem(n);
    MPFail++;
    pspSetK1(oldK1);
    return NULL;
}

/* Copies a buffer into a chain, starting "off" bytes from the beginning; extends the chain if needed (m_copyback). */
/* Subroutine sceNetMCopyback - Address 0x00002390 */
void sceNetMCopyback(struct mbuf *m0, s32 off, s32 len, u8 *cp)
{
    s32 mlen;
    struct mbuf *m = m0, *n;
    s32 totlen = 0;
    s32 oldK1 = pspShiftK1();

    if (cp == NULL || !pspK1DynBufOk(cp, len)) {
        pspSetK1(oldK1);
        return;
    }
    if (m0 == NULL || isKernelPtr(m0)) {
        pspSetK1(oldK1);
        return;
    }
    while (off > (mlen = m->m_len)) {
        if (isKernelPtr(m)) {
            pspSetK1(oldK1);
            return;
        }
        off -= mlen;
        totlen += mlen;
        if (m->m_next == NULL) {
            n = sceNetMGetclr(1, m->m_type);
            if (n == NULL)
                goto out;
            n->m_len = min(MLEN, len + off);
            m->m_next = n;
        }
        m = m->m_next;
    }
    while (len > 0) {
        if (isKernelPtr(m)) {
            pspSetK1(oldK1);
            return;
        }
        mlen = min(m->m_len - off, len);
        if (isKernelBuf(mtod(m, u8 *) + off, mlen) || isKernelBuf(cp, mlen)) {
            pspSetK1(oldK1);
            return;
        }
        memcpy(mtod(m, u8 *) + off, cp, mlen);
        cp += mlen;
        len -= mlen;
        mlen += off;
        off = 0;
        totlen += mlen;
        if (len == 0)
            break;
        if (m->m_next == NULL) {
            MGET(n, m->m_type);
            if (n == NULL)
                break;
            n->m_len = min(MLEN, len);
            m->m_next = n;
        }
        m = m->m_next;
    }
out:
    if (((m = m0)->m_flags & M_PKTHDR) && m->m_pkthdr.len < totlen)
        m->m_pkthdr.len = totlen;

    pspSetK1(oldK1);
}

/* Resets the header size limits. */
/* Subroutine _sce_pspnet_mbinit - Address 0x000025A0 */
void _sce_pspnet_mbinit(void)
{
    s32 oldK1 = pspShiftK1();

    max_linkhdr = 0;
    max_protohdr = 0;
    max_hdr = 0;
    max_datalen = 0;
    pspSetK1(oldK1);
}

/* Allocates an mbuf (m_get). */
/* Subroutine sceNetMGet - Address 0x000025D0 */
struct mbuf *sceNetMGet(s32 nowait __attribute__((unused)), s32 type)
{
    struct mbuf *m;
    s32 oldK1 = pspShiftK1();

    MGET(m, type);
    pspSetK1(oldK1);
    return m;
}

/* Allocates an mbuf with a packet header (m_gethdr). */
/* Subroutine sceNetMGethdr - Address 0x00002628 */
struct mbuf *sceNetMGethdr(s32 nowait __attribute__((unused)), s32 type)
{
    struct mbuf *m;
    s32 oldK1 = pspShiftK1();

    MGETHDR(m, type);
    pspSetK1(oldK1);
    return m;
}

/*
 * Copies a chain, starting off0 bytes from the beginning, for len bytes or up to the end (M_COPYALL). Clusters are
 * shared, not copied (m_copym).
 */
/* Subroutine sceNetMCopym - Address 0x00002688 */
struct mbuf *sceNetMCopym(struct mbuf *m, s32 off0, s32 len, s32 wait)
{
    return m_copym0(m, off0, len, wait, 0, 0);
}

/* Not in NetBSD: like sceNetMCopym(), but the packet header is copied even if off0 is not 0. */
/* Subroutine sceNetMCopymWithHdr - Address 0x000026A8 */
struct mbuf *sceNetMCopymWithHdr(struct mbuf *m, s32 off0, s32 len, s32 wait)
{
    return m_copym0(m, off0, len, wait, 0, 1);
}

/* Gets the header size limits. */
/* Subroutine _sce_pspnet_get_mbuf_variables - Address 0x000026C8 */
s32 _sce_pspnet_get_mbuf_variables(s32 *linkhdr, s32 *protohdr, s32 *hdr, s32 *datalen)
{
    s32 oldK1 = pspShiftK1();

    if ((linkhdr != NULL && !pspK1PtrOk(linkhdr)) || (protohdr != NULL && !pspK1PtrOk(protohdr))
        || (hdr != NULL && !pspK1PtrOk(hdr)) || (datalen != NULL && !pspK1PtrOk(datalen))) {
        pspSetK1(oldK1);
        return SCE_NET_ERROR_INVALID_ARG;
    }

    if (linkhdr != NULL)
        *linkhdr = max_linkhdr;
    if (protohdr != NULL)
        *protohdr = max_protohdr;
    if (hdr != NULL)
        *hdr = max_hdr;
    if (datalen != NULL)
        *datalen = max_datalen;

    pspSetK1(oldK1);
    return 0;
}

/* Sets the header size limits. */
/* Subroutine _sce_pspnet_set_mbuf_variables - Address 0x00002770 */
s32 _sce_pspnet_set_mbuf_variables(s32 linkhdr, s32 protohdr, s32 hdr, s32 datalen)
{
    s32 oldK1 = pspShiftK1();

    max_linkhdr = linkhdr;
    max_protohdr = protohdr;
    max_hdr = hdr;
    max_datalen = datalen;

    pspSetK1(oldK1);
    return 0;
}

/* "hdr" is an addition to the NetBSD function. */
/* Subroutine m_copym0 - Address 0x000027A4 */
static struct mbuf *m_copym0(struct mbuf *m, s32 off0, s32 len, s32 wait __attribute__((unused)), s32 deep,
    s32 hdr)
{
    struct mbuf *n, **np;
    s32 off = off0;
    struct mbuf *top;
    SceBool copyhdr = SCE_FALSE;
    s32 oldK1 = pspShiftK1();

    if (m == NULL || isKernelPtr(m)) {
        pspSetK1(oldK1);
        return NULL;
    }
    if (off < 0 || len < 0)
        panic();
    if ((off == 0 || hdr) && (m->m_flags & M_PKTHDR))
        copyhdr = SCE_TRUE;
    while (off > 0) {
        if (m == NULL)
            panic();
        if (isKernelPtr(m)) {
            pspSetK1(oldK1);
            return NULL;
        }
        if (off < m->m_len)
            break;
        off -= m->m_len;
        m = m->m_next;
    }
    np = &top;
    top = NULL;
    while (len > 0) {
        if (m == NULL) {
            if (len != M_COPYALL)
                panic();
            break;
        }
        if (isKernelPtr(m)) {
            pspSetK1(oldK1);
            return NULL;
        }
        MGET(n, m->m_type);
        *np = n;
        if (n == NULL)
            goto nospace;
        if (copyhdr) {
            M_COPY_PKTHDR(n, m);
            if (len == M_COPYALL)
                n->m_pkthdr.len -= off0;
            else
                n->m_pkthdr.len = len;
            copyhdr = SCE_FALSE;
        }
        n->m_len = min(len, m->m_len - off);
        if (m->m_flags & M_EXT) {
            if (!deep) {
                n->m_data = m->m_data + off;
                n->m_ext = m->m_ext;
                if (isKernelPtr(m->m_ext.ext_nextref)) {
                    pspSetK1(oldK1);
                    return NULL;
                }
                MCLADDREFERENCE(m, n);
            } else {
                MCLGET(n);
                n->m_len = 0;
                n->m_len = M_TRAILINGSPACE(n);
                n->m_len = min(n->m_len, len);
                n->m_len = min(n->m_len, m->m_len - off);
                if (isKernelBuf(mtod(n, u8 *), n->m_len) || isKernelBuf(mtod(m, u8 *) + off, n->m_len)) {
                    pspSetK1(oldK1);
                    return NULL;
                }
                memcpy(mtod(n, u8 *), mtod(m, u8 *) + off, n->m_len);
            }
        } else {
            if (isKernelBuf(mtod(n, u8 *), n->m_len) || isKernelBuf(mtod(m, u8 *) + off, n->m_len)) {
                pspSetK1(oldK1);
                return NULL;
            }
            memcpy(mtod(n, u8 *), mtod(m, u8 *) + off, n->m_len);
        }
        if (len != M_COPYALL)
            len -= n->m_len;
        off += n->m_len;
        if (off == m->m_len) {
            m = m->m_next;
            off = 0;
        }
        np = &n->m_next;
    }
    if (top == NULL)
        MCFail++;
    pspSetK1(oldK1);
    return top;
nospace:
    sceNetMFreem(top);
    MCFail++;
    pspSetK1(oldK1);
    return NULL;
}
