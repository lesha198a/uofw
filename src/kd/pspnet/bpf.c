/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * The Berkeley packet filter: the devices and the capture of packets.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet), checked against and corrected for the 6.60 module.
 */

/*	$NetBSD: bpf.c,v 1.57.2.1 2001/01/25 16:29:56 jhawk Exp $	*/

/*
 * Copyright (c) 1990, 1991, 1993
 *	The Regents of the University of California.  All rights reserved.
 *
 * This code is derived from the Stanford/CMU enet packet filter,
 * (net/enet.c) distributed as part of 4.3BSD, and code contributed
 * to Berkeley by Steven McCanne and Van Jacobson both of Lawrence
 * Berkeley Laboratory.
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
 *	@(#)bpf.c	8.4 (Berkeley) 1/9/95
 * static char rcsid[] =
 * "Header: bpf.c,v 1.67 96/09/26 22:00:52 leres Exp ";
 */

#include "pspnet_int.h"

#define NBPFILTER           8
#define BPF_MAXINSNS        512
#define BPF_MAXBUFSIZE      0x8000
#define BPF_MINBUFSIZE      32

struct bpf_program {
    u32 bf_len; /* 0 */
    struct bpf_insn *bf_insns; /* 4 */
};

struct bpf_hdr {
    struct timeval bh_tstamp; /* 0 */
    u32 bh_caplen; /* 8 */
    u32 bh_datalen; /* 12 */
    u16 bh_hdrlen; /* 16 */
};

struct bpf_stat {
    u32 bs_recv; /* 0 */
    u32 bs_drop; /* 4 */
};

struct bpf_version {
    u16 bv_major; /* 0 */
    u16 bv_minor; /* 2 */
};

/* An interface which can be captured. */
struct bpf_if {
    struct bpf_if *bif_next; /* 0 */
    struct bpf_d *bif_dlist; /* 4 */
    void **bif_driverp; /* 8 */
    u32 bif_dlt; /* 12 */
    u32 bif_hdrlen; /* 16 */
    struct ifnet *bif_ifp; /* 20 */
}; /* size: 24 */

/* A device. */
struct bpf_d {
    struct bpf_d *bd_next; /* 0: the device itself when it is closed */
    u8 *bd_sbuf; /* 4 */
    u8 *bd_hbuf; /* 8 */
    u8 *bd_fbuf; /* 12 */
    u32 bd_slen; /* 16 */
    u32 bd_hlen; /* 20 */
    u32 bd_bufsize; /* 24 */
    struct bpf_if *bd_bif; /* 28 */
    unsigned long bd_rtout; /* 32: u_long in NetBSD */
    struct bpf_insn *bd_filter; /* 36 */
    unsigned long bd_rcount; /* 40: u_long in NetBSD */
    unsigned long bd_dcount; /* 44 */
    u8 bd_promisc; /* 48 */
    u8 bd_state; /* 49 */
    u8 bd_immediate; /* 50 */
    u8 bd_unk51; /* 51 */
    u32 bd_hdrcmplt; /* 52 */
    SceUID bd_sel; /* 56: the thread waiting in sceNetBpfPoll() */
    u32 bd_unk60; /* 60 */
}; /* size: 64 */

static s32 bpf_setf(struct bpf_d *desc, struct bpf_program *fp);
static s32 bpf_setif(struct bpf_d *desc, const char *name);
static void bpf_ifname(struct ifnet *ifp, struct ifreq *ifr);
static s32 bpf_allocbufs(struct bpf_d *desc);
static u8 *bpf_mcopy(u8 *dst, void *src, u32 len);
static void bpf_catchpacket(struct bpf_d *desc, void *pkt, u32 pktlen, u32 snaplen,
    u8 *(*cpfn)(u8 *dst, void *src, u32 len));

static u32 g_bpfBufsize = 0x2000;
static struct bpf_if *g_bpfIflist;
static struct bpf_d g_bpfDtab[NBPFILTER];

static inline void bpf_detachd(struct bpf_d *desc)
{
    struct bpf_if *bp = desc->bd_bif;
    struct bpf_d **pp = &bp->bif_dlist;

    while (*pp != desc)
        pp = &(*pp)->bd_next;
    *pp = (*pp)->bd_next;
    if (bp->bif_dlist == NULL)
        *bp->bif_driverp = NULL;
    desc->bd_bif = NULL;
}

/** Drops what a device has captured. */
static inline void bpf_reset_d(struct bpf_d *desc)
{
    if (desc->bd_hbuf != NULL) {
        desc->bd_fbuf = desc->bd_hbuf;
        desc->bd_hbuf = NULL;
    }
    desc->bd_slen = 0;
    desc->bd_hlen = 0;
    desc->bd_rcount = 0;
    desc->bd_dcount = 0;
}

/* Subroutine bpf_read_dev - Address 0x0000483C */
s32 bpf_read_dev(u32 unit, struct uio *uio)
{
    struct bpf_d *desc = &g_bpfDtab[unit];
    s32 err;

    if (uio->uio_resid != desc->bd_bufsize)
        return 22;

    s32 spl = _sce_pspnet_spllock();
    while (desc->bd_hbuf == NULL) {
        if (desc->bd_immediate && desc->bd_slen != 0) {
            desc->bd_hbuf = desc->bd_sbuf;
            desc->bd_hlen = desc->bd_slen;
            desc->bd_sbuf = desc->bd_fbuf;
            desc->bd_fbuf = NULL;
            desc->bd_slen = 0;
            break;
        }
        err = 11;
        if (desc->bd_rtout != (unsigned long)-1)
            err = _sce_pspnet_tsleep(desc, (u32)desc->bd_rtout);
        if (err == 11) {
            if (desc->bd_hbuf != NULL)
                break;
            if (desc->bd_slen == 0) {
                _sce_pspnet_splunlock(spl);
                return 0;
            }
            desc->bd_hbuf = desc->bd_sbuf;
            desc->bd_hlen = desc->bd_slen;
            desc->bd_sbuf = desc->bd_fbuf;
            desc->bd_fbuf = NULL;
            desc->bd_slen = 0;
            break;
        }
        if (err != 0) {
            _sce_pspnet_splunlock(spl);
            return err;
        }
    }

    _sce_pspnet_splunlock(spl);
    err = _sce_pspnet_uiomove(desc->bd_hbuf, (s32)desc->bd_hlen, uio);
    spl = _sce_pspnet_spllock();
    desc->bd_fbuf = desc->bd_hbuf;
    desc->bd_hbuf = NULL;
    desc->bd_hlen = 0;
    _sce_pspnet_splunlock(spl);
    return err;
}

/* Subroutine bpf_write_dev - Address 0x000049A4 */
s32 bpf_write_dev(u32 unit, struct uio *uio)
{
    struct bpf_d *desc = &g_bpfDtab[unit];
    struct ifnet *ifp;
    struct mbuf *mbuf;
    s32 err;
    s32 spl;
    u32 len;

    if (desc->bd_bif == NULL)
        return NET_ENXIO;

    ifp = desc->bd_bif->bif_ifp;
    len = uio->uio_resid;
    if (len == 0)
        return 0;

    mbuf = (struct mbuf *)sceNetMallocInternal(sizeof(struct mbuf));
    if (mbuf == NULL)
        return NET_ENOBUFS;

    mbuf->m_type = 1;
    mbuf->m_data = mbuf->m_pktdat;
    mbuf->m_flags = 2;
    mbuf->m_next = NULL;
    mbuf->m_nextpkt = NULL;
    mbuf->m_pkthdr.aux = 0;
    mbuf->m_pkthdr.rcvif = NULL;
    mbuf->m_pkthdr.len = len;

    if (len > 208) {
        mbuf->m_ext.ext_buf = (u8 *)sceNetMallocInternal(2048);
        if (mbuf->m_ext.ext_buf == NULL)
            mbuf->m_ext.ext_buf = (u8 *)sceNetMallocInternal(2048);
        if (mbuf->m_ext.ext_buf != NULL) {
            mbuf->m_data = mbuf->m_ext.ext_buf;
            mbuf->m_flags |= 9;
            mbuf->m_ext.ext_size = 2048;
            mbuf->m_ext.ext_free = NULL;
            mbuf->m_ext.ext_arg = NULL;
            mbuf->m_ext.ext_prevref = mbuf;
            mbuf->m_ext.ext_nextref = mbuf;
        }
        if ((mbuf->m_flags & 1) == 0) {
            err = NET_ENOBUFS;
            goto bad;
        }
    }

    err = _sce_pspnet_uiomove(mbuf->m_data, len, uio);
    if (err != 0)
        goto bad;

    mbuf->m_len = len;
    spl = _sce_pspnet_spllock();
    if (ifp->if_snd.ifq_len >= ifp->if_snd.ifq_maxlen) {
        err = NET_ENOBUFS;
        _sce_pspnet_splunlock(spl);
        goto bad;
    }
    ifp->if_data.ifi_obytes += mbuf->m_pkthdr.len;
    mbuf->m_nextpkt = NULL;
    if (ifp->if_snd.ifq_tail == NULL)
        ifp->if_snd.ifq_head = mbuf;
    else
        ifp->if_snd.ifq_tail->m_nextpkt = mbuf;
    ifp->if_snd.ifq_tail = mbuf;
    ifp->if_snd.ifq_len++;
    if ((ifp->if_flags & IFF_OACTIVE) == 0)
        ifp->if_start(ifp);
    _sce_pspnet_splunlock(spl);
    return 0;

bad:
    sceNetMFreem(mbuf);
    return err;
}

/* Subroutine bpf_ioctl_dev - Address 0x00004B84 */
s32 bpf_ioctl_dev(u32 unit, u32 cmd, void *addr)
{
    struct bpf_d *desc = &g_bpfDtab[unit];
    s32 spl;
    s32 err = 0;

    switch (cmd) {
    default:
        err = NET_EINVAL;
        break;
    case 0x4004667Fu: /* FIONREAD */ {
        s32 avail;
        spl = _sce_pspnet_spllock();
        avail = desc->bd_slen;
        if (desc->bd_hbuf != NULL)
            avail += desc->bd_hlen;
        _sce_pspnet_splunlock(spl);
        *(s32 *)addr = avail;
        break;
    }
    case 0x40044266u: /* BIOCGBLEN */
        *(u32 *)addr = desc->bd_bufsize;
        break;
    case 0xC0044266u: /* BIOCSBLEN */
        if (desc->bd_bif != NULL) {
            err = NET_EINVAL;
        } else {
            u32 sz = *(u32 *)addr;
            if (sz > BPF_MAXBUFSIZE)
                *(u32 *)addr = sz = BPF_MAXBUFSIZE;
            else if (sz < BPF_MINBUFSIZE)
                *(u32 *)addr = sz = BPF_MINBUFSIZE;
            desc->bd_bufsize = sz;
        }
        break;
    case 0x80084267u: /* BIOCSETF */
        err = bpf_setf(desc, (struct bpf_program *)addr);
        break;
    case 0x20004268u: /* BIOCFLUSH */
        spl = _sce_pspnet_spllock();
        bpf_reset_d(desc);
        _sce_pspnet_splunlock(spl);
        break;
    case 0x4004426Au: /* BIOCGDLT */
        if (desc->bd_bif == NULL)
            err = NET_EINVAL;
        else
            *(u32 *)addr = desc->bd_bif->bif_dlt;
        break;
    case 0x4020426Bu: /* BIOCGETIF */
        if (desc->bd_bif == NULL)
            err = NET_EINVAL;
        else
            bpf_ifname(desc->bd_bif->bif_ifp, (struct ifreq *)addr);
        break;
    case 0x8020426Cu: /* BIOCSETIF */
        err = bpf_setif(desc, (const char *)addr);
        break;
    case 0x8008426Du: /* BIOCSRTIMEOUT */ {
        struct timeval *tv = (struct timeval *)addr;
        desc->bd_rtout = tv->tv_sec * 100 + tv->tv_usec / 10000;
        if (desc->bd_rtout == 0 && tv->tv_usec != 0)
            desc->bd_rtout = 1;
        break;
    }
    case 0x4008426Eu: /* BIOCGRTIMEOUT */ {
        struct timeval *tv = (struct timeval *)addr;
        tv->tv_sec = desc->bd_rtout / 100;
        tv->tv_usec = (desc->bd_rtout % 100) * 10000;
        break;
    }
    case 0x4008426Fu: /* BIOCGSTATS */ {
        struct bpf_stat *st = (struct bpf_stat *)addr;
        st->bs_recv = desc->bd_rcount;
        st->bs_drop = desc->bd_dcount;
        break;
    }
    case 0x80044270u: /* BIOCIMMEDIATE */
        desc->bd_immediate = *(u8 *)addr;
        break;
    case 0x40044271u: /* BIOCVERSION */ {
        struct bpf_version *ver = (struct bpf_version *)addr;
        ver->bv_major = 1;
        ver->bv_minor = 1;
        break;
    }
    case 0x40044274u: /* BIOCGHDRCMPLT */
        *(u32 *)addr = desc->bd_hdrcmplt;
        break;
    case 0x80044275u: /* BIOCSHDRCMPLT */
        desc->bd_hdrcmplt = (*(u32 *)addr != 0) ? 1 : 0;
        break;
    case 0x8004667Eu: /* FIONBIO */
        if (*(u32 *)addr != 0)
            desc->bd_rtout = -1;
        else
            desc->bd_rtout = 0;
        break;
    }
    return err;
}

/* Subroutine bpf_setf - Address 0x00004EE4 */
static s32 bpf_setf(struct bpf_d *desc, struct bpf_program *fp)
{
    struct bpf_insn *fcode;
    struct bpf_insn *old;
    u32 flen;
    u32 size;
    s32 spl;

    old = desc->bd_filter;
    if (fp->bf_insns == NULL) {
        if (fp->bf_len != 0)
            return NET_EINVAL;
        spl = _sce_pspnet_spllock();
        desc->bd_filter = NULL;
        bpf_reset_d(desc);
        _sce_pspnet_splunlock(spl);
        if (old != NULL)
            sceNetFreeInternal(old);
        return 0;
    }
    flen = fp->bf_len;
    if (flen > BPF_MAXINSNS)
        return NET_EINVAL;
    size = flen * sizeof(struct bpf_insn);
    fcode = (struct bpf_insn *)sceNetMallocInternal(size);
    if (fcode == NULL)
        return NET_ENOMEM;
    sceNetBcopy(fp->bf_insns, fcode, size);
    if (bpf_validate(fcode, (s32)flen)) {
        spl = _sce_pspnet_spllock();
        desc->bd_filter = fcode;
        bpf_reset_d(desc);
        _sce_pspnet_splunlock(spl);
        if (old != NULL)
            sceNetFreeInternal(old);
        return 0;
    }
    sceNetFreeInternal(fcode);
    return NET_EINVAL;
}

/* Subroutine bpf_setif - Address 0x00005008 */
static s32 bpf_setif(struct bpf_d *desc, const char *ifr_name)
{
    struct bpf_if *bp;
    s32 spl;
    s32 err;

    for (bp = g_bpfIflist; bp != NULL; bp = bp->bif_next) {
        struct ifnet *ifp = bp->bif_ifp;

        if (ifp == NULL || sceNetStrcmp(ifp->if_xname, ifr_name) != 0)
            continue;
        if (desc->bd_sbuf == NULL) {
            err = bpf_allocbufs(desc);
            if (err != 0)
                return err;
        }
        spl = _sce_pspnet_spllock();
        if (bp != desc->bd_bif) {
            if (desc->bd_bif != NULL)
                bpf_detachd(desc);
            desc->bd_bif = bp;
            desc->bd_next = bp->bif_dlist;
            bp->bif_dlist = desc;
            *bp->bif_driverp = bp;
        }
        bpf_reset_d(desc);
        _sce_pspnet_splunlock(spl);
        return 0;
    }
    return NET_ENXIO;
}

/* Subroutine bpf_ifname - Address 0x0000513C */
static void bpf_ifname(struct ifnet *ifp, struct ifreq *ifr)
{
    sceKernelMemcpy(ifr->ifr_name, ifp->if_xname, 16);
}

/* Subroutine bpf_allocbufs - Address 0x00005168 */
static s32 bpf_allocbufs(struct bpf_d *desc)
{
    desc->bd_fbuf = (u8 *)sceNetMallocInternal(desc->bd_bufsize);
    if (desc->bd_fbuf == NULL)
        return 12;
    desc->bd_sbuf = (u8 *)sceNetMallocInternal(desc->bd_bufsize);
    if (desc->bd_sbuf == NULL) {
        sceNetFreeInternal(desc->bd_fbuf);
        return 12;
    }
    desc->bd_slen = 0;
    desc->bd_hlen = 0;
    return 0;
}

/* Subroutine bpf_detach - Address 0x000051CC */
void bpf_detach(struct ifnet *ifp)
{
    struct bpf_if *bp;
    struct bpf_if **pbp;
    struct bpf_d *desc;
    s32 idx;
    s32 spl;

    for (idx = 0; idx < NBPFILTER; idx++) {
        desc = &g_bpfDtab[idx];
        if (desc != desc->bd_next && desc->bd_bif != NULL && desc->bd_bif->bif_ifp == ifp) {
            spl = _sce_pspnet_spllock();
            bpf_detachd(desc);
            _sce_pspnet_splunlock(spl);
        }
    }
    for (bp = g_bpfIflist, pbp = &g_bpfIflist; bp != NULL; pbp = &bp->bif_next, bp = bp->bif_next) {
        if (bp->bif_ifp == ifp) {
            *pbp = bp->bif_next;
            sceNetFreeInternal(bp);
            break;
        }
    }
}

/* Subroutine bpf_init - Address 0x000052D8 */
void bpf_init(s32 count __attribute__((unused)))
{
    s32 idx;
    g_bpfBufsize = 0x2000;
    g_bpfIflist = NULL;
    for (idx = 0; idx < NBPFILTER; idx++)
        g_bpfDtab[idx].bd_next = &g_bpfDtab[idx];
}

/* Subroutine bpf_open_dev - Address 0x00005318 */
s32 bpf_open_dev(s32 unit)
{
    struct bpf_d *desc;

    if ((u32)unit >= NBPFILTER)
        return NET_ENXIO;
    desc = &g_bpfDtab[unit];
    if (desc != desc->bd_next)
        return NET_EBUSY;
    sceKernelMemset(desc, 0, sizeof(struct bpf_d));
    desc->bd_bufsize = g_bpfBufsize;
    return 0;
}

/* Subroutine bpf_close_dev - Address 0x00005384 */
s32 bpf_close_dev(u32 unit)
{
    struct bpf_d *desc = &g_bpfDtab[unit];
    s32 spl = _sce_pspnet_spllock();
    if (desc->bd_bif != NULL)
        bpf_detachd(desc);
    _sce_pspnet_splunlock(spl);

    if (desc->bd_sbuf != NULL) {
        sceNetFreeInternal(desc->bd_sbuf);
        if (desc->bd_hbuf != NULL)
            sceNetFreeInternal(desc->bd_hbuf);
        if (desc->bd_fbuf != NULL)
            sceNetFreeInternal(desc->bd_fbuf);
    }
    if (desc->bd_filter != NULL)
        sceNetFreeInternal(desc->bd_filter);
    desc->bd_next = desc;
    return 0;
}

/* Subroutine bpf_poll_dev - Address 0x0000547C */
s32 bpf_poll_dev(u32 unit, s32 events, SceNetThread *ti)
{
    struct bpf_d *desc = &g_bpfDtab[unit];
    s32 revents = 0;
    s32 spl = _sce_pspnet_spllock();
    if (events & 0x41) {
        if (desc->bd_hlen != 0 || (desc->bd_immediate && desc->bd_slen != 0))
            revents = events & 0x41;
        else
            _sce_pspnet_selrecord(ti, &desc->bd_sel);
    }
    _sce_pspnet_splunlock(spl);
    return revents;
}

/* Subroutine bpf_mtap - Address 0x0000552C */
void bpf_mtap(void *bp_arg, struct mbuf *mbuf_head)
{
    struct bpf_if *bp = (struct bpf_if *)bp_arg;
    struct mbuf *mbuf = mbuf_head;
    u32 pktlen = 0;
    while (mbuf != NULL) {
        pktlen += mbuf->m_len;
        mbuf = mbuf->m_next;
    }
    s32 spl = _sce_pspnet_spllock();
    struct bpf_d *desc = bp->bif_dlist;
    while (desc != NULL) {
        desc->bd_rcount++;
        u32 slen = bpf_filter(desc->bd_filter, (u8 *)mbuf_head, pktlen, 0);
        if (slen != 0)
            bpf_catchpacket(desc, mbuf_head, pktlen, slen, bpf_mcopy);
        desc = desc->bd_next;
    }
    _sce_pspnet_splunlock(spl);
}

/* Subroutine bpf_attach - Address 0x00005600 */
void bpf_attach(void **bp_ptr, struct ifnet *ifp, u32 dlt, u32 hdrlen)
{
    struct bpf_if *bp = (struct bpf_if *)sceNetMallocInternal(sizeof(struct bpf_if));
    bp->bif_next = g_bpfIflist;
    bp->bif_ifp = ifp;
    g_bpfIflist = bp;
    bp->bif_dlt = dlt;
    bp->bif_dlist = NULL;
    bp->bif_driverp = bp_ptr;
    *(struct bpf_if **)bp_ptr = NULL; /* as a struct bpf_if *, like in NetBSD: this keeps the order of the stores */
    bp->bif_hdrlen = ((hdrlen + 23) & ~3u) - hdrlen;
}

/* Subroutine bpf_mcopy - Address 0x00005680 */
static u8 *bpf_mcopy(u8 *dst, void *src_mbuf, u32 len)
{
    struct mbuf *mbuf = (struct mbuf *)src_mbuf;
    u8 *dp = dst;
    u32 count;

    while (len > 0) {
        count = mbuf->m_len;
        if (count >= len)
            count = len;
        sceKernelMemcpy(dp, mbuf->m_data, count);
        mbuf = mbuf->m_next;
        dp += count;
        len -= count;
    }
    return dst;
}

/* Subroutine bpf_catchpacket - Address 0x00005700 */
static void bpf_catchpacket(struct bpf_d *desc, void *pkt, u32 pktlen, u32 snaplen,
    u8 *(*cpfn)(u8 *dst, void *src, u32 len))
{
    struct bpf_hdr *hdr;
    s32 totlen, curlen;
    s32 hdrlen = desc->bd_bif->bif_hdrlen;
    struct timeval tv;

    if (snaplen >= pktlen)
        snaplen = pktlen;
    totlen = hdrlen + snaplen;
    if (totlen > (s32)desc->bd_bufsize)
        totlen = desc->bd_bufsize;

    curlen = (desc->bd_slen + 3) & ~3u;
    if (curlen + totlen > (s32)desc->bd_bufsize) {
        if (desc->bd_fbuf == NULL) {
            desc->bd_dcount++;
            return;
        }
        desc->bd_hbuf = desc->bd_sbuf;
        desc->bd_hlen = desc->bd_slen;
        desc->bd_sbuf = desc->bd_fbuf;
        desc->bd_slen = 0;
        desc->bd_fbuf = NULL;
        _sce_pspnet_wakeup(desc);
        _sce_pspnet_selwakeup(&desc->bd_sel);
        curlen = 0;
    } else if (desc->bd_immediate) {
        _sce_pspnet_wakeup(desc);
        _sce_pspnet_selwakeup(&desc->bd_sel);
    }
    hdr = (struct bpf_hdr *)(desc->bd_sbuf + curlen);
    _sce_pspnet_microtime(&tv);
    hdr->bh_tstamp = tv;
    hdr->bh_datalen = pktlen;
    hdr->bh_hdrlen = hdrlen;
    cpfn((u8 *)hdr + hdrlen, pkt, (hdr->bh_caplen = totlen - hdrlen));
    desc->bd_slen = curlen + totlen;
}
