/* Copyright (C) 2011 - 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/net/pspnet.h
 *
 * Helpers of pspnet.prx (sceNet_lib) and of ifhandle.prx (sceNetIfhandle_lib), only those uOFW modules use so far.
 */

#ifndef PSPNET_H
#define PSPNET_H

#include <common/types.h>

/* sceNet */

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

/** A function to call later (struct callout of NetBSD). */
typedef struct {
    u32 unk0[9];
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
