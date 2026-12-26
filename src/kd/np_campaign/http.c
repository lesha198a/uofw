/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* HTTPS connection to the campaign server. */

#include "np_campaign_int.h"

/* 0x2980: indexed by the request type */
static const char *g_campActions[6] = {
    "XXX", "register_console", "get_sku_id_list", "consume_umd", "get_own_voucher", "check_console"
};

/* 0x2D04 */
static s32 g_httpTemplate;
/* 0x2D08 */
static s32 g_httpConnection;
/* 0x2D0C */
static s32 g_httpRequest;
/* 0x2D10 */
static char g_hostName[64];

/* Subroutine campHttpInit - Address 0x00000260 */
s32 campHttpInit(void)
{
    char env[16];
    s32 ret;

    ret = sceHttpCreateTemplate("campaign/1.0 (PSP (PlayStation Portable); 6.00)", 1, 0);
    if (ret < 0)
        goto error;
    g_httpTemplate = ret;

    ret = sceHttpSetConnectTimeOut(g_httpTemplate, 20000000);
    if (ret < 0)
        goto error;
    ret = sceHttpSetRecvTimeOut(g_httpTemplate, 60000000);
    if (ret < 0)
        goto error;
    ret = sceHttpSetSendTimeOut(g_httpTemplate, 20000000);
    if (ret < 0)
        goto error;

    if (sceNp_E24DA399() > 0) {
        ret = sceHttpsEnableOptionPrivate(g_httpTemplate, 0x40);
        if (ret < 0)
            goto error;
        ret = sceHttpsDisableOptionPrivate(g_httpTemplate, 1);
    } else {
        ret = sceHttpsEnableOptionPrivate(g_httpTemplate, 0x165);
        if (ret < 0)
            goto error;
        ret = sceHttpsDisableOptionPrivate(g_httpTemplate, 0x1A);
    }
    if (ret < 0)
        goto error;

    ret = sceNpCore_52440ABF(env);
    if (ret < 0)
        goto error;

    sceNetSprintf(g_hostName, "%s.%s.%s", "go-camp-go.ww", env, "community.playstation.net");
    g_hostName[63] = '\0';
    return ret;

error:
    if (g_httpTemplate != 0)
        sceHttpDeleteTemplate(g_httpTemplate);
    g_httpTemplate = 0;
    return ret;
}

/* Subroutine campHttpCreateRequest - Address 0x000003B8 */
s32 campHttpCreateRequest(s32 type, u64 contentLength)
{
    char path[64];
    s32 ret;

    if (g_httpConnection == 0) {
        ret = sceHttpCreateConnection(g_httpTemplate, g_hostName, "https", 443, 1);
        if (ret < 0)
            goto error;
        g_httpConnection = ret;
    }

    sceNetSprintf(path, "%s%s", "/go_campaign/sec/", g_campActions[type]);
    path[63] = '\0';

    ret = sceHttpCreateRequest(g_httpConnection, 1, path, contentLength);
    if (ret < 0)
        goto error;
    g_httpRequest = ret;
    return ret;

error:
    if (g_httpRequest != 0)
        sceHttpDeleteRequest(g_httpRequest);
    g_httpRequest = 0;
    return ret;
}

/* Subroutine campHttpTerm - Address 0x000004C8 */
s32 campHttpTerm(void)
{
    if (g_httpRequest != 0)
        sceHttpDeleteRequest(g_httpRequest);
    g_httpRequest = 0;

    if (g_httpConnection != 0)
        sceHttpDeleteConnection(g_httpConnection);
    g_httpConnection = 0;

    if (g_httpTemplate != 0)
        sceHttpDeleteTemplate(g_httpTemplate);
    g_httpTemplate = 0;
    return 0;
}

/* Subroutine campHttpDeleteRequest - Address 0x00000564 */
void campHttpDeleteRequest(void)
{
    if (sceHttpDeleteRequest(g_httpRequest) >= 0)
        g_httpRequest = 0;
}

/* Subroutine campHttpSend - Address 0x000005A0 */
s32 campHttpSend(const void *data, u32 size)
{
    return sceHttpSendRequest(g_httpRequest, data, size);
}

/* Subroutine campHttpCheckStatus - Address 0x000005CC */
s32 campHttpCheckStatus(void)
{
    s32 status;
    s32 ret;

    ret = sceHttpGetStatusCode(g_httpRequest, &status);
    if (ret < 0)
        return ret;
    return (status == 200) ? 0 : SCE_NP_CAMP_ERROR_HTTP_STATUS;
}

/* Subroutine campHttpRead - Address 0x0000060C */
s32 campHttpRead(void *data, u32 size)
{
    return sceHttpReadData(g_httpRequest, data, size);
}

/* Subroutine campHttpAbort - Address 0x00000638 */
s32 campHttpAbort(void)
{
    return sceHttpAbortRequest(g_httpRequest);
}
