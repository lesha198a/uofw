/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/net/pspnet_adhoc_download.h
 *
 * sceNetAdhocDownload_Library (pspnet_adhoc_download.prx): sends a piece of data (a game demo, for instance) from one
 * PSP to others over ad hoc PTP sockets. A server sends to one client at a time, a "distribution server" to several
 * at once; a client lists the servers, asks one for a session and receives the data.
 *
 * The names of the structures, error codes and of the functions written with a hexadecimal suffix are uOFW names or
 * unknown.
 */

#ifndef PSPNET_ADHOC_DOWNLOAD_H
#define PSPNET_ADHOC_DOWNLOAD_H

#include <common/types.h>

#define SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_INITIALIZED        0x80410C01
#define SCE_NET_ADHOC_DOWNLOAD_ERROR_ALREADY_INITIALIZED    0x80410C02
#define SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_ARG            0x80410C03
#define SCE_NET_ADHOC_DOWNLOAD_ERROR_BUSY                   0x80410C04 /* Created already / not deleted yet. */
#define SCE_NET_ADHOC_DOWNLOAD_ERROR_NOT_CREATED            0x80410C05
#define SCE_NET_ADHOC_DOWNLOAD_ERROR_NO_MEMORY              0x80410C06
#define SCE_NET_ADHOC_DOWNLOAD_ERROR_INVALID_STATE          0x80410C07
#define SCE_NET_ADHOC_DOWNLOAD_ERROR_SESSION_NOT_ACCEPTED   0x80410C08 /* The client is gone. */
#define SCE_NET_ADHOC_DOWNLOAD_ERROR_SESSION_REJECTED       0x80410C09 /* The server refused. */
#define SCE_NET_ADHOC_DOWNLOAD_ERROR_ABORTED                0x80410C0A
#define SCE_NET_ADHOC_DOWNLOAD_ERROR_SEND_CALLBACK          0x80410C0B
#define SCE_NET_ADHOC_DOWNLOAD_ERROR_RECV_CALLBACK          0x80410C0C

/* The answers to a session request, for sceNetAdhocDownloadReplySession(). */
#define SCE_NET_ADHOC_DOWNLOAD_REPLY_REJECT                 0
#define SCE_NET_ADHOC_DOWNLOAD_REPLY_ACCEPT                 1
#define SCE_NET_ADHOC_DOWNLOAD_REPLY_STOP_LISTENING         2 /* Stop announcing the server. */

#define SCE_NET_ADHOC_DOWNLOAD_NICKNAME_LEN                 128

/** The progress of a server's transfer, updated by the library. It is also the argument of the request callback. */
typedef struct {
    /** The size of the structure; the other fields are only written if it is at least 16. */
    SceSize size;
    /** Set to 0x20000 when the server is created. */
    u32 version;
    /** The number of bytes to send. */
    u32 totalSize;
    /** The number of bytes sent so far. */
    u32 sentSize;
} SceNetAdhocDownloadProgress; /* Size of SceNetAdhocDownloadProgress: 16 */

/** Called when a client asks a server for a session; answer with sceNetAdhocDownloadReplySession(). */
typedef void (*SceNetAdhocDownloadRequestHandler)(SceNetAdhocDownloadProgress *progress, u8 *addr, char *nickname);

/** Called when a client finds a server or its data changes. */
typedef void (*SceNetAdhocDownloadServerHandler)(void *arg, u8 *addr, char *nickname, u32 dataLen, void *data,
                                                 void *extra);

/** Gives the server the next chunk to send. Returns < 0 to stop. */
typedef s32 (*SceNetAdhocDownloadSendHandler)(void *arg, void **data, s32 *len);

/** Receives a chunk on the client. Returns < 0 to stop. */
typedef s32 (*SceNetAdhocDownloadRecvHandler)(void *arg, u32 totalSize, void *data, s32 len);

/** Gives a distribution server the chunk at offset for one of its workers. Returns < 0 to stop. */
typedef s32 (*SceNetAdhocDownloadDistributeHandler)(s32 workerId, void *arg, s32 offset, void **data, s32 *len);

/** An entry of the list of sceNetAdhocDownloadGetServerList(). Its data (and extra data) follow it. */
typedef struct SceNetAdhocDownloadServerInfo {
    struct SceNetAdhocDownloadServerInfo *next;
    u32 dataLen;
    void *data;
    char nickname[SCE_NET_ADHOC_DOWNLOAD_NICKNAME_LEN]; // 12
    /** 8 bytes of extra data, or NULL. */
    void *extra; // 140
    u8 addr[6]; // 144
    u8 padding[2]; // 150
} SceNetAdhocDownloadServerInfo; /* Size of SceNetAdhocDownloadServerInfo: 152 */

/** The status of one worker of a distribution server, see sceNetAdhocDistributeGetWorkerStatus(). */
typedef struct {
    /** 0: stopped, 1: waiting for a client, 2: selecting it, 3: sending, 4: done. */
    s32 state;
    /** The result of the last transfer. */
    s32 result;
    u8 addr[6]; // 8
    u8 padding[2]; // 14
    char nickname[SCE_NET_ADHOC_DOWNLOAD_NICKNAME_LEN]; // 16
    u32 totalSize; // 144
    u32 sentSize; // 148
} SceNetAdhocDownloadWorkerStatus; /* Size of SceNetAdhocDownloadWorkerStatus: 152 */

/* Server */

s32 sceNetAdhocDownloadInitServer(SceSize poolSize);
s32 sceNetAdhocDownloadInitServerWithMpid(SceSize poolSize, s32 partition);
s32 sceNetAdhocDownloadTermServer(void);
/* extra is NULL or 8 bytes. */
s32 sceNetAdhocDownloadCreateServer(SceSize dataLen, const void *data, const void *extra,
                                    SceNetAdhocDownloadRequestHandler handler, SceNetAdhocDownloadProgress *progress);
s32 sceNetAdhocDownloadDeleteServer(void);
s32 sceNetAdhocDownloadStartServer(s32 eventPriority, s32 eventStackSize, s32 inputPriority, s32 inputStackSize);
s32 sceNetAdhocDownloadStartServerWithMpid(s32 eventPriority, s32 eventStackSize, s32 eventPartition, s32 inputPriority,
                                           s32 inputStackSize, s32 inputPartition);
s32 sceNetAdhocDownloadStopServer(void);
s32 sceNetAdhocDownloadReplySession(u8 *addr, s32 reply);
s32 sceNetAdhocDownloadAbortReplySession(void);
s32 sceNetAdhocDownloadSend(s32 totalSize, void *arg, SceNetAdhocDownloadSendHandler handler);
s32 sceNetAdhocDownloadAbortSend(void);

/* Client */

s32 sceNetAdhocDownloadInitClient(SceSize poolSize);
s32 sceNetAdhocDownloadInitClientWithMpid(SceSize poolSize, s32 partition);
s32 sceNetAdhocDownloadTermClient(void);
s32 sceNetAdhocDownloadCreateClient(SceNetAdhocDownloadServerHandler handler, void *arg);
s32 sceNetAdhocDownloadDeleteClient(void);
s32 sceNetAdhocDownloadStartClient(s32 eventPriority, s32 eventStackSize, s32 inputPriority, s32 inputStackSize);
s32 sceNetAdhocDownloadStartClientWithMpid(s32 eventPriority, s32 eventStackSize, s32 eventPartition, s32 inputPriority,
                                           s32 inputStackSize, s32 inputPartition);
s32 sceNetAdhocDownloadStopClient(void);
/* bufLen: in: size of buf, out: size used (or needed, if buf is NULL). */
s32 sceNetAdhocDownloadGetServerList(s32 *bufLen, void *buf);
s32 sceNetAdhocDownloadRequestSession(u8 *addr);
s32 sceNetAdhocDownloadAbortRequestSession(void);
s32 sceNetAdhocDownloadRecv(void *buf, s32 bufSize, void *arg, SceNetAdhocDownloadRecvHandler handler);
s32 sceNetAdhocDownloadAbortRecv(void);

/* Distribution server */

/* Initialize (like sceNetAdhocDownloadInitServer() and sceNetAdhocDownloadInitServerWithMpid()). */
s32 sceNetAdhocDistributeInitServer(SceSize poolSize);
s32 sceNetAdhocDistributeInitServerWithMpid(SceSize poolSize, s32 partition);
/* Terminate. */
s32 sceNetAdhocDistributeTermServer(void);
/* Create. */
s32 sceNetAdhocDistributeCreateServer(s32 maxWorkers, s32 workerPriority, s32 workerStackSize, SceSize dataLen,
                                      const void *data, const void *extra, s32 totalSize, void *arg,
                                      SceNetAdhocDownloadDistributeHandler handler, s32 maxConcurrent);
s32 sceNetAdhocDistributeCreateServerWithMpid(s32 maxWorkers, s32 workerPriority, s32 workerStackSize,
                                              s32 workerPartition, SceSize dataLen, const void *data, const void *extra,
                                              s32 totalSize, void *arg, SceNetAdhocDownloadDistributeHandler handler,
                                              s32 maxConcurrent);
/* Delete. */
s32 sceNetAdhocDistributeDeleteServer(void);
/* Start. */
s32 sceNetAdhocDistributeStartServer(s32 eventPriority, s32 eventStackSize, s32 inputPriority, s32 inputStackSize);
s32 sceNetAdhocDistributeStartServerWithMpid(s32 eventPriority, s32 eventStackSize, s32 eventPartition,
                                             s32 inputPriority, s32 inputStackSize, s32 inputPartition);
/* Stop. */
s32 sceNetAdhocDistributeStopServer(void);
/* Lets a finished worker take the next client. */
s32 sceNetAdhocDistributeRestartWorker(s32 workerId);
/* Gets the status of a worker. */
s32 sceNetAdhocDistributeGetWorkerStatus(s32 workerId, SceNetAdhocDownloadWorkerStatus *status);

#endif /* PSPNET_ADHOC_DOWNLOAD_H */
