/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef LIBUPDOWN_INT_H
#define LIBUPDOWN_INT_H

#include <common_imp.h>

/* sceNet_lib */
char *sceNetStrcat(char *dst, const char *src);
s32 sceNetStrcasecmp(const char *s1, const char *s2);
s32 sceNetTolower(s32 c);

/* sceHttp */
#define SCE_HTTP_ERROR_ABORTED 0x8043106D /* not in net/lib_http.h, name guessed */

s32 sceHttpCreateTemplate(const char *userAgent, s32 httpVer, s32 autoProxyConf);
s32 sceHttpDeleteTemplate(s32 templateId);
s32 sceHttpCreateConnectionWithURL(s32 templateId, const char *url, s32 keepAlive);
s32 sceHttpDeleteConnection(s32 connectionId);
s32 sceHttpCreateRequestWithURL(s32 connectionId, s32 method, const char *url, u64 contentLength);
s32 sceHttpDeleteRequest(s32 requestId);
s32 sceHttpAbortRequest(s32 requestId);
s32 sceHttpSendRequest(s32 requestId, const void *data, u32 size);
s32 sceHttpReadData(s32 requestId, void *data, u32 size);
s32 sceHttpGetStatusCode(s32 requestId, s32 *statusCode);
s32 sceHttpGetNetworkErrno(s32 requestId, s32 *errorNumber);
s32 sceHttpGetContentLength(s32 requestId, u64 *contentLength);
s32 sceHttpGetAllHeader(s32 requestId, char **header, u32 *headerSize);
s32 sceHttpAddExtraHeader(s32 id, const char *name, const char *value, s32 mode);
s32 sceHttpDeleteHeader(s32 id, const char *name);
s32 sceHttpSetResolveTimeOut(s32 id, u32 usec);
s32 sceHttpSetConnectTimeOut(s32 id, u32 usec);
s32 sceHttpSetSendTimeOut(s32 id, u32 usec);
s32 sceHttpSetRecvTimeOut(s32 id, u32 usec);

/* sceNetApctl */
#define SCE_NET_APCTL_ERROR_UNK06 0x80410A06 /* not in any header, meaning unknown */
#define SCE_NET_APCTL_ERROR_UNK07 0x80410A07
typedef void (*UpdateDlApctlHandler)(s32 oldState, s32 newState, s32 event, s32 error, void *arg);
s32 sceNetApctlAddHandler(UpdateDlApctlHandler handler, void *arg);
s32 sceNetApctlDelHandler(s32 handlerId);
s32 sceNetApctlGetInfo(s32 code, void *info);

/* MT19937 state */
typedef struct {
    u32 index; // 0x0
    u32 state[624]; // 0x4
} UpdateDlRandom;

/* One "key=value" field of a line of the update list */
typedef struct UpdateDlKeyValue {
    char *key; // 0x0
    char *value; // 0x4
    struct UpdateDlKeyValue *next; // 0x8
} UpdateDlKeyValue;

/* A download URL of the update image */
typedef struct UpdateDlUrl {
    char *url; // 0x0
    u32 timeout; // 0x4, connect timeout in seconds
    struct UpdateDlUrl *next; // 0x8
} UpdateDlUrl;

/* The fields of one line of the update list */
typedef struct {
    u32 imageVersion; // 0x0
    u32 numUris; // 0x4
    u32 retry; // 0x8
    u32 timeout; // 0xC
    u32 cdnTimeout; // 0x10
    char *uris[10]; // 0x14
    char *cdn; // 0x3C
} UpdateDlList;

typedef struct {
    void *(*allocFunc)(SceSize); // 0x0
    void (*freeFunc)(void *); // 0x4
    SceUID vplId; // 0x8
    s32 isUserAlloc; // 0xC
} UpdateDlMemory;

#endif /* LIBUPDOWN_INT_H */
