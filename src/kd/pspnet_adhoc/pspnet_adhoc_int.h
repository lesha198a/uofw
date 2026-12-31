/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * Internal declarations of pspnet_adhoc.prx.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet_adhoc), checked against and corrected for the 6.60 module.
 */

#ifndef PSPNET_ADHOC_INT_H
#define PSPNET_ADHOC_INT_H

#include <common_imp.h>

#include <threadman_kernel.h>
#include <usersystemlib_kernel.h>

#include <net/ifhandle.h>
#include <net/mbuf.h>
#include <net/psp_net_error.h>
#include <net/pspnet.h>
#include <net/pspnet_adhoc.h>

/* Errors of the network libraries without a name yet (uOFW names). */
#define SCE_NET_ERROR_NO_MEMORY             0x80410001
#define SCE_NET_ERROR_INTERNAL              0x80410002

/* The protocols of the ad hoc header. */
#define ADHOC_PROTO_PDP                     1
#define ADHOC_PROTO_PTP                     2

/*
 * A packet: the Ethernet header (14 bytes), then up to the ad hoc header at 48:
 * protocol (48), PTP type or PDP "more fragments" (49), length from 48 (50), source port (52), destination port (54),
 * sequence number (56: 4 bytes for PTP, 2 for PDP), PDP fragment offset (58).
 */
#define ADHOC_HDR_OFFSET                    48
#define ADHOC_HDR_SIZE                      60
/* The largest data of one packet. */
#define ADHOC_MSS                           1444

/* The types of a socket. */
#define ADHOC_SOCK_PDP                      1
#define ADHOC_SOCK_PTP                      2

/* The flags of a socket; bits 4 - 9 are the alerts, SCE_NET_ADHOC_F_ALERT*. */
#define ADHOC_SOCK_DELETED                  0x0001
#define ADHOC_SOCK_LISTENING                0x1000
#define ADHOC_SOCK_CONNECTING               0x2000
#define ADHOC_SOCK_CONNECTED                0x4000
#define ADHOC_SOCK_DISCONNECTED             0x8000

/* The bits of the wait flags: a thread waits in a call for the socket, or in sceNetAdhocPollSocket(). */
#define ADHOC_WAIT_CALL                     1
#define ADHOC_WAIT_POLL                     2

/* The errors of _sce_pspnet_tsleep_usec() (those of NetBSD). */
#define ADHOC_EINTR                         4
#define ADHOC_EIO                           5
#define ADHOC_EWOULDBLOCK                   11
#define ADHOC_EPIPE                         32

/* The start of the thread structure of the network libraries (struct proc of pspnet_inet). */
typedef struct AdhocThread {
    u8 unk0[32];
    void *waitChan; // 32
    u8 unk36[40];
    SceUID semaId; // 76
    u8 unk80[8];
    struct AdhocThread *next; // 88: in the list of the threads using a socket
} AdhocThread;

typedef struct AdhocSocket {
    struct AdhocSocket *next; // 0
    struct AdhocSocket **prev; // 4
    s32 id; // 8
    u32 flags; // 12: ADHOC_SOCK_*
    u8 type; // 16: ADHOC_SOCK_PDP or ADHOC_SOCK_PTP
    void *pcb; // 20
    void *sendChan; // 24: what a sending thread sleeps on
    void *recvChan; // 28
    void *pollChan; // 32
    AdhocThread *threads; // 36
} AdhocSocket; // size: 40

/* The part of struct ifnet used here (see pspnet_inet's if.h). */
typedef struct AdhocIfnet {
    u8 unk0[48];
    u16 flags; // 48
    u8 unk50[86];
    u64 obytes; // 136
    u8 unk144[40];
    void (*start)(struct AdhocIfnet *ifp); // 184
    u8 unk188[16];
    SceNetIfQueue sendQueue; // 204
    u8 *sadl; // 224: struct sockaddr_dl, the address is at 8 + sadl[5]
    u8 unk228[60];
    u32 waitFlags; // 288: ADHOC_WAIT_*, threads waiting for space in the send queue
} AdhocIfnet;

#define IFF_OACTIVE                         0x400
#define ADHOC_IF_ADDR(ifp)                  ((ifp)->sadl + (ifp)->sadl[5] + 8)

/* What the WLAN driver and pspnet_adhoc keep in the packet header of an mbuf. */
typedef struct {
    s16 rssi; // 0
    s16 rate; // 2
    u32 unk4; // 4
    s64 sendTime; // 8: when a PTP data packet was sent first
} AdhocPktInfo; // size: 16

#define ADHOC_PKT_INFO(m)                   ((AdhocPktInfo *)(m)->m_pkthdr.unk12)

struct PdpPcb;

/* A datagram being reassembled from fragments. */
typedef struct PdpFrag {
    struct PdpFrag *next; // 0
    struct PdpFrag **prev; // 4
    u16 len; // 8: the length field of the reassembled packet
    struct mbuf *m; // 12
    SceNetCallout timer; // 16
    struct PdpPcb *pcb; // 52
} PdpFrag; // size: 56

typedef struct PdpPcb {
    struct PdpPcb *next; // 0
    struct PdpPcb **prev; // 4
    u8 addr[6]; // 8
    u16 port; // 14
    struct mbuf *recvHead; // 16
    struct mbuf *recvTail; // 20
    u32 recvLen; // 24: bytes of data in the receive queue
    u32 recvSize; // 28
    u32 unk32; // 32
    u32 recvWaitFlags; // 36: ADHOC_WAIT_*
    AdhocSocket *sock; // 40
    PdpFrag *fragHead; // 44
    PdpFrag **fragTail; // 48
} PdpPcb; // size: 52

typedef struct PtpPcb {
    struct PtpPcb *next; // 0
    struct PtpPcb **prev; // 4
    struct PtpPcb *queueNext; // 8: in the queue of a listening socket
    struct PtpPcb **queuePrev; // 12
    struct PtpPcb *queueHead; // 16: the connections of a listening socket which are not accepted yet
    struct PtpPcb **queueTail; // 20
    u8 addr[6]; // 24
    u8 peerAddr[6]; // 30
    u16 port; // 36
    u16 peerPort; // 38
    struct mbuf *sendHead; // 40: packets not yet acknowledged
    struct mbuf *sendTail; // 44
    u32 sendLen; // 48
    u32 sendSize; // 52
    u32 sendLowat; // 56
    u32 sendWaitFlags; // 60
    struct mbuf *recvHead; // 64
    struct mbuf *recvTail; // 68
    u32 recvLen; // 72
    u32 recvSize; // 76
    u32 recvLowat; // 80
    u32 recvWaitFlags; // 84
    AdhocSocket *sock; // 88
    s32 state; // 92: SCE_NET_ADHOC_PTP_STATE_*
    u32 flags; // 96: PTP_PCB_*
    u32 mss; // 100
    u32 connId; // 104: sent in the sequence field of the handshake
    u32 sndMax; // 108: sequence number of the next packet to queue
    u32 sndUna; // 112: of the first packet not acknowledged
    u32 sndNxt; // 116: of the next packet to send
    u32 rcvNxt; // 120: of the next packet expected
    u32 peerWindow; // 124
    u32 unk128; // 128
    SceNetCallout rexmtTimer; // 132
    SceNetCallout probeTimer; // 168
    u32 rexmtInterval; // 204: in microseconds
    s32 rexmtCount; // 208
    s32 rexmtLeft; // 212
    s32 queueLen; // 216
    s32 backlog; // 220
    struct PtpPcb *parent; // 224: the listening socket, until accepted
} PtpPcb; // size: 228

/* A NACK was sent and no data has been accepted since. */
#define PTP_PCB_NACKED                      1

static inline u16 adhocSwap16(u16 value)
{
    return __builtin_allegrex_wsbh(value);
}

static inline u32 adhocSwap32(u32 value)
{
    return __builtin_allegrex_wsbw(value);
}

/* The pending bit of a callout. */
#define CALLOUT_PENDING(c)                  ((c)->c_flags & 1)

/* An entry of sceNetAdhocPollSocket(). */
typedef struct {
    AdhocSocket *sock;
    SceNetAdhocPollSd *sd;
} AdhocPollEntry;

/* A GameMode buffer. */
typedef struct GameModeBuffer {
    struct GameModeBuffer *next; // 0
    struct GameModeBuffer **prev; // 4
    s32 id; // 8
    u8 addr[6]; // 12
    void *data; // 20: of the user
    SceSize size; // 24
    u8 *buf; // 28: what is sent or received
    SceSize bufSize; // 32: size rounded up to 16
} GameModeBuffer; // size: 36

/* pspnet.prx (sceNet_lib) */
s32 _sce_pspnet_start_of_adhoc_module_in_if_ethersubr_core(s32 (*getRecvQueue)(s32, s32, SceNetIfQueue **));
void _sce_pspnet_stop_of_adhoc_module_in_if_ethersubr_core(void);
s32 _sce_pspnet_start_of_adhoc_module_in_netintr(void (*intr)(void), void (*sent)(AdhocIfnet *ifp));
void _sce_pspnet_stop_of_adhoc_module_in_netintr(void);
s32 _sce_pspnet_start_of_adhoc_module_in_sched(void (*abort)(AdhocSocket *sock, s32 flag));
void _sce_pspnet_stop_of_adhoc_module_in_sched(void);
void _sce_pspnet_adhoc_sabort(AdhocSocket *sock, s32 flag);
AdhocThread *_sce_pspnet_thread_enter(s32 *err);
void _sce_pspnet_thread_leave(AdhocThread *thread, s32 error);
s32 _sce_pspnet_tsleep_usec(void *chan, u32 usec);
void _sce_pspnet_wakeup(void *chan);
void _sce_pspnet_schednetintr_with_evf(s32 isr);
void _sce_pspnet_callout_reset_usec(SceNetCallout *callout, u32 usec, void *func, void *arg);
void _sce_pspnet_callout_stop(SceNetCallout *callout);
AdhocIfnet *_sce_pspnet_ifplookup_lladdr(const u8 *addr);

/* pspnet_adhoc_auth.prx: encrypt and decrypt GameMode data. */
s32 _sce_pspnet_adhoc_gmcrypt_decrypt(void *buf, SceSize size);
s32 _sce_pspnet_adhoc_gmcrypt_encrypt(void *buf, SceSize size);

/* wlan.prx */
s32 sceWlanDevIsGameMode(void);
s32 sceWlanGPPrevEstablishActive(const u8 *addr);
s32 sceWlanGPRecv(s32 id, void *buf, SceSize size, SceNetAdhocGameModeOptData *info);
s32 sceWlanGPSend(s32 id, void *buf, SceSize size);

/* pspnet_adhoc.c */
extern const u16 g_adhocEtherType;
extern const u16 g_adhocHdrVersion;
extern const u8 g_bcastAddr[6];
extern const u8 g_zeroAddr[6];
extern s32 g_initialized;
extern u32 g_pollChan;

void adhocIfOutput(AdhocIfnet *ifp, struct mbuf *m);
AdhocSocket *adhocSockFind(u8 type, s32 id);
s32 adhocSockAllocId(void);
s32 adhocSockCreate(u8 type, AdhocSocket **sock);
void adhocSockTryFree(AdhocSocket *sock);

/* pdp.c */
s32 pdpInit(void);
void pdpTerm(void);
void pdpFreePcb(AdhocSocket *sock);
void pdpIfSent(AdhocIfnet *ifp);
s32 pdpPollEvents(AdhocSocket *sock, s32 events);
void pdpInput(struct mbuf *m);

/* ptp.c */
s32 ptpInit(void);
void ptpTerm(void);
void ptpFreePcb(AdhocSocket *sock);
s32 ptpPollEvents(AdhocSocket *sock, s32 events);
void ptpInput(struct mbuf *m);

/* gamemode.c */
s32 gameModeInit(void);
void gameModeTerm(void);

/* Removes the thread from the list of those using the socket. */
static inline void adhocSockRemoveThread(AdhocSocket *sock, AdhocThread *thread)
{
    AdhocThread *cur;

    if (sock->threads == thread) {
        sock->threads = thread->next;
    } else {
        for (cur = sock->threads; cur->next != thread; cur = cur->next)
            ;
        cur->next = cur->next->next;
    }
}

/* m_gethdr() of NetBSD, without the malloc. */
static inline void adhocMbufInit(struct mbuf *m)
{
    m->m_type = 1;
    m->m_data = m->m_pktdat;
    m->m_flags = M_PKTHDR;
    m->m_next = NULL;
    m->m_nextpkt = NULL;
    m->m_pkthdr.aux = NULL;
}

/* MCLGET() of NetBSD: gets a cluster; the flags tell whether it succeeded. */
static inline void adhocMbufGetCluster(struct mbuf *m)
{
    m->m_ext.ext_buf = sceNetMallocInternal(MCLBYTES);
    if (m->m_ext.ext_buf == NULL)
        m->m_ext.ext_buf = sceNetMallocInternal(MCLBYTES);
    if (m->m_ext.ext_buf != NULL) {
        m->m_data = m->m_ext.ext_buf;
        m->m_flags |= M_EXT | M_CLUSTER;
        m->m_ext.ext_size = MCLBYTES;
        m->m_ext.ext_free = NULL;
        m->m_ext.ext_arg = NULL;
        m->m_ext.ext_prevref = m;
        m->m_ext.ext_nextref = m;
    }
}

/* Appends a packet to a queue given by its head and tail. */
#define ADHOC_ENQUEUE(head, tail, m)            \
    do {                                        \
        (m)->m_nextpkt = NULL;                  \
        if ((tail) != NULL)                     \
            (tail)->m_nextpkt = (m);            \
        else                                    \
            (head) = (m);                       \
        (tail) = (m);                           \
    } while (0)

/* IF_ENQUEUE() and IF_DEQUEUE() of NetBSD, on an interface queue. */
#define ADHOC_IF_ENQUEUE(q, m)                  \
    do {                                        \
        (m)->m_nextpkt = NULL;                  \
        if ((q)->tail == NULL)                  \
            (q)->head = (m);                    \
        else                                    \
            (q)->tail->m_nextpkt = (m);         \
        (q)->tail = (m);                        \
        (q)->len++;                             \
    } while (0)

#define ADHOC_IF_DEQUEUE(q, m)                  \
    do {                                        \
        (m) = (q)->head;                        \
        if ((m) != NULL) {                      \
            if (((q)->head = (m)->m_nextpkt) == NULL) \
                (q)->tail = NULL;               \
            (m)->m_nextpkt = NULL;              \
            (q)->len--;                         \
        }                                       \
    } while (0)

#endif /* PSPNET_ADHOC_INT_H */
