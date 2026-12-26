/*	$NetBSD: radix.h,v 1.9.32.1 2002/02/20 22:55:45 he Exp $	*/

/*
 * Copyright (c) 1988, 1989, 1993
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
 *	@(#)radix.h	8.2 (Berkeley) 10/31/94
 */

/* NetBSD 1.5's sys/net/radix.h. */

#ifndef INET_RADIX_H
#define INET_RADIX_H

#include <common/types.h>

struct radix_mask;

/* Radix search tree node layout. */
struct radix_node {
    struct radix_mask *rn_mklist; /* 0: list of masks contained in subtree */
    struct radix_node *rn_p; /* 4: parent */
    s16 rn_b; /* 8: bit offset; -1-index(netmask) */
    s8 rn_bmask; /* 10: node: mask for bit test */
    u8 rn_flags; /* 11: enumerated next */
    union {
        struct { /* leaf only data: */
            void *rn_Key; /* 12: object of search */
            void *rn_Mask; /* 16: netmask, if present */
            struct radix_node *rn_Dupedkey; /* 20 */
        } rn_leaf;
        struct { /* node only data: */
            s32 rn_Off; /* 12: where to start compare */
            struct radix_node *rn_L; /* 16: progeny */
            struct radix_node *rn_R; /* 20: progeny */
        } rn_node;
    } rn_u;
}; /* size: 24 */

#define RNF_NORMAL      1 /* leaf contains normal route */
#define RNF_ROOT        2 /* leaf is root leaf for tree */
#define RNF_ACTIVE      4 /* This node is alive (for rtfree) */

#define rn_dupedkey     rn_u.rn_leaf.rn_Dupedkey
#define rn_key          rn_u.rn_leaf.rn_Key
#define rn_mask         rn_u.rn_leaf.rn_Mask
#define rn_off          rn_u.rn_node.rn_Off
#define rn_l            rn_u.rn_node.rn_L
#define rn_r            rn_u.rn_node.rn_R

struct radix_node_head {
    struct radix_node *rnh_treetop; /* 0 */
    s32 rnh_addrsize; /* 4: permit, but not require fixed keys */
    s32 rnh_pktsize; /* 8: permit, but not require fixed keys */
    /* 12: add based on sockaddr */
    struct radix_node *(*rnh_addaddr)(void *v, void *mask, struct radix_node_head *head, struct radix_node nodes[]);
    /* 16: add based on packet hdr */
    struct radix_node *(*rnh_addpkt)(void *v, void *mask, struct radix_node_head *head, struct radix_node nodes[]);
    /* 20: remove based on sockaddr */
    struct radix_node *(*rnh_deladdr)(void *v, void *mask, struct radix_node_head *head);
    /* 24: remove based on packet hdr */
    struct radix_node *(*rnh_delpkt)(void *v, void *mask, struct radix_node_head *head);
    /* 28: locate based on sockaddr */
    struct radix_node *(*rnh_matchaddr)(void *v, struct radix_node_head *head);
    /* 32: locate based on sockaddr */
    struct radix_node *(*rnh_lookup)(void *v, void *mask, struct radix_node_head *head);
    /* 36: locate based on packet hdr */
    struct radix_node *(*rnh_matchpkt)(void *v, struct radix_node_head *head);
    /* 40: traverse tree */
    s32 (*rnh_walktree)(struct radix_node_head *head, s32 (*f)(struct radix_node *rn, void *w), void *w);
    struct radix_node rnh_nodes[3]; /* 44: empty tree for common case */
}; /* size: 116 */

/* radix.c */
void rn_init(void);

/*
 * Annotations to tree concerning potential routes applying to subtrees.
 */

extern struct radix_mask {
    s16 rm_b; /* bit offset; -1-index(netmask) */
    char rm_unused; /* cf. rn_bmask */
    u8 rm_flags; /* cf. rn_flags */
    struct radix_mask *rm_mklist; /* more masks to try */
    union {
        char *rmu_mask; /* the mask */
        struct radix_node *rmu_leaf; /* for normal routes */
    } rm_rmu;
    s32 rm_refs; /* # of references to this struct */
} *rn_mkfreelist;

#define rm_mask rm_rmu.rmu_mask
#define rm_leaf rm_rmu.rmu_leaf /* extra field would make 32 bytes */

#define MKGet(m)                                    \
    {                                               \
        if (rn_mkfreelist) {                        \
            m = rn_mkfreelist;                      \
            rn_mkfreelist = (m)->rm_mklist;         \
        } else                                      \
            m = sceNetMallocInternal(sizeof(*(m))); \
    }

#define MKFree(m)                       \
    {                                   \
        (m)->rm_mklist = rn_mkfreelist; \
        rn_mkfreelist = (m);            \
    }

s32 rn_inithead(void **, s32);
s32 rn_refines(void *, void *);
s32 rn_walktree(struct radix_node_head *, s32 (*)(struct radix_node *, void *), void *);

struct radix_node *rn_addmask(void *, s32, s32),
    *rn_addroute(void *, void *, struct radix_node_head *, struct radix_node[2]),
    *rn_delete(void *, void *, struct radix_node_head *),
    *rn_insert(void *, struct radix_node_head *, s32 *, struct radix_node[2]),
    *rn_lookup(void *, void *, struct radix_node_head *), *rn_match(void *, struct radix_node_head *);

#endif /* INET_RADIX_H */
