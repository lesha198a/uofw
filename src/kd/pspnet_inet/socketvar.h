/*	$NetBSD: socketvar.h,v 1.40.4.1 2000/12/15 00:09:27 he Exp $	*/

/*-
 * Copyright (c) 1982, 1986, 1990, 1993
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
 *	@(#)socketvar.h	8.3 (Berkeley) 2/19/95
 */

/* struct socket of NetBSD 1.5's sys/sys/socketvar.h, with Sony's changes. Only the start is known so far. */

#ifndef INET_SOCKETVAR_H
#define INET_SOCKETVAR_H

#include <common/types.h>

#include "queue.h"
#include "select.h"

struct mbuf;
struct msghdr;
struct proc;
struct protosw;
struct sockaddr;
struct uio;

TAILQ_HEAD(soqhead, socket);

/* Socket state bits. */
#define SS_NOFDREF              0x001 /* no file table ref any more */
#define SS_ISCONNECTED          0x002 /* socket connected to a peer */
#define SS_ISCONNECTING         0x004 /* in process of connecting to peer */
#define SS_ISDISCONNECTING      0x008 /* in process of disconnecting */
#define SS_CANTSENDMORE         0x010 /* can't send more data to peer */
#define SS_CANTRCVMORE          0x020 /* can't receive more data from peer */
#define SS_RCVATMARK            0x040 /* at mark on input */

/* uipc_socket.c */
void sofree(struct socket *so);



/*
 * Kernel structure per socket.
 * Contains send and receive buffer queues,
 * handle on protocol and pointer to protocol
 * private data and error information.
 */
struct socket {
    s16 so_type; /* generic type, see socket.h */
    s16 so_options; /* from socket call, see socket.h */
    s32 so_linger; /* time to linger while closing */
    u16 so_state; /* internal state flags SS_*, below */
    void *so_pcb; /* protocol control block */
    struct protosw *so_proto; /* protocol handle */
    /*
     * Variables for connection queueing.
     * Socket where accepts occur is so_head in all subsidiary sockets.
     * If so_head is 0, socket is not related to an accept.
     * For head socket so_q0 queues partially completed connections,
     * while so_q is a queue of connections ready to be accepted.
     * If a connection is aborted and it has so_head set, then
     * it has to be pulled out of either so_q0 or so_q.
     * We allow connections to queue up based on current queue lengths
     * and limit on number of queued connections for this socket.
     */
    struct socket *so_head; /* back pointer to accept socket */
    struct soqhead *so_onq; /* queue (q or q0) that we're on */
    struct soqhead so_q0; /* queue of partial connections */
    struct soqhead so_q; /* queue of incoming connections */
    TAILQ_ENTRY(socket) so_qe; /* our queue entry (q or q0) */
    s16 so_q0len; /* partials on so_q0 */
    s16 so_qlen; /* number of connections on so_q */
    s16 so_qlimit; /* max number queued connections */
    s16 so_timeo; /* connection timeout */
    u16 so_error; /* error affecting connection */
    u32 so_oobmark; /* chars to oob mark */
    /*
     * Variables for socket buffering.
     */
    struct sockbuf {
        /* u_long as in NetBSD: with other types sballoc() loads in another order than the original. */
        unsigned long sb_cc; /* actual chars in buffer */
        unsigned long sb_hiwat; /* max actual char count */
        unsigned long sb_mbcnt; /* chars of mbufs used */
        unsigned long sb_mbmax; /* max chars of mbufs to use */
        s32 sb_lowat; /* low water mark */
        struct mbuf *sb_mb; /* the mbuf chain */
        struct selinfo sb_sel; /* process selecting read/write */
        s16 sb_flags; /* flags, see below */
        s32 sb_timeo; /* timeout for read/write */
    } so_rcv, so_snd;

#define SB_MAX (256 * 1024) /* default for max chars in sockbuf */

#define SB_LOCK 0x01 /* lock on data queue */
#define SB_WANT 0x02 /* someone is waiting to lock */
#define SB_WAIT 0x04 /* someone is waiting for data/space */
#define SB_SEL 0x08 /* someone is selecting */
#define SB_ASYNC 0x10 /* ASYNC I/O, need signals */
#define SB_UPCALL 0x20 /* someone wants an upcall */
#define SB_NOINTR 0x40 /* operations not interruptible */

    void *so_internal; /* Space for svr4 stream data */
    void (*so_upcall)(struct socket *so, char *arg, s32 waitf);
    char *so_upcallarg; /* Arg for above */
    s32 (*so_send)(
        struct socket *so, struct mbuf *addr, struct uio *uio, struct mbuf *top, struct mbuf *control, s32 flags);
    s32 (*so_receive)(struct socket *so, struct mbuf **paddr, struct uio *uio, struct mbuf **mp0,
        struct mbuf **controlp, s32 *flagsp);
    /* The rest is not in NetBSD. */
    s32 so_id; /* 168: the socket number of the user, -1: none */
    TAILQ_ENTRY(socket) so_list; /* 172: entry in the list of all sockets */
    struct proc *so_proc; /* 180: the thread in sendit() or recvit() */
    struct socket *so_procnext; /* 184: next socket this thread is in */
};

#define SS_ISDISCONNECTED 0x800 /* socket disconnected from peer */
#define SS_NBIO 0x080 /* non-blocking ops */
#define SS_ASYNC 0x100 /* async i/o notify */
#define SS_ISCONFIRMING 0x200 /* deciding to accept connection req */

#define SS_MORETOCOME \
    0x400 /* hint from sosend to lower layer;

					   more data coming */

/*
 * Macros for sockets and socket buffering.
 */

/*
 * Do we need to notify the other side when I/O is possible?
 */
#define sb_notify(sb) (((sb)->sb_flags & (SB_WAIT | SB_SEL | SB_ASYNC | SB_UPCALL)) != 0)

/*
 * How much space is there in a socket buffer (so->so_snd or so->so_rcv)?
 * This is problematical if the fields are unsigned, as the space might
 * still be negative (cc > hiwat or mbcnt > mbmax).  Should detect
 * overflow and return 0.  Should use "lmin" but it doesn't exist now.
 */
#define sbspace(sb) ((s32)imin((s32)((sb)->sb_hiwat - (sb)->sb_cc), (s32)((sb)->sb_mbmax - (sb)->sb_mbcnt)))

/* do we have to send all at once on a socket? */
#define sosendallatonce(so) ((so)->so_proto->pr_flags & PR_ATOMIC)

/* can we read something from so? */
#define soreadable(so)                                                                                 \
    ((so)->so_rcv.sb_cc >= (u32)(so)->so_rcv.sb_lowat || ((so)->so_state & SS_CANTRCVMORE) || (so)->so_qlen \
        || (so)->so_error)

/* can we write something to so? */
#define sowriteable(so)                                                                               \
    ((sbspace(&(so)->so_snd) >= (so)->so_snd.sb_lowat                                                 \
         && (((so)->so_state & SS_ISCONNECTED) || ((so)->so_proto->pr_flags & PR_CONNREQUIRED) == 0)) \
        || ((so)->so_state & SS_CANTSENDMORE) || (so)->so_error)

/* adjust counters in sb reflecting allocation of m */
#define sballoc(sb, m)                             \
    {                                              \
        (sb)->sb_cc += (m)->m_len;                 \
        (sb)->sb_mbcnt += MSIZE;                   \
        if ((m)->m_flags & M_EXT)                  \
            (sb)->sb_mbcnt += (m)->m_ext.ext_size; \
    }

/* adjust counters in sb reflecting freeing of m */
#define sbfree(sb, m)                              \
    {                                              \
        (sb)->sb_cc -= (m)->m_len;                 \
        (sb)->sb_mbcnt -= MSIZE;                   \
        if ((m)->m_flags & M_EXT)                  \
            (sb)->sb_mbcnt -= (m)->m_ext.ext_size; \
    }

/*
 * Set lock on sockbuf sb; sleep if lock is already held.
 * Unless SB_NOINTR is set on sockbuf, sleep is interruptible.
 * Returns error without lock if sleep is interrupted.
 */
#define sblock(sb, wf) \
    ((void)((sb)->sb_flags & SB_LOCK ? (((wf) == M_WAIT) ? sb_lock(sb) : EAGAIN) : ((sb)->sb_flags |= SB_LOCK)), 0)

/* release lock on sockbuf sb */
#define sbunlock(sb)                                     \
    {                                                    \
        (sb)->sb_flags &= ~SB_LOCK;                      \
        if ((sb)->sb_flags & SB_WANT) {                  \
            (sb)->sb_flags &= ~SB_WANT;                  \
            _sce_pspnet_wakeup((char *)&(sb)->sb_flags); \
        }                                                \
    }

#define sorwakeup(so)                      \
    do {                                   \
        if (sb_notify(&(so)->so_rcv))      \
            sowakeup((so), &(so)->so_rcv); \
    } while (0)

#define sowwakeup(so)                      \
    do {                                   \
        if (sb_notify(&(so)->so_snd))      \
            sowakeup((so), &(so)->so_snd); \
    } while (0)

/* A variable in NetBSD. */
#define sb_max ((u32)SB_MAX)

/* uipc_socket.c */
extern struct soqhead socket_list; /* all sockets */
extern s32 somaxconn;

/* to catch callers missing new second argument to sonewconn: */
#define sonewconn(head, connstatus) sonewconn1((head), (connstatus))

struct sockaddr;
struct msghdr;

void sbappend(struct sockbuf *sb, struct mbuf *m);

s32 sbappendaddr(struct sockbuf *sb, struct sockaddr *asa, struct mbuf *m0, struct mbuf *control);

void sbcompress(struct sockbuf *sb, struct mbuf *m, struct mbuf *n);

struct mbuf *sbcreatecontrol(char *p, s32 size, s32 type, s32 level);

void sbdrop(struct sockbuf *sb, s32 len);
void sbdroprecord(struct sockbuf *sb);
void sbflush(struct sockbuf *sb);
void sbrelease(struct sockbuf *sb);

s32 sbreserve(struct sockbuf *sb, u32 cc);
s32 sbwait(struct sockbuf *sb);

void soinit(void);

/* The number given to the last socket (soinit()). */
extern s32 g_LastSocketId;

struct pollfd;
struct proc;

/* uipc_syscalls.c */
s32 sonewid(void);
struct socket *getsock(s32 id);
s32 sys_socket(s32 domain, s32 type, s32 protocol);
s32 sys_close(s32 s);
s32 sendit(struct proc *p, s32 s, struct msghdr *mp, s32 flags, s32 *retsize);
s32 recvit(struct proc *p, s32 s, struct msghdr *mp, u32 *namelenp, s32 *retsize);
s32 sockargs(struct mbuf **mp, const void *buf, s32 buflen, s32 type);
s32 selscan(struct proc *p, u32 *ibits, u32 *obits, s32 nfd, s32 *retval);
void sellink(struct proc *p, u32 *ibits, s32 nfd);
void selunlink(struct proc *p, u32 *ibits, s32 nfd);
s32 pollscan(struct proc *p, struct pollfd *fds, s32 nfd, s32 *retval);
void polllink(struct proc *p, struct pollfd *fds, s32 nfd);
void pollunlink(struct proc *p, struct pollfd *fds, s32 nfd);

s32 soo_poll(struct socket *so, s32 events, struct proc *p);
s32 soo_ioctl(struct socket *so, u32 com, void *data);

s32 soabort(struct socket *so);
s32 soaccept(struct socket *so, struct mbuf *nam);
s32 sobind(struct socket *so, struct mbuf *nam);

void socantrcvmore(struct socket *so);
void socantsendmore(struct socket *so);

s32 soclose(struct socket *so);
s32 soconnect(struct socket *so, struct mbuf *nam);
s32 socreate(s32 dom, struct socket **aso, s32 type, s32 proto);
s32 sodisconnect(struct socket *so);
s32 sogetopt(struct socket *so, s32 level, s32 optname, struct mbuf **mp);

void sohasoutofband(struct socket *so);
void soisconnected(struct socket *so);
void soisconnecting(struct socket *so);
void soisdisconnected(struct socket *so);
void soisdisconnecting(struct socket *so);

s32 solisten(struct socket *so, s32 backlog);

void soqinsque(struct socket *head, struct socket *so, s32 q);

s32 soqremque(struct socket *so, s32 q);

s32 sosend(
    struct socket *so, struct mbuf *addr, struct uio *uio, struct mbuf *top, struct mbuf *control, s32 flags);

s32 soreceive(
    struct socket *so, struct mbuf **paddr, struct uio *uio, struct mbuf **mp0, struct mbuf **controlp, s32 *flagsp);

s32 soreserve(struct socket *so, u32 sndcc, u32 rcvcc);

void sorflush(struct socket *so);

s32 sosetopt(struct socket *so, s32 level, s32 optname, struct mbuf *m0);
s32 soshutdown(struct socket *so, s32 how);
s32 sockargs(struct mbuf **, const void *, s32, s32);

void sowakeup(struct socket *so, struct sockbuf *sb);
struct socket *sonewconn1(struct socket *head, s32 connstatus);
s32 sb_lock(struct sockbuf *sb);

#endif /* INET_SOCKETVAR_H */
