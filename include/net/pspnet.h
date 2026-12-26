/* Copyright (C) 2011 - 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/net/pspnet.h
 *
 * pspnet.prx (sceNet_Library; the libraries sceNet and sceNet_lib) and helpers of ifhandle.prx (sceNetIfhandle_lib),
 * only those uOFW modules use so far. The hooks pspnet_inet and pspnet_adhoc register (the _sce_pspnet_start_of_*()
 * functions) use types of those modules and are declared there.
 */

#ifndef PSPNET_H
#define PSPNET_H

#include <common/types.h>

#include <stdarg.h>

#include <net/ifhandle.h>

/* sceNet */

/**
 * Initializes the network libraries.
 *
 * @param poolSize The size of the memory pool.
 * @param calloutPriority The priority of the callout thread.
 * @param calloutStack Not used, the stack of the thread has 4096 bytes.
 * @param netintrPriority The priority of the netintr thread.
 * @param netintrStack Not used, the stack of the thread has 4096 bytes.
 *
 * @return 0 on success, otherwise < 0.
 */
s32 sceNetInit(SceSize poolSize, s32 calloutPriority, SceSize calloutStack, s32 netintrPriority, SceSize netintrStack);
s32 sceNetTerm(void);
/** Aborts the call of the network libraries a thread waits in. */
s32 sceNetThreadAbort(SceUID thid);
/** Gets the statistics of the memory pool. */
s32 sceNetGetMallocStat(SceNetIfMallocStat *stat);
/** Writes an Ethernet address as "xx:xx:xx:xx:xx:xx". */
void sceNetEtherNtostr(const u8 *addr, char *str);
/** Parses an Ethernet address. */
void sceNetEtherStrton(const char *str, u8 *addr);

/* The packet filter, like read(), write(), ioctl() and poll() of a BSD /dev/bpf. */
s32 sceNetBpfOpen(void);
s32 sceNetBpfClose(u32 unit);
s32 sceNetBpfRead(u32 unit, void *buf, u32 size);
s32 sceNetBpfWrite(u32 unit, void *buf, u32 size);
s32 sceNetBpfIoctl(u32 unit, u32 cmd, void *data);
s32 sceNetBpfPoll(u32 unit, s32 events, s32 timeout);

/**
 * Gets the MAC address of this PSP.
 *
 * @param addr Receives the 6 bytes of the address.
 *
 * @return 0 on success, otherwise < 0.
 */
s32 sceNetGetLocalEtherAddr(u8 *addr);

/** Frees the per thread data the network libraries keep for a thread. */
s32 sceNetFreeThreadinfo(SceUID thid);

/* sceNet_lib */

/**
 * Gets a random number.
 *
 * @return The random number.
 */
u32 sceNetRand(void);

/**
 * Compares two memory blocks, like memcmp().
 *
 * @return 0 if they are equal, otherwise < 0 or > 0.
 */
s32 sceNetMemcmp(const void *s1, const void *s2, SceSize n);

/* Like strlen(), strcpy(), strncpy() and strchr(). */
SceSize sceNetStrlen(const char *s);
char *sceNetStrcpy(char *dst, const char *src);
char *sceNetStrncpy(char *dst, const char *src, SceSize n);
char *sceNetStrchr(const char *s, s32 c);
/* Like strncmp(), bcmp(), bcopy() and bzero(). */
s32 sceNetStrncmp(const char *s1, const char *s2, SceSize n);
s32 sceNetBcmp(const void *s1, const void *s2, SceSize n);
void sceNetBcopy(const void *src, void *dst, SceSize n);
void sceNetBzero(void *dst, SceSize n);
void *sceNetMemmove(void *dst, const void *src, SceSize n);

/* Like memcpy(), memset(), memchr(), strcmp(), strcat(), strrchr(), strcasecmp() and strncasecmp(). */
void *sceNetMemcpy(void *dst, const void *src, SceSize n);
void *sceNetMemset(void *dst, s32 c, SceSize n);
void *sceNetMemchr(const void *s, s32 c, SceSize n);
s32 sceNetStrcmp(const char *s1, const char *s2);
char *sceNetStrcat(char *dst, const char *src);
char *sceNetStrrchr(const char *s, s32 c);
s32 sceNetStrcasecmp(const char *s1, const char *s2);
s32 sceNetStrncasecmp(const char *s1, const char *s2, SceSize n);
s32 sceNetToupper(s32 c);
s32 sceNetTolower(s32 c);
/* Like sprintf(), vsprintf(), strtoul(), strtoull() and atoi(). */
s32 sceNetSprintf(char *buf, const char *format, ...);
s32 sceNetVsprintf(char *buf, const char *format, va_list args);
u32 sceNetStrtoul(const char *s, char **end, s32 base);
u64 sceNetStrtoull(const char *s, char **end, s32 base);
s32 sceNetAtoi(const char *s);

/* HMAC-SHA1. The context is 161 bytes: the SHA1 context (96) and the outer pad (65). */
s32 sceNetHmacSha1Init(void *ctx, const u8 *key, s32 keyLen);
s32 sceNetHmacSha1Transform(void *ctx, const void *data, u32 size);
s32 sceNetHmacSha1Final(u8 *digest, void *ctx);
s32 sceNetHmacSha1(const void *data, u32 size, const u8 *key, s32 keyLen, u8 *digest);

/*
 * The configuration of an interface, by its name (ioctls of NetBSD and of the WLAN driver).
 */
s32 sceNetConfig80211ScanJoinRequest(const char *ifname, const void *ssid, u32 ssidLen, const void *key, u32 keyLen,
    void *auth);
s32 sceNetConfig80211InfraScanJoinRequest(const char *ifname, const void *ssid, u32 ssidLen, void *wep, void *auth);
s32 sceNetConfig80211ScanCreateRequest(const char *ifname, const void *ssid, u32 ssidLen, u32 channel);
s32 sceNetConfig80211ScanRequest(const char *ifname, void *request, u32 *size, void *buf, u32 *status);
s32 sceNetConfig80211CreateRequest(const char *ifname, void *request, u32 *status);
s32 sceNetConfig80211JoinRequest(const char *ifname, void *request, u32 *status);
s32 sceNetConfig80211LeaveRequest(const char *ifname, u32 *status);
s32 sceNetConfig80211GetIfInfo(const char *ifname, s32 type, void *info);
s32 sceNetConfig80211GetBssDesc(const char *ifname, void *bss);
s32 sceNetConfig80211SetConf(const char *ifname, void *conf);
s32 sceNetConfig80211GetConf(const char *ifname, void *conf);
s32 sceNetConfig80211SetAuth(const char *ifname, void *auth);
s32 sceNetConfig80211GetAuth(const char *ifname, void *auth);
s32 sceNetConfig80211SetPowerSave(const char *ifname, void *mode);
s32 sceNetConfig80211GetPowerSave(const char *ifname, u32 *mode);
s32 sceNetConfig80211EnterGameMode(const char *ifname, u32 type, u32 flags, u32 *status);
s32 sceNetConfigUpInterface(const char *ifname);
s32 sceNetConfigDownInterface(const char *ifname);
s32 sceNetConfigGetEtherAddr(const char *ifname, u8 *addr);
s32 sceNetConfigGetIfEvent(const char *ifname, u32 *event, u32 *arg);
s32 sceNetConfigSetIfEventFlag(const char *ifname, u32 eventFlag, u32 bits);
s32 sceNetConfigGetIfEventFlag(const char *ifname, u32 *eventFlag, u32 *bits);
s32 sceNetConfigAddMulticastAddr(const char *ifname, const u8 *addr);
s32 sceNetConfigDelMulticastAddr(const char *ifname, const u8 *addr);

/**
 * Looks up the character type flags of a character (bit 0: upper case letter).
 */
s32 sceNetLook_ctype_table(s32 c);

/** Gets the seconds since the start of the system. */
u32 sceNetGetSystemClockSec(void);

/** Frees an interface address (ifafree() of NetBSD). */
void _sce_pspnet_ifafree(void *ifa);

/**
 * Takes the lock of the network libraries, a recursive mutex. It stands for all the spl functions of NetBSD.
 *
 * @return The value to pass to _sce_pspnet_splunlock(): 1, or < 0 if the lock was not taken.
 */
s32 _sce_pspnet_spllock(void);
s32 _sce_pspnet_splunlock(s32 s);

/**
 * Allocates a hash table of list heads.
 *
 * @param elements The number of entries, rounded up to a power of 2.
 * @param hashMask Receives the number of entries - 1.
 *
 * @return The table, or NULL.
 */
void *_sce_pspnet_hashinit(s32 elements, u32 *hashMask);

/**
 * A function to call later (struct callout of NetBSD). The fields belong to pspnet.prx.
 */
typedef struct SceNetCallout {
    struct SceNetCallout *c_ready_next; /* 0: on the list of callouts to run */
    struct SceNetCallout **c_ready_prev; /* 4 */
    struct SceNetCallout *c_next; /* 8: on the list of callouts waiting for their alarm */
    struct SceNetCallout **c_prev; /* 12 */
    void (*c_func)(void *arg); /* 16 */
    void *c_arg; /* 20 */
    u32 c_time; /* 24: in microseconds */
    u32 c_flags; /* 28 */
    s32 c_alarm; /* 32 */
} SceNetCallout; /* size: 36 */

void _sce_pspnet_callout_init(SceNetCallout *callout);
/** Schedules a call of func(arg) in the given number of 1/100 seconds. */
void _sce_pspnet_callout_reset(SceNetCallout *callout, u32 ticks, void (*func)(void *arg), void *arg);

/* sceNetIfhandle_lib */

/**
 * Allocates memory from the heap of the network libraries.
 *
 * @param size The size to allocate.
 *
 * @return The allocated block, or NULL.
 */
void *sceNetMallocInternal(SceSize size);

/**
 * Frees a block allocated by sceNetMallocInternal().
 *
 * @param ptr The block to free.
 */
void sceNetFreeInternal(void *ptr);

#endif /* PSPNET_H */
