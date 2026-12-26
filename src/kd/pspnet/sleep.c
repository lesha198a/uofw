/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * tsleep()/wakeup() of NetBSD and the lock which replaces its interrupt levels.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet), checked against and corrected for the 6.60 module.
 */

/*	$NetBSD: kern_synch.c,v 1.78.2.5 2000/09/26 02:07:17 enami Exp $	*/

/*-
 * Copyright (c) 1999, 2000 The NetBSD Foundation, Inc.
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

/*-
 * Copyright (c) 1982, 1986, 1990, 1991, 1993
 *	The Regents of the University of California.  All rights reserved.
 * (c) UNIX System Laboratories, Inc.
 * All or some portions of this file are derived from material licensed
 * to the University of California by American Telephone and Telegraph
 * Co. or Unix System Laboratories, Inc. and are reproduced herein with
 * the permission of UNIX System Laboratories, Inc.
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
 *	@(#)kern_synch.c	8.9 (Berkeley) 5/19/95
 */

#include "pspnet_int.h"

/* The sleep queue: threads by the channel they wait on. */
#define SLPQUE_SIZE         128
#define SLPQUE(ident)       (&g_slpque[((u32)(ident) >> 8) & (SLPQUE_SIZE - 1)])

struct slpque {
    SceNetThread *head;
    SceNetThread **tail;
};

static void slp_timeout_cb(void *arg);

static struct slpque g_slpque[SLPQUE_SIZE];
static SceLwMutex g_slpqueMutex;
static s32 g_slpqueInit = -1;

/* The hooks of pspnet_inet and pspnet_adhoc. */
static s32 g_inetSchedHooked;
static s32 g_adhocSchedHooked;
static void (*g_inetEnter)(SceNetThread *thread);
static void (*g_inetAbort)(void *sock);
static void (*g_adhocAbort)(void *sock, s32 flag);

static SceLwMutex g_splMutex;
static s32 g_splInit = -1;

/* Subroutine _sce_pspnet_tsleep_usec - Address 0x00003E48 */
s32 _sce_pspnet_tsleep_usec(void *ident, u32 usec)
{
    s32 ret = 0;
    SceUID thid = sceKernelGetThreadId();
    SceNetThread *thread = _sce_pspnet_get_threadinfo(thid);

    sceKernelLockLwMutex(&g_slpqueMutex, 1, NULL);
    if (g_inetSchedHooked > 0)
        g_inetEnter(thread);

    if (thread->slpFlags & SLP_ABORTED) {
        thread->slpFlags &= ~SLP_ABORTED;
        ret = NET_EINTR;
    } else {
        struct slpque *bucket = SLPQUE(ident);
        thread->slpNext = NULL;
        thread->slpPrev = bucket->tail;
        thread->wchan = ident;
        *bucket->tail = thread;
        bucket->tail = &thread->slpNext;
        sceKernelUnlockLwMutex(&g_slpqueMutex, 1);

        if (usec != 0)
            _sce_pspnet_callout_reset_usec(&thread->callout, usec, slp_timeout_cb, thread);

        s32 hadSpl = (_sce_pspnet_splunlock(1) >= 0);
        sceKernelWaitSema(thread->sema, 1, NULL);
        if (hadSpl)
            _sce_pspnet_spllock();
        if (usec != 0)
            _sce_pspnet_callout_stop(&thread->callout);

        sceKernelLockLwMutex(&g_slpqueMutex, 1, NULL);
        if (thread->slpNext != NULL)
            thread->slpNext->slpPrev = thread->slpPrev;
        else
            bucket->tail = thread->slpPrev;
        *thread->slpPrev = thread->slpNext;
        thread->slpNext = NULL;
        thread->slpPrev = NULL;

        if (thread->slpFlags & SLP_TIMEDOUT) {
            thread->slpFlags &= ~SLP_TIMEDOUT;
            ret = NET_EWOULDBLOCK;
        } else if (thread->slpFlags & SLP_ABORTED) {
            thread->slpFlags &= ~SLP_ABORTED;
            ret = NET_EINTR;
        }
    }

    sceKernelUnlockLwMutex(&g_slpqueMutex, 1);
    return ret;
}

/* Subroutine slpque_init - Address 0x00004034 */
s32 slpque_init(void)
{
    s32 i;
    for (i = 0; i < SLPQUE_SIZE; i++) {
        g_slpque[i].head = NULL;
        g_slpque[i].tail = &g_slpque[i].head;
    }
    g_slpqueInit = sceKernelCreateLwMutex(&g_slpqueMutex, "SceNetSlpque", 0, 0, NULL);
    return (g_slpqueInit < 0) ? g_slpqueInit : 0;
}

/* Subroutine slpque_term - Address 0x0000409C */
void slpque_term(void)
{
    if (g_slpqueInit >= 0)
        sceKernelDeleteLwMutex(&g_slpqueMutex);
    g_slpqueInit = -1;
}

/* Subroutine slp_timeout_cb - Address 0x00004120 */
static void slp_timeout_cb(void *arg)
{
    SceNetThread *thread = (SceNetThread *)arg;
    sceKernelLockLwMutex(&g_slpqueMutex, 1, NULL);
    if (thread->wchan != NULL) {
        thread->wchan = NULL;
        thread->slpFlags |= SLP_TIMEDOUT;
        sceKernelSignalSema(thread->sema, 1);
    }
    sceKernelUnlockLwMutex(&g_slpqueMutex, 1);
}

/* Subroutine _sce_pspnet_tsleep - Address 0x000040DC */
s32 _sce_pspnet_tsleep(void *ident, u32 timo)
{
    if (timo > 0xFFFFFFFFu / 10000)
        return NET_EINVAL;
    return _sce_pspnet_tsleep_usec(ident, timo * 10000);
}

/* Subroutine _sce_pspnet_wakeup - Address 0x00004198 */
s32 _sce_pspnet_wakeup(void *ident)
{
    sceKernelLockLwMutex(&g_slpqueMutex, 1, NULL);
    SceNetThread *thread = SLPQUE(ident)->head;
    while (thread != NULL) {
        if (thread->wchan == ident) {
            thread->wchan = NULL;
            sceKernelSignalSema(thread->sema, 1);
        }
        thread = thread->slpNext;
    }
    return sceKernelUnlockLwMutex(&g_slpqueMutex, 1);
}

/* Subroutine _sce_pspnet_tiwakeup - Address 0x00004238 */
s32 _sce_pspnet_tiwakeup(SceUID thid, void *ident)
{
    sceKernelLockLwMutex(&g_slpqueMutex, 1, NULL);
    SceNetThread *thread = SLPQUE(ident)->head;
    while (thread != NULL) {
        if ((thid < 0 || thread->thid == thid) && thread->wchan == ident) {
            thread->wchan = NULL;
            sceKernelSignalSema(thread->sema, 1);
        }
        thread = thread->slpNext;
    }
    return sceKernelUnlockLwMutex(&g_slpqueMutex, 1);
}

/* Subroutine _sce_pspnet_tabort - Address 0x000042F0 */
s32 _sce_pspnet_tabort(SceNetThread *thread)
{
    sceKernelLockLwMutex(&g_slpqueMutex, 1, NULL);
    thread->slpFlags |= SLP_ABORTED;
    if (thread->wchan != NULL) {
        thread->wchan = NULL;
        sceKernelSignalSema(thread->sema, 1);
    }
    return sceKernelUnlockLwMutex(&g_slpqueMutex, 1);
}

/* Subroutine _sce_pspnet_adhoc_sabort - Address 0x00004368 */
s32 _sce_pspnet_adhoc_sabort(void *sock, s32 flag)
{
    sceKernelLockLwMutex(&g_slpqueMutex, 1, NULL);
    if (g_adhocSchedHooked > 0)
        g_adhocAbort(sock, flag);
    return sceKernelUnlockLwMutex(&g_slpqueMutex, 1);
}

/* Subroutine _sce_pspnet_inet_sabort - Address 0x000043E4 */
s32 _sce_pspnet_inet_sabort(void *sock)
{
    sceKernelLockLwMutex(&g_slpqueMutex, 1, NULL);
    if (g_inetSchedHooked > 0)
        g_inetAbort(sock);
    return sceKernelUnlockLwMutex(&g_slpqueMutex, 1);
}

/* Subroutine _sce_pspnet_start_of_adhoc_module_in_sched - Address 0x00004450 */
s32 _sce_pspnet_start_of_adhoc_module_in_sched(void (*abort)(void *sock, s32 flag))
{
    g_adhocAbort = abort;
    g_adhocSchedHooked = 1;
    return 0;
}

/* Subroutine _sce_pspnet_stop_of_adhoc_module_in_sched - Address 0x0000446C */
s32 _sce_pspnet_stop_of_adhoc_module_in_sched(void)
{
    g_adhocSchedHooked = 0;
    g_adhocAbort = NULL;
    return 0;
}

/* Subroutine _sce_pspnet_start_of_inet_module_in_sched - Address 0x00004484 */
s32 _sce_pspnet_start_of_inet_module_in_sched(void (*enter)(SceNetThread *thread), void (*abort)(void *sock))
{
    g_inetEnter = enter;
    g_inetAbort = abort;
    g_inetSchedHooked = 1;
    return 0;
}

/* Subroutine _sce_pspnet_stop_of_inet_module_in_sched - Address 0x000044A8 */
s32 _sce_pspnet_stop_of_inet_module_in_sched(void)
{
    g_inetSchedHooked = 0;
    g_inetEnter = NULL;
    g_inetAbort = NULL;
    return 0;
}

/* Subroutine spl_init - Address 0x000044C8 */
s32 spl_init(void)
{
    g_splInit = sceKernelCreateLwMutex(&g_splMutex, "SceNetSpl", SCE_KERNEL_LWMUTEX_RECURSIVE, 0, NULL);
    return (g_splInit < 0) ? g_splInit : 0;
}

/* Subroutine spl_term - Address 0x00004510 */
void spl_term(void)
{
    if (g_splInit >= 0)
        sceKernelDeleteLwMutex(&g_splMutex);
    g_splInit = -1;
}

/* Subroutine _sce_pspnet_spllock - Address 0x00004550 */
s32 _sce_pspnet_spllock(void)
{
    u32 ret = (u32)sceKernelLockLwMutex(&g_splMutex, 1, NULL);
    if (((ret >> 31) & (ret != SCE_ERROR_KERNEL_LWMUTEX_LOCK_OVERFLOW)) != 0)
        return (s32)ret;
    return 1;
}

/* Subroutine _sce_pspnet_splunlock - Address 0x0000459C */
s32 _sce_pspnet_splunlock(s32 s)
{
    if (s > 0)
        return sceKernelUnlockLwMutex(&g_splMutex, 1);
    return s;
}
