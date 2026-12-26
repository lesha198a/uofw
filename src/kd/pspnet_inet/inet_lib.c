/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * The sceNetInet_lib library of pspnet_inet.prx 6.60, which other network modules use to configure the interfaces:
 * addresses (ioctl() on a socket), routes and ARP entries (messages on a routing socket, like NetBSD's ifconfig, route
 * and arp commands), the DNS servers, and the lists of the TCP and UDP control blocks. None of this is in NetBSD's
 * kernel.
 */

#include "inet_int.h"

#include <threadman_kernel.h>
#include <net/pspnet_inet.h>

#include "queue.h"
#include "socket.h"
#include "select.h"
#include "uio.h"
#include "socketvar.h"
#include "radix.h"
#include "if.h"
#include "route.h"
#include "in.h"
#include "in_var.h"
#include "ip.h"
#include "ip_var.h"
#include "in_pcb.h"
#include "if_types.h"
#include "if_dl.h"
#include "tcp.h"
#include "tcp_timer.h"
#include "tcpip.h"
#include "tcp_var.h"
#include "udp.h"
#include "udp_var.h"
#include "sockio.h"
#include "sysctl.h"

/* A sockaddr in a routing message is followed by the next one at the next multiple of 4. */
#define SA_SIZE(sa)     ((sa)->sa_len ? (((sa)->sa_len - 1) | 3) + 1 : 4)

/* Flags of a route which sceNetInet_lib_3D905F34() reports. */
#define ROUTE_FLAGS     (RTF_UP | RTF_GATEWAY | RTF_HOST | RTF_DYNAMIC | RTF_MODIFIED | RTF_STATIC)

/* Threads are only stopped when at least this much stack is left. */
#define STAT_STACK_SIZE 0xFE0

/* A routing message with room for its sockaddrs. */
struct rt_msg {
    struct rt_msghdr rtm; /* 0 */
    u8 data[512]; /* 76 */
}; /* size: 588 */

static s32 g_RouteSeq; /* 0x000323E0: sequence number of the last message of rt_send() */
static s32 g_ArpSeq; /* 0x000323E4: sequence number of the last message of rt_transaction() */
static u32 g_DnsPrimary; /* 0x000323E8 */
static u32 g_DnsSecondary; /* 0x000323EC */

static void so_check_abort(struct proc *p);
static void so_abort(struct socket *so);
static s32 rt_send(s32 type, struct sockaddr *dst, struct sockaddr *gateway, struct sockaddr *netmask, s32 flags);
static s32 rt_dump(u8 **bufp, u32 *lenp);
static s32 rt_transaction(s32 s, struct rt_msg *msg, s32 type, struct sockaddr *dst, struct sockaddr *gateway,
    struct sockaddr *netmask, s32 flags, s32 seq);

/* Writes an address of network byte order which may not be aligned. */
static inline void put_addr(struct in_addr *addr, u32 value)
{
    u8 *p = (u8 *)addr;

    p[0] = value;
    p[1] = (value >> 8) & 0xFF;
    p[2] = (value >> 16) & 0xFF;
    p[3] = value >> 24;
}

/* Subroutine sceNetInet_lib_4F68DB0E - Address 0x00000DAC */
s32 sceNetInet_lib_4F68DB0E(const char *ifname, const struct in_addr *addr, const struct in_addr *broadaddr,
    const struct in_addr *netmask)
{
    struct in_aliasreq req;
    s32 s, err;

    sceNetInet_lib_6A046357(ifname);
    s = sys_socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0)
        return SCE_NET_INET_ERROR_SOCKET;
    sceKernelMemset(&req, 0, sizeof(req));
    sceNetStrncpy(req.ifra_name, ifname, IFNAMSIZ);
    if (addr != NULL) {
        req.ifra_addr.sin_len = sizeof(req.ifra_addr);
        req.ifra_addr.sin_family = AF_INET;
        req.ifra_addr.sin_addr = *addr;
    }
    if (netmask != NULL) {
        req.ifra_mask.sin_len = sizeof(req.ifra_mask);
        req.ifra_mask.sin_addr = *netmask;
    }
    if (broadaddr != NULL) {
        req.ifra_broadaddr.sin_len = sizeof(req.ifra_broadaddr);
        req.ifra_broadaddr.sin_family = AF_INET;
        req.ifra_broadaddr.sin_addr = *broadaddr;
    }
    err = 0;
    if (sceNetInet_lib_AEE60F84(s, SIOCAIFADDR, &req) < 0)
        err = SCE_NET_INET_ERROR_SET_ADDRESS;
    sys_close(s);
    return err;
}

/* Subroutine sceNetInet_lib_6A046357 - Address 0x00000EEC */
s32 sceNetInet_lib_6A046357(const char *ifname)
{
    struct ifreq req;
    s32 s, err;

    s = sys_socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0)
        return SCE_NET_INET_ERROR_SOCKET;
    sceKernelMemset(&req, 0, sizeof(req));
    sceNetStrncpy(req.ifr_name, ifname, IFNAMSIZ);
    err = sceNetInet_lib_AEE60F84(s, SIOCDIFADDR, &req);
    if (err < 0) {
        /* It is no error if there is nothing to delete. */
        err = 0;
        if (inet_get_errno() != (s32)SCE_NET_INET_ERROR_NO_ADDRESS)
            err = SCE_NET_INET_ERROR_DELETE_ADDRESS;
    }
    sys_close(s);
    return err;
}

/* Subroutine sceNetInet_lib_5155EC8A - Address 0x00000FA4 */
s32 sceNetInet_lib_5155EC8A(const char *ifname, struct in_addr *addr, struct in_addr *broadaddr,
    struct in_addr *netmask)
{
    s32 err;

    if (addr != NULL)
        put_addr(addr, INADDR_ANY);
    if (broadaddr != NULL)
        put_addr(broadaddr, INADDR_ANY);
    if (netmask != NULL)
        put_addr(netmask, INADDR_ANY);
    /* in_getifaddr() returns positive error numbers, so this never happens. */
    err = in_getifaddr(ifname, addr, broadaddr, netmask);
    if (err < 0)
        err = inet_get_errno() == (s32)SCE_NET_INET_ERROR_NO_ADDRESS ? 0 : SCE_NET_INET_ERROR_GET_ADDRESS;
    return err;
}

/* Subroutine sceNetInet_lib_E6F67D14 - Address 0x00001088 */
s32 sceNetInet_lib_E6F67D14(const char *ifname)
{
    u8 *dump = NULL;
    u32 len;
    struct rt_msghdr *rtm;
    u8 *next, *end;
    s32 index, err, s, seq;

    index = _sce_pspnet_get_ifindex(ifname);
    err = SCE_NET_INET_ERROR_NO_INTERFACE;
    if (index >= 0 && (err = rt_dump(&dump, &len)) >= 0) {
        s = sceNetInetSocket(AF_ROUTE, SOCK_RAW, 0);
        if (s < 0) {
            err = SCE_NET_INET_ERROR_SOCKET;
        } else {
            sceNetInetShutdown(s, SHUT_RD);
            seq = 0;
            end = dump + len;
            for (next = dump; next < end; next += rtm->rtm_msglen) {
                rtm = (struct rt_msghdr *)next;
                if ((rtm->rtm_flags & RTF_GATEWAY) && ((struct sockaddr *)(rtm + 1))->sa_family == AF_INET
                    && rtm->rtm_index == index) {
                    rtm->rtm_seq = seq++;
                    rtm->rtm_type = RTM_DELETE;
                    if (sceNetInetSend(s, rtm, rtm->rtm_msglen, 0) < rtm->rtm_msglen) {
                        err = SCE_NET_INET_ERROR_FLUSH_ROUTES;
                        break;
                    }
                }
            }
        }
        if (dump != NULL)
            sceNetFreeInternal(dump);
        if (s >= 0)
            sceNetInetClose(s);
    }
    return err;
}

/* Subroutine sceNetInet_lib_3D905F34 - Address 0x00001200 */
s32 sceNetInet_lib_3D905F34(s32 *buflen, SceNetInetRouteEntry *buf)
{
    u8 *dump = NULL;
    u32 len;
    struct rt_msghdr *rtm;
    struct sockaddr *sa;
    SceNetInetRouteEntry *entry, *prev = NULL;
    u8 *next, *end;
    s32 err, n = 0, off = 0;

    err = rt_dump(&dump, &len);
    if (err < 0)
        return err;
    end = dump + len;
    for (next = dump; next < end; next += rtm->rtm_msglen) {
        rtm = (struct rt_msghdr *)next;
        if (rtm->rtm_flags & RTF_LLINFO)
            continue;
        sa = (struct sockaddr *)(rtm + 1);
        if (sa->sa_family != AF_INET)
            continue;
        if (buf != NULL) {
            if (off + (s32)sizeof(*entry) > *buflen)
                break;
            entry = (SceNetInetRouteEntry *)((u8 *)buf + off);
            if (prev != NULL)
                prev->next = entry;
            sceKernelMemset(entry, 0, sizeof(*entry));
            entry->flags = rtm->rtm_flags & ROUTE_FLAGS;
            sceKernelMemcpy(&entry->dst, &((struct sockaddr_in *)sa)->sin_addr, sizeof(entry->dst));
            n++;
            sa = (struct sockaddr *)((u8 *)sa + SA_SIZE(sa));
            if (rtm->rtm_addrs & RTA_GATEWAY) {
                sceKernelMemcpy(&entry->gateway, &((struct sockaddr_in *)sa)->sin_addr, sizeof(entry->gateway));
                sa = (struct sockaddr *)((u8 *)sa + SA_SIZE(sa));
            }
            if (rtm->rtm_addrs & RTA_NETMASK) {
                sceKernelMemcpy(&entry->netmask, &((struct sockaddr_in *)sa)->sin_addr, sizeof(entry->netmask));
                sa = (struct sockaddr *)((u8 *)sa + SA_SIZE(sa));
            }
            if (rtm->rtm_addrs & RTA_GENMASK)
                sa = (struct sockaddr *)((u8 *)sa + SA_SIZE(sa));
            if (rtm->rtm_addrs & RTA_IFP)
                sceKernelMemcpy(entry->ifname, ((struct sockaddr_dl *)sa)->sdl_data,
                    ((struct sockaddr_dl *)sa)->sdl_nlen);
            prev = entry;
        } else {
            n++;
        }
        off += sizeof(*entry);
    }
    *buflen = n * sizeof(SceNetInetRouteEntry);
    if (dump != NULL)
        sceNetFreeInternal(dump);
    return err;
}

/* Subroutine sceNetInet_lib_59561561 - Address 0x00001474 */
s32 sceNetInet_lib_59561561(const u8 *mac, const struct in_addr *ip)
{
    struct rt_msg msg;
    struct sockaddr_in sin;
    struct sockaddr_dl sdl_m;
    struct sockaddr_in *reply;
    struct sockaddr_dl *sdl;
    s32 s, err;

    s = sceNetInetSocket(AF_ROUTE, SOCK_RAW, 0);
    if (s < 0)
        return SCE_NET_INET_ERROR_SOCKET;
    sceKernelMemset(&sin, 0, sizeof(sin));
    *(u32 *)&sin.sin_addr = ip->s_addr;
    sin.sin_len = sizeof(sin);
    sin.sin_family = AF_INET;
    err = rt_transaction(s, &msg, RTM_GET, (struct sockaddr *)&sin, NULL, NULL, 0, ++g_ArpSeq);
    if (err >= 0) {
        reply = (struct sockaddr_in *)msg.data;
        sdl = (struct sockaddr_dl *)(msg.data + SA_SIZE((struct sockaddr *)reply));
        if (reply->sin_addr.s_addr == *(u32 *)&sin.sin_addr) {
            if (sdl->sdl_family == AF_LINK && (msg.rtm.rtm_flags & (RTF_LLINFO | RTF_GATEWAY)) == RTF_LLINFO
                && sdl->sdl_type == IFT_ETHER)
                goto overwrite;
            err = SCE_NET_INET_ERROR_ADD_ARP;
            goto out;
        }
overwrite:
        if (sdl->sdl_family != AF_LINK) {
            err = SCE_NET_INET_ERROR_ADD_ARP;
            goto out;
        }
        sceKernelMemset(&sdl_m, 0, sizeof(sdl_m));
        sdl_m.sdl_index = sdl->sdl_index;
        sdl_m.sdl_type = sdl->sdl_type;
        sdl_m.sdl_len = sizeof(sdl_m);
        sdl_m.sdl_family = AF_LINK;
        sceKernelMemcpy(LLADDR(&sdl_m), mac, 6);
        sdl_m.sdl_alen = 6;
        err = rt_transaction(s, &msg, RTM_ADD, (struct sockaddr *)&sin, (struct sockaddr *)&sdl_m, NULL,
            RTF_HOST | RTF_STATIC, ++g_ArpSeq);
    }
out:
    sceNetInetClose(s);
    return err;
}

/* Subroutine sceNetInet_lib_DC38FEE9 - Address 0x00001678 */
s32 sceNetInet_lib_DC38FEE9(const u8 *mac __attribute__((unused)), const struct in_addr *ip)
{
    struct rt_msg msg;
    struct sockaddr_in sin;
    struct sockaddr_in *reply;
    struct sockaddr_dl *sdl;
    s32 s, err;

    s = sceNetInetSocket(AF_ROUTE, SOCK_RAW, 0);
    if (s < 0)
        return SCE_NET_INET_ERROR_SOCKET;
    sceKernelMemset(&sin, 0, sizeof(sin));
    *(u32 *)&sin.sin_addr = ip->s_addr;
    sin.sin_len = sizeof(sin);
    sin.sin_family = AF_INET;
    err = rt_transaction(s, &msg, RTM_GET, (struct sockaddr *)&sin, NULL, NULL, 0, ++g_ArpSeq);
    if (err >= 0) {
        reply = (struct sockaddr_in *)msg.data;
        sdl = (struct sockaddr_dl *)(msg.data + SA_SIZE((struct sockaddr *)reply));
        if (reply->sin_addr.s_addr == *(u32 *)&sin.sin_addr) {
            if (sdl->sdl_family == AF_LINK && (msg.rtm.rtm_flags & (RTF_LLINFO | RTF_GATEWAY)) == RTF_LLINFO
                && sdl->sdl_type == IFT_ETHER)
                goto delete;
            err = SCE_NET_INET_ERROR_DELETE_ARP;
            goto out;
        }
delete:
        if (sdl->sdl_family != AF_LINK) {
            err = SCE_NET_INET_ERROR_DELETE_ARP;
            goto out;
        }
        /* The answer of RTM_GET is sent back. */
        err = rt_transaction(s, &msg, RTM_DELETE, NULL, NULL, NULL, 0, ++g_ArpSeq);
    }
out:
    sceNetInetClose(s);
    return err;
}

/* The same as sceNetInet_lib_E6F67D14() apart from the error code. */
/* Subroutine sceNetInet_lib_DE9E5174 - Address 0x00001810 */
s32 sceNetInet_lib_DE9E5174(const char *ifname)
{
    u8 *dump = NULL;
    u32 len;
    struct rt_msghdr *rtm;
    u8 *next, *end;
    s32 index, err, s, seq;

    index = _sce_pspnet_get_ifindex(ifname);
    err = SCE_NET_INET_ERROR_NO_INTERFACE;
    if (index >= 0 && (err = rt_dump(&dump, &len)) >= 0) {
        s = sceNetInetSocket(AF_ROUTE, SOCK_RAW, 0);
        if (s < 0) {
            err = SCE_NET_INET_ERROR_SOCKET;
        } else {
            sceNetInetShutdown(s, SHUT_RD);
            seq = 0;
            end = dump + len;
            for (next = dump; next < end; next += rtm->rtm_msglen) {
                rtm = (struct rt_msghdr *)next;
                if ((rtm->rtm_flags & RTF_GATEWAY) && ((struct sockaddr *)(rtm + 1))->sa_family == AF_INET
                    && rtm->rtm_index == index) {
                    rtm->rtm_seq = seq++;
                    rtm->rtm_type = RTM_DELETE;
                    if (sceNetInetSend(s, rtm, rtm->rtm_msglen, 0) < rtm->rtm_msglen) {
                        err = SCE_NET_INET_ERROR_FLUSH_ROUTES_2;
                        break;
                    }
                }
            }
        }
        if (dump != NULL)
            sceNetFreeInternal(dump);
        if (s >= 0)
            sceNetInetClose(s);
    }
    return err;
}

/* Subroutine sceNetInet_lib_824CBC6D - Address 0x00001988 */
s32 sceNetInet_lib_824CBC6D(s32 buflen, SceNetInetArpEntry *buf)
{
    u8 *dump = NULL;
    u32 len;
    struct rt_msghdr *rtm;
    struct sockaddr_in *sin;
    struct sockaddr_dl *sdl;
    struct ifnet *ifp;
    SceNetInetArpEntry *entry, *prev = NULL;
    u8 *next, *end;
    s32 err, n = 0, off = 0;

    err = rt_dump(&dump, &len);
    if (err < 0)
        return err;
    end = dump + len;
    for (next = dump; next < end; next += rtm->rtm_msglen) {
        rtm = (struct rt_msghdr *)next;
        if (!(rtm->rtm_flags & RTF_LLINFO))
            continue;
        sin = (struct sockaddr_in *)(rtm + 1);
        sdl = (struct sockaddr_dl *)((u8 *)sin + SA_SIZE((struct sockaddr *)sin));
        if (sdl->sdl_family != AF_LINK || sdl->sdl_type != IFT_ETHER)
            continue;
        ifp = sceNet_lib_45945E8D(sdl->sdl_index);
        if (ifp == NULL)
            continue;
        if (buf != NULL) {
            if (off > buflen)
                break;
            entry = (SceNetInetArpEntry *)((u8 *)buf + off);
            if (prev != NULL)
                prev->next = entry;
            sceKernelMemset(entry, 0, sizeof(*entry));
            entry->addr = sin->sin_addr.s_addr;
            off += sizeof(*entry);
            sceKernelMemcpy(entry->mac, LLADDR(sdl), 6);
            n++;
            sceKernelMemcpy(entry->ifname, ifp->if_xname, IFNAMSIZ);
            prev = entry;
        } else {
            n++;
            off += sizeof(*entry);
        }
    }
    if (dump != NULL)
        sceNetFreeInternal(dump);
    return n * sizeof(*entry);
}

/* route add */
/* Subroutine sceNetInet_lib_4459EAAF - Address 0x00001B68 */
s32 sceNetInet_lib_4459EAAF(const struct in_addr *dst, const struct in_addr *gateway, const struct in_addr *netmask)
{
    struct sockaddr_in sin_dst, sin_gateway, sin_netmask;

    sceKernelMemset(&sin_dst, 0, sizeof(sin_dst));
    sceKernelMemset(&sin_gateway, 0, sizeof(sin_gateway));
    sceKernelMemset(&sin_netmask, 0, sizeof(sin_netmask));
    *(u32 *)&sin_dst.sin_addr = dst->s_addr;
    *(u32 *)&sin_gateway.sin_addr = gateway->s_addr;
    *(u32 *)&sin_netmask.sin_addr = netmask->s_addr;
    sin_dst.sin_family = AF_INET;
    sin_dst.sin_len = sizeof(sin_dst);
    sin_netmask.sin_family = AF_INET;
    sin_gateway.sin_family = AF_INET;
    sin_netmask.sin_len = sizeof(sin_netmask);
    sin_gateway.sin_len = sizeof(sin_gateway);
    return rt_send(RTM_ADD, (struct sockaddr *)&sin_dst, (struct sockaddr *)&sin_gateway,
        (struct sockaddr *)&sin_netmask, RTF_UP | RTF_GATEWAY | RTF_STATIC);
}

/* route add, for the multicast addresses */
/* Subroutine sceNetInet_lib_A94A75E7 - Address 0x00001C44 */
s32 sceNetInet_lib_A94A75E7(const struct in_addr *gateway)
{
    struct sockaddr_in sin_dst, sin_gateway, sin_netmask;

    sceKernelMemset(&sin_dst, 0, sizeof(sin_dst));
    sceKernelMemset(&sin_gateway, 0, sizeof(sin_gateway));
    sceKernelMemset(&sin_netmask, 0, sizeof(sin_netmask));
    *(u32 *)&sin_gateway.sin_addr = gateway->s_addr;
    sin_dst.sin_family = AF_INET;
    sin_dst.sin_len = sizeof(sin_dst);
    *(u32 *)&sin_dst.sin_addr = IPADDR(0xE0000000);
    *(u32 *)&sin_netmask.sin_addr = IPADDR(0xF0000000);
    sin_netmask.sin_family = AF_INET;
    sin_gateway.sin_family = AF_INET;
    sin_netmask.sin_len = sizeof(sin_netmask);
    sin_gateway.sin_len = sizeof(sin_gateway);
    return rt_send(RTM_ADD, (struct sockaddr *)&sin_dst, (struct sockaddr *)&sin_gateway,
        (struct sockaddr *)&sin_netmask, RTF_UP | RTF_STATIC);
}

/* route delete */
/* Subroutine sceNetInet_lib_EB7A7E4F - Address 0x00001D08 */
s32 sceNetInet_lib_EB7A7E4F(const struct in_addr *dst, const struct in_addr *gateway, const struct in_addr *netmask)
{
    struct sockaddr_in sin_dst, sin_gateway, sin_netmask;

    sceKernelMemset(&sin_dst, 0, sizeof(sin_dst));
    sceKernelMemset(&sin_gateway, 0, sizeof(sin_gateway));
    sceKernelMemset(&sin_netmask, 0, sizeof(sin_netmask));
    *(u32 *)&sin_dst.sin_addr = dst->s_addr;
    *(u32 *)&sin_gateway.sin_addr = gateway->s_addr;
    *(u32 *)&sin_netmask.sin_addr = netmask->s_addr;
    sin_dst.sin_family = AF_INET;
    sin_dst.sin_len = sizeof(sin_dst);
    sin_netmask.sin_family = AF_INET;
    sin_gateway.sin_family = AF_INET;
    sin_netmask.sin_len = sizeof(sin_netmask);
    sin_gateway.sin_len = sizeof(sin_gateway);
    return rt_send(RTM_DELETE, (struct sockaddr *)&sin_dst, (struct sockaddr *)&sin_gateway,
        (struct sockaddr *)&sin_netmask, RTF_GATEWAY | RTF_STATIC);
}

/* route delete, for the multicast addresses */
/* Subroutine sceNetInet_lib_FDE938A7 - Address 0x00001DE4 */
s32 sceNetInet_lib_FDE938A7(const struct in_addr *gateway)
{
    struct sockaddr_in sin_dst, sin_gateway, sin_netmask;

    sceKernelMemset(&sin_dst, 0, sizeof(sin_dst));
    sceKernelMemset(&sin_gateway, 0, sizeof(sin_gateway));
    sceKernelMemset(&sin_netmask, 0, sizeof(sin_netmask));
    *(u32 *)&sin_gateway.sin_addr = gateway->s_addr;
    sin_dst.sin_family = AF_INET;
    sin_dst.sin_len = sizeof(sin_dst);
    *(u32 *)&sin_dst.sin_addr = IPADDR(0xE0000000);
    *(u32 *)&sin_netmask.sin_addr = IPADDR(0xF0000000);
    sin_netmask.sin_family = AF_INET;
    sin_gateway.sin_family = AF_INET;
    sin_netmask.sin_len = sizeof(sin_netmask);
    sin_gateway.sin_len = sizeof(sin_gateway);
    return rt_send(RTM_DELETE, (struct sockaddr *)&sin_dst, (struct sockaddr *)&sin_gateway,
        (struct sockaddr *)&sin_netmask, RTF_STATIC);
}

/* Replaces the default route. */
/* Subroutine sceNetInet_lib_7776A492 - Address 0x00001EA8 */
s32 sceNetInet_lib_7776A492(const struct in_addr *gateway)
{
    struct sockaddr_in sin_old_dst, sin_old_netmask;
    struct sockaddr_in sin_dst, sin_gateway, sin_netmask;

    sceKernelMemset(&sin_old_dst, 0, sizeof(sin_old_dst));
    sceKernelMemset(&sin_old_netmask, 0, sizeof(sin_old_netmask));
    sin_old_netmask.sin_family = AF_INET;
    sin_old_dst.sin_family = AF_INET;
    sin_old_netmask.sin_len = sizeof(sin_old_netmask);
    sin_old_dst.sin_len = sizeof(sin_old_dst);
    rt_send(RTM_DELETE, (struct sockaddr *)&sin_old_dst, NULL, (struct sockaddr *)&sin_old_netmask,
        RTF_GATEWAY | RTF_STATIC);
    sceKernelMemset(&sin_dst, 0, sizeof(sin_dst));
    sceKernelMemset(&sin_gateway, 0, sizeof(sin_gateway));
    sceKernelMemset(&sin_netmask, 0, sizeof(sin_netmask));
    sin_dst.sin_family = AF_INET;
    sin_dst.sin_len = sizeof(sin_dst);
    sin_netmask.sin_family = AF_INET;
    sin_gateway.sin_family = AF_INET;
    sin_netmask.sin_len = sizeof(sin_netmask);
    sin_gateway.sin_len = sizeof(sin_gateway);
    *(u32 *)&sin_gateway.sin_addr = gateway->s_addr;
    *(u32 *)&sin_dst.sin_addr = INADDR_ANY;
    *(u32 *)&sin_netmask.sin_addr = INADDR_ANY;
    return rt_send(RTM_ADD, (struct sockaddr *)&sin_dst, (struct sockaddr *)&sin_gateway,
        (struct sockaddr *)&sin_netmask, RTF_UP | RTF_GATEWAY | RTF_STATIC);
}

/* Deletes the default route. */
/* Subroutine sceNetInet_lib_3FDDB0BA - Address 0x00001FD8 */
s32 sceNetInet_lib_3FDDB0BA(void)
{
    struct sockaddr_in sin_dst, sin_netmask;

    sceKernelMemset(&sin_dst, 0, sizeof(sin_dst));
    sceKernelMemset(&sin_netmask, 0, sizeof(sin_netmask));
    sin_dst.sin_family = AF_INET;
    sin_dst.sin_len = sizeof(sin_dst);
    sin_netmask.sin_family = AF_INET;
    sin_netmask.sin_len = sizeof(sin_netmask);
    return rt_send(RTM_DELETE, (struct sockaddr *)&sin_dst, NULL, (struct sockaddr *)&sin_netmask,
        RTF_GATEWAY | RTF_STATIC);
}

/* Gets the gateway of the default route, which is expected to be the first route. */
/* Subroutine sceNetInet_lib_8FE19FC4 - Address 0x00002048 */
s32 sceNetInet_lib_8FE19FC4(struct in_addr *gateway)
{
    SceNetInetRouteEntry entry;
    s32 len = sizeof(entry);
    s32 err;

    err = sceNetInet_lib_3D905F34(&len, &entry);
    if (err >= 0) {
        if (entry.dst == 0)
            put_addr(gateway, entry.gateway);
        else
            err = SCE_NET_INET_ERROR_NO_DEFAULT_ROUTE;
    }
    return err;
}

/* Called by sceNetInetInit(). */
/* Subroutine inet_lib_init - Address 0x000020BC */
void inet_lib_init(void)
{
    g_ArpSeq = g_RouteSeq = 0;
}

/* Sends a routing message; NULL addresses are left out. */
/* Subroutine rt_send - Address 0x000020D0 */
static s32 rt_send(s32 type, struct sockaddr *dst, struct sockaddr *gateway, struct sockaddr *netmask, s32 flags)
{
    struct rt_msg msg;
    u8 *cp = msg.data;
    s32 s, len, err;

    s = sceNetInetSocket(AF_ROUTE, SOCK_RAW, 0);
    if (s < 0)
        return SCE_NET_INET_ERROR_SOCKET;
    sceKernelMemset(&msg, 0, sizeof(msg));
    msg.rtm.rtm_type = type;
    msg.rtm.rtm_flags = flags;
    msg.rtm.rtm_version = RTM_VERSION;
    msg.rtm.rtm_seq = ++g_RouteSeq;
    if (dst != NULL) {
        msg.rtm.rtm_addrs |= RTA_DST;
        len = SA_SIZE(dst);
        sceNetMemmove(cp, dst, len);
        cp += len;
    }
    if (gateway != NULL) {
        msg.rtm.rtm_addrs |= RTA_GATEWAY;
        len = SA_SIZE(gateway);
        sceNetMemmove(cp, gateway, len);
        cp += len;
    }
    if (netmask != NULL) {
        msg.rtm.rtm_addrs |= RTA_NETMASK;
        len = SA_SIZE(netmask);
        sceNetMemmove(cp, netmask, len);
        cp += len;
    }
    msg.rtm.rtm_msglen = cp - (u8 *)&msg;
    err = 0;
    if (sceNetInetSend(s, &msg, cp - (u8 *)&msg, 0) < 0)
        err = SCE_NET_INET_ERROR_CHANGE_ROUTE;
    sceNetInetClose(s);
    return err;
}

/*
 * Gets the routing messages of all IPv4 routes with sysctl(). The buffer is allocated here, unless there is no route:
 * then *bufp is left unchanged.
 */
/* Subroutine rt_dump - Address 0x00002278 */
static s32 rt_dump(u8 **bufp, u32 *lenp)
{
    s32 mib[6];
    u32 len;
    u8 *buf;
    s32 err = 0;

    for (;;) {
        mib[0] = CTL_NET;
        mib[1] = AF_ROUTE;
        mib[2] = 0;
        mib[3] = AF_INET;
        mib[4] = NET_RT_DUMP;
        mib[5] = 0;
        if (sceNetInet_lib_B3FF98EB(mib, 6, NULL, &len, NULL, 0) < 0)
            return SCE_NET_INET_ERROR_DUMP_ROUTES;
        if (len == 0) {
            *lenp = 0;
            return 0;
        }
        buf = sceNetMallocInternal(len);
        if (buf == NULL)
            return SCE_NET_INET_ERROR_NO_MEMORY;
        sceKernelMemset(buf, 0, len);
        if (sceNetInet_lib_B3FF98EB(mib, 6, buf, &len, NULL, 0) >= 0)
            break;
        /* The table has grown in the meantime. */
        if (sceNetInetGetErrno() != ENOSPC) {
            err = SCE_NET_INET_ERROR_DUMP_ROUTES;
            goto error;
        }
        sceNetFreeInternal(buf);
    }
    *bufp = buf;
    *lenp = len;
    if (err < 0) {
error:
        if (buf != NULL)
            sceNetFreeInternal(buf);
    }
    return err;
}

/*
 * Sends a routing message and waits for the kernel's copy of it, which is left in msg. For RTM_DELETE the message
 * already in msg is sent.
 */
/* Subroutine rt_transaction - Address 0x000023C0 */
static s32 rt_transaction(s32 s, struct rt_msg *msg, s32 type, struct sockaddr *dst, struct sockaddr *gateway,
    struct sockaddr *netmask, s32 flags, s32 seq)
{
    u8 *cp = msg->data;
    SceUID pid;
    s32 len, n;
    s32 err = 0;

    pid = sceKernelGetThreadId();
    if (pid < 0)
        return pid;
    if (type != RTM_DELETE) {
        sceKernelMemset(msg, 0, sizeof(*msg));
        msg->rtm.rtm_flags = flags;
        msg->rtm.rtm_version = RTM_VERSION;
        if (type == RTM_ADD) {
            msg->rtm.rtm_inits = RTV_EXPIRE;
            msg->rtm.rtm_rmx.rmx_expire = 0;
        }
        if (dst != NULL) {
            msg->rtm.rtm_addrs |= RTA_DST;
            len = SA_SIZE(dst);
            sceNetMemmove(cp, dst, len);
            cp += len;
        }
        if (gateway != NULL) {
            msg->rtm.rtm_addrs |= RTA_GATEWAY;
            len = SA_SIZE(gateway);
            sceNetMemmove(cp, gateway, len);
            cp += len;
        }
        if (netmask != NULL) {
            msg->rtm.rtm_addrs |= RTA_NETMASK;
            len = SA_SIZE(netmask);
            sceNetMemmove(cp, netmask, len);
            cp += len;
        }
        msg->rtm.rtm_msglen = cp - (u8 *)msg;
    }
    msg->rtm.rtm_type = type;
    msg->rtm.rtm_seq = seq;
    if (sceNetInetSend(s, msg, msg->rtm.rtm_msglen, 0) < 0) {
        err = SCE_NET_INET_ERROR_ROUTE_SEND;
    } else {
        do {
            n = sceNetInetRecv(s, msg, sizeof(*msg), 0);
        } while (n > 0 && (msg->rtm.rtm_seq != seq || msg->rtm.rtm_pid != pid));
        if (n < 0)
            err = SCE_NET_INET_ERROR_ROUTE_RECV;
    }
    return err;
}

/* Subroutine sceNetInet_lib_AC9D90A5 - Address 0x000025DC */
s32 sceNetInet_lib_AC9D90A5(u32 *primary, u32 *secondary)
{
    if (primary != NULL)
        sceKernelMemcpy(primary, &g_DnsPrimary, sizeof(*primary));
    if (secondary != NULL)
        sceKernelMemcpy(secondary, &g_DnsSecondary, sizeof(*secondary));
    return 0;
}

/* Subroutine sceNetInet_lib_AAF4895A - Address 0x00002630 */
s32 sceNetInet_lib_AAF4895A(const u32 *primary, const u32 *secondary)
{
    if (primary != NULL)
        sceKernelMemcpy(&g_DnsPrimary, primary, sizeof(*primary));
    if (secondary != NULL)
        sceKernelMemcpy(&g_DnsSecondary, secondary, sizeof(*secondary));
    return 0;
}

/*
 * The buffer length is compared with the number of entries, not with their size, so a buffer which is too small is
 * written past its end.
 */
/* Subroutine sceNetInetGetTcpcbstat - Address 0x00002690 */
s32 sceNetInetGetTcpcbstat(s32 *buflen, SceNetInetTcpcbstat *buf)
{
    SceNetInetTcpcbstat *entry, *prev = NULL;
    struct inpcb *inp;
    s32 s, n = 0;

    if (_sceKernelCheckThreadStack() < STAT_STACK_SIZE)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (buf == NULL && buflen == NULL)
        return SCE_NET_INET_ERROR_INVALID_ARG;
    s = _sce_pspnet_spllock();
    entry = buf;
    CIRCLEQ_FOREACH(inp, &tcbtable.inpt_queue, inp_queue) {
        if (buf != NULL) {
            if (*buflen < n + 1)
                break;
            if (prev != NULL)
                prev->next = entry;
            sceKernelMemset(entry, 0, sizeof(*entry));
            entry->so_rcv_cc = inp->inp_socket->so_rcv.sb_cc;
            entry->so_snd_cc = inp->inp_socket->so_snd.sb_cc;
            sceKernelMemcpy(&entry->laddr, &inp->inp_laddr, sizeof(entry->laddr));
            sceKernelMemcpy(&entry->faddr, &inp->inp_faddr, sizeof(entry->faddr));
            entry->lport = inp->inp_lport;
            entry->fport = inp->inp_fport;
            entry->state = intotcpcb(inp)->t_state;
            prev = entry++;
        }
        n++;
    }
    _sce_pspnet_splunlock(s);
    *buflen = n * sizeof(*entry);
    return 0;
}

/* Subroutine sceNetInetGetUdpcbstat - Address 0x000027EC */
s32 sceNetInetGetUdpcbstat(s32 *buflen, SceNetInetUdpcbstat *buf)
{
    SceNetInetUdpcbstat *entry, *prev = NULL;
    struct inpcb *inp;
    s32 s, n = 0;

    if (_sceKernelCheckThreadStack() < STAT_STACK_SIZE)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (buf == NULL && buflen == NULL)
        return SCE_NET_INET_ERROR_INVALID_ARG;
    s = _sce_pspnet_spllock();
    entry = buf;
    CIRCLEQ_FOREACH(inp, &udbtable.inpt_queue, inp_queue) {
        if (buf != NULL) {
            if (*buflen < n + 1)
                break;
            if (prev != NULL)
                prev->next = entry;
            sceKernelMemset(entry, 0, sizeof(*entry));
            entry->so_rcv_cc = inp->inp_socket->so_rcv.sb_cc;
            entry->so_snd_cc = inp->inp_socket->so_snd.sb_cc;
            sceKernelMemcpy(&entry->laddr, &inp->inp_laddr, sizeof(entry->laddr));
            sceKernelMemcpy(&entry->faddr, &inp->inp_faddr, sizeof(entry->faddr));
            entry->lport = inp->inp_lport;
            entry->fport = inp->inp_fport;
            prev = entry++;
        }
        n++;
    }
    _sce_pspnet_splunlock(s);
    *buflen = n * sizeof(*entry);
    return 0;
}

/* Subroutine so_hooks_register - Address 0x0000293C */
s32 so_hooks_register(void)
{
    return sceNet_lib_E155112D(so_check_abort, so_abort);
}

/* Subroutine so_hooks_unregister - Address 0x00002964 */
void so_hooks_unregister(void)
{
    sceNet_lib_41621EB0();
}

/* Run by pspnet.prx for a thread: marks it if one of its sockets was aborted while it did not sleep. */
/* Subroutine so_check_abort - Address 0x00002980 */
static void so_check_abort(struct proc *p)
{
    struct socket *so;

    for (so = p->p_sockets; so != NULL; so = so->so_procnext) {
        if (so->so_state & SS_ISDISCONNECTED) {
            so->so_state &= ~SS_ISDISCONNECTED;
            p->p_flag |= P_ABORTED;
        }
    }
}

/* Aborts the call a thread is in on a socket: wakes it up if it sleeps. */
/* Subroutine so_abort - Address 0x000029C4 */
static void so_abort(struct socket *so)
{
    struct proc *p = so->so_proc;

    if (p != NULL && p->p_wchan != 0) {
        p->p_wchan = 0;
        p->p_flag |= P_ABORTED;
        sceKernelSignalSema(p->p_sema, 1);
    } else {
        so->so_state |= SS_ISDISCONNECTED;
    }
}
