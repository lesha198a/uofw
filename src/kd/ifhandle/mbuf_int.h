/*	$NetBSD: mbuf.h,v 1.49.4.3 2001/02/04 19:17:51 he Exp $	*/

/*-
 * Copyright (c) 1996, 1997, 1999 The NetBSD Foundation, Inc.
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
 * Copyright (c) 1996 Matt Thomas.  All rights reserved.
 * Copyright (c) 1982, 1986, 1988, 1993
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
 *	@(#)mbuf.h	8.5 (Berkeley) 2/19/95
 */

/* The macros of NetBSD 1.5's sys/sys/mbuf.h, with Sony's changes (see mbuf.c). */

#ifndef MBUF_INT_H
#define MBUF_INT_H

#include <common_imp.h>
#include <net/mbuf.h>

/* Returns whether a pointer is into kernel memory. */
static inline s32 isKernelPtr(const void *ptr)
{
    return (s32)ptr < 0;
}

/* Returns whether a buffer starts or ends in kernel memory. */
static inline s32 isKernelBuf(const void *ptr, s32 len)
{
    return (s32)ptr < 0 || (s32)ptr + len < 0;
}

/* Returns whether the external storage of an mbuf, if it has any, has pointers into kernel memory. */
static inline s32 isKernelExt(u16 flags, const struct mbuf *nextref, const struct mbuf *prevref, const u8 *buf)
{
    return (flags & M_EXT) && ((s32)nextref < 0 || (s32)prevref < 0 || (s32)buf < 0);
}

#define panic()                                                 \
    do {                                                        \
        Kprintf("%s:%s()\n", __FILE__, __FUNCTION__);           \
        for (;;)                                                \
            ;                                                   \
    } while (0)

static inline u32 min(u32 a, u32 b)
{
    return a < b ? a : b;
}

static inline u32 max(u32 a, u32 b)
{
    return a > b ? a : b;
}

/* Allocates an mbuf and initializes it to contain internal data. */
#define MGET(m, type)                                           \
    do {                                                        \
        (m) = sceNetMallocInternal(MSIZE);                      \
        if ((m) != NULL) {                                      \
            (m)->m_type = (type);                               \
            (m)->m_next = NULL;                                 \
            (m)->m_nextpkt = NULL;                              \
            (m)->m_data = (m)->m_dat;                           \
            (m)->m_flags = 0;                                   \
        }                                                       \
    } while (0)

/* Allocates an mbuf and initializes it to contain a packet header and internal data. */
#define MGETHDR(m, type)                                        \
    do {                                                        \
        (m) = sceNetMallocInternal(MSIZE);                      \
        if ((m) != NULL) {                                      \
            (m)->m_type = (type);                               \
            (m)->m_next = NULL;                                 \
            (m)->m_nextpkt = NULL;                              \
            (m)->m_data = (m)->m_pktdat;                        \
            (m)->m_flags = M_PKTHDR;                            \
            (m)->m_pkthdr.aux = NULL;                           \
        }                                                       \
    } while (0)

#define MCLISREFERENCED(m)      ((m)->m_ext.ext_nextref != (m))

/* Adds mbuf n to the ring of the mbufs which share the external storage of o. */
#define MCLADDREFERENCE(o, n)                                   \
    do {                                                        \
        (n)->m_flags |= ((o)->m_flags & (M_EXT | M_CLUSTER));   \
        (n)->m_ext.ext_nextref = (o)->m_ext.ext_nextref;        \
        (n)->m_ext.ext_prevref = (o);                           \
        (o)->m_ext.ext_nextref = (n);                           \
        (n)->m_ext.ext_nextref->m_ext.ext_prevref = (n);        \
    } while (0)

/* Allocates a cluster and adds it to a normal mbuf; M_EXT is set on success. NetBSD calls m_reclaim() to free
 * memory before the second try. */
#define MCLGET(m)                                               \
    do {                                                        \
        (m)->m_ext.ext_buf = sceNetMallocInternal(MCLBYTES);    \
        if ((m)->m_ext.ext_buf == NULL)                         \
            (m)->m_ext.ext_buf = sceNetMallocInternal(MCLBYTES);    \
        if ((m)->m_ext.ext_buf != NULL) {                       \
            (m)->m_data = (m)->m_ext.ext_buf;                   \
            (m)->m_flags |= M_EXT | M_CLUSTER;                  \
            (m)->m_ext.ext_size = MCLBYTES;                     \
            (m)->m_ext.ext_free = NULL;                         \
            (m)->m_ext.ext_arg = NULL;                          \
            (m)->m_ext.ext_prevref = (m);                       \
            (m)->m_ext.ext_nextref = (m);                       \
        }                                                       \
    } while (0)

/* Frees a single mbuf and its external storage. Places the successor, if any, in n. */
#define MFREE(m, n)                                             \
    do {                                                        \
        if ((m)->m_flags & M_EXT) {                             \
            if (MCLISREFERENCED(m)) {                           \
                (m)->m_ext.ext_nextref->m_ext.ext_prevref = (m)->m_ext.ext_prevref; \
                (m)->m_ext.ext_prevref->m_ext.ext_nextref = (m)->m_ext.ext_nextref; \
            } else {                                            \
                sceNetFreeInternal((m)->m_ext.ext_buf);         \
            }                                                   \
            (m)->m_flags &= ~(M_CLUSTER | M_EXT);               \
            (m)->m_ext.ext_size = 0;                            \
        }                                                       \
        (n) = (m)->m_next;                                      \
        sceNetFreeInternal(m);                                  \
    } while (0)

/* Copies the packet header; `from' must have M_PKTHDR set, and `to' must be empty. */
#define M_COPY_PKTHDR(to, from)                                 \
    do {                                                        \
        (to)->m_pkthdr = (from)->m_pkthdr;                      \
        (to)->m_flags = (from)->m_flags & ~(M_EXT | M_CLUSTER); \
        (to)->m_data = (to)->m_pktdat;                          \
    } while (0)

/* Places an object of the given size at the end of a new mbuf with a packet header, longword aligned. */
#define MH_ALIGN(m, len)                                        \
    do {                                                        \
        (m)->m_data += (MHLEN - (len)) & ~(sizeof(s32) - 1);    \
    } while (0)

/* Space available before the start of the data. */
#define M_LEADINGSPACE(m)                                       \
    ((m)->m_flags & M_EXT ? 0 :                                 \
        (m)->m_flags & M_PKTHDR ? (m)->m_data - (m)->m_pktdat : (m)->m_data - (m)->m_dat)

/* Space available after the end of the data. */
#define M_TRAILINGSPACE(m)                                      \
    ((m)->m_flags & M_EXT ? (m)->m_ext.ext_buf + (m)->m_ext.ext_size - ((m)->m_data + (m)->m_len) : \
        &(m)->m_dat[MLEN] - ((m)->m_data + (m)->m_len))

#endif /* MBUF_INT_H */
