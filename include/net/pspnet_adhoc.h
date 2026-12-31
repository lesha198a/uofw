/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/net/pspnet_adhoc.h
 *
 * pspnet_adhoc.prx (sceNetAdhoc): datagram (PDP) and stream (PTP) sockets between PSPs in ad hoc mode, and the
 * GameMode buffers which all members of a GameMode group share.
 */

#ifndef PSPNET_ADHOC_H
#define PSPNET_ADHOC_H

#include <common/types.h>

/* Error codes (the names are PPSSPP's). */
#define SCE_NET_ADHOC_ERROR_NOT_ENOUGH_SPACE        0x80400706
#define SCE_NET_ADHOC_ERROR_NOT_OPENED              0x8040070D
#define SCE_NET_ADHOC_ERROR_NOT_LISTENED            0x8040070E
#define SCE_NET_ADHOC_ERROR_INVALID_SOCKET_ID       0x80410701
#define SCE_NET_ADHOC_ERROR_INVALID_ADDR            0x80410702
#define SCE_NET_ADHOC_ERROR_INVALID_PORT            0x80410703
#define SCE_NET_ADHOC_ERROR_INVALID_BUFLEN          0x80410704
#define SCE_NET_ADHOC_ERROR_INVALID_DATALEN         0x80410705
#define SCE_NET_ADHOC_ERROR_SOCKET_DELETED          0x80410707
#define SCE_NET_ADHOC_ERROR_SOCKET_ALERTED          0x80410708
#define SCE_NET_ADHOC_ERROR_WOULD_BLOCK             0x80410709
#define SCE_NET_ADHOC_ERROR_PORT_IN_USE             0x8041070A
#define SCE_NET_ADHOC_ERROR_NOT_CONNECTED           0x8041070B
#define SCE_NET_ADHOC_ERROR_DISCONNECTED            0x8041070C
#define SCE_NET_ADHOC_ERROR_SOCKET_ID_NOT_AVAIL     0x8041070F
#define SCE_NET_ADHOC_ERROR_PORT_NOT_AVAIL          0x80410710
#define SCE_NET_ADHOC_ERROR_INVALID_ARG             0x80410711
#define SCE_NET_ADHOC_ERROR_NOT_INITIALIZED         0x80410712
#define SCE_NET_ADHOC_ERROR_ALREADY_INITIALIZED     0x80410713
#define SCE_NET_ADHOC_ERROR_BUSY                    0x80410714
#define SCE_NET_ADHOC_ERROR_TIMEOUT                 0x80410715
#define SCE_NET_ADHOC_ERROR_NO_ENTRY                0x80410716
#define SCE_NET_ADHOC_ERROR_EXCEPTION_EVENT         0x80410717
#define SCE_NET_ADHOC_ERROR_CONNECTION_REFUSED      0x80410718
#define SCE_NET_ADHOC_ERROR_THREAD_ABORTED          0x80410719
#define SCE_NET_ADHOC_ERROR_ALREADY_CREATED         0x8041071A
#define SCE_NET_ADHOC_ERROR_NOT_IN_GAMEMODE         0x8041071B
#define SCE_NET_ADHOC_ERROR_NOT_CREATED             0x8041071C
#define SCE_NET_ADHOC_ERROR_INVALID_ALIGNMENT       0x8041071D /* uOFW name */

/* The flag of the calls which can wait. */
#define SCE_NET_ADHOC_F_NONBLOCK                    1

/* Alerts of sceNetAdhocSetSocketAlert(): the calls of the socket which return SCE_NET_ADHOC_ERROR_SOCKET_ALERTED. */
#define SCE_NET_ADHOC_F_ALERTSEND                   0x010
#define SCE_NET_ADHOC_F_ALERTRECV                   0x020
#define SCE_NET_ADHOC_F_ALERTPOLL                   0x040
#define SCE_NET_ADHOC_F_ALERTCONNECT                0x080
#define SCE_NET_ADHOC_F_ALERTACCEPT                 0x100
#define SCE_NET_ADHOC_F_ALERTFLUSH                  0x200

/* Events of sceNetAdhocPollSocket(). */
#define SCE_NET_ADHOC_EV_SEND                       0x001
#define SCE_NET_ADHOC_EV_RECV                       0x002
#define SCE_NET_ADHOC_EV_CONNECT                    0x004
#define SCE_NET_ADHOC_EV_ACCEPT                     0x008
#define SCE_NET_ADHOC_EV_FLUSH                      0x010
#define SCE_NET_ADHOC_EV_INVALID                    0x100
#define SCE_NET_ADHOC_EV_DELETE                     0x200
#define SCE_NET_ADHOC_EV_ALERT                      0x400
#define SCE_NET_ADHOC_EV_DISCONNECT                 0x800

/* The states of a PTP socket. */
#define SCE_NET_ADHOC_PTP_STATE_CLOSED              0
#define SCE_NET_ADHOC_PTP_STATE_LISTEN              1
#define SCE_NET_ADHOC_PTP_STATE_SYN_SENT            2
#define SCE_NET_ADHOC_PTP_STATE_SYN_RCVD            3
#define SCE_NET_ADHOC_PTP_STATE_ESTABLISHED         4

/* The largest GameMode buffer. */
#define SCE_NET_ADHOC_GAMEMODE_BUF_MAX              1024

typedef struct {
    s32 id; /* 0 */
    s32 events; /* 4: SCE_NET_ADHOC_EV_* to wait for */
    s32 revents; /* 8: the events which happened */
} SceNetAdhocPollSd; /* size: 12 */

typedef struct SceNetAdhocPdpStat {
    struct SceNetAdhocPdpStat *next; /* 0 */
    s32 id; /* 4 */
    u8 addr[6]; /* 8 */
    u16 port; /* 14 */
    u32 rcvdData; /* 16: bytes waiting to be received */
} SceNetAdhocPdpStat; /* size: 20 */

typedef struct SceNetAdhocPtpStat {
    struct SceNetAdhocPtpStat *next; /* 0 */
    s32 id; /* 4 */
    u8 addr[6]; /* 8 */
    u8 peerAddr[6]; /* 14 */
    u16 port; /* 20 */
    u16 peerPort; /* 22 */
    u32 sndData; /* 24: bytes not yet acknowledged */
    u32 rcvdData; /* 28: bytes waiting to be received */
    s32 state; /* 32: SCE_NET_ADHOC_PTP_STATE_* */
} SceNetAdhocPtpStat; /* size: 36 */

/* Information about a received datagram (uOFW name). */
typedef struct {
    s32 rssi; /* 0 */
    s32 rate; /* 4 */
} SceNetAdhocPdpRfInfo; /* size: 8 */

/* The optional output of sceNetAdhocGameModeUpdateReplica(). */
typedef struct {
    SceSize size; /* 0: of this struct, set by the caller */
    u32 flag; /* 4: not 0 if new data arrived */
    u64 timeStamp; /* 8 */
} SceNetAdhocGameModeOptData; /* size: 16 */

/** Initializes the library. */
s32 sceNetAdhocInit(void);
/** Terminates the library; fails with SCE_NET_ADHOC_ERROR_BUSY while a thread waits for a socket. */
s32 sceNetAdhocTerm(void);

/** Waits for events of several sockets. Returns the number of sockets with events. The timeout is in microseconds. */
s32 sceNetAdhocPollSocket(SceNetAdhocPollSd *sds, s32 count, u32 timeout, s32 flag);
s32 sceNetAdhocSetSocketAlert(s32 id, s32 flag);
s32 sceNetAdhocGetSocketAlert(s32 id, s32 *flag);

/* Opens a datagram socket. Returns the socket ID. A port of 0 chooses a free one. */
s32 sceNetAdhocPdpCreate(const u8 *addr, u16 port, u32 bufSize, s32 flag);
s32 sceNetAdhocPdpSend(s32 id, const u8 *destAddr, u16 destPort, const void *data, s32 len, u32 timeout, s32 flag);
/* addr and port receive the sender's, len holds the size of data and receives the size of the datagram. */
s32 sceNetAdhocPdpRecv(s32 id, u8 *addr, u16 *port, void *data, s32 *len, u32 timeout, s32 flag);
/* The same; info receives the signal strength and rate of the datagram (uOFW name). */
s32 sceNetAdhocPdpRecvWithRfInfo(s32 id, u8 *addr, u16 *port, void *data, s32 *len, u32 timeout, s32 flag,
                                 SceNetAdhocPdpRfInfo *info);
s32 sceNetAdhocPdpDelete(s32 id, s32 flag);
/* bufLen holds the size of stat and receives the size used, or needed if stat is NULL. */
s32 sceNetAdhocGetPdpStat(s32 *bufLen, SceNetAdhocPdpStat *stat);

/* Opens a socket which connects to destAddr:destPort. Returns the socket ID. */
s32 sceNetAdhocPtpOpen(u8 *srcAddr, u16 srcPort, u8 *destAddr, u16 destPort, u32 bufSize, u32 retryDelay,
                       s32 retryCount, s32 flag);
s32 sceNetAdhocPtpConnect(s32 id, u32 timeout, s32 flag);
/* Opens a listening socket. Returns the socket ID. */
s32 sceNetAdhocPtpListen(u8 *srcAddr, u16 srcPort, u32 bufSize, u32 retryDelay, s32 retryCount, s32 backlog,
                         s32 flag);
/* Returns the ID of the accepted socket; addr and port receive the peer's. */
s32 sceNetAdhocPtpAccept(s32 id, u8 *addr, u16 *port, u32 timeout, s32 flag);
s32 sceNetAdhocPtpSend(s32 id, const void *data, s32 *len, u32 timeout, s32 flag);
s32 sceNetAdhocPtpRecv(s32 id, void *data, s32 *len, u32 timeout, s32 flag);
s32 sceNetAdhocPtpFlush(s32 id, u32 timeout, s32 flag);
s32 sceNetAdhocPtpClose(s32 id, s32 flag);
s32 sceNetAdhocGetPtpStat(s32 *bufLen, SceNetAdhocPtpStat *stat);

/* Creates the buffer of this PSP, which the other members receive. */
s32 sceNetAdhocGameModeCreateMaster(void *data, SceSize size);
/* Creates the buffer for the data of the member addr. Returns its ID. */
s32 sceNetAdhocGameModeCreateReplica(const u8 *addr, void *data, SceSize size);
s32 sceNetAdhocGameModeUpdateMaster(void);
s32 sceNetAdhocGameModeUpdateReplica(s32 id, SceNetAdhocGameModeOptData *opt);
s32 sceNetAdhocGameModeDeleteMaster(void);
s32 sceNetAdhocGameModeDeleteReplica(s32 id);

/* sceNetAdhoc_lib */

/* The same, but keeps all 32 bits of the flag. */
s32 sceNetAdhocGameModeUpdateReplicaInternal(s32 id, SceNetAdhocGameModeOptData *opt);
/* Clear/read the PDP and PTP statistics (24 and 124 bytes of counters). */
void sceNetAdhocPdpResetPerformanceCounter(void);
s32 sceNetAdhocPdpGetPerformanceCounter(void *stat);
void sceNetAdhocPtpResetPerformanceCounter(void);
s32 sceNetAdhocPtpGetPerformanceCounter(void *stat);

#endif /* PSPNET_ADHOC_H */
