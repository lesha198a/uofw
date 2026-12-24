/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef PSPNET_WISPR_INT_H
#define PSPNET_WISPR_INT_H

#include <common_imp.h>
#include <net/pspnet_wispr.h>

/* Bits of the event flag that wakes the thread. */
#define WISPR_EVF_LOGIN     0x1
#define WISPR_EVF_ABORT     0x2
#define WISPR_EVF_EXIT      0x8
#define WISPR_EVF_LOGOFF    0x10

/* Bits of WisprContext.flags. */
#define WISPR_FLAG_IDLE     0x1
#define WISPR_FLAG_EXIT     0x2

/* Results of an HTTP transaction. */
#define WISPR_RESULT_CONTINUE       0
#define WISPR_RESULT_ABORTED        1
#define WISPR_RESULT_CONNECTED      2
#define WISPR_RESULT_AUTH_FAILED    3

/* Index of g_wisprProviders; 2 is empty. */
#define WISPR_PROVIDER_TMOBILE      1
#define WISPR_PROVIDER_PLAYSTATION  3

/* Level 1 element names (replies), see g_tagNames. */
#define WISPR_REPLY_REDIRECT        1
#define WISPR_REPLY_AUTH            3

/* Level 2 element names. */
#define WISPR_TAG_LOGIN_URL         4
#define WISPR_TAG_MESSAGE_TYPE      6
#define WISPR_TAG_RESPONSE_CODE     7
#define WISPR_TAG_REPLY_MESSAGE     10
#define WISPR_TAG_LOGOFF_URL        12

typedef struct {
    s32 state;                      // 0x000
    s32 event;                      // 0x004
    SceUID threadId;                // 0x008
    SceUID eventFlagId;             // 0x00C
    SceUID semaId;                  // 0x010
    s32 netConfId;                  // 0x014
    s32 error;                      // 0x018
    u32 flags;                      // 0x01C
    SceNetWisprInfo info;           // 0x020
    SceNetWisprCallback callback;   // 0x324
    void *callbackArg;              // 0x328
    s32 callbackGp;                 // 0x32C never written by the module
    u8 buf[0x734];                  // 0x330 request body, then the parsed reply (WisprReply)
    s32 provider;                   // 0xA64
    char userName[128];             // 0xA68
    char password[128];             // 0xAE8
    s32 unkB68;                     // 0xB68 net parameter 0x1B
} WisprContext;                     // size: 0xB6C

typedef struct {
    s32 tag;                        // 0x000
    char value[256];                // 0x004
} WisprElement;                     // size: 0x104

typedef struct {
    s32 rootTag;                    // 0x00
    s32 replyTag;                   // 0x04
    s32 messageTypeTag;             // 0x08
    s32 messageType;                // 0x0C
    s32 responseCodeTag;            // 0x10
    s32 responseCode;               // 0x14
    WisprElement elements[7];       // 0x18
} WisprReply;                       // size: 0x734

typedef struct {
    char tag[255];                  // 0x000
    char text[255];                 // 0x0FF
    s32 depth;                      // 0x200
    s32 state;                      // 0x204
    u32 pos;                        // 0x208
} WisprParser;                      // size: 0x20C

/* What differs between hotspot operators. */
typedef struct {
    s32 (*setupRequest)(WisprContext *ctx, s32 templateId);                             // 0x00
    s32 (*getUrl)(WisprContext *ctx, char **url);                                       // 0x04
    s32 (*checkRedirectStatus)(WisprContext *ctx, s32 status, s32 *result);             // 0x08
    s32 (*parseRedirect)(WisprContext *ctx, s32 reqId, s32 *result, char **loginUrl,
                         char **location, u32 *locationLen);                            // 0x0C
    s32 (*buildLogin)(WisprContext *ctx, char *buf, SceSize size);                      // 0x10
    s32 (*checkLoginStatus)(WisprContext *ctx, s32 status, s32 *result);                // 0x14
    s32 (*parseLoginReply)(WisprContext *ctx, s32 reqId, s32 *result, s32 *responseCode, char **replyMessage,
                           char **url, u32 *urlLen, char **logoffUrl);                  // 0x18
} WisprProvider;                                                                        // size: 0x1C

extern WisprProvider g_wisprProviders[4];

/* wispr_http.c */
s32 wisprHttpDetect(WisprContext *ctx, s32 *result);
s32 wisprHttpLogin(WisprContext *ctx, s32 *result);
s32 wisprHttpLogoff(WisprContext *ctx, s32 *result);
s32 wisprHttpInit(WisprContext *ctx);
void wisprHttpTerm(WisprContext *ctx);
s32 wisprHttpAbort(WisprContext *ctx);

/* pspnet_wispr.c */
s32 wisprLoadNetParam(WisprContext *ctx);
s32 wisprNotify(s32 prevState);

/* wispr_state.c */
s32 wisprThread(SceSize args, void *argp);

/* wispr_xml.c */
s32 wisprXmlParse(char *data, s32 len);
s32 wisprXmlInit(void *buf, SceSize size);
s32 wisprReplyGetLoginUrl(char **loginUrl);
s32 wisprReplyGetAuthResult(s32 *result, s32 *responseCode, char **replyMessage, char **logoffUrl);

/* Imports without a header. */
s32 sceKernelTerminateThread(SceUID thid);

s32 sceWlanGetEtherAddr(u8 *addr);
s32 sceUtilityCheckNetParam(s32 netConfId);
s32 sceUtility_netparam_internal_67C2105B(s32 netConfId, s32 param, void *data);
s32 sceUtility_28D35634(char *userName);
s32 sceUtility_EF3582B2(char *password);

s32 sceNetFreeThreadinfo(SceUID thid);
s32 sceNetApctlGetInfo(s32 code, void *info);
s32 sceNetStrcasecmp(const char *s1, const char *s2);
s32 sceNetStrncasecmp(const char *s1, const char *s2, SceSize n);
u32 sceNetStrtoul(const char *s, char **end, s32 base);
s32 sceNetSprintf(char *buf, const char *format, ...);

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
s32 sceHttpGetAllHeader(s32 requestId, char **header, u32 *headerLen);
s32 sceHttpGetNetworkErrno(s32 requestId, s32 *errorNum);
s32 sceHttpAddExtraHeader(s32 id, const char *name, const char *value, s32 mode);
s32 sceHttpEnableRedirect(s32 id);
s32 sceHttpDisableRedirect(s32 id);
s32 sceHttpsGetSslError(s32 requestId, s32 *errorNum, u32 *detail);
s32 sceHttpsDisableOption(u32 sslFlags);

#endif /* PSPNET_WISPR_INT_H */
