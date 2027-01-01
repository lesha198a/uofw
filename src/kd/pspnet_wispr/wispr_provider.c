/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* The operator specific parts: T-Mobile HotSpot and the PlayStation Spot service. */

#include <common_imp.h>
#include <net/psp_net_error.h>
#include <net/pspnet.h>
#include <net/lib_parse_http.h>
#include <net/lib_parse_uri.h>

#include "pspnet_wispr_int.h"

static char g_tmobileUrl[] = "http://welcome.hotspot.t-mobile.com/"; // 0x2E58
static char g_playstationUrl[] = "http://www.playstation.com/"; // 0x2E80

/* Subroutine tmobileParseRedirect - Address 0x00001EBC */
static s32 tmobileParseRedirect(WisprContext *ctx __attribute__((unused)), s32 requestId, s32 *result,
    char **loginUrl, char **location, u32 *locationLen)
{
    char *header;
    u32 headerLen;
    char *host;
    char *end;
    s32 ret;

    *loginUrl = NULL;
    *location = NULL;
    ret = wisprReplyGetLoginUrl(loginUrl);
    if (ret == (s32)SCE_NET_WISPR_ERROR_NOT_WISPR_REPLY) {
        *location = NULL;
        ret = sceHttpGetAllHeader(requestId, &header, &headerLen);
        if (ret >= 0)
            ret = sceParseHttpResponseHeader(header, headerLen, "Location", (const char **)location, locationLen);
        if (ret >= 0)
            *result = WISPR_RESULT_CONNECTED;
        return ret;
    }
    if (ret < 0)
        return ret;

    host = *loginUrl;
    if (sceNetStrncasecmp("https://", host, sceNetStrlen("https://")) != 0)
        return SCE_NET_WISPR_ERROR_NOT_HTTPS;
    host += sceNetStrlen("https://");
    end = sceNetStrchr(host, '/');
    if (end == NULL)
        end = host + sceNetStrlen(host);
    if (end - host < (s32)sceNetStrlen(".hotspot.t-mobile.com"))
        return SCE_NET_WISPR_ERROR_HOST_TOO_SHORT;
    ret = sceNetStrncasecmp(end - sceNetStrlen(".hotspot.t-mobile.com"), ".hotspot.t-mobile.com",
        sceNetStrlen(".hotspot.t-mobile.com"));
    if (ret != 0)
        ret = SCE_NET_WISPR_ERROR_UNTRUSTED_HOST;
    return ret;
}

/* Subroutine tmobileSetupRequest - Address 0x00002038 */
static s32 tmobileSetupRequest(WisprContext *ctx __attribute__((unused)), s32 templateId)
{
    return sceHttpDisableRedirect(templateId);
}

/* Subroutine tmobileGetUrl - Address 0x00002054 */
static s32 tmobileGetUrl(WisprContext *ctx __attribute__((unused)), char **url)
{
    *url = g_tmobileUrl;
    return 0;
}

/* Subroutine tmobileCheckRedirectStatus - Address 0x00002068 */
static s32 tmobileCheckRedirectStatus(WisprContext *ctx __attribute__((unused)), s32 status, s32 *result)
{
    s32 ret = 0;

    switch (status) {
    case 200:
        *result = WISPR_RESULT_CONNECTED;
        break;
    case 302:
        break;
    default:
        ret = SCE_NET_WISPR_ERROR_REDIRECT_STATUS;
        break;
    }
    return ret;
}

/* Subroutine tmobileBuildLogin - Address 0x0000209C */
static s32 tmobileBuildLogin(WisprContext *ctx, char *buf, SceSize size __attribute__((unused)))
{
    u8 mac[16];
    char ip[128];
    char *cur;
    s32 ret;

    cur = buf + sceNetSprintf(buf, "UserName=%s&", ctx->userName);
    ret = sceNetApctlGetInfo(8, ip);
    if (ret < 0)
        goto end;
    ret = sceWlanGetEtherAddr(mac);
    if (ret < 0)
        goto end;
    cur += sceNetSprintf(cur, "Password=0101/C/%s/%02x%02x%02x%02x%02x%02x/%s&", ip, mac[0], mac[1], mac[2],
        mac[3], mac[4], mac[5], ctx->password);
    cur += sceNetSprintf(cur, "button=Login&FNAME=0&OriginatingServer=%s", g_tmobileUrl);
    ret = cur - buf;
end:
    return ret;
}

/* Subroutine tmobileCheckLoginStatus - Address 0x00002170 */
static s32 tmobileCheckLoginStatus(WisprContext *ctx __attribute__((unused)), s32 status, s32 *result)
{
    s32 ret = 0;

    switch (status) {
    case 200:
        *result = WISPR_RESULT_CONNECTED;
        break;
    case 302:
        break;
    default:
        ret = SCE_NET_WISPR_ERROR_LOGIN_STATUS;
        break;
    }
    return ret;
}

/* Subroutine tmobileParseLoginReply - Address 0x000021A4 */
static s32 tmobileParseLoginReply(WisprContext *ctx __attribute__((unused)), s32 requestId, s32 *result,
    s32 *responseCode, char **replyMessage, char **url, u32 *urlLen, char **logoffUrl)
{
    char *header;
    u32 headerLen;
    s32 ret;

    *replyMessage = NULL;
    *url = NULL;
    *logoffUrl = NULL;
    ret = wisprReplyGetAuthResult(result, responseCode, replyMessage, logoffUrl);
    if (ret < 0 || *result != 0)
        return ret;

    *url = NULL;
    ret = sceHttpGetAllHeader(requestId, &header, &headerLen);
    if (ret >= 0)
        ret = sceParseHttpResponseHeader(header, headerLen, "Location", (const char **)url, urlLen);
    return ret;
}

/* Subroutine psParseRedirect - Address 0x0000225C */
static s32 psParseRedirect(WisprContext *ctx __attribute__((unused)), s32 requestId __attribute__((unused)),
    s32 *result, char **loginUrl, char **location, u32 *locationLen __attribute__((unused)))
{
    char *url;
    s32 ret;

    *loginUrl = NULL;
    *location = NULL;
    ret = wisprReplyGetLoginUrl(loginUrl);
    if (ret == (s32)SCE_NET_WISPR_ERROR_NOT_WISPR_REPLY) {
        *result = WISPR_RESULT_CONNECTED;
        ret = 0;
        goto end;
    }
    if (ret < 0)
        goto end;

    url = *loginUrl;
    ret = sceNetStrncasecmp("https://", url, sceNetStrlen("https://"));
    if (ret != 0)
        ret = SCE_NET_WISPR_ERROR_NOT_HTTPS;
end:
    return ret;
}

/* Subroutine psBuildLogin - Address 0x000022F4 */
static s32 psBuildLogin(WisprContext *ctx __attribute__((unused)), char *buf, SceSize size __attribute__((unused)))
{
    char escaped[384];
    char userName[64];
    char password[64];
    char *cur;
    s32 ret;

    userName[0] = '\0';
    password[0] = '\0';
    ret = sceUtility_28D35634(userName);
    if (ret < 0)
        goto end;
    ret = sceUriEscape(escaped, NULL, sizeof(escaped), userName);
    if (ret < 0)
        goto end;
    cur = buf + sceNetSprintf(buf, "UserName=%s&", escaped);
    ret = sceUtility_EF3582B2(password);
    if (ret < 0)
        goto end;
    ret = sceUriEscape(escaped, NULL, sizeof(escaped), password);
    if (ret < 0)
        goto end;
    cur += sceNetSprintf(cur, "Password=%s&", escaped);
    ret = sceUriEscape(escaped, NULL, sizeof(escaped), g_playstationUrl);
    if (ret < 0)
        goto end;
    cur += sceNetSprintf(cur, "button=Login&FNAME=0&OriginatingServer=%s", escaped);
    ret = cur - buf;
end:
    return ret;
}

/* Subroutine psSetupRequest - Address 0x000023F8 */
static s32 psSetupRequest(WisprContext *ctx __attribute__((unused)), s32 templateId)
{
    return sceHttpEnableRedirect(templateId);
}

/* Subroutine psGetUrl - Address 0x00002414 */
static s32 psGetUrl(WisprContext *ctx __attribute__((unused)), char **url)
{
    *url = g_playstationUrl;
    return 0;
}

/* Subroutine psCheckRedirectStatus - Address 0x00002428 */
static s32 psCheckRedirectStatus(WisprContext *ctx __attribute__((unused)), s32 status,
    s32 *result __attribute__((unused)))
{
    return (status != 200) ? SCE_NET_WISPR_ERROR_REDIRECT_STATUS : 0;
}

/* Subroutine psCheckLoginStatus - Address 0x0000243C */
static s32 psCheckLoginStatus(WisprContext *ctx __attribute__((unused)), s32 status,
    s32 *result __attribute__((unused)))
{
    return (status != 200) ? SCE_NET_WISPR_ERROR_REDIRECT_STATUS : 0;
}

/* Subroutine psParseLoginReply - Address 0x00002450 */
static s32 psParseLoginReply(WisprContext *ctx __attribute__((unused)), s32 requestId __attribute__((unused)),
    s32 *result, s32 *responseCode, char **replyMessage, char **url, u32 *urlLen __attribute__((unused)),
    char **logoffUrl)
{
    *replyMessage = NULL;
    *url = NULL;
    *logoffUrl = NULL;
    return wisprReplyGetAuthResult(result, responseCode, replyMessage, logoffUrl);
}

/* Indexed by the provider number of the network configuration; entries 0 and 2 are empty. */
WisprProvider g_wisprProviders[4] = { // 0x2D00
    { NULL, NULL, NULL, NULL, NULL, NULL, NULL },
    { tmobileSetupRequest, tmobileGetUrl, tmobileCheckRedirectStatus, tmobileParseRedirect, tmobileBuildLogin,
        tmobileCheckLoginStatus, tmobileParseLoginReply },
    { NULL, NULL, NULL, NULL, NULL, NULL, NULL },
    { psSetupRequest, psGetUrl, psCheckRedirectStatus, psParseRedirect, psBuildLogin, psCheckLoginStatus,
        psParseLoginReply }
};
