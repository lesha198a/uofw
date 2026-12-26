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

/**
 * uofw/include/net/mbuf.h
 *
 * The network buffers of ifhandle.prx: NetBSD 1.5's sys/sys/mbuf.h, reduced to what the PSP uses. The functions are
 * exported by sceNetIfhandle_lib and sceNetIfhandle_driver; m_xxx() is called sceNetMXxx() here.
 */

#ifndef NET_MBUF_H
#define NET_MBUF_H

#include <common/types.h>

#define MSIZE           256     /* Size of an mbuf, including its header. */
#define MCLBYTES        2048    /* Size of an mbuf cluster. */

#define MLEN            (MSIZE - sizeof(struct m_hdr))      /* Normal data length: 236. */
#define MHLEN           (MLEN - sizeof(struct pkthdr))      /* Data length with a packet header: 208. */

/* Converts an mbuf pointer to a data pointer of the given type. */
#define mtod(m, t)      ((t)((m)->m_data))

/* Header at the beginning of each mbuf. */
struct m_hdr {
    struct mbuf *mh_next; /* 0: next buffer in chain */
    struct mbuf *mh_nextpkt; /* 4: next chain in queue/record */
    u8 *mh_data; /* 8: location of data */
    s32 mh_len; /* 12: amount of data in this mbuf */
    s16 mh_type; /* 16: type of data in this mbuf */
    s16 mh_flags; /* 18: M_XXX */
}; /* size: 20 */

/* Packet header in the first mbuf of a chain, valid if M_PKTHDR is set. */
struct pkthdr {
    void *rcvif; /* 0: interface (struct ifnet) the packet was received from */
    s32 len; /* 4: total packet length */
    struct mbuf *aux; /* 8: extra data buffer */
    s32 unk12[4]; /* 12: not in NetBSD 1.5 */
}; /* size: 28 */

/* Description of external storage mapped into an mbuf, valid if M_EXT is set. */
struct m_ext {
    u8 *ext_buf; /* 0: start of buffer */
    void (*ext_free)(u8 *buf, u32 size, void *arg); /* 4: free routine if not the usual */
    void *ext_arg; /* 8: argument for ext_free */
    u32 ext_size; /* 12: size of buffer, for ext_free */
    s32 ext_type; /* 16: malloc type */
    struct mbuf *ext_nextref; /* 20: ring of the mbufs which share the buffer */
    struct mbuf *ext_prevref; /* 24 */
}; /* size: 28 */

struct mbuf {
    struct m_hdr m_hdr; /* 0 */
    union {
        struct {
            struct pkthdr MH_pkthdr; /* 20: M_PKTHDR set */
            union {
                struct m_ext MH_ext; /* 48: M_EXT set */
                u8 MH_databuf[MHLEN]; /* 48 */
            } MH_dat;
        } MH;
        u8 M_databuf[MLEN]; /* 20: !M_PKTHDR, !M_EXT */
    } M_dat;
}; /* size: 256 */

#define m_next          m_hdr.mh_next
#define m_len           m_hdr.mh_len
#define m_data          m_hdr.mh_data
#define m_type          m_hdr.mh_type
#define m_flags         m_hdr.mh_flags
#define m_nextpkt       m_hdr.mh_nextpkt
#define m_pkthdr        M_dat.MH.MH_pkthdr
#define m_ext           M_dat.MH.MH_dat.MH_ext
#define m_pktdat        M_dat.MH.MH_dat.MH_databuf
#define m_dat           M_dat.M_databuf

/* mbuf flags */
#define M_EXT           0x0001  /* has associated external storage */
#define M_PKTHDR        0x0002  /* start of record */
#define M_EOR           0x0004  /* end of record */
#define M_CLUSTER       0x0008  /* external storage is a cluster */
#define M_DECRYPTED     0x0020  /* confidentiality */

/* mbuf pkthdr flags, also in m_flags */
#define M_BCAST         0x0100  /* send/received as link-level broadcast */
#define M_MCAST         0x0200  /* send/received as link-level multicast */
#define M_ADHOC_AUTH    0x8000  /* PSP (uOFW name): goes through the hooks of pspnet_adhoc_auth when sent */

/* Length to copy everything, for sceNetMCopym(). */
#define M_COPYALL       1000000000

/* The nowait/wait arguments are ignored. */
#define M_WAIT          0
#define M_DONTWAIT      1

struct mbuf *sceNetMGet(s32 nowait, s32 type);
struct mbuf *sceNetMGethdr(s32 nowait, s32 type);
struct mbuf *sceNetMGetclr(s32 nowait, s32 type);
struct mbuf *sceNetMFree(struct mbuf *m);
void sceNetMFreem(struct mbuf *m);
struct mbuf *sceNetMPrepend(struct mbuf *m, s32 len, s32 how);
struct mbuf *sceNetMCopym(struct mbuf *m, s32 off0, s32 len, s32 wait);
void sceNetMCopydata(struct mbuf *m, s32 off, s32 len, u8 *cp);
void sceNetMCopyback(struct mbuf *m0, s32 off, s32 len, u8 *cp);
void sceNetMCat(struct mbuf *m, struct mbuf *n);
void sceNetMAdj(struct mbuf *mp, s32 req_len);
struct mbuf *sceNetMPullup(struct mbuf *n, s32 len);
struct mbuf *sceNetMPulldown(struct mbuf *m, s32 off, s32 len, s32 *offp);

/** Like sceNetMCopym(), but copies the packet header even if off0 is not 0. */
struct mbuf *sceNetIfhandle_lib_E9BF5332(struct mbuf *m, s32 off0, s32 len, s32 wait);

/** Resets max_linkhdr, max_protohdr, max_hdr and max_datalen to 0. */
void sceNetIfhandle_lib_0FB8AE0D(void);
/** Gets max_linkhdr, max_protohdr, max_hdr and max_datalen; the pointers may be NULL. */
s32 sceNetIfhandle_lib_5FB31C72(s32 *linkhdr, s32 *protohdr, s32 *hdr, s32 *datalen);
/** Sets max_linkhdr, max_protohdr, max_hdr and max_datalen. */
s32 sceNetIfhandle_lib_62B20015(s32 linkhdr, s32 protohdr, s32 hdr, s32 datalen);

#endif /* NET_MBUF_H */
