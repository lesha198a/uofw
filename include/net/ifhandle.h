/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/net/ifhandle.h
 *
 * ifhandle.prx (sceNet_Service): connects the network drivers (kernel) to the network libraries (user mode).
 *
 * A driver owns a handle, which holds its callbacks and its send queue. The struct ifnet behind it is allocated from
 * the heap of the network libraries, so both sides can access it. The names of the structs and their fields are uOFW's,
 * but the queues and lists are those of NetBSD.
 */

#ifndef NET_IFHANDLE_H
#define NET_IFHANDLE_H

#include <common/types.h>

#include <net/mbuf.h>

/** Maximum number of interfaces. */
#define SCE_NET_IFHANDLE_MAX            8

#define SCE_NET_IFHANDLE_NAME_SIZE      16

/** Bits set in the event flag given to sceNetIfhandleInit(). */
#define SCE_NET_IFHANDLE_EVENT_ATTACH_ETHER     0x01
#define SCE_NET_IFHANDLE_EVENT_DETACH_ETHER     0x02
#define SCE_NET_IFHANDLE_EVENT_RECEIVED         0x04 /* A packet was added to the receive queue. */
#define SCE_NET_IFHANDLE_EVENT_SENT             0x08 /* A driver took a packet from its send queue. */
#define SCE_NET_IFHANDLE_EVENT_ATTACH_PPP       0x20
#define SCE_NET_IFHANDLE_EVENT_DETACH_PPP       0x40

/** struct ifqueue of NetBSD: packets linked by m_nextpkt. */
typedef struct {
    struct mbuf *head; /* 0 */
    struct mbuf *tail; /* 4 */
    s32 len; /* 8 */
    s32 maxLen; /* 12: not used by ifhandle */
    s32 drops; /* 16: not used by ifhandle */
} SceNetIfQueue; /* size: 20 */

/** An event of an interface, in a TAILQ. */
typedef struct SceNetIfEvent {
    struct SceNetIfEvent *next; /* 0 */
    struct SceNetIfEvent **prev; /* 4: address of the next field of the previous element */
    s32 event; /* 8 */
    s32 arg; /* 12 */
} SceNetIfEvent; /* size: 16 */

typedef struct {
    u8 data[6];
} SceNetIfEtherAddr;

/** The start of the struct ifnet of the network libraries. */
typedef struct {
    u8 unk0[20]; /* 0 */
    char name[SCE_NET_IFHANDLE_NAME_SIZE]; /* 20 */
    u8 unk36[200]; /* 36 */
    SceNetIfEtherAddr etherAddr; /* 236 */
    u8 unk242[14]; /* 242 */
    SceUID ioctlSema; /* 256: signaled when the driver has completed an ioctl */
    SceUID ioctlOkSema; /* 260 */
    s32 unk264; /* 264 */
    s32 ioctlResult; /* 268 */
    SceNetIfEvent *eventHead; /* 272 */
    SceNetIfEvent **eventTail; /* 276 */
    SceUID eventFlag; /* 280: event flag to set when an event is added to the list, or 0 */
    u32 eventFlagBits; /* 284 */
    u8 unk288[32]; /* 288 */
} SceNetIfnet; /* size: 320, more for PPP */

/** The handle of a driver. */
typedef struct SceNetIfHandle {
    SceNetIfnet *ifp; /* 0 */
    void *driverData; /* 4 */
    s32 (*up)(struct SceNetIfHandle *handle); /* 8 */
    s32 (*down)(struct SceNetIfHandle *handle); /* 12 */
    s32 (*start)(struct SceNetIfHandle *handle); /* 16: packets were added to the send queue */
    /* 20: ptrs holds the pointers found in data, already checked against the rights of the caller. */
    s32 (*ioctl)(struct SceNetIfHandle *handle, s32 cmd, void *data, void **ptrs);
    SceNetIfQueue sendQueue; /* 24 */
} SceNetIfHandle; /* size: 44 */

/** Hook of pspnet_adhoc_auth for a packet. */
typedef s32 (*SceNetAdhocAuthHook)(struct mbuf *m);

/** Statistics of the heap of the network libraries. */
typedef struct {
    s32 poolSize; /* 0 */
    s32 maxUsed; /* 4: the most memory in use so far */
    s32 freeSize; /* 8 */
} SceNetIfMallocStat; /* size: 12 */

/* sceNetIfhandle_lib: for the network libraries */

/**
 * Initializes the interface table and the receive queue.
 *
 * @param eventFlag The event flag to tell the network libraries about events.
 *
 * @return 0 on success, SCE_NET_ERROR_INVALID_ARG if the event flag is invalid.
 */
s32 sceNetIfhandleInit(SceUID eventFlag);
void sceNetIfhandleTerm(void);

/** Calls the up callback of the driver of an interface. */
void sceNetIfhandleIfUp(SceNetIfnet *ifp);
/** Calls the down callback of the driver of an interface. */
void sceNetIfhandleIfDown(SceNetIfnet *ifp);
/** Adds a packet to the send queue of an interface and starts its driver. */
void sceNetIfhandleIfStart(SceNetIfnet *ifp, struct mbuf *m);
/** Calls the ioctl callback of the driver of an interface. */
void sceNetIfhandleIfIoctl(SceNetIfnet *ifp, s32 cmd, void *data);
/** Takes a packet from the receive queue, returns NULL if it is empty. */
struct mbuf *sceNetIfhandleIfDequeue(void);

/**
 * Gets the interface a driver is waiting to attach/detach, and the semaphore to signal when that is done.
 *
 * @return 0 on success, SCE_NET_ERROR_NO_REQUEST if no driver is waiting.
 */
s32 sceNetIfhandleGetAttachEther(SceNetIfnet **ifp, SceUID *sema);
s32 sceNetIfhandleGetDetachEther(SceNetIfnet **ifp, SceUID *sema);
s32 sceNetIfhandleGetAttachPpp(SceNetIfnet **ifp, SceUID *sema);
s32 sceNetIfhandleGetDetachPpp(SceNetIfnet **ifp, SceUID *sema);

/** Semaphore functions restricted to the semaphores of ifhandle. */
s32 sceNetIfhandleSignalSema(SceUID sema, s32 signal);
s32 sceNetIfhandleWaitSema(SceUID sema, s32 signal, u32 *timeout);
s32 sceNetIfhandlePollSema(SceUID sema, s32 signal);

/**
 * Creates the heap of the network libraries.
 *
 * @param partition The memory partition, 2 or 5. Always 2 if the version of sceNet_Library is 1.1.
 * @param size The size of the heap. With sceNet_Library 1.1, the size is the first argument instead.
 *
 * @return >= 0 on success, otherwise < 0.
 */
s32 _sce_pspnet_arch_malloc_init(s32 partition, s32 size);
/** Deletes the heap of the network libraries. */
s32 _sce_pspnet_arch_malloc_term(void);
s32 sceNetGetMallocStatInternal(SceNetIfMallocStat *stat);

/** Looks up whether the running game needs special parameters. Called by sceNetIfhandleInit(). */
void sceNetConsistentInit(void);
/** Forgets the special parameters of the game. */
void sceNetConsistentTerm(void);
/** Gets special parameter 0 - 3 of the running game, 0 if it has none. */
s32 sceNetConsistentGetValue(s32 index);

/* sceNetIfhandle_driver: for the drivers, in addition to the above */

s32 sceNetCreateIfhandleEther(SceNetIfHandle *handle);
s32 sceNetCreateIfhandlePpp(SceNetIfHandle *handle);
s32 sceNetDestroyIfhandleEther(SceNetIfHandle *handle);
s32 sceNetDestroyIfhandlePpp(SceNetIfHandle *handle);

/** Attaches an interface; waits until the network libraries have done so. */
s32 sceNetAttachIfhandleEther(SceNetIfHandle *handle, const SceNetIfEtherAddr *addr, const char *name);
s32 sceNetAttachIfhandlePpp(SceNetIfHandle *handle, const char *name);
/** Detaches an interface and frees its packets; waits until the network libraries have done so. */
s32 sceNetDetachIfhandleEther(SceNetIfHandle *handle);
s32 sceNetDetachIfhandlePpp(SceNetIfHandle *handle);

/** Adds a received packet to the receive queue. */
void sceNetIfEnqueue(SceNetIfHandle *handle, struct mbuf *m);
void sceNetIfEnqueuePpp(SceNetIfHandle *handle, struct mbuf *m);
/** Takes the next packet to send from the send queue, returns NULL if it is empty. */
struct mbuf *sceNetIfDequeue(SceNetIfHandle *handle);
/** Puts a packet back at the start of the send queue. */
void sceNetIfPrepend(SceNetIfHandle *handle, struct mbuf *m);

/** Completes an ioctl; the second argument is not used. */
void sceNetSendIfEvent(SceNetIfHandle *handle, s32 unused, s32 result);
/** Adds an event to the event list of an interface, if someone listens to it. */
void sceNetFlagIfEvent(SceNetIfHandle *handle, s32 event, s32 arg);

/** Sets the driver data of a handle. */
s32 sceNetSetIfhandleOpt(SceNetIfHandle *handle, void *driverData);
/** Gets the driver data of a handle. */
void *sceNetGetIfhandleOpt(SceNetIfHandle *handle);
/** Finds a handle by interface name, returns NULL if there is none. */
SceNetIfHandle *_sce_pspnet_ifhandle_by_name(const char *name);
/** Gets the MAC address of an interface. */
s32 _sce_pspnet_ifhandle_mac_addr(SceNetIfHandle *handle, SceNetIfEtherAddr *addr);

/**
 * Sets the hooks of pspnet_adhoc_auth. They return < 0 to have the packet dropped.
 *
 * @param received Called for received data packets.
 * @param sending Called for packets to send with the flag M_ADHOC_AUTH.
 * @param control Called for received authentication packets, which it consumes.
 */
s32 _sce_pspnet_ifhandle_start_of_adhoc_auth_module_in_ifhandle(SceNetAdhocAuthHook received,
                                                                SceNetAdhocAuthHook sending,
                                                                SceNetAdhocAuthHook control);
/** Removes the hooks of pspnet_adhoc_auth. */
s32 _sce_pspnet_ifhandle_stop_of_adhoc_auth_module_in_ifhandle(void);

/* sceNetIfhandle */

/** Gets/sets the packet drop rate of the WLAN driver, to test bad connections. */
s32 sceNetGetDropRate(u32 *dropRate, u32 *dropDuration);
s32 sceNetSetDropRate(u32 dropRate, u32 dropDuration);

#endif /* NET_IFHANDLE_H */
