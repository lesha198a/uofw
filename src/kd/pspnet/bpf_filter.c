/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * The interpreter of the filter programs.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet), checked against and corrected for the 6.60 module.
 */

/*	$NetBSD: bpf_filter.c,v 1.16 2000/04/12 04:21:22 chs Exp $	*/

/*-
 * Copyright (c) 1990, 1991, 1992, 1993, 1994, 1995, 1996, 1997
 *	The Regents of the University of California.  All rights reserved.
 *
 * This code is derived from the Stanford/CMU enet packet filter,
 * (net/enet.c) distributed as part of 4.3BSD, and code contributed
 * to Berkeley by Steven McCanne and Van Jacobson both of Lawrence
 * Berkeley Laboratory.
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
 *	@(#)bpf_filter.c	8.1 (Berkeley) 6/10/93
 */

#if 0
#if !(defined(lint) || defined(KERNEL))
static const char rcsid[] =
    "@(#) Header: bpf_filter.c,v 1.33 97/04/26 13:37:18 leres Exp  (LBL)";
#endif
#endif

#include "pspnet_int.h"

static u32 m_xword(struct mbuf *m, s32 k, s32 *err);
static u32 m_xhalf(struct mbuf *m, s32 k, s32 *err);

/* Subroutine bpf_filter - Address 0x00005840 */
u32 bpf_filter(const struct bpf_insn *pc, u8 *pkt, u32 wirelen, u32 buflen)
{
    u32 acc = 0;
    u32 reg_x = 0;
    u32 mem[16];
    s32 merr;

    if (pc == NULL)
        return (u32)-1;

    pc--;
    for (;;) {
        pc++;
        switch (pc->code) {
        case 0x00: acc = pc->k; continue;
        case 0x01: reg_x = pc->k; continue;
        case 0x02: mem[pc->k] = acc; continue;
        case 0x03: mem[pc->k] = reg_x; continue;
        case 0x04: acc += pc->k; continue;
        case 0x05: pc += pc->k; continue;
        case 0x06: return pc->k;
        case 0x07: reg_x = acc; continue;
        case 0x0C: acc += reg_x; continue;
        case 0x14: acc -= pc->k; continue;
        case 0x15: pc += (acc == pc->k) ? pc->jt : pc->jf; continue;
        case 0x16: return acc;
        case 0x1C: acc -= reg_x; continue;
        case 0x1D: pc += (acc == reg_x) ? pc->jt : pc->jf; continue;
        case 0x20: {
            u32 offset = pc->k;
            if (offset + 4 <= buflen) {
                u8 *cp = (u8 *)pkt + offset;
                acc = ((u32)cp[0] << 24) | ((u32)cp[1] << 16) | ((u32)cp[2] << 8) | cp[3];
            } else {
                if (buflen != 0)
                    return 0;
                merr = 0;
                acc = m_xword((struct mbuf *)pkt, offset, &merr);
                if (merr != 0)
                    return 0;
            }
            continue;
        }
        case 0x24: acc *= pc->k; continue;
        case 0x25: pc += (acc > pc->k) ? pc->jt : pc->jf; continue;
        case 0x28: {
            u32 offset = pc->k;
            if (offset + 2 <= buflen) {
                u8 *cp = (u8 *)pkt + offset;
                acc = ((u32)cp[0] << 8) | cp[1];
            } else {
                if (buflen != 0)
                    return 0;
                merr = 0;
                acc = m_xhalf((struct mbuf *)pkt, offset, &merr);
            }
            continue;
        }
        case 0x2C: acc *= reg_x; continue;
        case 0x2D: pc += (acc > reg_x) ? pc->jt : pc->jf; continue;
        case 0x30: {
            s32 offset = (s32)pc->k;
            if ((u32)offset < buflen) {
                acc = ((u8 *)pkt)[offset];
            } else {
                if (buflen != 0)
                    return 0;
                struct mbuf *mbuf = (struct mbuf *)pkt;
                while (offset >= (s32)mbuf->m_len) {
                    offset -= (s32)mbuf->m_len;
                    mbuf = mbuf->m_next;
                    if (mbuf == NULL)
                        return 0;
                }
                acc = mbuf->m_data[offset];
            }
            continue;
        }
        case 0x34: acc /= pc->k; continue;
        case 0x35: pc += (acc >= pc->k) ? pc->jt : pc->jf; continue;
        case 0x3C:
            if (reg_x == 0)
                return 0;
            acc /= reg_x;
            continue;
        case 0x3D: pc += (acc >= reg_x) ? pc->jt : pc->jf; continue;
        case 0x40: {
            u32 offset = reg_x + pc->k;
            if (offset + 4 <= buflen) {
                u8 *cp = (u8 *)pkt + offset;
                acc = ((u32)cp[0] << 24) | ((u32)cp[1] << 16) | ((u32)cp[2] << 8) | cp[3];
            } else {
                if (buflen != 0)
                    return 0;
                merr = 0;
                acc = m_xword((struct mbuf *)pkt, offset, &merr);
                if (merr != 0)
                    return 0;
            }
            continue;
        }
        case 0x44: acc |= pc->k; continue;
        case 0x45: pc += (acc & pc->k) ? pc->jt : pc->jf; continue;
        case 0x48: {
            u32 offset = reg_x + pc->k;
            if (offset + 2 <= buflen) {
                u8 *cp = (u8 *)pkt + offset;
                acc = ((u32)cp[0] << 8) | cp[1];
            } else {
                if (buflen != 0)
                    return 0;
                merr = 0;
                acc = m_xhalf((struct mbuf *)pkt, offset, &merr);
                if (merr != 0)
                    return 0;
            }
            continue;
        }
        case 0x4C: acc |= reg_x; continue;
        case 0x4D: pc += (acc & reg_x) ? pc->jt : pc->jf; continue;
        case 0x50: {
            s32 offset = (s32)(reg_x + pc->k);
            if ((u32)offset < buflen) {
                acc = ((u8 *)pkt)[offset];
            } else {
                if (buflen != 0)
                    return 0;
                struct mbuf *mbuf = (struct mbuf *)pkt;
                while (offset >= (s32)mbuf->m_len) {
                    offset -= (s32)mbuf->m_len;
                    mbuf = mbuf->m_next;
                    if (mbuf == NULL)
                        return 0;
                }
                acc = mbuf->m_data[offset];
            }
            continue;
        }
        case 0x54: acc &= pc->k; continue;
        case 0x5C: acc &= reg_x; continue;
        case 0x60: acc = mem[pc->k]; continue;
        case 0x61: reg_x = mem[pc->k]; continue;
        case 0x64: acc <<= pc->k; continue;
        case 0x6C: acc <<= reg_x; continue;
        case 0x74: acc >>= pc->k; continue;
        case 0x7C: acc >>= reg_x; continue;
        case 0x80: acc = wirelen; continue;
        case 0x81: reg_x = wirelen; continue;
        case 0x84: acc = (u32)(-(s32)acc); continue;
        case 0x87: acc = reg_x; continue;
        case 0xB1: {
            s32 offset = (s32)pc->k;
            if ((u32)offset < buflen) {
                reg_x = 4 * (((u8 *)pkt)[offset] & 0xF);
            } else {
                if (buflen != 0)
                    return 0;
                struct mbuf *mbuf = (struct mbuf *)pkt;
                while (offset >= (s32)mbuf->m_len) {
                    offset -= (s32)mbuf->m_len;
                    mbuf = mbuf->m_next;
                    if (mbuf == NULL)
                        return 0;
                }
                reg_x = 4 * (mbuf->m_data[offset] & 0xF);
            }
            continue;
        }
        default:
            return 0;
        }
    }
}

/* Subroutine bpf_validate - Address 0x00005D2C */
s32 bpf_validate(const struct bpf_insn *insns, s32 len)
{
    s32 idx;
    const struct bpf_insn *insn;

    for (idx = 0; idx < len; idx++) {
        insn = &insns[idx];
        if ((insn->code & 7) == 5) {
            s32 from = idx + 1;

            if ((insn->code & 0xF0) == 0) {
                if ((s32)insn->k < 0 || from + (s32)insn->k >= len || from + (s32)insn->k < 0)
                    return 0;
            } else if (from + insn->jt >= len || from + insn->jf >= len) {
                return 0;
            }
        }
        if (((insn->code & 7) == 2 || ((insn->code & 7) == 0 && (insn->code & 0xE0) == 0x60))
            && (insn->k >= 16 || (s32)insn->k < 0))
            return 0;
        if (insn->code == 0x34 && insn->k == 0)
            return 0;
    }
    return (insns[len - 1].code & 7) == 6;
}

/* Subroutine m_xword - Address 0x00005E3C */
static u32 m_xword(struct mbuf *mbuf, s32 offset, s32 *err)
{
    struct mbuf *next;
    s32 len;
    u8 *cp;
    u8 *np;

    len = mbuf->m_len;
    /* The original leaves *err untouched when the chain ends here (NetBSD sets it). */
    while (offset >= len) {
        offset -= len;
        mbuf = mbuf->m_next;
        if (mbuf == NULL)
            return 0;
        len = mbuf->m_len;
    }
    cp = mbuf->m_data + offset;
    if (len - offset >= 4) {
        *err = 0;
        return ((u32)cp[0] << 24) | ((u32)cp[1] << 16) | ((u32)cp[2] << 8) | cp[3];
    }
    next = mbuf->m_next;
    if (next == NULL || (s32)next->m_len + len - offset < 4)
        goto bad;
    *err = 0;
    np = next->m_data;
    switch (len - offset) {
    case 1:
        return ((u32)cp[0] << 24) | ((u32)np[0] << 16) | ((u32)np[1] << 8) | np[2];
    case 2:
        return ((u32)cp[0] << 24) | ((u32)cp[1] << 16) | ((u32)np[0] << 8) | np[1];
    default:
        return ((u32)cp[0] << 24) | ((u32)cp[1] << 16) | ((u32)cp[2] << 8) | np[0];
    }
bad:
    *err = 1;
    return 0;
}

/* Subroutine m_xhalf - Address 0x00005F50 */
static u32 m_xhalf(struct mbuf *mbuf, s32 offset, s32 *err)
{
    struct mbuf *next;
    s32 len;
    u8 *cp;

    len = mbuf->m_len;
    /* The original leaves *err untouched when the chain ends here (NetBSD sets it). */
    while (offset >= len) {
        offset -= len;
        mbuf = mbuf->m_next;
        if (mbuf == NULL)
            return 0;
        len = mbuf->m_len;
    }
    cp = mbuf->m_data + offset;
    if (len - offset >= 2) {
        *err = 0;
        return ((u32)cp[0] << 8) | cp[1];
    }
    next = mbuf->m_next;
    if (next == NULL)
        goto bad;
    *err = 0;
    return ((u32)cp[0] << 8) | next->m_data[0];
bad:
    *err = 1;
    return 0;
}
