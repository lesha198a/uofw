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
