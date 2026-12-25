/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef NP_AUTH_INT_H
#define NP_AUTH_INT_H

#include <common_imp.h>
#include <np_auth_user.h>

/* Request states, as returned by sceNpAuth_61BB18B3(). */
#define NP_AUTH_STATE_CREATED   0
#define NP_AUTH_STATE_QUEUED    1
#define NP_AUTH_STATE_RUNNING   2
#define NP_AUTH_STATE_ABORTED   3
#define NP_AUTH_STATE_DONE      4

#define NP_AUTH_REQUEST_ID_MAX  16

/* Request parameter IDs; bit (1 << id) of NpAuthRequest.paramMask is set once added. */
#define NP_AUTH_PARAM_0             0 /* "%u" of hasEntitlement */
#define NP_AUTH_PARAM_1             1 /* from sceNpCore_243690EE() */
#define NP_AUTH_PARAM_SERVICE_ID    2
#define NP_AUTH_PARAM_LOGIN_ID      3
#define NP_AUTH_PARAM_PASSWORD      4
#define NP_AUTH_PARAM_ENTITLEMENT_ID 5
#define NP_AUTH_PARAM_CONSUMED_COUNT 6
#define NP_AUTH_PARAM_COOKIE        7
#define NP_AUTH_PARAM_8             8 /* from sceNpCore_E7AED5A3() */
#define NP_AUTH_PARAM_NUM           9

typedef struct NpAuthParam {
    struct NpAuthParam *next; // 0
    u32 id; // 4
    SceSize len; // 8
    char data[]; // 0xC, NUL-terminated (allocation size len + 0xD)
} NpAuthParam;

typedef struct SceKernelMsgPacket {
    struct SceKernelMsgPacket *next; // 0
    u8 msgPriority; // 4
    u8 reserved[3]; // 5
} SceKernelMsgPacket;

struct NpAuthRequest;

/* The message sent to the worker thread; id == 0 ends it. */
typedef struct {
    SceKernelMsgPacket header; // 0
    s64 id; // 8
    struct NpAuthRequest *req; // 0x10
} NpAuthMsg; // size 0x18

typedef struct NpAuthRequest {
    struct NpAuthRequest *next; // 0
    s32 id; // 4
    u8 state; // 8
    u8 hasEntitlement; // 9
    u8 unk10; // 0xA, if set the parameter 1 is (re)built
    u8 unk11; // 0xB
    SceNpTicketVersion version; // 0xC
    NpAuthParam *paramHead; // 0x10
    NpAuthParam *paramTail; // 0x14
    u32 paramMask; // 0x18
    SceNpAuthConnectCallback connectCb; // 0x1C
    SceNpAuthRequestCallback requestCb; // 0x20
    void *arg; // 0x24
    s32 httpRequestId; // 0x28
    s32 unk44; // 0x2C
    NpAuthMsg msg; // 0x30
    u32 connectGp; // 0x48
    u32 requestGp; // 0x4C
} NpAuthRequest; // size 0x50

/* np_auth.c */
void *npAuthMalloc(SceSize size);
void npAuthFree(void *ptr);
SceSize npAuthGetStackSize(void);
extern s32 g_isInit;

/* request.c */
extern NpAuthRequest *g_requestList;
s32 npAuthRequestCreate(s32 *id, SceNpTicketVersion *version, const char *serviceId, s32 unk);
s32 npAuthRequestDestroy(s32 id);
NpAuthRequest *npAuthRequestFind(s32 id, NpAuthRequest **prev);
s32 npAuthRequestBuildBody(NpAuthRequest *req, char *buf, SceSize size);
s32 npAuthRequestSetLogin(NpAuthRequest *req, const char *loginId, const char *password);
s32 npAuthRequestSetEntitlement(NpAuthRequest *req, const char *entitlementId, u32 consumedCount);
s32 npAuthRequestSetCookie(NpAuthRequest *req, const void *cookie, SceSize cookieSize);

/* http.c */
s32 npAuthRequestProcess(NpAuthRequest *req);
s32 npAuthHttpReadData(NpAuthRequest *req, void *buf, SceSize size);

/* Imports without a prototype in include/. */
s32 sceHttpsGetSslError(s32 id, s32 *errNum, u32 *detail);
/* SysMemUserForUser NID 0x2A3E5280 (sceKernelQueryMemoryInfoForUser), the name libSysMemUserForUser.a gives it. */
s32 sceKernelQueryMemoryInfo(void *addr, s32 *partitionId, void *attr);
SceUID sceKernelCreateMbx(const char *name, u32 attr, void *opt);
s32 sceKernelDeleteMbx(SceUID mbxId);
s32 sceKernelSendMbx(SceUID mbxId, void *msg);
s32 sceKernelReceiveMbx(SceUID mbxId, void **msg, u32 *timeout);
s32 sceNetFreeThreadinfo(SceUID threadId);
s32 sceNetSprintf(char *buf, const char *fmt, ...);

/* The argument lists of the NP imports are deduced from the calls made by this module. */
s32 sceNp_B4063F7A(char *out);
s32 sceNp_B819A0C8(char *loginId, char *password, s32 arg2);
s32 sceNp_E24DA399(void);
s32 sceNpCore_0366DAB6(char *buf, SceSize size);
s32 sceNpCore_04096629(s32 index, char *name, SceSize size);
s32 sceNpCore_243690EE(char *buf, SceSize size);
s32 sceNpCore_5145344F(s32 index, char *name, SceSize nameSize, char *value, SceSize valueSize);
s32 sceNpCore_515B65E8(s32 index, const char *value, u32 len);
s32 sceNpCore_8AFAB4A0(NpAuthParam *param, char *out, SceSize size);
s32 sceNpCore_9218ACF6(const char *name, SceSize nameSize, char *out, SceSize size);
s32 sceNpCore_B13D27CA(char *url, SceSize size);
s32 sceNpCore_E7AED5A3(char *buf, SceSize size);

s32 sceHttpCreateTemplate(const char *userAgent, s32 httpVer, s32 autoProxyConf);
s32 sceHttpDeleteTemplate(s32 templateId);
s32 sceHttpCreateConnectionWithURL(s32 templateId, const char *url, s32 keepAlive);
s32 sceHttpDeleteConnection(s32 connectionId);
s32 sceHttpCreateRequestWithURL(s32 connectionId, s32 method, const char *url, u64 contentLength);
s32 sceHttpDeleteRequest(s32 requestId);
s32 sceHttpAddExtraHeader(s32 id, const char *name, const char *value, s32 mode);
s32 sceHttpSendRequest(s32 requestId, const void *data, SceSize size);
s32 sceHttpAbortRequest(s32 requestId);
s32 sceHttpReadData(s32 requestId, void *data, SceSize size);
s32 sceHttpGetStatusCode(s32 requestId, s32 *statusCode);
s32 sceHttpGetAllHeader(s32 requestId, char **header, u32 *headerSize);
s32 sceHttpGetContentLength(s32 requestId, u64 *contentLength);
s32 sceHttpSetConnectTimeOut(s32 id, u32 usec);
s32 sceHttpSetSendTimeOut(s32 id, u32 usec);
s32 sceHttpSetRecvTimeOut(s32 id, u32 usec);
s32 sceHttp_3C478044(s32 id, s32 arg1);
s32 sceHttp_87F1E666(s32 id, s32 arg1);

#endif /* NP_AUTH_INT_H */
