/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef OPENPSID_INT_H
#define OPENPSID_INT_H

#include <common_header.h>

/* Return values of the certificate readers (0x000000E8, 0x000001C4). */
#define OPENPSID_ERROR_CERT_INVALID     0xC0520001
#define OPENPSID_ERROR_CERT_NOT_FOUND   0xC0520002

/* Return values of the PCACT and MLNPSNL authentication functions (no official names known). */
#define OPENPSID_ERROR_AUTH_INVALID_ARGUMENT    0x80520330
#define OPENPSID_ERROR_AUTH_INVALID_DATA        0x80520331
#define OPENPSID_ERROR_AUTH_PRNG                0x80520332
#define OPENPSID_ERROR_AUTH_KIRK_DECRYPT        0x80520333
#define OPENPSID_ERROR_AUTH_KIRK_ENCRYPT        0x80520334
#define OPENPSID_ERROR_AUTH_KIRK_HASH           0x80520335
#define OPENPSID_ERROR_AUTH_SEMAPHORE           0x80520336
#define OPENPSID_ERROR_AUTH_HASH_MISMATCH       0x80520337
#define OPENPSID_ERROR_AUTH_SESSION_MISMATCH    0x80520338
#define OPENPSID_ERROR_AUTH_CONSOLE_ID          0x80520340

/* Return values of the M1 functions (no official names known). */
#define OPENPSID_ERROR_M1_INVALID_ARGUMENT      0x80520400
#define OPENPSID_ERROR_M1_PRNG                  0x80520401
#define OPENPSID_ERROR_M1_KIRK_DECRYPT          0x80520402
#define OPENPSID_ERROR_M1_KIRK_ENCRYPT          0x80520403
#define OPENPSID_ERROR_M1_KIRK_ENCRYPT_FUSE     0x80520404
#define OPENPSID_ERROR_M1_KIRK_HASH             0x80520405
#define OPENPSID_ERROR_M1_SEMAPHORE             0x80520406
#define OPENPSID_ERROR_M1_QTGP3                 0x80520407
#define OPENPSID_ERROR_M1_QTGP2                 0x80520408
#define OPENPSID_ERROR_M1_RTC                   0x80520409
#define OPENPSID_ERROR_M1_KIRK_SIGN             0x8052040A
#define OPENPSID_ERROR_M1_NO_UMD_DATA           0x8052040B

/* Every copy and clear loop of the original has an index of its own, hence macros. */
#define OPENPSID_COPY(dst, src, size) \
    do { \
        u32 n_; \
        for (n_ = 0; n_ < (size); n_++) \
            (dst)[n_] = (src)[n_]; \
    } while (0)

#define OPENPSID_CLEAR(buf, size) \
    do { \
        u32 n_; \
        for (n_ = 0; n_ < (size); n_++) \
            (buf)[n_] = 0; \
    } while (0)

/* Semaphore protecting the work areas of the whole module (0x00004540, defined in ddrdb.c). */
extern SceUID g_semaId;

#endif /* OPENPSID_INT_H */
