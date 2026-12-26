/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* UDPP2P: Sony's datagrams with virtual ports on top of UDP. */

#ifndef INET_UDPP2P_H
#define INET_UDPP2P_H

#include <common/types.h>

#include "in.h"
#include "ioccom.h"
#include "queue.h"

struct mbuf;
struct route;
struct socket;

/** The virtual port used if a sockaddr does not set one (the port of the PSP's UDP hole punching). */
#define UDPP2P_DEFAULT_PORT 3658

/** The first byte of a UDPP2P packet, which is the payload of a UDP datagram. */
#define UDPP2P_MAGIC        0xFF

/*
 * The second byte: the type. Types 3 to 6 are datagrams, types 7 to 10 are TCP segments.
 * UDPP2P_SHORT_LEN and UDPP2P_SHORT_PORTS are only read, the module never sends them.
 */
#define UDPP2P_DGRAM            3
#define UDPP2P_DGRAM_CRYPT      4
#define UDPP2P_DGRAM_SIGN       5
#define UDPP2P_DGRAM_CRYPT_SIGN 6
#define UDPP2P_TCP              7
#define UDPP2P_TCP_CRYPT        8
#define UDPP2P_TCP_SIGN         9
#define UDPP2P_TCP_CRYPT_SIGN   10
#define UDPP2P_TYPE_MASK        0x0F
#define UDPP2P_SHORT_PORTS      0x40 /* the virtual ports have one byte each */
#define UDPP2P_SHORT_LEN        0x80 /* there is no length field; the IV and the signature have 4 bytes */

/*
 * The header of a packet. len counts everything that follows it. In a datagram (types 3 to 6) the virtual ports come
 * next, in a TCP segment they are the ports of the TCP header. Then the IV (if encrypted), the signature (if signed)
 * and the data follow.
 */
struct udpp2p_tcphdr {
    u8 th_magic; /* 0 */
    u8 th_type; /* 1 */
    u16 th_len; /* 2: network byte order */
} __attribute__((__packed__));

/* The virtual ports of a datagram: of the sender and of the receiver. */
struct udpp2p_ports {
    u16 pp_sport;
    u16 pp_dport;
} __attribute__((__packed__));

/** The virtual port of a struct sockaddr_in: the first two bytes of sin_zero, in network byte order. */
#define SIN_VPORT(sin)      (*(u16 *)(sin)->sin_zero)

/* The argument of the ioctls about keys and peers. */
struct udpp2p_peerreq {
    struct sockaddr_in addr; /* 0: address and UDP port of the peer */
    u8 key[16]; /* 16: key to sign and encrypt with */
    u16 vport; /* 32: virtual port the peer uses in the UDP header's place, 0: none */
    u16 unk34;
}; /* size: 36 */

#define SIOCFLUSHUDPP2PPEERS    _IO('P', 200)
#define SIOCSUDPP2PKEY          _IOW('P', 201, struct udpp2p_peerreq)
#define SIOCGUDPP2PKEY          _IOWR('P', 202, struct udpp2p_peerreq)
#define SIOCAUDPP2PPEER         _IOW('P', 203, struct udpp2p_peerreq)
#define SIOCDUDPP2PPEER         _IOW('P', 204, struct udpp2p_peerreq)
#define SIOCSUDPP2PPORT         _IOW('P', 207, u16)
#define SIOCGUDPP2PPORT         _IOWR('P', 208, u16)

/* A peer whose packets can be checked and decrypted. */
struct udpp2p_peer {
    LIST_ENTRY(udpp2p_peer) list; /* 0 */
    struct sockaddr_in addr; /* 8 */
    u8 key[16]; /* 24 */
    u16 vport; /* 40 */
    u16 unk42;
    s32 refs; /* 44: how often the peer was added */
}; /* size: 48 */

struct udpp2pstat {
    u64 udps_ipackets; /* 0: datagrams delivered */
    u64 udps_hdrops; /* 8: packet shorter than header */
    u64 udps_badlen; /* 16: data length larger than packet */
    u64 udps_fullsock; /* 24: not delivered, input socket full */
    u64 udps_opackets; /* 32: datagrams sent */
    u64 unk40;
    u64 udps_tcppackets; /* 48: TCP segments sent and received */
}; /* size: 56 */

extern u16 g_Udpp2pPort; /* network byte order */

s32 udpp2p_input(struct sockaddr_in *src, struct sockaddr_in *dst, struct mbuf *m, s32 off);
s32 udpp2p_tcp_input(struct sockaddr_in *src, struct sockaddr_in *dst, struct mbuf *m, s32 off);
/* In tcpp2p_input.c. */
s32 tcpp2p_input(struct sockaddr_in *src, struct sockaddr_in *dst, struct mbuf *m, s32 off, s32 len, u8 type);
/**
 * Sends a TCP segment over UDPP2P. The address and the virtual port of src and dst are used; opt1 (encrypt) and opt2
 * (sign) add the parts of the header selected by the socket options SO_UDPP2P_CRYPT and SO_UDPP2P_SIGN. so is what
 * ip_output() gets as mtu_p.
 */
s32 udpp2p_output(struct sockaddr_in *src, struct sockaddr_in *dst, struct mbuf *m, struct route *ro,
    struct socket *so, s32 opt1, s32 opt2);
struct udpp2p_peer *udpp2p_lookup_peer(struct in_addr addr, u16 port);
struct mbuf *udpp2p_decode(struct mbuf *m, s32 off, s32 len, u8 type);
void udpp2p_init(void);
s32 udpp2p_usrreq(struct socket *, s32, struct mbuf *, struct mbuf *, struct mbuf *);

#endif /* INET_UDPP2P_H */
