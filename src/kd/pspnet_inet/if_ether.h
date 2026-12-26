/*	$NetBSD: if_ether.h,v 1.17.2.2 2001/06/07 17:00:01 he Exp $	*/

/*
 * Copyright (c) 1982, 1986, 1993
 *	The Regents of the University of California.  All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. All advertising materials mentioning features or use of this software
 *    must display the following acknowledgement:
 *	This product includes software developed by the University of
 *	California, Berkeley and its contributors.
 * 4. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 *
 *	@(#)if_ether.h	8.1 (Berkeley) 6/10/93
 */

/* NetBSD 1.5's sys/net/if_ether.h. */

#ifndef INET_IF_ETHER_H
#define INET_IF_ETHER_H

#include <common/types.h>

/*
 * Some basic Ethernet constants.
 */
#define ETHER_ADDR_LEN 6 /* length of an Ethernet address */
#define ETHER_TYPE_LEN 2 /* length of the Ethernet type field */
#define ETHER_CRC_LEN 4 /* length of the Ethernet CRC */
#define ETHER_HDR_LEN ((ETHER_ADDR_LEN * 2) + ETHER_TYPE_LEN)
#define ETHER_MIN_LEN 64 /* minimum frame length, including CRC */
#define ETHER_MAX_LEN 1518 /* maximum frame length, including CRC */

/*
 * Some Ethernet extensions.
 */
#define ETHER_VLAN_ENCAP_LEN 4 /* length of 802.1Q VLAN encapsulation */

/*
 * Ethernet address - 6 octets
 * this is only used by the ethers(3) functions.
 */
struct ether_addr {
    u8 ether_addr_octet[ETHER_ADDR_LEN];
} __attribute__((__packed__));

struct ifqueue;
struct mbuf;

/*
 * Structure of a 10Mb/s Ethernet header.
 */
struct ether_header {
    u8 ether_dhost[ETHER_ADDR_LEN];
    u8 ether_shost[ETHER_ADDR_LEN];
    u16 ether_type;
} __attribute__((__packed__));

#define ETHER_IS_MULTICAST(addr) (*(addr) & 0x01) /* is address mcast/bcast? */

#define ETHERMTU (ETHER_MAX_LEN - ETHER_HDR_LEN - ETHER_CRC_LEN)
#define ETHERMIN (ETHER_MIN_LEN - ETHER_HDR_LEN - ETHER_CRC_LEN)

/*
 * Compute the maximum frame size based on ethertype (i.e. possible
 * encapsulation) and whether or not an FCS is present.
 */
#define ETHER_MAX_FRAME(ifp, etype, hasfcs)                         \
    ((ifp)->if_mtu + ETHER_HDR_LEN + ((hasfcs) ? ETHER_CRC_LEN : 0) \
        + (((etype) == ETHERTYPE_VLAN) ? ETHER_VLAN_ENCAP_LEN : 0))

/*
 * Ethernet CRC32 polynomials (big- and little-endian verions).
 */
#define ETHER_CRC_POLY_LE 0xedb88320
#define ETHER_CRC_POLY_BE 0x04c11db6

/*
 * Ethernet-specific mbuf flags.
 */
#define M_HASFCS M_LINK0 /* FCS included at end of frame */

/*
 * Macro to map an IP multicast address to an Ethernet multicast address.
 * The high-order 25 bits of the Ethernet address are statically assigned,
 * and the low-order 23 bits are taken from the low end of the IP address.
 */
#define ETHER_MAP_IP_MULTICAST(ipaddr, enaddr)  \
    /* struct in_addr *ipaddr; */               \
    /* u_int8_t enaddr[ETHER_ADDR_LEN]; */      \
    {                                           \
        (enaddr)[0] = 0x01;                     \
        (enaddr)[1] = 0x00;                     \
        (enaddr)[2] = 0x5e;                     \
        (enaddr)[3] = ((u8 *)ipaddr)[1] & 0x7f; \
        (enaddr)[4] = ((u8 *)ipaddr)[2];        \
        (enaddr)[5] = ((u8 *)ipaddr)[3];        \
    }
/*
 * Macro to map an IP6 multicast address to an Ethernet multicast address.
 * The high-order 16 bits of the Ethernet address are statically assigned,
 * and the low-order 32 bits are taken from the low end of the IP6 address.
 */
#define ETHER_MAP_IPV6_MULTICAST(ip6addr, enaddr) \
    /* struct in6_addr *ip6addr; */               \
    /* u_int8_t enaddr[ETHER_ADDR_LEN]; */        \
    {                                             \
        (enaddr)[0] = 0x33;                       \
        (enaddr)[1] = 0x33;                       \
        (enaddr)[2] = ((u8 *)ip6addr)[12];        \
        (enaddr)[3] = ((u8 *)ip6addr)[13];        \
        (enaddr)[4] = ((u8 *)ip6addr)[14];        \
        (enaddr)[5] = ((u8 *)ip6addr)[15];        \
    }

/*
 * Structure shared between the ethernet driver modules and
 * the multicast list code.  For example, each ec_softc or il_softc
 * begins with this structure.
 */
struct ethercom {
    struct ifnet ec_if; /* network-visible interface */
    LIST_HEAD(, ether_multi) ec_multiaddrs; /* list of ether multicast
						   addrs */
    s32 ec_multicnt; /* length of ec_multiaddrs
						   list */
    s32 ec_capabilities; /* capabilities, provided by
						   driver */
    s32 ec_capenable; /* tells hardware which
						   capabilities to enable */

    s32 ec_nvlans; /* # VLANs on this interface */
};

#define ETHERCAP_VLAN_MTU 0x00000001 /* VLAN-compatible MTU */
#define ETHERCAP_VLAN_HWTAGGING 0x00000002 /* hardware VLAN tag support */

extern u8 etherbroadcastaddr[ETHER_ADDR_LEN];
extern u8 ether_ipmulticast_min[ETHER_ADDR_LEN];
extern u8 ether_ipmulticast_max[ETHER_ADDR_LEN];

/** An input function which sees the frames of an interface first; it sets *handled to consume one. */
typedef void (*ether_input_hook_t)(struct mbuf *m, u16 etype, s32 *handled);

/* if_ethersubr.c */
s32 ether_set_input_hook(ether_input_hook_t hook);
s32 ether_clear_input_hook(void);
s32 ether_init(void);
void ether_term(void);
struct ifqueue *_sce_pspnet_inet_ipintrq(void);

/*
 * Ethernet multicast address structure.  There is one of these for each
 * multicast address or range of multicast addresses that we are supposed
 * to listen to on a particular interface.  They are kept in a linked list,
 * rooted in the interface's ethercom structure.
 */
struct ether_multi {
    u8 enm_addrlo[ETHER_ADDR_LEN]; /* low  or only address of range */
    u8 enm_addrhi[ETHER_ADDR_LEN]; /* high or only address of range */
    struct ethercom *enm_ec; /* back pointer to ethercom */
    u32 enm_refcount; /* no. claims to this addr/range */
    LIST_ENTRY(ether_multi) enm_list;
};

/*
 * Structure used by macros below to remember position when stepping through
 * all of the ether_multi records.
 */
struct ether_multistep {
    struct ether_multi *e_enm;
};

/*
 * Macro for looking up the ether_multi record for a given range of Ethernet
 * multicast addresses connected to a given ethercom structure.  If no matching
 * record is found, "enm" returns NULL.
 */
#define ETHER_LOOKUP_MULTI(addrlo, addrhi, ec, enm)                               \
    /* u_int8_t addrlo[ETHER_ADDR_LEN]; */                                        \
    /* u_int8_t addrhi[ETHER_ADDR_LEN]; */                                        \
    /* struct ethercom *ec; */                                                    \
    /* struct ether_multi *enm; */                                                \
    {                                                                             \
        for ((enm) = (ec)->ec_multiaddrs.lh_first; (enm) != NULL                  \
            && (sceNetBcmp((enm)->enm_addrlo, (addrlo), ETHER_ADDR_LEN) != 0      \
                || sceNetBcmp((enm)->enm_addrhi, (addrhi), ETHER_ADDR_LEN) != 0); \
            (enm) = (enm)->enm_list.le_next)                                      \
            ;                                                                     \
    }

/*
 * Macro to step through all of the ether_multi records, one at a time.
 * The current position is remembered in "step", which the caller must
 * provide.  ETHER_FIRST_MULTI(), below, must be called to initialize "step"
 * and get the first record.  Both macros return a NULL "enm" when there
 * are no remaining records.
 */
#define ETHER_NEXT_MULTI(step, enm)                 \
    /* struct ether_multistep step; */              \
    /* struct ether_multi *enm; */                  \
    {                                               \
        if (((enm) = (step).e_enm) != NULL)         \
            (step).e_enm = (enm)->enm_list.le_next; \
    }

#define ETHER_FIRST_MULTI(step, ec, enm)             \
    /* struct ether_multistep step; */               \
    /* struct ethercom *ec; */                       \
    /* struct ether_multi *enm; */                   \
    {                                                \
        (step).e_enm = (ec)->ec_multiaddrs.lh_first; \
        ETHER_NEXT_MULTI((step), (enm));             \
    }

#endif /* INET_IF_ETHER_H */
