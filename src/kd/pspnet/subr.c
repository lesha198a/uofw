/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * Small kernel functions of NetBSD: time, uiomove(), hash tables and select().
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet), checked against and corrected for the 6.60 module.
 */

/*	$NetBSD: kern_subr.c,v 1.70.2.2 2001/05/06 15:08:22 he Exp $	*/

/*-
 * Copyright (c) 1997, 1998, 1999 The NetBSD Foundation, Inc.
 * All rights reserved.
 *
 * This code is derived from software contributed to The NetBSD Foundation
 * by Jason R. Thorpe of the Numerical Aerospace Simulation Facility,
 * NASA Ames Research Center, and by Luke Mewburn.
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
 * Copyright (c) 1982, 1986, 1991, 1993
 *	The Regents of the University of California.  All rights reserved.
 * (c) UNIX System Laboratories, Inc.
 * All or some portions of this file are derived from material licensed
 * to the University of California by American Telephone and Telegraph
 * Co. or Unix System Laboratories, Inc. and are reproduced herein with
 * the permission of UNIX System Laboratories, Inc.
 *
 * Copyright (c) 1992, 1993
 *	The Regents of the University of California.  All rights reserved.
 *
 * This software was developed by the Computer Systems Engineering group
 * at Lawrence Berkeley Laboratory under DARPA contract BG 91-66 and
 * contributed to Berkeley.
 *
 * All advertising materials mentioning features or use of this software
 * must display the following acknowledgement:
 *	This product includes software developed by the University of
 *	California, Lawrence Berkeley Laboratory.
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
 *	@(#)kern_subr.c	8.4 (Berkeley) 2/14/95
 */

#include "pspnet_int.h"

u32 g_selwait;

/* Subroutine _sce_pspnet_microtime - Address 0x000045D8 */
u64 _sce_pspnet_microtime(struct timeval *tv)
{
    u64 now = (u64)sceKernelGetSystemTimeWide();
    tv->tv_sec = (u32)(now / 1000000ULL);
    u64 rem = now % 1000000ULL;
    tv->tv_usec = (u32)rem;
    return rem;
}

/* Subroutine _sce_pspnet_uiomove - Address 0x0000464C */
s32 _sce_pspnet_uiomove(void *cp, s32 len, struct uio *uio)
{
    u8 *cursor = (u8 *)cp;
    struct iovec *iov;
    u32 cnt;

    while (len > 0 && uio->uio_resid != 0) {
        iov = uio->uio_iov;
        cnt = iov->iov_len;
        if (cnt == 0) {
            uio->uio_iov++;
            uio->uio_iovcnt--;
            continue;
        }
        if (cnt > (u32)len)
            cnt = len;
        if (uio->uio_rw == UIO_READ)
            sceNetBcopy(cursor, iov->iov_base, cnt);
        else
            sceNetBcopy(iov->iov_base, cursor, cnt);
        iov->iov_base = (u8 *)iov->iov_base + cnt;
        iov->iov_len -= cnt;
        uio->uio_offset += cnt;
        uio->uio_resid -= cnt;
        cursor += cnt;
        len -= cnt;
    }
    return 0;
}

/* Subroutine _sce_pspnet_hashinit - Address 0x00004744 */
void *_sce_pspnet_hashinit(s32 elements, u32 *hashMask)
{
    s32 sz = 1;
    while (sz < elements)
        sz <<= 1;
    u32 *tbl = (u32 *)sceNetMallocInternal((u32)(sz * 4));
    if (tbl == NULL)
        return NULL;
    s32 idx;
    for (idx = 0; idx < sz; idx++)
        tbl[idx] = 0;
    *hashMask = (u32)(sz - 1);
    return tbl;
}

/* Subroutine _sce_pspnet_hashdone - Address 0x000047C4 */
void _sce_pspnet_hashdone(void *tbl)
{
    sceNetFreeInternal(tbl);
}

/* Subroutine _sce_pspnet_selrecord - Address 0x000047E0 */
void _sce_pspnet_selrecord(SceNetThread *ti, SceUID *sel_thid)
{
    *sel_thid = ti->thid;
}

/* Subroutine _sce_pspnet_selwakeup - Address 0x000047EC */
void _sce_pspnet_selwakeup(SceUID *sel_thid)
{
    SceUID thid = *sel_thid;
    if (thid != 0) {
        _sce_pspnet_tiwakeup(thid, &g_selwait);
        *sel_thid = 0;
    }
}

/* Subroutine _sce_pspnet_get_selwait_addr - Address 0x00004830 */
void *_sce_pspnet_get_selwait_addr(void)
{
    return &g_selwait;
}
