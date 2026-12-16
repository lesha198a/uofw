/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef SEMAWM_H
#define SEMAWM_H

#include "common_header.h"

/*
 * sceSemawm (semawm.prx): the cryptography of the activation of a PSP from a PS3 (see usbstorboot.prx). What these
 * functions compute is unknown; their uses there are noted below. ctx is a 64-byte area owned by the caller.
 */

/* Starts a session. Returns < 0 on error. */
s32 sceSemawm_D5907D5D(void);
/* Ends the session started by sceSemawm_D5907D5D(). */
s32 sceSemawm_9C751D09(void);
/* First authentication step: computes the 32-byte answer out to the 32-byte challenge in. Returns 0 on success. */
s32 sceSemawm_0ABCA2E5(void *ctx, void *in, void *out);
/* Second authentication step, same buffers as sceSemawm_0ABCA2E5(). Returns 0 on success. */
s32 sceSemawm_82469912(void *ctx, void *in, void *out);
/* Decrypts and checks size bytes of buf in place, with the key of the session. Returns < 0 on error. */
s32 sceSemawm_BA4684DB(void *ctx, void *buf, SceSize size);

#endif /* SEMAWM_H */
