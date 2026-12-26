/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* The sysctl functions of NetBSD 1.5's sys/kern/kern_sysctl.c which pspnet_inet uses, see uipc_syscalls.c. */

#ifndef INET_SYSCTL_H
#define INET_SYSCTL_H

#include <common/types.h>

#define CTL_NET         4
#define CTL_MAXNAME     12

s32 sysctl_int(void *oldp, u32 *oldlenp, void *newp, u32 newlen, s32 *valp);
s32 sysctl_rdint(void *oldp, u32 *oldlenp, void *newp, s32 val);
s32 sysctl_rdstruct(void *oldp, u32 *oldlenp, void *newp, void *sp, s32 len);

/* uipc_domain.c: sysctl() of the CTL_NET names */
s32 net_sysctl(s32 *name, u32 namelen, void *oldp, u32 *oldlenp, void *newp, u32 newlen);

#endif /* INET_SYSCTL_H */
