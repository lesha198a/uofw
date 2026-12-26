/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* The part of NetBSD 1.5's sys/sys/select.h that pspnet_inet uses. */

#ifndef INET_SELECT_H
#define INET_SELECT_H

#include <common/types.h>

/* Remembers who waits in select() or poll() for a socket buffer. Used by selrecord() and selwakeup(). */
struct selinfo {
    SceUID si_pid; /* 0: thread to be notified */
    s16 si_flags; /* 4 */
}; /* size: 8 */

#endif /* INET_SELECT_H */
