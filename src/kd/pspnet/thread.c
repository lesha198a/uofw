/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * The data the network libraries keep for each thread which uses them.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet), checked against and corrected for the 6.60 module.
 */

#include "pspnet_int.h"

static struct {
    SceNetThread *head;
    SceNetThread **tail;
} g_threads;
static SceLwMutex g_threadMutex;
static s32 g_threadsInit = -1;

/* Subroutine _sce_pspnet_thread_enter - Address 0x00002C3C */
SceNetThread *_sce_pspnet_thread_enter(s32 *error)
{
    SceUID thid = sceKernelGetThreadId();
    s32 ret;
    if (thid < 0) {
        *error = thid;
        return NULL;
    }
    ret = sceKernelLockLwMutex(&g_threadMutex, 1, NULL);
    if (ret < 0) {
        *error = ret;
        return NULL;
    }

    SceNetThread *thread = g_threads.head;
    while (thread != NULL && thread->thid != thid)
        thread = thread->next;

    if (thread == NULL) {
        thread = (SceNetThread *)sceNetMallocInternal(sizeof(SceNetThread));
        if (thread == NULL) {
            *error = SCE_NET_ERROR_NO_MEMORY;
            sceKernelUnlockLwMutex(&g_threadMutex, 1);
            return NULL;
        }
        sceKernelMemset(thread, 0, sizeof(SceNetThread));
        thread->next = NULL;
        thread->prev = g_threads.tail;
        thread->thid = thid;
        *g_threads.tail = thread;
        g_threads.tail = &thread->next;

        thread->sema = sceKernelCreateSema(SEMA_NAME_THREAD, 0, 0, 1, NULL);
        if (thread->sema < 0) {
            thread->error = NET_ENOLCK;
            *error = thread->sema;
            sceKernelUnlockLwMutex(&g_threadMutex, 1);
            return NULL;
        }
    }

    thread->error = 0;
    thread->busyCount++;
    *error = 0;
    sceKernelUnlockLwMutex(&g_threadMutex, 1);
    return thread;
}

/* Subroutine sceNetFreeThreadinfo - Address 0x00002DA0 */
s32 sceNetFreeThreadinfo(SceUID thid)
{
    s32 ret = 0;
    if (_sceKernelCheckThreadStack() < 992)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;

    sceKernelLockLwMutex(&g_threadMutex, 1, NULL);
    SceNetThread *thread = g_threads.head;
    while (thread != NULL && thread->thid != thid)
        thread = thread->next;

    if (thread == NULL) {
        ret = SCE_NET_CORE_ERROR_NOT_FOUND;
    } else if (thread->busyCount > 0) {
        ret = SCE_NET_CORE_ERROR_BUSY;
    } else {
        if (thread->next != NULL)
            thread->next->prev = thread->prev;
        else
            g_threads.tail = thread->prev;
        *thread->prev = thread->next;
        _sce_pspnet_callout_cleanup(&thread->callout);
        sceKernelDeleteSema(thread->sema);
        sceNetFreeInternal(thread);
    }

    sceKernelUnlockLwMutex(&g_threadMutex, 1);
    return ret;
}

/* Subroutine threadlist_init - Address 0x00002EAC */
s32 threadlist_init(void)
{
    g_threads.tail = &g_threads.head;
    g_threads.head = NULL;
    s32 ret = sceKernelCreateLwMutex(&g_threadMutex, "SceNetThreadList", 0, 0, NULL);
    if (ret >= 0) {
        g_threadsInit = 0;
        return 0;
    }
    return ret;
}

/* Subroutine _sce_pspnet_get_threadinfo - Address 0x00002F08 */
SceNetThread *_sce_pspnet_get_threadinfo(SceUID thid)
{
    sceKernelLockLwMutex(&g_threadMutex, 1, NULL);
    SceNetThread *thread = g_threads.head;
    while (thread != NULL && thread->thid != thid)
        thread = thread->next;
    sceKernelUnlockLwMutex(&g_threadMutex, 1);
    return thread;
}

/* Subroutine _sce_pspnet_lock_threadinfo - Address 0x00002F88 */
SceNetThread *_sce_pspnet_lock_threadinfo(SceUID thid)
{
    sceKernelLockLwMutex(&g_threadMutex, 1, NULL);
    SceNetThread *thread = g_threads.head;
    while (thread != NULL && thread->thid != thid)
        thread = thread->next;
    if (thread != NULL)
        thread->busyCount++;
    sceKernelUnlockLwMutex(&g_threadMutex, 1);
    return thread;
}

/* Subroutine _sce_pspnet_unlock_threadinfo - Address 0x00003020 */
s32 _sce_pspnet_unlock_threadinfo(SceNetThread *thread)
{
    sceKernelLockLwMutex(&g_threadMutex, 1, NULL);
    thread->busyCount--;
    return sceKernelUnlockLwMutex(&g_threadMutex, 1);
}

/* Subroutine _sce_pspnet_thread_leave - Address 0x00003078 */
s32 _sce_pspnet_thread_leave(SceNetThread *thread, s32 err)
{
    sceKernelLockLwMutex(&g_threadMutex, 1, NULL);
    thread->error = err;
    thread->busyCount--;
    sceKernelUnlockLwMutex(&g_threadMutex, 1);
    return (err == 0) ? 0 : -1;
}

/* Subroutine _sce_pspnet_get_thread_errno - Address 0x000030E8 */
s32 _sce_pspnet_get_thread_errno(void)
{
    SceUID thid = sceKernelGetThreadId();
    sceKernelLockLwMutex(&g_threadMutex, 1, NULL);
    SceNetThread *thread = g_threads.head;
    while (thread != NULL && thread->thid != thid)
        thread = thread->next;
    sceKernelUnlockLwMutex(&g_threadMutex, 1);
    if (thread == NULL)
        return SCE_NET_ERROR_NO_MEMORY;
    return thread->error;
}

/* Subroutine _sce_pspnet_set_thread_errno - Address 0x00003174 */
s32 _sce_pspnet_set_thread_errno(s32 err)
{
    SceUID thid = sceKernelGetThreadId();
    sceKernelLockLwMutex(&g_threadMutex, 1, NULL);
    SceNetThread *thread = g_threads.head;
    while (thread != NULL && thread->thid != thid)
        thread = thread->next;
    sceKernelUnlockLwMutex(&g_threadMutex, 1);
    if (thread == NULL)
        return SCE_NET_ERROR_NO_MEMORY;
    thread->error = err;
    return 0;
}

/* Subroutine _sce_pspnet_thread_busycount - Address 0x00003210 */
s32 _sce_pspnet_thread_busycount(void)
{
    s32 busy = 0;
    sceKernelLockLwMutex(&g_threadMutex, 1, NULL);
    SceNetThread *thread = g_threads.head;
    while (thread != NULL) {
        if (thread->busyCount > 0)
            busy++;
        thread = thread->next;
    }
    sceKernelUnlockLwMutex(&g_threadMutex, 1);
    return (busy == 0) ? 0 : SCE_NET_CORE_ERROR_BUSY;
}

/* Subroutine threadlist_term - Address 0x00003288 */
void threadlist_term(void)
{
    sceKernelLockLwMutex(&g_threadMutex, 1, NULL);
    if (g_threadsInit >= 0) {
        SceNetThread *thread = g_threads.head;
        while (thread != NULL) {
            sceKernelDeleteSema(thread->sema);
            thread = thread->next;
        }
        sceKernelDeleteLwMutex(&g_threadMutex);
    }
    g_threadsInit = -1;
}

/* Subroutine sceNetThreadAbort - Address 0x00003308 */
s32 sceNetThreadAbort(SceUID thid)
{
    s32 err = 0;
    s32 ret = 0;
    if (_sceKernelCheckThreadStack() < 976)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;

    SceNetThread *self = _sce_pspnet_thread_enter(&ret);
    if (self == NULL)
        return ret;

    sceKernelLockLwMutex(&g_threadMutex, 1, NULL);
    SceNetThread *target = g_threads.head;
    while (target != NULL && target->thid != thid)
        target = target->next;
    if (target != NULL)
        target->busyCount++;
    sceKernelUnlockLwMutex(&g_threadMutex, 1);

    if (target != NULL) {
        _sce_pspnet_tabort(target);
        sceKernelLockLwMutex(&g_threadMutex, 1, NULL);
        target->busyCount--;
        sceKernelUnlockLwMutex(&g_threadMutex, 1);
    } else {
        err = NET_ENOENT;
        ret = SCE_NET_CORE_ERROR_NOT_FOUND;
    }

    sceKernelLockLwMutex(&g_threadMutex, 1, NULL);
    self->error = err;
    self->busyCount--;
    sceKernelUnlockLwMutex(&g_threadMutex, 1);
    return ret;
}
