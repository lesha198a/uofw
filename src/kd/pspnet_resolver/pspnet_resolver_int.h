/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#include <common_imp.h>
#include <net/pspnet_resolver.h>

/* SceNetResolverCtx.flags */
#define RESOLVER_FLAG_STOP      0x1 /* sceNetResolverStop() was called. */
#define RESOLVER_FLAG_BUSY      0x2 /* A request is running. */
#define RESOLVER_FLAG_ASYNC     0x4 /* The request is asynchronous. */
#define RESOLVER_FLAG_NONBLOCK  0x8 /* The socket was set non-blocking. */

/* Request types. */
#define RESOLVER_TYPE_NTOA      0
#define RESOLVER_TYPE_ATON      1

/* SceNetResolverAsync.state */
#define RESOLVER_STATE_NONE     0
#define RESOLVER_STATE_SENT     1
#define RESOLVER_STATE_WAITING  2

/* Saved state of an asynchronous request. Size: 0x30. */
typedef struct {
    s32 type;                   // 0x00
    u32 queryId;                // 0x04
    s32 curRetry;               // 0x08
    s32 curServer;              // 0x0C
    s32 state;                  // 0x10
    u32 startTime;              // 0x14
    u32 timeout;                // 0x18
    s32 retry;                  // 0x1C
    char *name;                 // 0x20: copy of the host name (NtoA only)
    union {
        SceNetInAddr *out;      // NtoA: where to store the address
        SceNetInAddr in;        // AtoN: the address to look up
    } addr;                     // 0x24
    char *host;                 // 0x28: AtoN output buffer
    SceSize hostLen;            // 0x2C
} SceNetResolverAsync;

/* A resolver, created by sceNetResolverCreate(). Size: 0x1C. */
typedef struct SceNetResolverCtx {
    s32 id;                         // 0x00
    struct SceNetResolverCtx *next; // 0x04
    void *buf;                      // 0x08: work buffer given by the caller
    SceSize bufLen;                 // 0x0C
    s32 sock;                       // 0x10
    u32 flags;                      // 0x14
    SceNetResolverAsync *async;     // 0x18
} SceNetResolverCtx;

/* DNS message header. Size: 0xC. 16-bit values are in network byte order. */
typedef struct {
    u16 id;                     // 0x0
    u8 rd:1;                    // 0x2
    u8 tc:1;
    u8 aa:1;
    u8 opcode:4;
    u8 qr:1;
    u8 rcode:4;                 // 0x3
    u8 z:3;
    u8 ra:1;
    u16 qdCount;                // 0x4
    u16 anCount;                // 0x6
    u16 nsCount;                // 0x8
    u16 arCount;                // 0xA
} SceNetResolverDnsHeader;
