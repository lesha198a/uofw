/* Copyright (C) 2011 - 2016 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/net/lib_http.h
 *
 */

#ifndef LIB_HTTP_H
#define	LIB_HTTP_H

#include <common/types.h>

/* lib_http specific error codes. */

#define SCE_HTTP_ERROR_BEFORE_INIT              0x80431001
#define SCE_HTTP_ERROR_NOT_SUPPORTED            0x80431004
#define SCE_HTTP_ERROR_ALREADY_INITED           0x80431020
#define SCE_HTTP_ERROR_BUSY                     0x80431021
#define SCE_HTTP_ERROR_OUT_OF_MEMORY            0x80431022
#define SCE_HTTP_ERROR_NOT_FOUND                0x80431025
#define SCE_HTTP_ERROR_NETWORK                  0x80431063  /* Details: sceHttpGetNetworkErrno(). */
#define SCE_HTTP_ERROR_SSL                      0x80431075  /* Details: sceHttpsGetSslError(). */
#define SCE_HTTP_ERROR_INSUFFICIENT_HEAPSIZE    0x80431077
#define SCE_HTTP_ERROR_BEFORE_COOKIE_LOAD       0x80431078
#define SCE_HTTP_ERROR_INVALID_ID               0x80431100
#define SCE_HTTP_ERROR_OUT_OF_SIZE              0x80431104
#define SCE_HTTP_INVALID_VALUE                  0x804311FE

/* libparse_http specific error codes. */

#define SCE_HTTP_ERROR_PARSE_HTTP_NOT_FOUND         0x80432025
#define SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE  0x80432060
#define SCE_HTTP_ERROR_PARSE_HTTP_INVALID_VALUE     0x804321FE

/* libparse_uri specific error codes. */

#define SCE_HTTP_ERROR_PARSE_URI_OUT_OF_MEMORY      0x80433022
#define SCE_HTTP_ERROR_PARSE_URI_INVALID_URL        0x80433060
#define SCE_HTTP_ERROR_PARSE_URI_INVALID_VALUE      0x804331FE

/* libhttp functions. */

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
s32 sceHttpGetContentLength(s32 requestId, u64 *contentLength);
s32 sceHttpDeleteHeader(s32 id, const char *name);
s32 sceHttpSetConnectTimeOut(s32 id, u32 usec);
s32 sceHttpSetSendTimeOut(s32 id, u32 usec);
s32 sceHttpSetRecvTimeOut(s32 id, u32 usec);
s32 sceHttpsEnableOptionPrivate(s32 id, u32 flags);
s32 sceHttpsDisableOptionPrivate(s32 id, u32 flags);

#endif	/* LIB_HTTP_H */

