/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#include <umdcache_kernel.h>

/* list.c: the chunk LRU list and the pending read-ahead request list. */
void umdCacheListInit(void);
void umdCacheLruInsertHead(SceUmdCacheNode *node);
void umdCacheReqInsertTail(SceUmdCacheNode *node);
void umdCacheLruRemove(SceUmdCacheNode *node);
void umdCacheReqRemove(SceUmdCacheNode *node);
s32 umdCacheLruGetCount(void);
s32 umdCacheReqGetCount(void);
SceUmdCacheNode *umdCacheLruGetHead(void);
SceUmdCacheNode *umdCacheReqGetHead(void);
SceUmdCacheNode *umdCacheLruGetTail(void);
SceUmdCacheNode *umdCacheReqGetTail(void);
