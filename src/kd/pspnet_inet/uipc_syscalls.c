/*	$NetBSD: uipc_syscalls.c,v 1.52.4.4 2002/12/15 16:03:09 he Exp $	*/

/*
 * Copyright (c) 1982, 1986, 1989, 1990, 1993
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
 *	@(#)uipc_syscalls.c	8.6 (Berkeley) 2/14/95
 */

/*
 * This is NetBSD 1.5's sys/kern/uipc_syscalls.c, with the select(), poll() and ioctl() of sys_generic.c and the
 * sysctl helpers of kern_sysctl.c, as Sony ships them in pspnet_inet.prx 6.60:
 *  - the system calls are the exports of the sceNetInet library. They get the thread information from
 *    _sce_pspnet_thread_enter(), check the stack size first and leave through _sce_pspnet_thread_leave(), which stores
 *    the error number and returns 0 or -1;
 *  - there are no files: sockets have a number from 1 to 255 and are linked in a global list;
 *  - while a thread is in a socket, the socket is linked into the thread information (p_sockets);
 *  - user buffers are used directly: copyin()/copyout() are copies;
 *  - socketpair(), pipe(), signals and the user address checks are gone;
 *  - inet_ntoa() is at the end of this code (from the C library in NetBSD).
 */

#include "inet_int.h"

#include <threadman_kernel.h>
#include <net/psp_net_error.h>
#include <net/pspnet_inet.h>

#include "queue.h"
#include "socket.h"
#include "select.h"
#include "uio.h"
#include "protosw.h"
#include "socketvar.h"
#include "in.h"
#include "ioccom.h"
#include "poll.h"
#include "sysctl.h"

/* Sizes of an fd_set, in bits and in words. Six of them (in and out; read, write, except) are kept on the stack. */
#define FD_SETSIZE      256
#define NFDBITS         32
#define FDS_WORDS       (6 * FD_SETSIZE / NFDBITS)

/* Number of struct iovec kept on the stack, and the highest number accepted. */
#define UIO_SMALLIOV    8
#define IOV_MAX         1024

/* Number of struct pollfd kept on the stack. */
#define SMALL_POLLFDS   32

static void selsocks(struct proc *p, u32 *ibits, s32 nfd, s32 unlink);

/* The events selscan() asks for, for the read, write and except sets. */
static const s32 g_SelectFlags[3] = {
    POLLRDNORM | POLLHUP | POLLERR, POLLOUT | POLLHUP | POLLERR, POLLRDBAND
};

/* Remembers that the thread p is using the socket. */
static inline void so_link(struct socket *so, struct proc *p)
{
    so->so_proc = p;
    so->so_procnext = p->p_sockets;
    p->p_sockets = so;
}

static inline void so_unlink(struct socket *so, struct proc *p)
{
    struct socket *prev = p->p_sockets;

    so->so_proc = NULL;
    if (prev == so) {
        p->p_sockets = prev->so_procnext;
    } else {
        while (prev != NULL && prev->so_procnext != so)
            prev = prev->so_procnext;
        if (prev != NULL)
            prev->so_procnext = so->so_procnext;
    }
}

/* libkern's ffs() */
static inline s32 lowestBit(s32 value)
{
    s32 bit;

    if (value == 0)
        return 0;
    for (bit = 1; !(value & 1); bit++)
        value >>= 1;
    return bit;
}

/* Like selsocks(), for the sockets of an array of struct pollfd. */
static inline void pollsocks(struct proc *p, struct pollfd *fds, s32 nfd, s32 unlink)
{
    struct socket *so;
    s32 i;

    for (i = 0; i < nfd; i++, fds++) {
        so = getsock(fds->fd);
        if (so == NULL)
            continue;
        if (unlink == 0) {
            if (so->so_proc == NULL)
                so_link(so, p);
        } else if (unlink == 1) {
            if (so->so_proc == p)
                so_unlink(so, p);
        }
    }
}

/* Subroutine sys_socket - Address 0x000064D0 */
s32 sys_socket(s32 domain, s32 type, s32 protocol)
{
    struct proc *p;
    struct socket *so;
    s32 error, s, id;

    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    s = _sce_pspnet_spllock();
    id = sonewid();
    if (id < 0) {
        error = EMFILE;
    } else {
        error = socreate(domain, &so, type, protocol);
        if (error == 0)
            so->so_id = id;
    }
    _sce_pspnet_splunlock(s);
    if (_sce_pspnet_thread_leave(p, error) < 0)
        return -1;
    error = so->so_id;
    return error;
}

/* Subroutine sceNetInetBind - Address 0x000065AC */
s32 sceNetInetBind(s32 s, const struct sockaddr *name, socklen_t namelen)
{
    struct proc *p;
    struct socket *so;
    struct mbuf *nam;
    s32 error;

    if (_sceKernelCheckThreadStack() < 0xFD0)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    so = getsock(s);
    if (so == NULL) {
        error = EBADF;
    } else {
        so_link(so, p);
        error = sockargs(&nam, name, namelen, MT_SONAME);
        if (error)
            goto unlink;
        error = sobind(so, nam);
        sceNetMFreem(nam);
unlink:
        so_unlink(so, p);
    }
    error = _sce_pspnet_thread_leave(p, error);
    return error;
}

/* Subroutine sceNetInetAccept - Address 0x000066DC */
s32 sceNetInetAccept(s32 s, struct sockaddr *name, socklen_t *anamelen)
{
    struct proc *p;
    struct socket *so;
    struct socket *aso = NULL;
    struct mbuf *nam;
    u32 namelen = 0;
    s32 error, sl, id;

    if (_sceKernelCheckThreadStack() < 0xFC0)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    if (name != NULL)
        namelen = *anamelen;
    so = getsock(s);
    if (so == NULL) {
        error = EBADF;
        goto out;
    }
    so_link(so, p);
    sl = _sce_pspnet_spllock();
    if (!(so->so_proto->pr_flags & PR_LISTEN)) {
        _sce_pspnet_splunlock(sl);
        error = EOPNOTSUPP;
        goto unlink;
    }
    if ((so->so_options & SO_ACCEPTCONN) == 0) {
        _sce_pspnet_splunlock(sl);
        error = EINVAL;
        goto unlink;
    }
    if ((so->so_state & SS_NBIO) && so->so_qlen == 0) {
        _sce_pspnet_splunlock(sl);
        error = EAGAIN;
        goto unlink;
    }
    while (so->so_qlen == 0 && so->so_error == 0) {
        if (so->so_state & SS_CANTRCVMORE) {
            so->so_error = ECONNABORTED;
            break;
        }
        error = _sce_pspnet_tsleep((char *)&so->so_timeo, 0);
        if (error)
            goto unlock;
    }
    if (so->so_error == 0) {
        id = sonewid();
        if (id < 0) {
            error = EMFILE;
        } else {
            aso = so->so_q.tqh_first;
            if (soqremque(aso, 1) == 0)
                panic();
            nam = sceNetMGet(M_WAIT, MT_SONAME);
            if (nam == NULL) {
                error = ENOMEM;
            } else {
                error = soaccept(aso, nam);
                if (error == 0) {
                    if (name != NULL) {
                        if (namelen > (u32)nam->m_len)
                            namelen = nam->m_len;
                        sceNetBcopy(mtod(nam, void *), name, namelen);
                        *anamelen = namelen;
                    }
                }
                if (error == 0)
                    aso->so_id = id;
                else
                    aso->so_id = -1;
                sceNetMFreem(nam);
            }
        }
    } else {
        error = so->so_error;
        so->so_error = 0;
    }
unlock:
    _sce_pspnet_splunlock(sl);
unlink:
    so_unlink(so, p);
out:
    if (_sce_pspnet_thread_leave(p, error) < 0)
        return -1;
    error = aso->so_id;
    return error;
}

/* Subroutine sceNetInetConnect - Address 0x000069B4 */
s32 sceNetInetConnect(s32 s, const struct sockaddr *name, socklen_t namelen)
{
    struct proc *p;
    struct socket *so;
    struct mbuf *nam;
    s32 error, sl;
    u16 state;

    if (_sceKernelCheckThreadStack() < 0xFD0)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    so = getsock(s);
    if (so == NULL) {
        error = EBADF;
        goto out;
    }
    state = so->so_state;
    so_link(so, p);
    if ((state & (SS_NBIO | SS_ISCONNECTING)) == (SS_NBIO | SS_ISCONNECTING)) {
        error = EALREADY;
        goto unlink;
    }
    error = sockargs(&nam, name, namelen, MT_SONAME);
    if (error)
        goto unlink;
    error = soconnect(so, nam);
    if (error)
        goto bad;
    if ((so->so_state & (SS_NBIO | SS_ISCONNECTING)) == (SS_NBIO | SS_ISCONNECTING)) {
        sceNetMFreem(nam);
        error = EINPROGRESS;
        goto unlink;
    }
    sl = _sce_pspnet_spllock();
    while ((so->so_state & SS_ISCONNECTING) && so->so_error == 0) {
        error = _sce_pspnet_tsleep((char *)&so->so_timeo, 0);
        if (error)
            break;
    }
    if (error == 0) {
        error = so->so_error;
        so->so_error = 0;
    }
    _sce_pspnet_splunlock(sl);
bad:
    so->so_state &= ~SS_ISCONNECTING;
    sceNetMFreem(nam);
unlink:
    so_unlink(so, p);
out:
    error = _sce_pspnet_thread_leave(p, error);
    return error;
}

/* Subroutine sceNetInetSend - Address 0x00006BB4 */
s32 sceNetInetSend(s32 s, const void *buf, SceSize len, s32 flags)
{
    struct proc *p;
    struct msghdr msg;
    struct iovec aiov;
    s32 error, retsize;

    if (_sceKernelCheckThreadStack() < 0xFA0)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    msg.msg_name = NULL;
    msg.msg_namelen = 0;
    msg.msg_iov = &aiov;
    msg.msg_iovlen = 1;
    msg.msg_control = NULL;
    aiov.iov_base = (void *)buf;
    aiov.iov_len = len;
    error = sendit(p, s, &msg, flags, &retsize);
    if (_sce_pspnet_thread_leave(p, error) < 0)
        return -1;
    return retsize;
}

/* Subroutine sceNetInetSendto - Address 0x00006C88 */
s32 sceNetInetSendto(s32 s, const void *buf, SceSize len, s32 flags, const void *to, u32 toLen)
{
    struct proc *p;
    struct msghdr msg;
    struct iovec aiov;
    s32 error, retsize;

    if (_sceKernelCheckThreadStack() < 0xFA0)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    msg.msg_name = (void *)to;
    msg.msg_namelen = toLen;
    msg.msg_iov = &aiov;
    msg.msg_iovlen = 1;
    msg.msg_control = NULL;
    aiov.iov_base = (void *)buf;
    aiov.iov_len = len;
    error = sendit(p, s, &msg, flags, &retsize);
    if (_sce_pspnet_thread_leave(p, error) < 0)
        return -1;
    return retsize;
}

/* Subroutine sceNetInetSendmsg - Address 0x00006D74 */
s32 sceNetInetSendmsg(s32 s, const struct msghdr *umsg, s32 flags)
{
    struct proc *p;
    struct msghdr msg;
    struct iovec aiov[UIO_SMALLIOV], *iov;
    s32 error, retsize;

    if (_sceKernelCheckThreadStack() < 0xF70)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    if (umsg == NULL) {
        error = EINVAL;
        goto out;
    }
    sceKernelMemcpy(&msg, umsg, sizeof(msg));
    iov = aiov;
    if ((u32)msg.msg_iovlen > UIO_SMALLIOV) {
        if ((u32)msg.msg_iovlen > IOV_MAX) {
            error = EMSGSIZE;
            goto out;
        }
        iov = sceNetMallocInternal(sizeof(struct iovec) * msg.msg_iovlen);
        if (iov == NULL) {
            error = ENOMEM;
            goto out;
        }
    }
    if (msg.msg_iovlen != 0)
        sceKernelMemcpy(iov, msg.msg_iov, sizeof(struct iovec) * msg.msg_iovlen);
    msg.msg_iov = iov;
    error = sendit(p, s, &msg, flags, &retsize);
    if (iov != aiov)
        sceNetFreeInternal(iov);
out:
    if (_sce_pspnet_thread_leave(p, error) < 0)
        return -1;
    return retsize;
}

/* Subroutine sendit - Address 0x00006EA4 */
s32 sendit(struct proc *p, s32 s, struct msghdr *mp, s32 flags, s32 *retsize)
{
    struct socket *so;
    struct uio auio;
    struct iovec *iov;
    struct mbuf *to, *control;
    s32 i, len, error;

    so = getsock(s);
    if (so == NULL)
        return EBADF;
    so_link(so, p);
    auio.uio_iov = mp->msg_iov;
    auio.uio_iovcnt = mp->msg_iovlen;
    auio.uio_rw = UIO_WRITE;
    auio.uio_offset = 0;
    auio.uio_resid = 0;
    iov = mp->msg_iov;
    for (i = 0; i < mp->msg_iovlen; i++, iov++) {
        auio.uio_resid += iov->iov_len;
        if ((s32)iov->iov_len < 0 || auio.uio_resid < 0) {
            error = EINVAL;
            goto out;
        }
    }
    if (mp->msg_name) {
        error = sockargs(&to, mp->msg_name, mp->msg_namelen, MT_SONAME);
        if (error)
            goto out;
    } else {
        to = NULL;
    }
    if (mp->msg_control) {
        if (mp->msg_controllen < sizeof(struct cmsghdr)) {
            error = EINVAL;
            goto bad;
        }
        error = sockargs(&control, mp->msg_control, mp->msg_controllen, MT_CONTROL);
        if (error)
            goto bad;
    } else {
        control = NULL;
    }
    len = auio.uio_resid;
    error = (*so->so_send)(so, to, &auio, NULL, control, flags);
    if (error) {
        if (auio.uio_resid != len && (error == EINTR || error == EAGAIN))
            error = 0;
    }
    if (error == 0)
        *retsize = len - auio.uio_resid;
bad:
    if (to)
        sceNetMFreem(to);
out:
    so_unlink(so, p);
    return error;
}

/* Subroutine sceNetInetRecv - Address 0x000070B4 */
s32 sceNetInetRecv(s32 s, void *buf, SceSize len, s32 flags)
{
    struct proc *p;
    struct msghdr msg;
    struct iovec aiov;
    s32 error, retsize;

    if (_sceKernelCheckThreadStack() < 0xFA0)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    msg.msg_name = NULL;
    msg.msg_namelen = 0;
    msg.msg_iov = &aiov;
    msg.msg_iovlen = 1;
    msg.msg_control = NULL;
    aiov.iov_base = buf;
    aiov.iov_len = len;
    msg.msg_flags = flags;
    error = recvit(p, s, &msg, NULL, &retsize);
    if (_sce_pspnet_thread_leave(p, error) < 0)
        return -1;
    return retsize;
}

/* Subroutine sceNetInetRecvfrom - Address 0x0000718C */
s32 sceNetInetRecvfrom(s32 s, void *buf, SceSize len, s32 flags, void *from, u32 *fromLen)
{
    struct proc *p;
    struct msghdr msg;
    struct iovec aiov;
    s32 error, retsize;

    if (_sceKernelCheckThreadStack() < 0xFA0)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    if (fromLen != NULL)
        msg.msg_namelen = *fromLen;
    else
        msg.msg_namelen = 0;
    msg.msg_name = from;
    msg.msg_iov = &aiov;
    msg.msg_iovlen = 1;
    msg.msg_control = NULL;
    aiov.iov_base = buf;
    aiov.iov_len = len;
    msg.msg_flags = flags;
    error = recvit(p, s, &msg, fromLen, &retsize);
    if (_sce_pspnet_thread_leave(p, error) < 0)
        return -1;
    return retsize;
}

/* Subroutine sceNetInetRecvmsg - Address 0x00007288 */
s32 sceNetInetRecvmsg(s32 s, struct msghdr *umsg, s32 flags)
{
    struct proc *p;
    struct msghdr msg;
    struct iovec aiov[UIO_SMALLIOV], *uiov, *iov;
    s32 error, retsize;

    if (_sceKernelCheckThreadStack() < 0xF70)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    if (umsg == NULL) {
        error = EINVAL;
        goto out;
    }
    sceKernelMemcpy(&msg, umsg, sizeof(msg));
    iov = aiov;
    if ((u32)msg.msg_iovlen > UIO_SMALLIOV) {
        if ((u32)msg.msg_iovlen > IOV_MAX) {
            error = EMSGSIZE;
            goto out;
        }
        iov = sceNetMallocInternal(sizeof(struct iovec) * msg.msg_iovlen);
        if (iov == NULL) {
            error = ENOMEM;
            goto out;
        }
    }
    if (msg.msg_iovlen != 0)
        sceKernelMemcpy(iov, msg.msg_iov, sizeof(struct iovec) * msg.msg_iovlen);
    uiov = msg.msg_iov;
    msg.msg_iov = iov;
    msg.msg_flags = flags;
    error = recvit(p, s, &msg, NULL, &retsize);
    if (error == 0) {
        msg.msg_iov = uiov;
        sceKernelMemcpy(umsg, &msg, sizeof(msg));
    }
    if (iov != aiov)
        sceNetFreeInternal(iov);
out:
    if (_sce_pspnet_thread_leave(p, error) < 0)
        return -1;
    return retsize;
}

/* Subroutine recvit - Address 0x000073EC */
s32 recvit(struct proc *p, s32 s, struct msghdr *mp, u32 *namelenp, s32 *retsize)
{
    struct socket *so;
    struct uio auio;
    struct iovec *iov;
    struct mbuf *from = NULL, *control = NULL;
    s32 i, len, error;

    so = getsock(s);
    if (so == NULL)
        return EBADF;
    so_link(so, p);
    auio.uio_iov = mp->msg_iov;
    auio.uio_iovcnt = mp->msg_iovlen;
    auio.uio_rw = UIO_READ;
    auio.uio_offset = 0;
    auio.uio_resid = 0;
    iov = mp->msg_iov;
    for (i = 0; i < mp->msg_iovlen; i++, iov++) {
        auio.uio_resid += iov->iov_len;
        if ((s32)iov->iov_len < 0 || auio.uio_resid < 0) {
            error = EINVAL;
            goto out1;
        }
    }
    len = auio.uio_resid;
    error = (*so->so_receive)(so, &from, &auio, NULL, mp->msg_control ? &control : NULL, &mp->msg_flags);
    if (error) {
        if (auio.uio_resid != len && (error == EINTR || error == EAGAIN))
            error = 0;
    }
    if (error)
        goto out;
    *retsize = len - auio.uio_resid;
    if (mp->msg_name) {
        len = mp->msg_namelen;
        if (len <= 0 || from == NULL) {
            len = 0;
        } else {
            len = imin(from->m_len, len);
            sceNetBcopy(mtod(from, void *), mp->msg_name, len);
        }
        mp->msg_namelen = len;
        /* Only the lowest byte of the length is written. */
        if (namelenp)
            *(u8 *)namelenp = len;
    }
    if (mp->msg_control) {
        len = mp->msg_controllen;
        if (len <= 0 || control == NULL) {
            len = 0;
        } else {
            struct mbuf *m = control;
            char *cp = (char *)mp->msg_control;

            do {
                i = m->m_len;
                if (len < i) {
                    mp->msg_flags |= MSG_CTRUNC;
                    i = len;
                }
                sceNetBcopy(mtod(m, void *), cp, i);
                if (m->m_next != NULL)
                    i = (i + 3) & ~3;
                cp += i;
                len -= i;
                if (len <= 0)
                    break;
                m = m->m_next;
            } while (m != NULL);
            len = cp - (char *)mp->msg_control;
        }
        mp->msg_controllen = len;
    }
out:
    if (from)
        sceNetMFreem(from);
    if (control)
        sceNetMFreem(control);
out1:
    so_unlink(so, p);
    return error;
}

/* Subroutine sceNetInetSetsockopt - Address 0x000076AC */
s32 sceNetInetSetsockopt(s32 s, s32 level, s32 optName, const void *optVal, u32 optLen)
{
    struct proc *p;
    struct socket *so;
    struct mbuf *m = NULL;
    s32 error;

    if (_sceKernelCheckThreadStack() < 0xFD0)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    so = getsock(s);
    if (so == NULL) {
        error = EBADF;
    } else {
        so_link(so, p);
        if (optLen > MLEN) {
            error = EINVAL;
            goto unlink;
        }
        if (optVal != NULL) {
            m = sceNetMGet(M_WAIT, MT_SOOPTS);
            if (m == NULL) {
                error = ENOMEM;
                goto unlink;
            }
            sceNetBcopy(optVal, mtod(m, void *), optLen);
            m->m_len = optLen;
        }
        error = sosetopt(so, level, optName, m);
unlink:
        so_unlink(so, p);
    }
    error = _sce_pspnet_thread_leave(p, error);
    return error;
}

/* Subroutine sceNetInetGetsockopt - Address 0x00007820 */
s32 sceNetInetGetsockopt(s32 s, s32 level, s32 optName, void *optVal, u32 *optLen)
{
    struct proc *p;
    struct socket *so;
    struct mbuf *m = NULL, *m0;
    u32 op, i, valsize;
    s32 error;

    if (_sceKernelCheckThreadStack() < 0xFC0)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    so = getsock(s);
    if (so == NULL) {
        error = EBADF;
        goto out;
    }
    so_link(so, p);
    valsize = 0;
    if (optVal != NULL)
        valsize = *optLen;
    if ((error = sogetopt(so, level, optName, &m)) == 0 && optVal != NULL && valsize && m != NULL) {
        op = 0;
        while (m != NULL && op < valsize) {
            i = min(m->m_len, (valsize - op));
            sceNetBcopy(mtod(m, void *), optVal, i);
            optVal = (u8 *)optVal + i;
            op += i;
            m0 = m;
            MFREE(m0, m);
        }
        if (error == 0)
            *optLen = op;
    }
    if (m != NULL)
        sceNetMFree(m);
    so_unlink(so, p);
out:
    error = _sce_pspnet_thread_leave(p, error);
    return error;
}

/*
 * Get socket name.
 */
/* Subroutine sceNetInetGetsockname - Address 0x00007A6C */
s32 sceNetInetGetsockname(s32 s, struct sockaddr *asa, socklen_t *alen)
{
    struct proc *p;
    struct socket *so;
    struct mbuf *m;
    u32 len;
    s32 error;

    if (_sceKernelCheckThreadStack() < 0xFD0)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    so = getsock(s);
    if (so == NULL) {
        error = EBADF;
        goto out;
    }
    so_link(so, p);
    len = *alen;
    m = sceNetMGetclr(M_WAIT, MT_SONAME);
    if (m == NULL) {
        error = ENOMEM;
        goto unlink;
    }
    error = (*so->so_proto->pr_usrreq)(so, PRU_SOCKADDR, NULL, m, NULL);
    if (error)
        goto bad;
    if (len > (u32)m->m_len)
        len = m->m_len;
    sceNetBcopy(mtod(m, void *), asa, len);
    *alen = len;
bad:
    sceNetMFreem(m);
unlink:
    so_unlink(so, p);
out:
    error = _sce_pspnet_thread_leave(p, error);
    return error;
}

/*
 * Get name of peer for connected socket.
 */
/* Subroutine sceNetInetGetpeername - Address 0x00007BE8 */
s32 sceNetInetGetpeername(s32 s, struct sockaddr *asa, socklen_t *alen)
{
    struct proc *p;
    struct socket *so;
    struct mbuf *m;
    u32 len;
    s32 error;

    if (_sceKernelCheckThreadStack() < 0xFD0)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    so = getsock(s);
    if (so == NULL) {
        error = EBADF;
    } else {
        so_link(so, p);
        if ((so->so_state & (SS_ISCONNECTED | SS_ISCONFIRMING)) == 0) {
            error = ENOTCONN;
            goto unlink;
        }
        len = *alen;
        m = sceNetMGetclr(M_WAIT, MT_SONAME);
        if (m == NULL) {
            error = ENOMEM;
            goto unlink;
        }
        error = (*so->so_proto->pr_usrreq)(so, PRU_PEERADDR, NULL, m, NULL);
        if (error)
            goto bad;
        if (len > (u32)m->m_len)
            len = m->m_len;
        sceNetBcopy(mtod(m, void *), asa, len);
        *alen = len;
bad:
        sceNetMFreem(m);
unlink:
        so_unlink(so, p);
    }
    error = _sce_pspnet_thread_leave(p, error);
    return error;
}

/*
 * XXX In a perfect world, we wouldn't pass around socket control
 * XXX arguments in mbufs, and this could go away.
 */
/* Subroutine sockargs - Address 0x00007D74 */
s32 sockargs(struct mbuf **mp, const void *buf, s32 buflen, s32 type)
{
    struct mbuf *m;

    /*
     * We can't allow socket names > UCHAR_MAX in length, since that
     * will overflow sa_len.
     */
    if (type == MT_SONAME && (u32)buflen > 255)
        return EINVAL;

    /* Allocate an mbuf to hold the arguments. */
    m = sceNetMGet(M_WAIT, type);
    if (m == NULL)
        return ENOMEM;
    if ((u32)buflen > MLEN) {
        /*
         * Won't fit into a regular mbuf, so we allocate just
         * enough external storage to hold the argument.
         */
        m->m_ext.ext_buf = sceNetMallocInternal(buflen);
        if (m->m_ext.ext_buf != NULL) {
            m->m_data = m->m_ext.ext_buf;
            m->m_flags = (m->m_flags | M_EXT) & ~M_CLUSTER;
            m->m_ext.ext_type = m->m_type;
            m->m_ext.ext_size = buflen;
            m->m_ext.ext_free = NULL;
            m->m_ext.ext_arg = NULL;
            m->m_ext.ext_prevref = m;
            m->m_ext.ext_nextref = m;
        }
        if (!(m->m_flags & M_EXT)) {
            sceNetMFree(m);
            return ENOMEM;
        }
    }
    m->m_len = buflen;
    sceNetBcopy(buf, mtod(m, void *), buflen);
    *mp = m;
    if (type == MT_SONAME)
        mtod(m, struct sockaddr *)->sa_len = buflen;
    return 0;
}

/* Subroutine sceNetInetSelect - Address 0x00007E90 */
s32 sceNetInetSelect(s32 nfds, u32 *readfds, u32 *writefds, u32 *exceptfds, struct timeval *tv)
{
    u32 bits[FDS_WORDS];
    struct proc *p;
    s32 error = 0;
    s32 retval = 0;
    u32 usec = 0, left = 0;
    u64 start;
    s32 words, ni, obits, s;

    if (_sceKernelCheckThreadStack() < 0xEF0)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    if (nfds < 0) {
        error = EINVAL;
        goto out;
    }
    if (nfds > FD_SETSIZE)
        nfds = FD_SETSIZE;
    words = (nfds + NFDBITS - 1) / NFDBITS;
    ni = words * sizeof(u32);
    if (readfds != NULL)
        sceNetBcopy(readfds, bits, ni);
    else
        sceKernelMemset(bits, 0, ni);
    if (writefds != NULL)
        sceNetBcopy(writefds, bits + words, ni);
    else
        sceKernelMemset(bits + words, 0, ni);
    obits = words * 2;
    if (exceptfds != NULL)
        sceNetBcopy(exceptfds, bits + obits, ni);
    else
        sceKernelMemset(bits + obits, 0, ni);
    start = 0;
    if (tv != NULL) {
        if ((u32)tv->tv_sec >= 0xFFFFFFFF / 1000000) {
            error = EINVAL;
            goto out;
        }
        usec = tv->tv_sec * 1000000 + tv->tv_usec;
        left = usec;
        if ((u32)tv->tv_usec >= 1000000) {
            error = EINVAL;
            goto out;
        }
    }
    for (;;) {
        sellink(p, bits, nfds);
        s = _sce_pspnet_spllock();
        error = selscan(p, bits, bits + obits + words, nfds, &retval);
        if (error || retval)
            break;
        if (tv != NULL) {
            u64 now;

            if (start == 0)
                start = sceKernelGetSystemTimeWide();
            now = sceKernelGetSystemTimeWide();
            if (now - start >= usec)
                break;
            left = usec - (u32)(now - start);
        }
        error = _sce_pspnet_tsleep_usec(_sce_pspnet_get_selwait_addr(), left);
        _sce_pspnet_splunlock(s);
        if (error)
            goto done;
        selunlink(p, bits, nfds);
    }
    _sce_pspnet_splunlock(s);
done:
    selunlink(p, bits, nfds);
    if (error == EAGAIN)
        error = 0;
    if (error == 0) {
        if (readfds != NULL)
            sceNetBcopy(bits + obits + words, readfds, ni);
        if (writefds != NULL)
            sceNetBcopy(bits + words * 4, writefds, ni);
        if (exceptfds != NULL)
            sceNetBcopy(bits + words * 5, exceptfds, ni);
    }
out:
    if (_sce_pspnet_thread_leave(p, error) < 0)
        return -1;
    return retval;
}

/* Subroutine selscan - Address 0x000081FC */
s32 selscan(struct proc *p, u32 *ibitp, u32 *obitp, s32 nfd, s32 *retval)
{
    struct socket *so;
    s32 msk, i, j, fd;
    u32 ibits, obits;
    s32 n = 0;

    for (msk = 0; msk < 3; msk++) {
        for (i = 0; i < nfd; i += NFDBITS) {
            obits = 0;
            ibits = *ibitp++;
            while ((j = lowestBit(ibits)) && (fd = i + --j) < nfd) {
                ibits &= ~(1 << j);
                so = getsock(fd);
                if (so == NULL)
                    return EBADF;
                if (soo_poll(so, g_SelectFlags[msk], p)) {
                    obits |= 1 << j;
                    n++;
                }
            }
            *obitp++ = obits;
        }
    }
    *retval = n;
    return 0;
}

/* Subroutine sellink - Address 0x00008370 */
void sellink(struct proc *p, u32 *ibits, s32 nfd)
{
    selsocks(p, ibits, nfd, 0);
}

/* Subroutine selunlink - Address 0x0000838C */
void selunlink(struct proc *p, u32 *ibits, s32 nfd)
{
    selsocks(p, ibits, nfd, 1);
}

/* Subroutine sceNetInetPoll - Address 0x000083A8 */
s32 sceNetInetPoll(struct pollfd *fds, nfds_t nfds, s32 timeout)
{
    struct pollfd pfds[SMALL_POLLFDS];
    struct pollfd *buf = pfds;
    struct proc *p;
    s32 error = 0;
    s32 retval = 0;
    u32 usec = 0, left = 0;
    u64 start = 0;
    u32 ni;
    s32 small, s;

    if (_sceKernelCheckThreadStack() < 0xEB0)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    ni = nfds * sizeof(struct pollfd);
    small = ni <= sizeof(pfds);
    if (!small) {
        buf = sceNetMallocInternal(ni);
        if (buf == NULL) {
            error = ENOMEM;
            goto out;
        }
    }
    sceNetBcopy(fds, buf, ni);
    if (timeout != INFTIM) {
        usec = timeout * 1000;
        left = usec;
        if (timeout >= 0x418938) {
            error = EINVAL;
            goto done;
        }
    }
    for (;;) {
        polllink(p, buf, nfds);
        s = _sce_pspnet_spllock();
        error = pollscan(p, buf, nfds, &retval);
        if (error || retval)
            break;
        if (timeout != INFTIM) {
            u64 now;

            if (start == 0)
                start = sceKernelGetSystemTimeWide();
            now = sceKernelGetSystemTimeWide();
            if (now - start >= usec)
                break;
            left = usec - (u32)(now - start);
        }
        error = _sce_pspnet_tsleep_usec(_sce_pspnet_get_selwait_addr(), left);
        _sce_pspnet_splunlock(s);
        if (error)
            goto done;
        pollunlink(p, buf, nfds);
    }
    _sce_pspnet_splunlock(s);
done:
    pollunlink(p, buf, nfds);
    if (error == EAGAIN)
        error = 0;
    if (error == 0)
        sceNetBcopy(buf, fds, ni);
    if (!small)
        sceNetFreeInternal(buf);
out:
    if (_sce_pspnet_thread_leave(p, error) < 0)
        return -1;
    return retval;
}

/* Subroutine pollscan - Address 0x0000863C */
s32 pollscan(struct proc *p, struct pollfd *fds, s32 nfd, s32 *retval)
{
    struct socket *so;
    s32 i;
    s32 n = 0;

    for (i = 0; i < nfd; i++, fds++) {
        so = getsock(fds->fd);
        if (so == NULL) {
            fds->revents = POLLNVAL;
            n++;
        } else {
            fds->revents = soo_poll(so, fds->events | POLLERR | POLLHUP, p);
            if (fds->revents != 0)
                n++;
        }
    }
    *retval = n;
    return 0;
}

/* Subroutine polllink - Address 0x000086EC */
void polllink(struct proc *p, struct pollfd *fds, s32 nfd)
{
    pollsocks(p, fds, nfd, 0);
}

/* Subroutine pollunlink - Address 0x00008764 */
void pollunlink(struct proc *p, struct pollfd *fds, s32 nfd)
{
    pollsocks(p, fds, nfd, 1);
}

/*
 * Ioctl on a socket.
 */
/* Subroutine _sce_pspnet_ioctl_wait - Address 0x00008848 */
s32 _sce_pspnet_ioctl_wait(s32 s, u32 com, void *arg)
{
    u32 stkbuf[128 / sizeof(u32)];
    struct proc *p;
    struct socket *so;
    void *data = stkbuf;
    void *memp = NULL;
    u32 size;
    s32 error = 0;

    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    so = getsock(s);
    if (so == NULL) {
        error = EBADF;
        goto out;
    }
    so_link(so, p);
    size = IOCPARM_LEN(com);
    if (size > sizeof(stkbuf)) {
        memp = sceNetMallocInternal(size);
        data = memp;
        if (data == NULL) {
            error = ENOMEM;
            goto unlink;
        }
    }
    if (com & IOC_IN) {
        if (size)
            sceNetBcopy(arg, data, size);
        else
            *(void **)data = arg;
    } else if ((com & IOC_OUT) && size) {
        sceKernelMemset(data, 0, size);
    } else if (com & IOC_VOID) {
        *(void **)data = arg;
    }
    error = soo_ioctl(so, com, data);
    if (error == 0 && (com & IOC_OUT) && size)
        sceNetBcopy(data, arg, size);
    if (memp != NULL)
        sceNetFreeInternal(memp);
unlink:
    so_unlink(so, p);
out:
    error = _sce_pspnet_thread_leave(p, error);
    return error;
}

/*
 * sysctl(), only for the CTL_NET names.
 */
/* Subroutine _sce_pspnet_sysctl - Address 0x00008A28 */
s32 _sce_pspnet_sysctl(const s32 *name, u32 namelen, void *oldp, u32 *oldlenp, void *newp, u32 newlen)
{
    s32 mib[CTL_MAXNAME];
    u32 oldlen = 0;
    u32 *lenp;
    s32 (*fn)(s32 *, u32, void *, u32 *, void *, u32);
    struct proc *p;
    s32 error;

    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    if (namelen - 2 >= CTL_MAXNAME - 1) {
        error = EINVAL;
        goto out;
    }
    sceNetBcopy(name, mib, namelen * sizeof(s32));
    switch (mib[0]) {
    case CTL_NET:
        fn = net_sysctl;
        break;
    default:
        error = EOPNOTSUPP;
        goto out;
    }
    lenp = NULL;
    if (oldlenp != NULL) {
        sceNetBcopy(oldlenp, &oldlen, sizeof(oldlen));
        lenp = &oldlen;
    }
    error = (*fn)(mib + 1, namelen - 1, oldp, lenp, newp, newlen);
    if (error)
        goto out;
    if (oldlenp != NULL)
        sceNetBcopy(&oldlen, oldlenp, sizeof(oldlen));
out:
    return _sce_pspnet_thread_leave(p, error);
}

/* Subroutine sceNetInetSocket - Address 0x00008B44 */
s32 sceNetInetSocket(s32 domain, s32 type, s32 protocol)
{
    if (_sceKernelCheckThreadStack() < 0xFD0)
        return -1;
    return sys_socket(domain, type, protocol);
}

/* Subroutine sceNetInetListen - Address 0x00008BA8 */
s32 sceNetInetListen(s32 s, s32 backlog)
{
    struct proc *p;
    struct socket *so;
    s32 error;

    if (_sceKernelCheckThreadStack() < 0xFE0)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    so = getsock(s);
    if (so == NULL) {
        error = EBADF;
    } else {
        so_link(so, p);
        error = solisten(so, backlog);
        so_unlink(so, p);
    }
    error = _sce_pspnet_thread_leave(p, error);
    return error;
}

/* Subroutine sceNetInetShutdown - Address 0x00008CA4 */
s32 sceNetInetShutdown(s32 s, s32 how)
{
    struct proc *p;
    struct socket *so;
    s32 error;

    if (_sceKernelCheckThreadStack() < 0xFE0)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    so = getsock(s);
    if (so == NULL) {
        error = EBADF;
    } else {
        so_link(so, p);
        error = soshutdown(so, how);
        so_unlink(so, p);
    }
    error = _sce_pspnet_thread_leave(p, error);
    return error;
}

/* close() for the other files of the module (no stack check). */
/* Subroutine sys_close - Address 0x00008DA0 */
s32 sys_close(s32 s)
{
    struct proc *p;
    struct socket *so;
    s32 error;

    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    so = getsock(s);
    if (so == NULL)
        error = EBADF;
    else
        error = soclose(so);
    error = _sce_pspnet_thread_leave(p, error);
    return error;
}

/* Subroutine sceNetInetClose - Address 0x00008E14 */
s32 sceNetInetClose(s32 s)
{
    struct proc *p;
    struct socket *so;
    s32 error;
    s32 ret;

    if (_sceKernelCheckThreadStack() < 0xFE0)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    ret = -1;
    if (p != NULL) {
        so = getsock(s);
        if (so == NULL)
            error = EBADF;
        else
            error = soclose(so);
        ret = error = _sce_pspnet_thread_leave(p, error);
    }
    return ret;
}

/* Subroutine sceNetInetCloseWithRST - Address 0x00008EA4 */
s32 sceNetInetCloseWithRST(s32 s)
{
    struct proc *p;
    struct socket *so;
    s32 error;

    if (_sceKernelCheckThreadStack() < 0xFE0)
        return -1;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    so = getsock(s);
    if (so == NULL) {
        error = EBADF;
    } else {
        soabort(so);
        error = soclose(so);
    }
    error = _sce_pspnet_thread_leave(p, error);
    return error;
}

/* Subroutine sceNetInetSocketAbort - Address 0x00008F40 */
s32 sceNetInetSocketAbort(s32 s)
{
    struct proc *p;
    struct socket *so;
    s32 error = 0;
    s32 sl;

    if (_sceKernelCheckThreadStack() < 0xFE0)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return -1;
    sl = _sce_pspnet_spllock();
    so = getsock(s);
    if (so == NULL)
        error = EBADF;
    else
        _sce_pspnet_inet_sabort(so);
    _sce_pspnet_splunlock(sl);
    error = _sce_pspnet_thread_leave(p, error);
    return error;
}

/*
 * Adds the sockets of the fd_sets ibits to the thread's list (unlink 0), or removes them again (unlink 1).
 */
/* Subroutine selsocks - Address 0x00008FF0 */
static void selsocks(struct proc *p, u32 *ibits, s32 nfd, s32 unlink)
{
    struct socket *so, *prev;
    s32 msk, i, j, fd;
    u32 bits;

    for (msk = 0; msk < 3; msk++) {
        for (i = 0; i < nfd; i += NFDBITS) {
            bits = *ibits++;
            while ((j = lowestBit(bits)) && (fd = i + --j) < nfd) {
                bits &= ~(1 << j);
                so = getsock(fd);
                if (so == NULL)
                    continue;
                if (unlink == 0) {
                    if (so->so_proc == NULL) {
                        /* so_link(), with the stores in the order of the original. */
                        struct socket *next = p->p_sockets;

                        so->so_proc = p;
                        p->p_sockets = so;
                        so->so_procnext = next;
                    }
                } else if (unlink == 1) {
                    if (so->so_proc == p) {
                        /* so_unlink() written out: the original has the search loop in another shape here. */
                        prev = p->p_sockets;
                        so->so_proc = NULL;
                        if (prev == so) {
                            p->p_sockets = prev->so_procnext;
                        } else {
                            for (;;) {
                                if (prev == NULL)
                                    break;
                                if (prev->so_procnext != so) {
                                    prev = prev->so_procnext;
                                    continue;
                                }
                                prev->so_procnext = so->so_procnext;
                                break;
                            }
                        }
                    }
                }
            }
        }
    }
}

/*
 * Validate that the argument of an int sysctl has the right size, and copy it.
 */
/* Subroutine sysctl_int - Address 0x00009160 */
s32 sysctl_int(void *oldp, u32 *oldlenp, void *newp, u32 newlen, s32 *valp)
{
    _Bool write = newp != NULL;
    _Bool badLen = newlen != sizeof(s32);

    if (write & badLen)
        return EINVAL;
    if (oldlenp) {
        if (oldp == NULL) {
            *oldlenp = sizeof(s32);
        } else {
            if (*oldlenp < sizeof(s32))
                return ENOMEM;
            *oldlenp = sizeof(s32);
            sceNetBcopy(valp, oldp, sizeof(s32));
        }
    }
    if (write & 1) /* "& 1" as in the original */
        sceNetBcopy(newp, valp, sizeof(s32));
    return 0;
}

/*
 * As above, but read-only.
 */
/* Subroutine sysctl_rdint - Address 0x0000921C */
s32 sysctl_rdint(void *oldp, u32 *oldlenp, void *newp, s32 val)
{
    if (newp)
        return EPERM;
    if (oldlenp) {
        if (oldp == NULL) {
            *oldlenp = sizeof(s32);
        } else {
            if (*oldlenp < sizeof(s32))
                return ENOMEM;
            *oldlenp = sizeof(s32);
            sceNetBcopy(&val, oldp, sizeof(s32));
        }
    }
    return 0;
}

/*
 * As above, but for a structure.
 */
/* Subroutine sysctl_rdstruct - Address 0x0000928C */
s32 sysctl_rdstruct(void *oldp, u32 *oldlenp, void *newp, void *sp, s32 len)
{
    if (newp)
        return EPERM;
    if (oldlenp) {
        if (oldp == NULL) {
            *oldlenp = len;
        } else {
            if (*oldlenp < (u32)len)
                return ENOMEM;
            *oldlenp = len;
            sceNetBcopy(sp, oldp, len);
        }
    }
    return 0;
}

/*
 * The dotted notation of an address, built from the end of a static buffer.
 */
/* Subroutine inet_ntoa - Address 0x000092F0 */
char *inet_ntoa(u32 ina)
{
    static char buf[16];
    char *cp;
    u32 octet;
    s32 i;

    cp = buf + sizeof(buf);
    *--cp = '\0';
    ina = ntohl(ina);
    i = 4;
    do {
        octet = ina & 0xFF;
        *--cp = octet % 10 + '0';
        octet /= 10;
        if (octet != 0) {
            *--cp = octet % 10 + '0';
            octet /= 10;
            if (octet != 0)
                *--cp = octet + '0';
        }
        *--cp = '.';
        ina >>= 8;
    } while (--i > 0);
    return cp + 1;
}
