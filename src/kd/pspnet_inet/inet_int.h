/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* What the files of pspnet_inet share that does not come from NetBSD. */

#ifndef INET_INT_H
#define INET_INT_H

#include <common_imp.h>
#include <net/mbuf.h>
#include <net/pspnet.h>
#include <usersystemlib_kernel.h>

/* The error numbers of the C library of the PSP SDK (newlib), not those of NetBSD. */
#define ESRCH           3
#define EAGAIN          11
#define EEXIST          17
#define EINVAL          22
#define EOPNOTSUPP      95
#define ENOBUFS         105
#define EAFNOSUPPORT    106
#define EADDRINUSE      112
#define ENETUNREACH     114
#define EHOSTUNREACH    118
#define EADDRNOTAVAIL   125

/** Ticks per second of _sce_pspnet_callout_reset(). */
#define HZ              100

/* The built-ins match the original code, the asm of pspWsbw() does not. */
#define ntohl(x)        ((u32)__builtin_allegrex_wsbw(x))
#define htonl(x)        ((u32)__builtin_allegrex_wsbw(x))
#define ntohs(x)        ((u16)__builtin_allegrex_wsbh(x))
#define htons(x)        ((u16)__builtin_allegrex_wsbh(x))

#endif /* INET_INT_H */
