/*	$NetBSD: if_pppoe.h $	*/

/*-
 * Copyright (c) 2002 The NetBSD Foundation, Inc.
 * All rights reserved.
 *
 * This code is derived from software contributed to The NetBSD Foundation
 * by Martin Husemann <martin@netbsd.org>.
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
 *        This product includes software developed by the NetBSD
 *        Foundation, Inc. and its contributors.
 * 4. Neither the name of The NetBSD Foundation nor the names of its
 *    contributors may be used to endorse or promote products derived
 *    from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE NETBSD FOUNDATION, INC. AND CONTRIBUTORS
 * ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
 * TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE FOUNDATION OR CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

/* The softc is not NetBSD's: it was reconstructed from pspnet_inet.prx 6.60, the offsets are in comments. */

#ifndef INET_IF_PPPOE_H
#define INET_IF_PPPOE_H

#include "if_sppp.h"

/* sc_state: discovery phase or session connected */
#define PPPOE_STATE_INITIAL     0
#define PPPOE_STATE_PADI_SENT   1
#define PPPOE_STATE_PADR_SENT   2
#define PPPOE_STATE_SESSION     3
#define PPPOE_STATE_CLOSING     4

#define PPPOE_ERROR_MSG_LEN     256

/* There is only one instance, so there is no list. */
struct pppoe_softc {
    struct sppp sc_sppp; /* 0x0: contains a struct ifnet as first element */
    struct ifnet *sc_eth_if; /* 0x2390: ethernet interface we are using */
    s32 sc_state; /* 0x2394: PPPOE_STATE_* */
    u8 sc_dest[ETHER_ADDR_LEN]; /* 0x2398: hardware address of concentrator */
    u16 sc_session; /* 0x239E: PPPoE session id */
    char *sc_service_name; /* 0x23A0: if != NULL: requested name of service */
    char *sc_concentrator_name; /* 0x23A4: if != NULL: requested concentrator id */
    u8 *sc_ac_cookie; /* 0x23A8: content of AC cookie we must echo back */
    u32 sc_ac_cookie_len; /* 0x23AC: length of cookie data */
    SceNetCallout sc_timeout; /* 0x23B0: timeout while not in session state */
    s32 sc_padi_retried; /* 0x23D4: number of PADI retries already done */
    s32 sc_padr_retried; /* 0x23D8: number of PADR retries already done */
    s32 sc_progress; /* 0x23DC: how far the discovery got, for the user */
    u32 sc_error_tag; /* 0x23E0: tag of the last error the concentrator sent */
    char sc_error_msg[PPPOE_ERROR_MSG_LEN]; /* 0x23E4 */
    u8 *sc_relay_sid; /* 0x24E4: relay session id we must echo back */
    u32 sc_relay_sid_len; /* 0x24E8 */
    u32 unk9452; /* 0x24EC */
}; /* size: 0x24F0 */

/* The requests of the PPPoE ioctls. */
struct pppoesessionreq {
    char ifname[IFNAMSIZ];
    s32 state;
    u32 session_id;
    s32 padi_retry_no;
    s32 padr_retry_no;
}; /* size: 32 */

struct pppoeprogressreq {
    char ifname[IFNAMSIZ];
    s32 progress;
}; /* size: 20 */

struct pppoeerrorreq {
    char ifname[IFNAMSIZ];
    u32 tag;
    char msg[PPPOE_ERROR_MSG_LEN];
}; /* size: 276 */

#define PPPOEGETSESSION         _IOWR('i', 112, struct pppoesessionreq)
#define PPPOERESETPROGRESS      _IOW('i', 113, struct pppoeprogressreq)
#define PPPOEGETPROGRESS        _IOW('i', 114, struct pppoeprogressreq)
#define PPPOEGETERROR           _IOWR('i', 116, struct pppoeerrorreq)

/* Exports of sceNetInet_lib. */
s32 sceNetInet_lib_7CB1D9E3(const char *ifname);
s32 sceNetInet_lib_4C13BE10(void);

#endif /* INET_IF_PPPOE_H */
