/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * Functions called after a delay.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet), checked against and corrected for the 6.60 module.
 */

#include "pspnet_int.h"

static s32 g_calloutSema = -1;
static SceUID g_calloutThid = -1;

/* The callouts whose alarm has expired, and those waiting for their alarm. */
static struct {
    SceNetCallout *head;
    SceNetCallout **tail;
} g_ready;
static struct {
    SceNetCallout *head;
    SceNetCallout **tail;
} g_pending;

static u32 callout_alarm_cb(void *arg);
static s32 callout_thread(SceSize args, void *argp);

/* Subroutine callout_term - Address 0x000038D0 */
void callout_term(void)
{
    s32 intr = sceKernelCpuSuspendIntr();
    while (g_pending.head != NULL) {
        SceNetCallout *co = g_pending.head;
        if (co->c_next != NULL)
            co->c_next->c_prev = co->c_prev;
        else
            g_pending.tail = co->c_prev;
        *co->c_prev = co->c_next;
        co->c_next = NULL;
        co->c_prev = NULL;
        sceKernelCancelAlarm(co->c_alarm);
    }
    sceKernelCpuResumeIntr(intr);

    if (g_calloutThid >= 0) {
        sceKernelTerminateThread(g_calloutThid);
        sceKernelDeleteThread(g_calloutThid);
    }
    g_calloutThid = -1;
    if (g_calloutSema >= 0)
        sceKernelDeleteSema(g_calloutSema);
    g_calloutSema = -1;
}

/* Subroutine _sce_pspnet_callout_reset_usec - Address 0x00003990 */
void _sce_pspnet_callout_reset_usec(SceNetCallout *co, u32 usec, void (*fn)(void *), void *arg)
{
    if (usec == 0)
        usec = 1;
    s32 intr = sceKernelCpuSuspendIntr();
    if (co->c_flags & 2)
        _sce_pspnet_callout_stop(co);
    co->c_flags = 3;
    co->c_arg = arg;
    co->c_func = fn;
    co->c_time = usec;
    co->c_ready_next = NULL;
    co->c_ready_prev = NULL;
    co->c_alarm = sceKernelSetAlarm(usec, callout_alarm_cb, co);
    co->c_prev = g_pending.tail;
    co->c_next = NULL;
    SceNetCallout **prev_tail = g_pending.tail;
    g_pending.tail = &co->c_next;
    *prev_tail = co;
    sceKernelCpuResumeIntr(intr);
}

/* Subroutine _sce_pspnet_callout_stop - Address 0x00003A6C */
void _sce_pspnet_callout_stop(SceNetCallout *co)
{
    s32 intr = sceKernelCpuSuspendIntr();
    if ((co->c_flags & 2) == 0) {
        co->c_flags &= ~1u;
        sceKernelCpuResumeIntr(intr);
        return;
    }

    SceNetCallout *cur = g_pending.head;
    while (cur != NULL && cur != co)
        cur = cur->c_next;

    if (cur != NULL) {
        if (sceKernelCancelAlarm(cur->c_alarm) < 0) {
            sceKernelCpuResumeIntr(intr);
            return;
        }
        cur->c_alarm = 0;
        if (cur->c_next != NULL)
            cur->c_next->c_prev = cur->c_prev;
        else
            g_pending.tail = cur->c_prev;
        *cur->c_prev = cur->c_next;
        cur->c_next = NULL;
        cur->c_prev = NULL;
        co->c_flags &= ~3u;
        co->c_func = NULL;
        co->c_ready_next = NULL;
        co->c_ready_prev = NULL;
        sceKernelCpuResumeIntr(intr);
        return;
    }

    cur = g_ready.head;
    while (cur != NULL && cur != co)
        cur = cur->c_ready_next;
    if (cur != NULL) {
        if (cur->c_ready_next != NULL)
            cur->c_ready_next->c_ready_prev = cur->c_ready_prev;
        else
            g_ready.tail = cur->c_ready_prev;
        *cur->c_ready_prev = cur->c_ready_next;
        co->c_flags &= ~3u;
        co->c_func = NULL;
        co->c_ready_next = NULL;
        co->c_ready_prev = NULL;
    }
    sceKernelCpuResumeIntr(intr);
}

/* Subroutine callout_init - Address 0x00003BB0 */
s32 callout_init(s32 priority, SceUID partition, SceSize stackSize)
{
    SceKernelThreadOptParam opt;
    g_ready.tail = &g_ready.head;
    g_pending.tail = &g_pending.head;
    g_ready.head = NULL;
    g_pending.head = NULL;

    g_calloutSema = sceKernelCreateSema("SceNetCalloutQueue", 0, 0, 1, NULL);
    if (g_calloutSema < 0)
        return g_calloutSema;

    opt.size = sizeof(opt);
    opt.stackMpid = partition;
    g_calloutThid = sceKernelCreateThread("SceNetCallout", callout_thread, priority, stackSize, 0, &opt);
    if (g_calloutThid < 0)
        return g_calloutThid;

    s32 ret = sceKernelStartThread(g_calloutThid, 0, NULL);
    return (ret < 0) ? ret : 0;
}

/* Subroutine _sce_pspnet_callout_init - Address 0x00003C94 */
void _sce_pspnet_callout_init(SceNetCallout *co)
{
    sceKernelMemset(co, 0, sizeof(SceNetCallout));
}

/* Subroutine _sce_pspnet_callout_cleanup - Address 0x00003CB4 */
void _sce_pspnet_callout_cleanup(SceNetCallout *co)
{
    (void)co;
}

/* Subroutine _sce_pspnet_callout_reset - Address 0x00003CBC */
void _sce_pspnet_callout_reset(SceNetCallout *co, u32 ticks, void (*fn)(void *), void *arg)
{
    if (ticks == 0)
        ticks = 1;
    if (ticks <= 0x68DB8u)
        _sce_pspnet_callout_reset_usec(co, ticks * 10000u, fn, arg);
}

/* Subroutine callout_thread - Address 0x00003CFC */
static s32 callout_thread(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    for (;;) {
        sceKernelWaitSema(g_calloutSema, 1, NULL);
        s32 s = _sce_pspnet_spllock();
        for (;;) {
            s32 intr = sceKernelCpuSuspendIntr();
            SceNetCallout *co = g_ready.head;
            if (co == NULL) {
                sceKernelCpuResumeIntr(intr);
                break;
            }
            if (co->c_ready_next != NULL)
                co->c_ready_next->c_ready_prev = co->c_ready_prev;
            else
                g_ready.tail = co->c_ready_prev;
            *co->c_ready_prev = co->c_ready_next;
            void (*fn)(void *) = co->c_func;
            void *arg = co->c_arg;
            co->c_flags &= ~2u;
            co->c_ready_next = NULL;
            co->c_ready_prev = NULL;
            co->c_func = NULL;
            sceKernelCpuResumeIntr(intr);
            fn(arg);
        }
        _sce_pspnet_splunlock(s);
    }
    return 0;
}

/* Subroutine callout_alarm_cb - Address 0x00003DCC */
static u32 callout_alarm_cb(void *arg)
{
    SceNetCallout *co = (SceNetCallout *)arg;
    co->c_ready_next = NULL;
    co->c_ready_prev = g_ready.tail;
    *g_ready.tail = co;
    g_ready.tail = &co->c_ready_next;

    if (co->c_next != NULL)
        co->c_next->c_prev = co->c_prev;
    else
        g_pending.tail = co->c_prev;
    *co->c_prev = co->c_next;
    co->c_next = NULL;
    co->c_prev = NULL;

    sceKernelSignalSema(g_calloutSema, 1);
    return 0;
}
