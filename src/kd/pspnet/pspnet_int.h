/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * Internal declarations of pspnet.prx.
 *
 * The network interface, address and request structures are those of NetBSD 1.5 (sys/net/if.h, if_dl.h), see the
 * copyright notice of if.c below.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet), checked against and corrected for the 6.60 module.
 */

/*
 * Copyright (c) 1982, 1986, 1989, 1993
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
 */

#ifndef PSPNET_INT_H
#define PSPNET_INT_H

#include <common_imp.h>

#include <stdarg.h>

#include <threadman_kernel.h>
#include <threadman_user.h>
#include <usersystemlib_kernel.h>

#include <net/ifhandle.h>
#include <net/mbuf.h>
#include <net/psp_net_error.h>
#include <net/pspnet.h>

/* Imports without a header. */
s32 sceWlanDrv_lib_8D5F551B(s32 flags);
/* SysMemUserForUser NID 0x2A3E5280 (sceKernelQueryMemoryInfoForUser), the name libSysMemUserForUser.a gives it. */
s32 sceKernelQueryMemoryInfo(void *addr, SceUID *partition, s32 *block);
s32 sceKernelTerminateThread(SceUID thid);
s32 sceKernelUtilsSha1BlockInit(void *ctx);
s32 sceKernelUtilsSha1BlockUpdate(void *ctx, const void *data, u32 size);
s32 sceKernelUtilsSha1BlockResult(void *ctx, u8 *digest);

/* sceNetIfhandle_lib, not in a header yet. */
s32 sceNetIfhandle_lib_0C391E9F(s32 partition, s32 size);

#define SEMA_NAME_THREAD    "SceNetThreadInfo"

#define IFNAMSIZ            16

#define IFF_UP              0x1
#define IFF_DEBUG           0x4
#define IFF_RUNNING         0x40
#define IFF_PROMISC         0x100
#define IFF_OACTIVE         0x400

#define IFT_ETHER           6
#define IFT_PPP             23

#define AF_UNSPEC           0
#define AF_INET             2
#define AF_LINK             18

struct sockaddr {
    u8 sa_len; /* 0 */
    u8 sa_family; /* 1 */
    u8 sa_data[14]; /* 2 */
}; /* size: 16 */

struct sockaddr_dl {
    u8 sdl_len; /* 0 */
    u8 sdl_family; /* 1 */
    u16 sdl_index; /* 2 */
    u8 sdl_type; /* 4 */
    u8 sdl_nlen; /* 5 */
    u8 sdl_alen; /* 6 */
    u8 sdl_slen; /* 7 */
    u8 sdl_data[12]; /* 8: the name of the interface, then its address */
}; /* size: 20 */

#define LLADDR(sdl)         ((sdl)->sdl_data + (sdl)->sdl_nlen)

struct ifnet;
struct rtentry;
struct socket;

struct ifaddr {
    struct sockaddr *ifa_addr; /* 0 */
    struct sockaddr *ifa_dstaddr; /* 4 */
    struct sockaddr *ifa_netmask; /* 8 */
    struct ifnet *ifa_ifp; /* 12 */
    struct ifaddr *ifa_next; /* 16: TAILQ_ENTRY ifa_list */
    struct ifaddr **ifa_prev; /* 20 */
    u32 ifa_data[4]; /* 24 */
    void (*ifa_rtrequest)(s32 req, struct rtentry *rt, struct sockaddr *sa); /* 40 */
    u32 ifa_flags; /* 44 */
    s32 ifa_refcnt; /* 48 */
    s32 ifa_metric; /* 52 */
}; /* size: 56 */

struct if_data {
    u8 ifi_type; /* 0 */
    u8 ifi_addrlen; /* 1 */
    u8 ifi_hdrlen; /* 2 */
    s32 ifi_link_state; /* 4 */
    u64 ifi_mtu; /* 8 */
    u64 ifi_metric; /* 16 */
    u64 ifi_baudrate; /* 24 */
    u64 ifi_ipackets; /* 32 */
    u64 ifi_ierrors; /* 40 */
    u64 ifi_opackets; /* 48 */
    u64 ifi_oerrors; /* 56 */
    u64 ifi_collisions; /* 64 */
    u64 ifi_ibytes; /* 72 */
    u64 ifi_obytes; /* 80 */
    u64 ifi_imcasts; /* 88 */
    u64 ifi_omcasts; /* 96 */
    u64 ifi_iqdrops; /* 104 */
    u64 ifi_noproto; /* 112 */
}; /* size: 120 */

struct ifqueue {
    struct mbuf *ifq_head; /* 0 */
    struct mbuf *ifq_tail; /* 4 */
    s32 ifq_len; /* 8 */
    s32 ifq_maxlen; /* 12 */
    s32 ifq_drops; /* 16 */
}; /* size: 20 */

/* The list of interfaces: TAILQ_HEAD(ifnet_head, ifnet). */
struct ifnet_head {
    struct ifnet *tqh_first; /* 0 */
    struct ifnet **tqh_last; /* 4 */
}; /* size: 8 */

/* The network interface, allocated by ifhandle.prx (SceNetIfnet of net/ifhandle.h). */
struct ifnet {
    void *if_softc; /* 0 */
    struct ifnet *if_next; /* 4: TAILQ_ENTRY if_list */
    struct ifnet **if_prev; /* 8 */
    struct ifaddr *if_addrhead; /* 12: TAILQ_HEAD if_addrlist */
    struct ifaddr **if_addrtail; /* 16 */
    char if_xname[IFNAMSIZ]; /* 20 */
    s32 if_pcount; /* 36 */
    void *if_bpf; /* 40 */
    u16 if_index; /* 44 */
    s16 if_timer; /* 46 */
    u16 if_flags; /* 48 */
    u16 if_pad; /* 50 */
    u32 if_capabilities; /* 52 */
    struct if_data if_data; /* 56 */
    /* 176 */
    s32 (*if_output)(struct ifnet *ifp, struct mbuf *m, struct sockaddr *dst, struct rtentry *rt);
    void (*if_input)(struct ifnet *ifp, struct mbuf *m); /* 180 */
    void (*if_start)(struct ifnet *ifp); /* 184 */
    s32 (*if_ioctl)(struct ifnet *ifp, u32 cmd, void *data); /* 188 */
    s32 (*if_reset)(struct ifnet *ifp); /* 192 */
    void (*if_watchdog)(struct ifnet *ifp); /* 196 */
    void (*if_drain)(struct ifnet *ifp); /* 200 */
    struct ifqueue if_snd; /* 204 */
    struct sockaddr_dl *if_sadl; /* 224 */
    const u8 *if_broadcastaddr; /* 228 */
    void *if_prefixlist; /* 232 */
    u8 if_enaddr[8]; /* 236: not in NetBSD */
    void (*if_drv_up)(SceNetIfnet *ifp); /* 244 */
    void (*if_drv_down)(SceNetIfnet *ifp); /* 248 */
    void (*if_drv_ioctl)(SceNetIfnet *ifp, s32 cmd, void *data); /* 252 */
    SceUID if_ioctl_done_sema; /* 256 */
    SceUID if_ioctl_lock_sema; /* 260 */
    s32 if_ioctl_pending; /* 264 */
    s32 if_ioctl_result; /* 268 */
    SceNetIfEvent *if_ev_head; /* 272 */
    SceNetIfEvent **if_ev_tail; /* 276 */
    u32 if_ev_flag; /* 280 */
    u32 if_ev_bits; /* 284 */
}; /* size: 288 */

/* A PPP interface (struct sppp of pspnet_inet), only the fields used here. */
struct ppp_softc {
    struct ifnet sc_if; /* 0 */
    u32 sc_unk288[7]; /* 288 */
    u32 sc_flags; /* 316 */
    u8 sc_unk320[268]; /* 320 */
    u32 sc_tx_accm_ctl; /* 588 */
    u32 sc_rx_accm_ctl; /* 592 */
    u8 sc_unk596[28]; /* 596 */
    u32 sc_raccm; /* 624 */
    u32 sc_xaccm_lo; /* 628 */
    u32 sc_drv_cfg[4]; /* 632 */
    u8 sc_unk648[8424]; /* 648 */
    void (*sc_start_link)(struct ppp_softc *sc); /* 9072 */
    void (*sc_stop_link)(struct ppp_softc *sc); /* 9076 */
    void (*sc_sync_to_drv)(struct ppp_softc *sc); /* 9080 */
    u32 sc_unk9084[3]; /* 9084 */
    void (*sc_sync_from_drv)(struct ppp_softc *sc); /* 9096 */
    u32 sc_unk9100; /* 9100 */
    u32 sc_xaccm[8]; /* 9104 */
    u32 sc_raccm_cfg; /* 9136 */
}; /* size: 9140 */

struct ifreq {
    char ifr_name[IFNAMSIZ]; /* 0 */
    union {
        struct sockaddr ifru_addr;
        s16 ifru_flags;
        s32 ifru_metric;
        s32 ifru_mtu;
        u32 ifru_value;
        void *ifru_data;
    } ifr_ifru; /* 16 */
}; /* size: 32 */

#define ifr_addr    ifr_ifru.ifru_addr
#define ifr_flags   ifr_ifru.ifru_flags
#define ifr_metric  ifr_ifru.ifru_metric
#define ifr_mtu     ifr_ifru.ifru_mtu
#define ifr_value   ifr_ifru.ifru_value
#define ifr_data    ifr_ifru.ifru_data

struct timeval {
    u32 tv_sec; /* 0 */
    u32 tv_usec; /* 4 */
};

struct iovec {
    void *iov_base; /* 0 */
    u32 iov_len; /* 4 */
};

enum uio_rw {
    UIO_READ,
    UIO_WRITE
};

struct uio {
    struct iovec *uio_iov; /* 0 */
    s32 uio_iovcnt; /* 4 */
    long uio_offset; /* 8: off_t; with a u32 the original load order is not reproduced */
    u32 uio_resid; /* 12 */
    enum uio_rw uio_rw; /* 16 */
}; /* size: 20 */

/* The flags of a callout. */
#define CALLOUT_ACTIVE      0x1
#define CALLOUT_PENDING     0x2

/* The data of a thread which uses the network libraries. */
typedef struct SceNetThread {
    struct SceNetThread *next; /* 0 */
    struct SceNetThread **prev; /* 4 */
    SceUID thid; /* 8 */
    s16 busyCount; /* 12 */
    s32 error; /* 16 */
    u32 unk20; /* 20 */
    struct SceNetThread *slpNext; /* 24: on the sleep queue */
    struct SceNetThread **slpPrev; /* 28 */
    void *wchan; /* 32: what the thread sleeps on */
    SceNetCallout callout; /* 36: the timeout of the sleep */
    u32 slpFlags; /* 72: SLP_* */
    SceUID sema; /* 76 */
    u32 unk80[3]; /* 80 */
} SceNetThread; /* size: 92 */

#define SLP_TIMEDOUT        0x1
#define SLP_ABORTED         0x2

/* The errors of NetBSD. */
#define NET_ENOENT          2
#define NET_EINTR           4
#define NET_ENXIO           6
#define NET_EWOULDBLOCK     11
#define NET_ENOMEM          12
#define NET_EBUSY           16
#define NET_EINVAL          22
#define NET_ENOLCK          46
#define NET_EOPNOTSUPP      95
#define NET_ENOBUFS         105
#define NET_EAFNOSUPPORT    106
#define NET_ECANCELED       125

/* The bits of the netisr, given to _sce_pspnet_schednetintr(). */
#define NETISR_IP           2
#define NETISR_ARP          28
#define NETISR_EAPOL        29
#define NETISR_PPPOE        30

/* The event of the netintr thread set by _sce_pspnet_schednetintr_with_evf(), the others are those of ifhandle. */
#define NETINTR_EVENT_ISR   0x10

/* The exports without a public prototype (see net/pspnet.h). */
void _sce_pspnet_callout_reset_usec(SceNetCallout *callout, u32 usec, void (*func)(void *arg), void *arg);
void _sce_pspnet_callout_stop(SceNetCallout *callout);
void _sce_pspnet_callout_cleanup(SceNetCallout *callout);
s32 _sce_pspnet_schednetintr_with_evf(s32 isr);
void _sce_pspnet_schednetintr(s32 isr);

/* thread.c */
s32 threadlist_init(void);
void threadlist_term(void);
SceNetThread *_sce_pspnet_thread_enter(s32 *error);
s32 _sce_pspnet_thread_leave(SceNetThread *thread, s32 error);
SceNetThread *_sce_pspnet_get_threadinfo(SceUID thid);

/* callout.c */
s32 callout_init(s32 priority, SceUID partition, SceSize stackSize);
void callout_term(void);

/* sleep.c */
s32 slpque_init(void);
void slpque_term(void);
s32 spl_init(void);
void spl_term(void);
s32 _sce_pspnet_tsleep(void *ident, u32 timo);
s32 _sce_pspnet_tsleep_usec(void *ident, u32 usec);
s32 _sce_pspnet_wakeup(void *ident);
s32 _sce_pspnet_tiwakeup(SceUID thid, void *ident);
s32 _sce_pspnet_tabort(SceNetThread *thread);

/* subr.c */
u64 _sce_pspnet_microtime(struct timeval *tv);
s32 _sce_pspnet_uiomove(void *cp, s32 n, struct uio *uio);
void _sce_pspnet_selrecord(SceNetThread *selector, SceUID *sel);
void _sce_pspnet_selwakeup(SceUID *sel);
extern u32 g_selwait;

/* bpf.c */
void bpf_init(s32 count);
void bpf_attach(void **bpp, struct ifnet *ifp, u32 dlt, u32 hdrlen);
void bpf_detach(struct ifnet *ifp);
void bpf_mtap(void *arg, struct mbuf *m);
s32 bpf_open_dev(s32 unit);
s32 bpf_close_dev(u32 unit);
s32 bpf_read_dev(u32 unit, struct uio *uio);
s32 bpf_write_dev(u32 unit, struct uio *uio);
s32 bpf_ioctl_dev(u32 unit, u32 cmd, void *addr);
s32 bpf_poll_dev(u32 unit, s32 events, SceNetThread *thread);

/* bpf_filter.c */
struct bpf_insn {
    u16 code; /* 0 */
    u8 jt; /* 2 */
    u8 jf; /* 3 */
    u32 k; /* 4 */
}; /* size: 8 */

u32 bpf_filter(const struct bpf_insn *pc, u8 *p, u32 wirelen, u32 buflen);
s32 bpf_validate(const struct bpf_insn *f, s32 len);

/* if.c */
extern struct ifnet_head g_ifnet;
void ifinit(void);
void _sce_pspnet_if_attach(struct ifnet *ifp);
void _sce_pspnet_if_detach(struct ifnet *ifp);
void _sce_pspnet_if_up(struct ifnet *ifp);
void _sce_pspnet_if_down(struct ifnet *ifp);
struct ifnet *_sce_pspnet_ifunit(const char *name);
/** Frees the events of an interface. */
static inline void if_free_events(struct ifnet *ifp)
{
    SceNetIfEvent *ev;

    while ((ev = ifp->if_ev_head) != NULL) {
        if (ev->next != NULL)
            ev->next->prev = ev->prev;
        else
            ifp->if_ev_tail = ev->prev;
        *ev->prev = ev->next;
        sceNetFreeInternal(ev);
    }
}
s32 _sce_pspnet_ifioctl(struct socket *so, u32 cmd, void *data, s32 wait);
s32 _sce_pspnet_if_nulloutput(struct ifnet *ifp, struct mbuf *m, struct sockaddr *dst, struct rtentry *rt);
void _sce_pspnet_link_rtrequest(s32 cmd, struct rtentry *rt, struct sockaddr *sa);

/* if_ethersubr.c */
void ether_ifattach(struct ifnet *ifp, const u8 *lla);
void ether_ifdetach(struct ifnet *ifp);
s32 ether_ioctl(struct ifnet *ifp, u32 cmd, void *data);
void ether_start(struct ifnet *ifp);

/* if_ppp.c */
void ppp_attach(struct ifnet *ifp);
void ppp_detach(struct ifnet *ifp);

/* ifmem.c */
s32 net_ifhandle_init(SceUID partition, SceSize size);
s32 net_ifhandle_term(void);

/* random.c */
void net_prng_seed(u32 seed);

#endif /* PSPNET_INT_H */
