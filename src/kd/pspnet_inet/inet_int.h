/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* What the files of pspnet_inet share that does not come from NetBSD. */

#ifndef INET_INT_H
#define INET_INT_H

#include <common_imp.h>
#include <stdarg.h>
#include <net/mbuf.h>
#include <net/pspnet.h>
#include <net/psp_net_error.h>
#include <usersystemlib_kernel.h>

/* The error numbers of the C library of the PSP SDK (newlib), not those of NetBSD. */
#define EPERM           1
#define ENOENT          2
#define ESRCH           3
#define EINTR           4
#define EIO             5
#define ENXIO           6
#define EBADF           9
#define EAGAIN          11
#define ENOMEM          12
#define EACCES          13
#define EFAULT          14
#define EBUSY           16
#define EEXIST          17
#define ENOTDIR         20
#define EISDIR          21
#define EINVAL          22
#define EMFILE          24
#define ENOTTY          25
#define ENOSPC          28
#define EPIPE           32
#define EDOM            33
#define EOPNOTSUPP      95
#define EPFNOSUPPORT    96
#define ECONNRESET      104
#define ENOBUFS         105
#define EAFNOSUPPORT    106
#define EPROTOTYPE      107
#define ENOPROTOOPT     109
#define ECONNREFUSED    111
#define EADDRINUSE      112
#define ECONNABORTED    113
#define ENETUNREACH     114
#define ENETDOWN        115
#define ETIMEDOUT       116
#define EHOSTDOWN       117
#define EHOSTUNREACH    118
#define EINPROGRESS     119
#define EALREADY        120
#define EDESTADDRREQ    121
#define EMSGSIZE        122
#define EPROTONOSUPPORT 123
#define EADDRNOTAVAIL   125
#define EISCONN         127
#define ENOTCONN        128
#define ETOOMANYREFS    129
#define EDQUOT          132

#define NTOHS(x)        ((x) = ntohs(x))
#define HTONS(x)        ((x) = htons(x))
#define NTOHL(x)        ((x) = ntohl(x))
#define HTONL(x)        ((x) = htonl(x))

#define offsetof(type, member) __builtin_offsetof(type, member)

/** Ticks per second of _sce_pspnet_callout_reset(). */
#define HZ              100

/* The built-ins match the original code, the asm of pspWsbw() does not. */
#define ntohl(x)        ((u32)__builtin_allegrex_wsbw(x))
#define htonl(x)        ((u32)__builtin_allegrex_wsbw(x))
#define ntohs(x)        ((u16)__builtin_allegrex_wsbh(x))
#define htons(x)        ((u16)__builtin_allegrex_wsbh(x))

/** Not in the original code: marks what NetBSD does not expect to happen. */
#define panic()         do { } while (0)

static inline s32 imin(s32 a, s32 b)
{
    return a < b ? a : b;
}

static inline s32 imax(s32 a, s32 b)
{
    return a > b ? a : b;
}

static inline u32 min(u32 a, u32 b)
{
    return a < b ? a : b;
}

static inline u32 max(u32 a, u32 b)
{
    return a > b ? a : b;
}

/* Allocates an mbuf and initializes it to contain internal data. */
#define MGET(m, how, type)                                      \
    do {                                                        \
        (m) = sceNetMallocInternal(MSIZE);                      \
        if ((m) != NULL) {                                      \
            (m)->m_type = (type);                               \
            (m)->m_next = NULL;                                 \
            (m)->m_nextpkt = NULL;                              \
            (m)->m_data = (m)->m_dat;                           \
            (m)->m_flags = 0;                                   \
        }                                                       \
    } while (0)

/* Allocates an mbuf and initializes it to contain a packet header and internal data. */
#define MGETHDR(m, how, type)                                   \
    do {                                                        \
        (m) = sceNetMallocInternal(MSIZE);                      \
        if ((m) != NULL) {                                      \
            (m)->m_type = (type);                               \
            (m)->m_next = NULL;                                 \
            (m)->m_nextpkt = NULL;                              \
            (m)->m_data = (m)->m_pktdat;                        \
            (m)->m_flags = M_PKTHDR;                            \
            (m)->m_pkthdr.aux = NULL;                           \
        }                                                       \
    } while (0)

#define MCLISREFERENCED(m)      ((m)->m_ext.ext_nextref != (m))

/* Adds mbuf n to the ring of the mbufs which share the external storage of o. */
#define MCLADDREFERENCE(o, n)                                   \
    do {                                                        \
        (n)->m_flags |= ((o)->m_flags & (M_EXT | M_CLUSTER));   \
        (n)->m_ext.ext_nextref = (o)->m_ext.ext_nextref;        \
        (n)->m_ext.ext_prevref = (o);                           \
        (o)->m_ext.ext_nextref = (n);                           \
        (n)->m_ext.ext_nextref->m_ext.ext_prevref = (n);        \
    } while (0)

/* Allocates a cluster and adds it to a normal mbuf; M_EXT is set on success. NetBSD calls m_reclaim() to free
 * memory before the second try. */
#define MCLGET(m, how)                                          \
    do {                                                        \
        (m)->m_ext.ext_buf = sceNetMallocInternal(MCLBYTES);    \
        if ((m)->m_ext.ext_buf == NULL)                         \
            (m)->m_ext.ext_buf = sceNetMallocInternal(MCLBYTES);    \
        if ((m)->m_ext.ext_buf != NULL) {                       \
            (m)->m_data = (m)->m_ext.ext_buf;                   \
            (m)->m_flags |= M_EXT | M_CLUSTER;                  \
            (m)->m_ext.ext_size = MCLBYTES;                     \
            (m)->m_ext.ext_free = NULL;                         \
            (m)->m_ext.ext_arg = NULL;                          \
            (m)->m_ext.ext_prevref = (m);                       \
            (m)->m_ext.ext_nextref = (m);                       \
        }                                                       \
    } while (0)

/* Frees a single mbuf and its external storage. Places the successor, if any, in n. */
#define MFREE(m, n)                                             \
    do {                                                        \
        if ((m)->m_flags & M_EXT) {                             \
            if (MCLISREFERENCED(m)) {                           \
                (m)->m_ext.ext_nextref->m_ext.ext_prevref = (m)->m_ext.ext_prevref; \
                (m)->m_ext.ext_prevref->m_ext.ext_nextref = (m)->m_ext.ext_nextref; \
            } else {                                            \
                sceNetFreeInternal((m)->m_ext.ext_buf);         \
            }                                                   \
            (m)->m_flags &= ~(M_CLUSTER | M_EXT);               \
            (m)->m_ext.ext_size = 0;                            \
        }                                                       \
        (n) = (m)->m_next;                                      \
        sceNetFreeInternal(m);                                  \
    } while (0)

/* Copies the packet header; `from' must have M_PKTHDR set, and `to' must be empty. */
#define M_COPY_PKTHDR(to, from)                                 \
    do {                                                        \
        (to)->m_pkthdr = (from)->m_pkthdr;                      \
        (to)->m_flags = (from)->m_flags & ~(M_EXT | M_CLUSTER); \
        (to)->m_data = (to)->m_pktdat;                          \
    } while (0)

/* Places an object of the given size at the end of a new mbuf with a packet header, longword aligned. */
#define MH_ALIGN(m, len)                                        \
    do {                                                        \
        (m)->m_data += (MHLEN - (len)) & ~(sizeof(s32) - 1);    \
    } while (0)

/* Space available before the start of the data. */
#define M_LEADINGSPACE(m)                                       \
    ((m)->m_flags & M_EXT ? 0 :                                 \
        (m)->m_flags & M_PKTHDR ? (m)->m_data - (m)->m_pktdat : (m)->m_data - (m)->m_dat)

/* Space available after the end of the data. */
#define M_TRAILINGSPACE(m)                                      \
    ((m)->m_flags & M_EXT ? (m)->m_ext.ext_buf + (m)->m_ext.ext_size - ((m)->m_data + (m)->m_len) : \
        &(m)->m_dat[MLEN] - ((m)->m_data + (m)->m_len))

/* Adds len bytes before the data, in a new mbuf if there is no space. */
#define M_PREPEND(m, plen, how)                                 \
    do {                                                        \
        if ((__typeof__((plen) + 0))M_LEADINGSPACE(m) >= (plen)) {                      \
            (m)->m_data -= (plen);                              \
            (m)->m_len += (plen);                               \
        } else {                                                \
            (m) = sceNetMPrepend((m), (plen), (how));           \
        }                                                       \
        if ((m) != NULL && ((m)->m_flags & M_PKTHDR))           \
            (m)->m_pkthdr.len += (plen);                        \
    } while (0)

/* Places an object of the given size at the end of a new mbuf, longword aligned. */
#define M_ALIGN(m, len)                                         \
    do {                                                        \
        (m)->m_data += (MLEN - (len)) & ~(sizeof(s32) - 1);     \
    } while (0)

/* mbuf types */
#define MT_DATA         1 /* dynamic (data) allocation */
#define MT_HEADER       2 /* packet header */
#define MT_SONAME       3 /* socket name */
#define MT_SOOPTS       4 /* socket options */
#define MT_FTABLE       5 /* fragment reassembly header */
#define MT_CONTROL      6 /* extra-data protocol message */
#define MT_OOBDATA      7 /* expedited data */

/* The part of the thread information of pspnet.prx that is used here. It takes the place of NetBSD's struct proc. */
struct proc {
    u8 unk0[16];
    s32 p_errno; /* 16: error of the last call */
    u8 unk20[12];
    s32 p_wchan; /* 32: not 0 while the thread sleeps */
    u8 unk36[36];
    s32 p_flag; /* 72: P_* */
    SceUID p_sema; /* 76: signaled to wake the thread up */
    struct socket *p_sockets; /* 80: sockets the thread is sending to or receiving from, linked by so_procnext */
};

/* aes.c */
struct SceNetInetAesContext;
s32 aes_set_key(struct SceNetInetAesContext *ctx, s32 blockBits, s32 keyBits, const u8 *key);
s32 inet_aes_encrypt(void *dst, const void *src, u32 len, const u8 *key, s32 keyBits, const void *iv);
s32 inet_aes_decrypt(void *dst, const void *src, u32 len, const u8 *key, s32 keyBits, const void *iv);

#define P_ABORTED       0x2 /* a socket the thread is in was aborted */

/* Error codes of the sceNetInet_lib functions (uOFW names). */
#define SCE_NET_INET_ERROR_NO_MEMORY            0x80410001
#define SCE_NET_INET_ERROR_NO_ADDRESS           0x80410183 /* from the thread error number of pspnet.prx */
#define SCE_NET_INET_ERROR_NO_INTERFACE         0x80410203
#define SCE_NET_INET_ERROR_GET_ADDRESS          0x80410204
#define SCE_NET_INET_ERROR_SET_ADDRESS          0x80410205
#define SCE_NET_INET_ERROR_DELETE_ADDRESS       0x80410206
#define SCE_NET_INET_ERROR_NO_DEFAULT_ROUTE     0x80410207
#define SCE_NET_INET_ERROR_DUMP_ROUTES          0x80410208
#define SCE_NET_INET_ERROR_CHANGE_ROUTE         0x80410209
#define SCE_NET_INET_ERROR_FLUSH_ROUTES         0x8041020A
#define SCE_NET_INET_ERROR_INVALID_ARG          0x8041020B
#define SCE_NET_INET_ERROR_SOCKET               0x80410280
#define SCE_NET_INET_ERROR_ROUTE_SEND           0x80410281
#define SCE_NET_INET_ERROR_ROUTE_RECV           0x80410282
#define SCE_NET_INET_ERROR_ADD_ARP              0x80410283
#define SCE_NET_INET_ERROR_DELETE_ARP           0x80410284
#define SCE_NET_INET_ERROR_FLUSH_ROUTES_2       0x80410285
#define SCE_NET_INET_ERROR_ALREADY_INITIALIZED  0x80410201

#define SCE_ERROR_ERRNO_BASE                    0x80010000

/* inet_lib.c */
void inet_lib_init(void);
s32 so_hooks_register(void);
void so_hooks_unregister(void);

/* inet_core.c: the error number of the last call of the thread */
s32 inet_get_errno(void);
s32 _sce_pspnet_get_thread_errno(void);
void _sce_pspnet_set_thread_errno(s32 error);

struct timeval {
    s32 tv_sec; /* 0: seconds */
    s32 tv_usec; /* 4: microseconds */
};

/* pspnet.prx */
void _sce_pspnet_microtime(struct timeval *tv);
#define microtime(tv)   _sce_pspnet_microtime(tv)

struct ifnet;
/* The ioctl of an interface; < 0 on failure. */
s32 _sce_pspnet_ifp_ifioctl_wait(struct ifnet *ifp, u32 cmd, char *data);

struct uio;
s32 _sce_pspnet_uiomove(void *cp, s32 n, struct uio *uio);
#define uiomove(cp, n, uio) _sce_pspnet_uiomove(cp, n, uio)

/* Soft interrupts of the network stack. */
#define NETISR_IP       2  /* AF_INET */
#define NETISR_ARP      28 /* AF_ARP */
void _sce_pspnet_schednetintr_with_evf(s32 isr);
#define schednetisr(isr) _sce_pspnet_schednetintr_with_evf(isr)

struct sockaddr;
struct rtentry;
struct ether_header;
struct ifqueue;
/* Registers the Ethernet functions of this module in pspnet.prx: the output routine, the two steps of the input
 * routine and the IP case of ether_multiaddr(). */
s32 _sce_pspnet_start_of_inet_module_in_if_ethersubr_core(
    s32 (*output)(struct ifnet *ifp, struct mbuf *m, struct sockaddr *dst, struct rtentry *rt),
    void (*input)(struct ifnet *ifp, struct mbuf *m, u16 etype, s32 *handled),
    void (*demux)(struct ifnet *ifp, struct mbuf *m, u16 etype, struct ether_header *eh, struct ifqueue **inq,
        s32 *isr, s32 *handled),
    s32 (*multiaddr)(struct sockaddr *sa, u8 *addrlo, u8 *addrhi, s32 *handled));
void _sce_pspnet_stop_of_inet_module_in_if_ethersubr_core(void);

/* Registers an interface in the lists of pspnet.prx (NetBSD's if_attach()). */
struct ifnet;
void _sce_pspnet_if_attach(struct ifnet *ifp);
void _sce_pspnet_if_detach(struct ifnet *ifp);
/* NetBSD's if_up() and if_down(). */
void _sce_pspnet_if_up(struct ifnet *ifp);
void _sce_pspnet_if_down(struct ifnet *ifp);
s32 sceNetSprintf(char *str, const char *format, ...);

struct selinfo;
void _sce_pspnet_selrecord(struct proc *selector, struct selinfo *sip);
#define selrecord(selector, sip) _sce_pspnet_selrecord(selector, sip)
void _sce_pspnet_selwakeup(struct selinfo *sip);

s32 _sce_pspnet_tsleep(void *ident, s32 timo);
void _sce_pspnet_wakeup(void *ident);
void _sce_pspnet_callout_stop(SceNetCallout *callout);
struct ifnet *_sce_pspnet_ifunit(const char *name);
struct socket;
s32 _sce_pspnet_ifioctl(struct socket *so, u32 cmd, void *data, s32 unk3);

/* Enters a call of the library: returns the thread information and clears err, or NULL. */
struct proc *_sce_pspnet_thread_enter(s32 *err);
/* Leaves the call, storing the error number: returns 0, or -1 if error is not 0. */
s32 _sce_pspnet_thread_leave(struct proc *p, s32 error);
/* The object the thread sleeps on in select() and poll(). */
s32 _sce_pspnet_get_selwait_addr(void);
/* Sleeps on it for usec microseconds (0: no limit); returns an error number. */
s32 _sce_pspnet_tsleep_usec(s32 id, u32 usec);
/* Aborts the calls the threads are in on a socket. */
struct socket;
void _sce_pspnet_inet_sabort(struct socket *so);

/* Functions which ifhandle.prx and pspnet.prx call back; each of them is removed again at the end. */
struct ifaddr;
s32 _sce_pspnet_start_of_inet_module_in_ifhandle_ether(void (*arp_init)(struct ifnet *ifp, struct ifaddr *ifa));
void _sce_pspnet_stop_of_inet_module_in_ifhandle_ether(void);
/* The soft interrupts of IP and ARP. */
s32 _sce_pspnet_start_of_inet_module_in_netintr(void (*ip_intr)(void), void (*arp_intr)(void));
void _sce_pspnet_stop_of_inet_module_in_netintr(void);
/* The soft interrupt of PPPoE. */
s32 _sce_pspnet_start_of_pppoe_module_in_netintr(void (*intr)(void));
void _sce_pspnet_stop_of_pppoe_module_in_netintr(void);
/* PPP. */
s32 _sce_pspnet_start_of_inet_module_in_if_ppp(void (*attach)(struct ifnet *ifp), void (*detach)(struct ifnet *ifp),
    s32 (*output)(struct ifnet *ifp, struct mbuf *m, struct sockaddr *dst, struct rtentry *rt),
    void (*input)(struct ifnet *ifp, struct mbuf *m), s32 (*ioctl)(struct ifnet *ifp, u32 cmd, void *data),
    struct mbuf *(*dequeue)(struct ifnet *ifp));
void _sce_pspnet_stop_of_inet_module_in_if_ppp(void);
/* What a thread does when it enters the module, and how its socket is aborted. */
s32 _sce_pspnet_start_of_inet_module_in_sched(void (*enter)(struct proc *p), void (*abort)(struct socket *so));
void _sce_pspnet_stop_of_inet_module_in_sched(void);

/* A second way to ask for a soft interrupt. */
void _sce_pspnet_schednetintr(s32 isr);

struct ifnet *_sce_pspnet_ifplookup_index(u32 index);
s32 _sce_pspnet_get_ifindex(const char *name);

#endif /* INET_INT_H */
