/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * The exported functions of the packet filter.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet), checked against and corrected for the 6.60 module.
 */

#include "pspnet_int.h"

/* Subroutine sceNetBpfPoll - Address 0x00003458 */
s32 sceNetBpfPoll(u32 unit, s32 events, s32 timeout_ms)
{
    s32 err = 0;
    s32 revents = 0;
    s64 start_time = 0;
    SceNetThread *thread = _sce_pspnet_thread_enter(&err);
    if (thread == NULL)
        return -1;

    u32 timeout_us = 0;
    s32 valid = 1;
    if (timeout_ms != -1) {
        if (timeout_ms > 4294967) {
            err = 22;
            valid = 0;
        } else {
            timeout_us = (u32)timeout_ms * 1000u;
        }
    }

    if (valid) {
        u32 rem_us = timeout_us;
        for (;;) {
            s32 s = _sce_pspnet_spllock();
            err = bpf_poll_dev(unit, events, thread);
            if (err != 0) {
                _sce_pspnet_splunlock(s);
                break;
            }
            if (timeout_ms != -1) {
                if (start_time == 0)
                    start_time = sceKernelGetSystemTimeWide();
                s64 now = sceKernelGetSystemTimeWide();
                if ((u64)(now - start_time) >= (u64)timeout_us) {
                    _sce_pspnet_splunlock(s);
                    break;
                }
                rem_us = timeout_us - (u32)(now - start_time);
            }
            err = _sce_pspnet_tsleep_usec(&g_selwait, rem_us);
            _sce_pspnet_splunlock(s);
            if (err != 0)
                break;
        }
    }

    if (err > 0) {
        revents = err;
        err = 0;
    }
    if (_sce_pspnet_thread_leave(thread, err) < 0)
        return -1;
    return revents;
}

/* Subroutine sceNetBpfOpen - Address 0x00003618 */
s32 sceNetBpfOpen(void)
{
    s32 err;
    s32 fd = 0;
    s32 unit = 0;
    SceNetThread *thread = _sce_pspnet_thread_enter(&err);
    if (thread == NULL)
        return -1;

again:
    err = bpf_open_dev(unit);
    if (err == 0) {
        fd = unit;
    } else if (err == NET_EBUSY) {
        unit++;
        goto again;
    }
    return (_sce_pspnet_thread_leave(thread, err) < 0) ? -1 : fd;
}

/* Subroutine sceNetBpfClose - Address 0x000036A0 */
s32 sceNetBpfClose(u32 unit)
{
    s32 err;
    SceNetThread *thread = _sce_pspnet_thread_enter(&err);
    if (thread == NULL)
        return -1;
    err = bpf_close_dev(unit);
    err = _sce_pspnet_thread_leave(thread, err);
    return err;
}

/* Subroutine sceNetBpfRead - Address 0x000036FC */
s32 sceNetBpfRead(u32 unit, void *buf, u32 len)
{
    struct uio uio;
    struct iovec iov;
    s32 err;
    SceNetThread *thread;
    s32 transferred;

    thread = _sce_pspnet_thread_enter(&err);
    if (thread == NULL)
        return -1;

    uio.uio_iov = &iov;
    uio.uio_iovcnt = 1;
    iov.iov_base = buf;
    uio.uio_rw = UIO_READ;
    uio.uio_offset = 0;
    uio.uio_resid = len;
    iov.iov_len = len;

    err = bpf_read_dev(unit, &uio);
    transferred = len - uio.uio_resid;
    return (_sce_pspnet_thread_leave(thread, err) < 0) ? -1 : transferred;
}

/* Subroutine sceNetBpfWrite - Address 0x000037A8 */
s32 sceNetBpfWrite(u32 unit, void *buf, u32 len)
{
    s32 err = 0;
    struct uio uio;
    struct iovec iov;
    SceNetThread *thread = _sce_pspnet_thread_enter(&err);
    if (thread == NULL)
        return -1;

    iov.iov_base = buf;
    iov.iov_len = len;
    uio.uio_iov = &iov;
    uio.uio_iovcnt = 1;
    uio.uio_offset = 0;
    uio.uio_resid = len;
    uio.uio_rw = 1;

    err = bpf_write_dev(unit, &uio);
    s32 transferred = (s32)(len - uio.uio_resid);
    if (_sce_pspnet_thread_leave(thread, err) < 0)
        return -1;
    return transferred;
}

/* Subroutine sceNetBpfIoctl - Address 0x00003854 */
s32 sceNetBpfIoctl(u32 unit, u32 cmd, void *arg)
{
    s32 err;
    SceNetThread *thread = _sce_pspnet_thread_enter(&err);
    if (thread == NULL)
        return -1;
    err = bpf_ioctl_dev(unit, cmd, arg);
    err = _sce_pspnet_thread_leave(thread, err);
    return err;
}
