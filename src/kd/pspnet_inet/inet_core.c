/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * The start and end of pspnet_inet.prx 6.60, the address conversion functions and the error numbers. The parser of
 * sceNetInetInetAton() is inet_aton() of NetBSD's libc (inet_addr.c).
 */

#include "inet_int.h"

#include <net/pspnet_inet.h>

#include "queue.h"
#include "domain.h"
#include "if.h"
#include "route.h"
#include "socket.h"
#include "socketvar.h"
#include "in.h"
#include "in_var.h"
#include "ip.h"
#include "ip_var.h"
#include "if_ether.h"
#include "if_inarp.h"
#include "if_sppp.h"

SCE_MODULE_INFO("sceNetInet_Library", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 3);
SCE_SDK_VERSION(SDK_VERSION);

/* Stack needed to start, and to call the other functions of this file. */
#define INIT_STACK_SIZE 0xFD0
#define CALL_STACK_SIZE 0xFF0

#define INET_NTOA_SIZE  18

/* The result of inet_addr() for an invalid address. */
#define INADDR_NONE     0xFFFFFFFF

/* The character classes of sceNetLook_ctype_table(). */
#define CTYPE_LOWER     0x02
#define CTYPE_DIGIT     0x04
#define CTYPE_SPACE     0x08
#define CTYPE_HEX       0x40

static s32 inet_parse(const u8 *cp, struct in_addr *addr, s32 strict);

static char g_InetNtoaBuf[INET_NTOA_SIZE]; /* 0x00034A20 */
static s32 g_Initialized; /* 0x00034A34 */

/* Subroutine sceNetInetInetNtoa - Address 0x0002F494 */
char *sceNetInetInetNtoa(u32 addr)
{
    sceNetStrcpy(g_InetNtoaBuf, "[inet_ntoa error]");
    sceNetInetInetNtop(AF_INET, &addr, g_InetNtoaBuf, INET_NTOA_SIZE);
    return g_InetNtoaBuf;
}

/* Subroutine sceNetInetInetNtop - Address 0x0002F4E4 */
const char *sceNetInetInetNtop(s32 af, const void *src, char *dst, u32 size)
{
    char buf[16];
    struct proc *p;
    const u8 *cp = src;
    const char *ret = NULL;
    u32 len;
    s32 error;

    if (src == NULL || dst == NULL)
        return NULL;
    p = _sce_pspnet_thread_enter(&error);
    if (p == NULL)
        return NULL;
    if (af != AF_INET) {
        _sce_pspnet_thread_leave(p, EAFNOSUPPORT);
        return NULL;
    }
    len = sceNetSprintf(buf, "%u.%u.%u.%u", cp[0], cp[1], cp[2], cp[3]);
    if (len == 0 || len >= size) {
        _sce_pspnet_set_thread_errno(ENOSPC);
    } else {
        sceNetStrcpy(dst, buf);
        ret = dst;
    }
    _sce_pspnet_thread_leave(p, p->p_errno);
    return ret;
}

/* Subroutine sceNetInetInetPton - Address 0x0002F5E4 */
s32 sceNetInetInetPton(s32 af, const char *src, void *dst)
{
    struct proc *p;
    s32 ret;

    p = _sce_pspnet_thread_enter(&ret);
    if (p == NULL)
        return -1;
    if (af != AF_INET) {
        _sce_pspnet_thread_leave(p, EAFNOSUPPORT);
        return -1;
    }
    ret = inet_parse((const u8 *)src, dst, 1);
    _sce_pspnet_thread_leave(p, p->p_errno);
    return ret;
}

/* Subroutine sceNetInetInetAddr - Address 0x0002F67C */
u32 sceNetInetInetAddr(const char *cp)
{
    struct in_addr addr;

    if (inet_parse((const u8 *)cp, &addr, 0))
        return addr.s_addr;
    return INADDR_NONE;
}

/* Subroutine sceNetInetInetAton - Address 0x0002F6AC */
s32 sceNetInetInetAton(const char *cp, struct in_addr *addr)
{
    return inet_parse((const u8 *)cp, addr, 0);
}

/*
 * inet_aton(). With strict (sceNetInetInetPton()), only four decimal numbers are accepted.
 */
/* Subroutine inet_parse - Address 0x0002F6C8 */
static s32 inet_parse(const u8 *cp, struct in_addr *addr, s32 strict)
{
    u32 val;
    u32 base;
    u32 digit;
    u32 n;
    u32 parts[4];
    u32 *pp = parts;
    u32 c;

    if (cp == NULL)
        return 0;
    c = *cp;
    for (;;) {
        if (!(sceNetLook_ctype_table(c) & CTYPE_DIGIT))
            return 0;
        val = 0;
        base = 10;
        if (c == '0') {
            c = *++cp;
            if (c == 'x' || c == 'X') {
                base = 16;
                c = *++cp;
            } else if ((sceNetLook_ctype_table(c) & CTYPE_DIGIT) && c != '9') {
                base = 8;
            }
        }
        if (strict && base != 10)
            return 0;
        for (;;) {
            if (sceNetLook_ctype_table(c) & CTYPE_DIGIT) {
                digit = c - '0';
                if (digit >= base)
                    break;
                val = val * base + digit;
                c = *++cp;
            } else if (base == 16 && (sceNetLook_ctype_table(c) & (CTYPE_DIGIT | CTYPE_HEX))) {
                digit = c - ((sceNetLook_ctype_table(c) & CTYPE_LOWER) ? 'a' - 10 : 'A' - 10);
                if (digit >= 16)
                    break;
                val = (val << 4) | digit;
                c = *++cp;
            } else {
                break;
            }
        }
        if (c != '.')
            break;
        if (pp >= parts + 3)
            return 0;
        *pp++ = val;
        c = *++cp;
    }
    if (c != '\0' && !(sceNetLook_ctype_table(c) & CTYPE_SPACE))
        return 0;
    n = pp - parts + 1;
    if (strict && n != 4)
        return 0;
    switch (n) {
    case 0:
        return 0;
    case 1:
        break;
    case 2:
        if (parts[0] > 0xFF || val > 0xFFFFFF)
            return 0;
        val |= parts[0] << 24;
        break;
    case 3:
        if ((parts[0] | parts[1]) > 0xFF || val > 0xFFFF)
            return 0;
        val |= (parts[0] << 24) | (parts[1] << 16);
        break;
    case 4:
        if ((parts[0] | parts[1] | parts[2] | val) > 0xFF)
            return 0;
        val |= (parts[0] << 24) | (parts[1] << 16) | (parts[2] << 8);
        break;
    }
    if (addr != NULL) {
        val = htonl(val);
        sceKernelMemcpy(addr, &val, sizeof(val));
    }
    return 1;
}

/* Undoes sceNetInetInit(). */
static inline void inet_cleanup(void)
{
    _sce_pspnet_stop_of_inet_module_in_netintr();
    sppp_unregister();
    ether_term();
    ifterm();
    _sce_pspnet_stop_of_inet_module_in_ifhandle_ether();
    so_hooks_unregister();
    domainterm();
}

/* Subroutine sceNetInetInit - Address 0x0002F9F0 */
s32 sceNetInetInit(void)
{
    struct in_addr addr, netmask;
    s32 err;

    if (_sceKernelCheckThreadStack() < INIT_STACK_SIZE)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (g_Initialized == 1)
        return SCE_NET_INET_ERROR_ALREADY_INITIALIZED;
    err = domaininit();
    if (err >= 0) {
        soinit();
        if ((err = so_hooks_register()) >= 0
            && (err = _sce_pspnet_start_of_inet_module_in_ifhandle_ether(arp_ifinit)) >= 0
            && (err = ifinit()) >= 0 && (err = ether_init()) >= 0 && (err = sppp_register()) >= 0
            && (err = _sce_pspnet_start_of_inet_module_in_netintr(ipintr, arpintr)) >= 0) {
            inet_lib_init();
            loopattach();
            addr.s_addr = INADDR_LOOPBACK;
            netmask.s_addr = IN_CLASSA_NET;
            if ((err = sceNetConfigSetIfaddr("lo0", &addr, NULL, &netmask)) >= 0) {
                g_Initialized = 1;
                return 0;
            }
        }
    }
    inet_cleanup();
    return err;
}

/* Subroutine sceNetInetTerm - Address 0x0002FB68 */
s32 sceNetInetTerm(void)
{
    if (_sceKernelCheckThreadStack() < CALL_STACK_SIZE)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (g_Initialized != 0) {
        inet_cleanup();
        g_Initialized = 0;
    }
    return 0;
}

/* Subroutine inet_get_errno - Address 0x0002FBF0 */
s32 inet_get_errno(void)
{
    return _sce_pspnet_get_thread_errno();
}

/* Subroutine sceNetInetGetErrno - Address 0x0002FC0C */
s32 sceNetInetGetErrno(void)
{
    if (_sceKernelCheckThreadStack() < CALL_STACK_SIZE)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    return _sce_pspnet_get_thread_errno();
}

/* Subroutine sceNetInetGetPspError - Address 0x0002FC48 */
s32 sceNetInetGetPspError(void)
{
    s32 error;

    if (_sceKernelCheckThreadStack() < CALL_STACK_SIZE)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    error = _sce_pspnet_get_thread_errno();
    if (error != 0)
        error = SCE_ERROR_ERRNO_BASE | (error & 0xFFFF);
    return error;
}

/* Subroutine sceNetInetAddArp - Address 0x0002FC94 */
s32 sceNetInetAddArp(const u8 *mac, const struct in_addr *ip)
{
    return sceNetConfigAddArp(mac, ip);
}

/* Subroutine sceNetInetDelArp - Address 0x0002FCB0 */
s32 sceNetInetDelArp(const u8 *mac, const struct in_addr *ip)
{
    return sceNetConfigDelArp(mac, ip);
}

/* Subroutine sceNetInetGetArpInfo - Address 0x0002FCCC */
s32 sceNetInetGetArpInfo(s32 buflen, SceNetInetArpEntry *buf)
{
    return sceNetConfigGetArpInfo(buflen, buf);
}
