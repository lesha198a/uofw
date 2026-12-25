/*	$NetBSD: queue.h,v 1.21.2.1 2001/05/06 15:07:45 he Exp $	*/

/*
 * Copyright (c) 1991, 1993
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
 *	@(#)queue.h	8.5 (Berkeley) 8/20/94
 */

/* The queue macros of NetBSD 1.5's sys/sys/queue.h which pspnet_inet uses. */

#ifndef INET_QUEUE_H
#define INET_QUEUE_H

/* List definitions. */

#define LIST_HEAD(name, type)                                   \
struct name {                                                   \
    struct type *lh_first; /* first element */                  \
}

#define LIST_ENTRY(type)                                        \
struct {                                                        \
    struct type *le_next; /* next element */                    \
    struct type **le_prev; /* address of previous next element */ \
}

#define LIST_FIRST(head)            ((head)->lh_first)
#define LIST_NEXT(elm, field)       ((elm)->field.le_next)

#define LIST_INIT(head)                                         \
    do {                                                        \
        (head)->lh_first = NULL;                                \
    } while (0)

#define LIST_INSERT_HEAD(head, elm, field)                      \
    do {                                                        \
        if (((elm)->field.le_next = (head)->lh_first) != NULL)  \
            (head)->lh_first->field.le_prev = &(elm)->field.le_next; \
        (head)->lh_first = (elm);                               \
        (elm)->field.le_prev = &(head)->lh_first;               \
    } while (0)

#define LIST_REMOVE(elm, field)                                 \
    do {                                                        \
        if ((elm)->field.le_next != NULL)                       \
            (elm)->field.le_next->field.le_prev = (elm)->field.le_prev; \
        *(elm)->field.le_prev = (elm)->field.le_next;           \
    } while (0)

/* Tail queue definitions. */

#define TAILQ_HEAD(name, type)                                  \
struct name {                                                   \
    struct type *tqh_first; /* first element */                 \
    struct type **tqh_last; /* address of last next element */  \
}

#define TAILQ_ENTRY(type)                                       \
struct {                                                        \
    struct type *tqe_next; /* next element */                   \
    struct type **tqe_prev; /* address of previous next element */ \
}

#define TAILQ_FIRST(head)           ((head)->tqh_first)
#define TAILQ_NEXT(elm, field)      ((elm)->field.tqe_next)

#define TAILQ_INIT(head)                                        \
    do {                                                        \
        (head)->tqh_first = NULL;                               \
        (head)->tqh_last = &(head)->tqh_first;                  \
    } while (0)

#define TAILQ_INSERT_TAIL(head, elm, field)                     \
    do {                                                        \
        (elm)->field.tqe_next = NULL;                           \
        (elm)->field.tqe_prev = (head)->tqh_last;               \
        *(head)->tqh_last = (elm);                              \
        (head)->tqh_last = &(elm)->field.tqe_next;              \
    } while (0)

#define TAILQ_REMOVE(head, elm, field)                          \
    do {                                                        \
        if ((elm)->field.tqe_next != NULL)                      \
            (elm)->field.tqe_next->field.tqe_prev = (elm)->field.tqe_prev; \
        else                                                    \
            (head)->tqh_last = (elm)->field.tqe_prev;           \
        *(elm)->field.tqe_prev = (elm)->field.tqe_next;         \
    } while (0)

/* Circular queue definitions. The head stands for the end of the queue on both sides. */

#define CIRCLEQ_HEAD(name, type)                                \
struct name {                                                   \
    struct type *cqh_first; /* first element */                 \
    struct type *cqh_last; /* last element */                   \
}

#define CIRCLEQ_ENTRY(type)                                     \
struct {                                                        \
    struct type *cqe_next; /* next element */                   \
    struct type *cqe_prev; /* previous element */               \
}

#define CIRCLEQ_INIT(head)                                      \
    do {                                                        \
        (head)->cqh_first = (void *)(head);                     \
        (head)->cqh_last = (void *)(head);                      \
    } while (0)

#define CIRCLEQ_INSERT_HEAD(head, elm, field)                   \
    do {                                                        \
        (elm)->field.cqe_next = (head)->cqh_first;              \
        (elm)->field.cqe_prev = (void *)(head);                 \
        if ((head)->cqh_last == (void *)(head))                 \
            (head)->cqh_last = (elm);                           \
        else                                                    \
            (head)->cqh_first->field.cqe_prev = (elm);          \
        (head)->cqh_first = (elm);                              \
    } while (0)

#define CIRCLEQ_REMOVE(head, elm, field)                        \
    do {                                                        \
        if ((elm)->field.cqe_next == (void *)(head))            \
            (head)->cqh_last = (elm)->field.cqe_prev;           \
        else                                                    \
            (elm)->field.cqe_next->field.cqe_prev = (elm)->field.cqe_prev; \
        if ((elm)->field.cqe_prev == (void *)(head))            \
            (head)->cqh_first = (elm)->field.cqe_next;          \
        else                                                    \
            (elm)->field.cqe_prev->field.cqe_next = (elm)->field.cqe_next; \
    } while (0)

#endif /* INET_QUEUE_H */
