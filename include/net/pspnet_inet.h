/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/net/pspnet_inet.h
 *
 * Functions of pspnet_inet.prx (sceNetInet, sceNetInet_lib). Addresses are in network byte order.
 */

#ifndef PSPNET_INET_H
#define PSPNET_INET_H

#include <common/types.h>

struct in_addr;
struct sockaddr;
struct msghdr;
struct timeval;
struct pollfd;

/** A route, as listed by sceNetInet_lib_3D905F34(). */
typedef struct SceNetInetRouteEntry {
    struct SceNetInetRouteEntry *next;
    u32 flags; /* RTF_* */
    u32 dst;
    u32 gateway;
    u32 netmask;
    char ifname[16];
} SceNetInetRouteEntry;

/** An ARP table entry, as listed by sceNetInet_lib_824CBC6D(). */
typedef struct SceNetInetArpEntry {
    struct SceNetInetArpEntry *next;
    u32 unk4;
    u32 addr;
    u8 mac[6];
    u16 unk18;
    char ifname[16];
} SceNetInetArpEntry;

typedef struct SceNetInetTcpcbstat {
    struct SceNetInetTcpcbstat *next;
    u32 so_snd_cc;
    u32 so_rcv_cc;
    u32 laddr;
    u32 faddr;
    u16 lport;
    u16 fport;
    u16 state;
    u16 unk26;
} SceNetInetTcpcbstat;

typedef struct SceNetInetUdpcbstat {
    struct SceNetInetUdpcbstat *next;
    u32 so_snd_cc;
    u32 so_rcv_cc;
    u32 laddr;
    u32 faddr;
    u16 lport;
    u16 fport;
} SceNetInetUdpcbstat;

/* sceNetInet */

s32 sceNetInetSocket(s32 domain, s32 type, s32 protocol);
s32 sceNetInetClose(s32 s);
s32 sceNetInetSocketAbort(s32 s);
s32 sceNetInetSetsockopt(s32 s, s32 level, s32 optName, const void *optVal, u32 optLen);
s32 sceNetInetSendto(s32 s, const void *buf, SceSize len, s32 flags, const void *to, u32 toLen);
s32 sceNetInetRecvfrom(s32 s, void *buf, SceSize len, s32 flags, void *from, u32 *fromLen);
s32 sceNetInetGetErrno(void);

/*
 * The BSD socket functions. All return -1 on error and set the error number of the thread (sceNetInetGetErrno()).
 */
s32 sceNetInetBind(s32 s, const struct sockaddr *name, u32 namelen);
s32 sceNetInetListen(s32 s, s32 backlog);
s32 sceNetInetAccept(s32 s, struct sockaddr *name, u32 *anamelen);
s32 sceNetInetConnect(s32 s, const struct sockaddr *name, u32 namelen);
s32 sceNetInetSendmsg(s32 s, const struct msghdr *msg, s32 flags);
s32 sceNetInetRecvmsg(s32 s, struct msghdr *msg, s32 flags);
s32 sceNetInetGetsockopt(s32 s, s32 level, s32 optName, void *optVal, u32 *optLen);
s32 sceNetInetGetsockname(s32 s, struct sockaddr *name, u32 *namelen);
s32 sceNetInetGetpeername(s32 s, struct sockaddr *name, u32 *namelen);
/** select(), with sets of at most 256 sockets. */
s32 sceNetInetSelect(s32 nfds, u32 *readfds, u32 *writefds, u32 *exceptfds, struct timeval *tv);
/** poll(), with a timeout in milliseconds. */
s32 sceNetInetPoll(struct pollfd *fds, u32 nfds, s32 timeout);
/** close() which resets a TCP connection. */
s32 sceNetInetCloseWithRST(s32 s);

/**
 * Initializes the network stack and sets up the loopback interface.
 *
 * @return 0 on success, an error code otherwise.
 */
s32 sceNetInetInit(void);

/** Stops the network stack. */
s32 sceNetInetTerm(void);

/** @return The error number of the last call of the thread as an SCE_ERROR_ERRNO_* code, or 0. */
s32 sceNetInetGetPspError(void);

/** inet_ntop(), only for AF_INET. */
const char *sceNetInetInetNtop(s32 af, const void *src, char *dst, u32 size);
/** inet_pton(), only for AF_INET. */
s32 sceNetInetInetPton(s32 af, const char *src, void *dst);
/** inet_addr(). */
u32 sceNetInetInetAddr(const char *cp);
/** inet_aton(). */
s32 sceNetInetInetAton(const char *cp, struct in_addr *addr);
s32 sceNetInetSend(s32 s, const void *buf, SceSize len, s32 flags);
s32 sceNetInetRecv(s32 s, void *buf, SceSize len, s32 flags);
s32 sceNetInetShutdown(s32 s, s32 how);

/**
 * Gets the list of the TCP control blocks. buf may be NULL to get the needed length.
 */
s32 sceNetInetGetTcpcbstat(s32 *buflen, SceNetInetTcpcbstat *buf);

/**
 * Gets the list of the UDP control blocks. buf may be NULL to get the needed length.
 */
s32 sceNetInetGetUdpcbstat(s32 *buflen, SceNetInetUdpcbstat *buf);

/* sceNetInet_lib (unknown names) */

/** Replaces the addresses of an interface. NULL pointers are left out. */
s32 sceNetInet_lib_4F68DB0E(const char *ifname, const struct in_addr *addr, const struct in_addr *broadaddr,
    const struct in_addr *netmask);
/** Deletes an address of an interface. @return 0 too if there was none. */
s32 sceNetInet_lib_6A046357(const char *ifname);
/** Gets the addresses of an interface. */
s32 sceNetInet_lib_5155EC8A(const char *ifname, struct in_addr *addr, struct in_addr *broadaddr,
    struct in_addr *netmask);
/** Deletes the routes through a gateway of an interface. */
s32 sceNetInet_lib_E6F67D14(const char *ifname);
/** The same as sceNetInet_lib_E6F67D14(), with another error code. */
s32 sceNetInet_lib_DE9E5174(const char *ifname);
/** Gets the routes. buf may be NULL to get the needed length. */
s32 sceNetInet_lib_3D905F34(s32 *buflen, SceNetInetRouteEntry *buf);
/** Adds a static ARP entry. */
s32 sceNetInet_lib_59561561(const u8 *mac, const struct in_addr *ip);
/** Deletes an ARP entry. */
s32 sceNetInet_lib_DC38FEE9(const u8 *mac, const struct in_addr *ip);
/** Gets the ARP table. buf may be NULL. @return The length of the entries, or an error code. */
s32 sceNetInet_lib_824CBC6D(s32 buflen, SceNetInetArpEntry *buf);
/** Adds a route. */
s32 sceNetInet_lib_4459EAAF(const struct in_addr *dst, const struct in_addr *gateway, const struct in_addr *netmask);
/** Deletes a route. */
s32 sceNetInet_lib_EB7A7E4F(const struct in_addr *dst, const struct in_addr *gateway, const struct in_addr *netmask);
/** Adds the route of the multicast addresses. */
s32 sceNetInet_lib_A94A75E7(const struct in_addr *gateway);
/** Deletes the route of the multicast addresses. */
s32 sceNetInet_lib_FDE938A7(const struct in_addr *gateway);
/** Replaces the default route. */
s32 sceNetInet_lib_7776A492(const struct in_addr *gateway);
/** Deletes the default route. */
s32 sceNetInet_lib_3FDDB0BA(void);
/** Gets the gateway of the default route. */
s32 sceNetInet_lib_8FE19FC4(struct in_addr *gateway);
/** Sets the addresses of the two DNS servers. Either pointer may be NULL. */
s32 sceNetInet_lib_AAF4895A(const u32 *primary, const u32 *secondary);
/** An expanded AES key. */
struct SceNetInetAesContext;

/**
 * Expands an AES (Rijndael) key into a context of 972 bytes. blockBits and keyBits are 128, 192 or 256.
 *
 * @return 0 on success, SCE_ERROR_INVALID_POINTER or SCE_ERROR_INVALID_VALUE otherwise.
 */
s32 sceNetInet_lib_0238B6DF(struct SceNetInetAesContext *ctx, s32 blockBits, s32 keyBits, const u8 *key);
/** Encrypts one block. in and out are aligned to 4 bytes and may be the same. */
s32 sceNetInet_lib_D6598787(const struct SceNetInetAesContext *ctx, const void *in, void *out);
/** Decrypts one block, like sceNetInet_lib_D6598787(). Wrong results for blocks of 192 bits. */
s32 sceNetInet_lib_D609AD36(const struct SceNetInetAesContext *ctx, const void *in, void *out);
/** inet_ntoa() into a static buffer. */
char *sceNetInet_lib_2595064C(u32 addr);
/** The same as sceNetInet_lib_59561561(), for user mode. */
s32 sceNetInet_CCC18C45(const u8 *mac, const struct in_addr *ip);
/** The same as sceNetInet_lib_DC38FEE9(), for user mode. */
s32 sceNetInet_2D5868C0(const u8 *mac, const struct in_addr *ip);
/** The same as sceNetInet_lib_824CBC6D(), for user mode. */
s32 sceNetInet_1D023504(s32 buflen, SceNetInetArpEntry *buf);
/** ioctl() on a socket. */
s32 sceNetInet_lib_AEE60F84(s32 s, u32 com, void *arg);
/** sysctl(), only of the CTL_NET names. */
s32 sceNetInet_lib_B3FF98EB(const s32 *name, u32 namelen, void *oldp, u32 *oldlenp, void *newp, u32 newlen);


/**
 * Gets the addresses of the two DNS servers (unknown name). Either pointer may be NULL.
 *
 * @return Always 0.
 */
s32 sceNetInet_lib_AC9D90A5(u32 *primary, u32 *secondary);

#endif /* PSPNET_INET_H */
