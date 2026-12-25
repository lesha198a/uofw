/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Circular lists of the cache: chunks in LRU order and pending read-ahead requests. */

#include <common_imp.h>

#include "umdcache_int.h"

static s32 g_lruCount; // 0x3650
static s32 g_reqCount; // 0x3654
static SceUmdCacheNode g_lruList; // 0x3658
static SceUmdCacheNode g_reqList; // 0x3660

/* Subroutine umdCacheListInit - Address 0x00002EE0 */
void umdCacheListInit(void)
{
    g_lruList.next = &g_lruList;
    g_lruList.prev = &g_lruList;
    g_reqList.next = &g_reqList;
    g_reqList.prev = &g_reqList;
    g_lruCount = 0;
    g_reqCount = 0;
}

/* Subroutine umdCacheLruInsertHead - Address 0x00002F14 */
void umdCacheLruInsertHead(SceUmdCacheNode *node)
{
    SceUmdCacheNode *next = g_lruList.next;

    g_lruCount++;
    node->next = next;
    next->prev = node;
    g_lruList.next = node;
    node->prev = &g_lruList;
}

/* Subroutine umdCacheReqInsertTail - Address 0x00002F44 */
void umdCacheReqInsertTail(SceUmdCacheNode *node)
{
    SceUmdCacheNode *prev = g_reqList.prev;

    node->next = &g_reqList;
    g_reqList.prev = node;
    g_reqCount++;
    prev->next = node;
    node->prev = prev;
}

/* Subroutine umdCacheLruRemove - Address 0x00002F74 */
void umdCacheLruRemove(SceUmdCacheNode *node)
{
    SceUmdCacheNode *prev = node->prev;
    SceUmdCacheNode *next = node->next;

    prev->next = next;
    next->prev = prev;
    node->next = NULL;
    node->prev = NULL;
    if (g_lruCount != 0)
        g_lruCount--;
}

/* Subroutine umdCacheReqRemove - Address 0x00002FA8 */
void umdCacheReqRemove(SceUmdCacheNode *node)
{
    SceUmdCacheNode *prev = node->prev;
    SceUmdCacheNode *next = node->next;

    prev->next = next;
    next->prev = prev;
    if (node->next != node->prev) {
        node->prev = NULL;
        node->next = NULL;
    }
    if (g_reqCount != 0)
        g_reqCount--;
}

/* Subroutine umdCacheLruGetCount - Address 0x00002FEC */
s32 umdCacheLruGetCount(void)
{
    return g_lruCount;
}

/* Subroutine umdCacheReqGetCount - Address 0x00002FF8 */
s32 umdCacheReqGetCount(void)
{
    return g_reqCount;
}

/* Subroutine umdCacheLruGetHead - Address 0x00003004 */
SceUmdCacheNode *umdCacheLruGetHead(void)
{
    return g_lruList.next;
}

/* Subroutine umdCacheReqGetHead - Address 0x00003010 */
SceUmdCacheNode *umdCacheReqGetHead(void)
{
    return g_reqList.next;
}

/* Subroutine umdCacheLruGetTail - Address 0x0000301C */
SceUmdCacheNode *umdCacheLruGetTail(void)
{
    return g_lruList.prev;
}

/* Subroutine umdCacheReqGetTail - Address 0x00003028 */
SceUmdCacheNode *umdCacheReqGetTail(void)
{
    return g_reqList.prev;
}
