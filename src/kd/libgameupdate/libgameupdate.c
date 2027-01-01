/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceGameUpdate_Library: asks the update server whether there is a patch for the running game. It downloads the
 * XML list of the patches over HTTPS and parses it with a small XML parser.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/libgameupdate), checked against and corrected for the 6.60 module.
 */

#include <common_imp.h>
#include <libgameupdate.h>
#include <net/lib_http.h>
#include <net/pspnet.h>
#include <threadman_kernel.h>
#include <threadman_user.h>
#include <usersystemlib_kernel.h>
#include <utility/utility_sysparam.h>

#include "libgameupdate_int.h"

SCE_MODULE_INFO("sceGameUpdate_Library", SCE_MODULE_USER, 1, 1);
SCE_SDK_VERSION(SDK_VERSION);

static s32 gameUpdateInit(s32 mode, const SceGameUpdateInitParam *param);
static s32 gameUpdateCheck(SceGameUpdateResult *result, SceGameUpdateDetail *detail);
static s32 gameUpdateHttpInitTemplate(void);
static s32 gameUpdateHttpOpenRequest(void);
static s32 gameUpdateHttpCloseRequest(void);
static s32 gameUpdateHttpFetchXml(void);
static s32 gameUpdateHttpReset(void);
static s32 gameUpdateHttpTermTemplate(void);
static s32 gameUpdateHttpAbort(void);
static s32 gameUpdateIsProxyEnabled(void);
static s32 gameUpdateParseVersion(const char *str, u16 *major, u16 *minor, u32 formats);
static s32 gameUpdateXmlInit(void);
static s32 gameUpdateXmlFeed(const u8 *buf, s32 len);
static s32 gameUpdateXmlCallback(XmlParser *parser, s32 event, u32 depth, u32 tag, const char *name,
    const char *value, void *arg);
static s32 gameUpdateInsertPackage(PackageNode *node);
static s32 xmlParserFeed(XmlParser *parser, const u8 *buf, s32 len);
static s32 xmlParserInit(XmlParser *parser, const XmlSchema *schema, XmlCallback callback, void *arg);
static s32 xmlParserMatchStartTag(XmlParser *parser, u32 *matched);
static s32 xmlParserMatchEndTag(XmlParser *parser, u32 *matched);
static s32 xmlUnescapeString(char *dst, u32 dstSize, const u8 *src, u32 srcLen, u32 *outLen);
static s32 xmlDecodeChar(char *dst, u32 dstSize, const u8 *src, u32 srcLen, u32 *written, u32 *consumed);

/* The tag of the title in the system language: "title_NN" */
static char g_langTitleTag[] = "title_00";

static const XmlTag g_rootTags[] = {
    { "titlepatch", 0 },
    { "", 1 }
};

static const XmlTag g_tagTags[] = {
    { "tag", 0 },
    { "", 1 }
};

static const XmlTag g_packageTags[] = {
    { "package", 0 },
    { "", 1 }
};

static const XmlTag g_paramsfoTags[] = {
    { "paramsfo", 0 },
    { "", 1 }
};

static const XmlTag g_titleTags[] = {
    { "title", 1 },
    { g_langTitleTag, 1 },
    { "", 1 }
};

static const XmlTag *const g_tagLevels[] = {
    g_rootTags,
    g_tagTags,
    g_packageTags,
    g_paramsfoTags,
    g_titleTags
};

static const XmlSchema g_schema = {
    g_tagLevels,
    5
};

static GameUpdateHttp g_http = { -1, -1, -1, 0, 0, { 0 } };

static GameUpdateContext g_ctx;
static GameUpdateXml g_xml;

/* Subroutine sceGameUpdateTerm - Address 0x00000000 */
s32 sceGameUpdateTerm(void)
{
    PackageNode *cur;
    PackageNode *next;
    s32 ret;

    if (g_ctx.state == GAMEUPDATE_STATE_NONE)
        return SCE_GAMEUPDATE_ERROR_NOT_INITIALIZED;

    ret = sceKernelLockLwMutex(&g_ctx.mutex, 1, NULL);
    if (ret < 0)
        return ret;

    switch (g_ctx.state) {
    case GAMEUPDATE_STATE_RUNNING:
        gameUpdateHttpAbort();
        g_ctx.state = GAMEUPDATE_STATE_ABORTING;
        /* fallthrough */
    case GAMEUPDATE_STATE_ABORTING:
        sceKernelUnlockLwMutex(&g_ctx.mutex, 1);
        /* wait for the running check to finish */
        for (;;) {
            sceKernelDelayThread(100000);
            ret = sceKernelLockLwMutex(&g_ctx.mutex, 1, NULL);
            if (ret < 0)
                return ret;
            if (g_ctx.state == GAMEUPDATE_STATE_DONE)
                break;
            sceKernelUnlockLwMutex(&g_ctx.mutex, 1);
        }
        /* fallthrough */
    case GAMEUPDATE_STATE_DONE:
        for (cur = g_ctx.packages; cur != NULL; cur = next) {
            next = cur->next;
            if (g_ctx.freeFunc != NULL)
                g_ctx.freeFunc(cur);
        }
        /* fallthrough */
    case GAMEUPDATE_STATE_READY:
        break;
    default:
        sceKernelUnlockLwMutex(&g_ctx.mutex, 1);
        return SCE_GAMEUPDATE_ERROR_INTERNAL;
    }

    gameUpdateHttpCloseRequest();
    gameUpdateHttpTermTemplate();
    g_ctx.state = GAMEUPDATE_STATE_NONE;
    sceKernelDeleteLwMutex(&g_ctx.mutex);
    return ret;
}

/* Subroutine sceGameUpdateAbort - Address 0x00000194 */
s32 sceGameUpdateAbort(void)
{
    s32 ret;

    if (g_ctx.state == GAMEUPDATE_STATE_NONE)
        return SCE_GAMEUPDATE_ERROR_NOT_INITIALIZED;

    ret = sceKernelLockLwMutex(&g_ctx.mutex, 1, NULL);
    if (ret < 0)
        return ret;

    if (g_ctx.state == GAMEUPDATE_STATE_RUNNING) {
        gameUpdateHttpAbort();
        g_ctx.state = GAMEUPDATE_STATE_ABORTING;
    }
    sceKernelUnlockLwMutex(&g_ctx.mutex, 1);
    return ret;
}

/* Subroutine sceGameUpdate_D92F50CA - Address 0x00000234 */
s32 sceGameUpdate_D92F50CA(u32 index, SceGameUpdatePackageInfo *info)
{
    PackageNode *cur;
    u32 i;
    s32 ret;

    if (g_ctx.state == GAMEUPDATE_STATE_NONE)
        return SCE_GAMEUPDATE_ERROR_NOT_INITIALIZED;
    if (info == NULL)
        return SCE_GAMEUPDATE_ERROR_INVALID_ARGUMENT;

    ret = sceKernelLockLwMutex(&g_ctx.mutex, 1, NULL);
    if (ret < 0)
        return ret;

    if (g_ctx.state <= 0) {
        ret = SCE_GAMEUPDATE_ERROR_INTERNAL;
    } else if (g_ctx.state < GAMEUPDATE_STATE_DONE) {
        ret = SCE_GAMEUPDATE_ERROR_NOT_FOUND;
    } else if (g_ctx.state == GAMEUPDATE_STATE_DONE) {
        for (cur = g_ctx.packages, i = 0; cur != NULL; cur = cur->next, i++) {
            if (i == index)
                break;
        }
        if (cur == NULL) {
            ret = SCE_GAMEUPDATE_ERROR_NOT_FOUND;
        } else {
            info->size = cur->size;
            sceKernelMemcpy(info->sha1sum, cur->sha1sum, 20);
            sceKernelMemcpy(info->url, cur->url, 256);
        }
    } else {
        ret = SCE_GAMEUPDATE_ERROR_INTERNAL;
    }

    sceKernelUnlockLwMutex(&g_ctx.mutex, 1);
    return ret;
}

/* Subroutine sceGameUpdateInit - Address 0x0000035C */
s32 sceGameUpdateInit(s32 mode)
{
    if (g_ctx.state != GAMEUPDATE_STATE_NONE)
        return SCE_GAMEUPDATE_ERROR_ALREADY_INITIALIZED;
    if (mode != 0)
        return SCE_GAMEUPDATE_ERROR_INVALID_ARGUMENT;
    return gameUpdateInit(0, NULL);
}

/* Subroutine sceGameUpdateRun - Address 0x0000039C */
s32 sceGameUpdateRun(SceGameUpdateResult *result)
{
    if (g_ctx.state == GAMEUPDATE_STATE_NONE)
        return SCE_GAMEUPDATE_ERROR_NOT_INITIALIZED;
    if (result == NULL)
        return SCE_GAMEUPDATE_ERROR_INVALID_ARGUMENT;
    return gameUpdateCheck(result, NULL);
}

/* Subroutine sceGameUpdateInitInternal - Address 0x000003DC */
s32 sceGameUpdateInitInternal(s32 mode, const SceGameUpdateInitParam *param)
{
    if (g_ctx.state != GAMEUPDATE_STATE_NONE)
        return SCE_GAMEUPDATE_ERROR_ALREADY_INITIALIZED;
    if (mode != 0 || param == NULL)
        return SCE_GAMEUPDATE_ERROR_INVALID_ARGUMENT;
    return gameUpdateInit(mode, param);
}

/* Subroutine sceGameUpdateRunInternal - Address 0x0000042C */
s32 sceGameUpdateRunInternal(SceGameUpdateResult *result, SceGameUpdateDetail *detail)
{
    if (g_ctx.state == GAMEUPDATE_STATE_NONE)
        return SCE_GAMEUPDATE_ERROR_NOT_INITIALIZED;
    if (result == NULL || detail == NULL)
        return SCE_GAMEUPDATE_ERROR_INVALID_ARGUMENT;
    return gameUpdateCheck(result, detail);
}

/*
 * Subroutine gameUpdateInit - Address 0x0000047C
 *
 * Without param, the game information of the running game is used and the result has no package list.
 */
static s32 gameUpdateInit(s32 mode __attribute__((unused)), const SceGameUpdateInitParam *param)
{
    char version[16];
    s32 ret;

    sceKernelMemset(&g_ctx, 0, sizeof(g_ctx));
    ret = sceKernelCreateLwMutex(&g_ctx.mutex, "SceGameUpdate", 0x200, 0, NULL);
    if (ret < 0)
        return ret;

    if (param != NULL) {
        g_ctx.allocFunc = param->allocFunc;
        g_ctx.freeFunc = param->freeFunc;
        sceNetStrncpy(g_ctx.titleId, param->titleId, 13);
        if (param->appVersion[0] != '\0') {
            ret = gameUpdateParseVersion(param->appVersion, &g_ctx.appVerMajor, &g_ctx.appVerMinor, 1);
            if (ret < 0)
                goto failMutex;
        }
        ret = gameUpdateParseVersion(param->systemVersion, &g_ctx.sysVerMajor, &g_ctx.sysVerMinor, 5);
        if (ret < 0)
            goto failMutex;
    } else {
        ret = sceHttpStorage_bridge_EFE06A20(1, g_ctx.titleId, 16);
        if (ret < 0)
            goto failMutex;
        ret = sceHttpStorage_bridge_EFE06A20(2, version, 8);
        if (ret < 0)
            goto failMutex;
        if (version[0] != '\0') {
            ret = gameUpdateParseVersion(version, &g_ctx.appVerMajor, &g_ctx.appVerMinor, 1);
            if (ret < 0)
                goto failMutex;
        }
        ret = sceHttpStorage_bridge_EFE06A20(3, version, 8);
        if (ret < 0)
            goto failMutex;
        if (version[0] != '\0') {
            ret = gameUpdateParseVersion(version, &g_ctx.sysVerMajor, &g_ctx.sysVerMinor, 5);
            if (ret < 0)
                goto failMutex;
        }
    }

    ret = gameUpdateHttpReset();
    if (ret < 0)
        goto failMutex;
    ret = gameUpdateHttpInitTemplate();
    if (ret < 0)
        goto failMutex;
    ret = gameUpdateHttpOpenRequest();
    if (ret < 0)
        goto failTemplate;
    ret = gameUpdateXmlInit();
    if (ret < 0)
        goto failRequest;

    g_ctx.state = GAMEUPDATE_STATE_READY;
    return ret;

failRequest:
    gameUpdateHttpCloseRequest();
failTemplate:
    gameUpdateHttpTermTemplate();
failMutex:
    sceKernelDeleteLwMutex(&g_ctx.mutex);
    return ret;
}

/* Subroutine gameUpdateCheck - Address 0x00000650 */
static s32 gameUpdateCheck(SceGameUpdateResult *result, SceGameUpdateDetail *detail)
{
    PackageNode *cur;
    u32 count;
    s32 res;
    s32 ret;
    s32 oldState;

    ret = sceKernelLockLwMutex(&g_ctx.mutex, 1, NULL);
    if (ret < 0)
        return ret;

    if (g_ctx.state >= GAMEUPDATE_STATE_DONE) {
        if (g_ctx.state == GAMEUPDATE_STATE_DONE) {
            sceKernelUnlockLwMutex(&g_ctx.mutex, 1);
            return 0;
        }
        sceKernelUnlockLwMutex(&g_ctx.mutex, 1);
        return SCE_GAMEUPDATE_ERROR_INTERNAL;
    }
    if (g_ctx.state >= GAMEUPDATE_STATE_RUNNING) {
        sceKernelUnlockLwMutex(&g_ctx.mutex, 1);
        return SCE_GAMEUPDATE_ERROR_BUSY;
    }
    if (g_ctx.state != GAMEUPDATE_STATE_READY) {
        sceKernelUnlockLwMutex(&g_ctx.mutex, 1);
        return SCE_GAMEUPDATE_ERROR_INTERNAL;
    }

    g_ctx.state = GAMEUPDATE_STATE_RUNNING;
    sceKernelUnlockLwMutex(&g_ctx.mutex, 1);

    res = SCE_GAMEUPDATE_ERROR_INVALID_ARGUMENT;
    if (result->size == sizeof(SceGameUpdateResult)) {
        res = gameUpdateHttpFetchXml();
        if (res >= 0) {
            if (g_ctx.maintenance == 1) {
                result->status = SCE_GAMEUPDATE_STATUS_MAINTENANCE;
            } else {
                if (detail != NULL)
                    sceNetStrncpy(detail->tag, g_ctx.tag, 16);
                if (g_ctx.sysVerMajor < g_ctx.reqSysVerMajor) {
                    result->status = SCE_GAMEUPDATE_STATUS_SYSTEM_UPDATE_NEEDED;
                } else if (g_ctx.sysVerMajor == g_ctx.reqSysVerMajor && g_ctx.sysVerMinor < g_ctx.reqSysVerMinor) {
                    result->status = SCE_GAMEUPDATE_STATUS_SYSTEM_UPDATE_NEEDED;
                } else if (g_ctx.newVerMajor == 0 && g_ctx.newVerMinor == 0) {
                    result->status = SCE_GAMEUPDATE_STATUS_NO_UPDATE;
                } else {
                    if (detail != NULL) {
                        cur = g_ctx.packages;
                        detail->numPackages = 1;
                        for (count = 1; cur->next != NULL; count++)
                            cur = cur->next;
                        detail->numPackages = count;
                        sceNetStrncpy(detail->title, cur->title, 127);
                    }
                    result->status = SCE_GAMEUPDATE_STATUS_UPDATE_FOUND;
                    result->version[0] = g_ctx.newVerMajor / 10 + '0';
                    result->version[2] = '.';
                    result->version[1] = g_ctx.newVerMajor % 10 + '0';
                    result->version[3] = g_ctx.newVerMinor / 10 + '0';
                    result->version[5] = '\0';
                    result->version[4] = g_ctx.newVerMinor % 10 + '0';
                }
            }
        }
    }

    ret = sceKernelLockLwMutex(&g_ctx.mutex, 1, NULL);
    if (ret < 0)
        return ret;
    oldState = g_ctx.state;
    g_ctx.state = GAMEUPDATE_STATE_DONE;
    if (oldState == GAMEUPDATE_STATE_ABORTING)
        res = SCE_GAMEUPDATE_ERROR_ABORTED;
    sceKernelUnlockLwMutex(&g_ctx.mutex, 1);
    return res;
}

/* Subroutine gameUpdateHttpInitTemplate - Address 0x00000918 */
static s32 gameUpdateHttpInitTemplate(void)
{
    s32 ret;

    ret = sceHttpCreateTemplate("PSPGameUpdate-agent/1.0.0 libhttp/1.0.0", 1, 1);
    if (ret < 0)
        goto fail;
    g_http.templateId = ret;
    sceHttpSetConnectTimeOut(ret, 30000000);
    sceHttpSetRecvTimeOut(g_http.templateId, 60000000);
    sceHttpSetSendTimeOut(g_http.templateId, 60000000);
    sceHttpDeleteHeader(g_http.templateId, "Accept");
    sceHttpDeleteHeader(g_http.templateId, "Accept-Encoding");
    sceHttpDeleteHeader(g_http.templateId, "Accept-Charset");
    ret = sceHttpsEnableOptionPrivate(g_http.templateId, 0x165);
    if (ret < 0)
        goto fail;
    ret = sceHttpsDisableOptionPrivate(g_http.templateId, 0x1A);
    if (ret < 0)
        goto fail;
    goto done;

fail:
    if (g_http.templateId >= 0) {
        sceHttpDeleteTemplate(g_http.templateId);
        g_http.templateId = -1;
    }
done:
    if (ret == (s32)SCE_HTTP_ERROR_OUT_OF_MEMORY) {
        ret = SCE_GAMEUPDATE_ERROR_HTTP_OUT_OF_MEMORY;
        goto end;
    }
    if (ret < 0)
        ret = SCE_GAMEUPDATE_ERROR_HTTP_LOCAL;
end:
    return ret;
}

/* Subroutine gameUpdateHttpOpenRequest - Address 0x00000A3C */
static s32 gameUpdateHttpOpenRequest(void)
{
    char url[256];
    char env[16];
    s32 ret;

    sceKernelMemset(url, 0, 256);
    sceKernelMemset(env, 0, 9);
    ret = sceKernelGetNpEnv(env);
    if (ret >= 0) {
        sceNetStrncpy(url + sceNetStrlen(url), "https://a0.ww.", 15);
        sceNetStrncpy(url + sceNetStrlen(url), env, 9);
        sceNetStrncpy(url + sceNetStrlen(url), ".dl.playstation.net/tpl/", 25);
        sceNetStrncpy(url + sceNetStrlen(url), env, 9);
        sceNetStrncpy(url + sceNetStrlen(url), "/", 2);
        sceNetStrncpy(url + sceNetStrlen(url), g_ctx.titleId, 16);
        sceNetStrncpy(url + sceNetStrlen(url), "/", 2);
        sceNetStrncpy(url + sceNetStrlen(url), g_ctx.titleId, 16);
        sceNetStrncpy(url + sceNetStrlen(url), "-ver.xml", 9);

        ret = sceHttpCreateConnectionWithURL(g_http.templateId, url, 0);
        if (ret >= 0) {
            g_http.connectionId = ret;
            ret = sceHttpCreateRequestWithURL(ret, 0, url, 0);
            if (ret >= 0)
                g_http.requestId = ret;
        }
    }

    if (ret == (s32)SCE_HTTP_ERROR_OUT_OF_MEMORY)
        return SCE_GAMEUPDATE_ERROR_HTTP_OUT_OF_MEMORY;
    if (ret < 0)
        ret = SCE_GAMEUPDATE_ERROR_HTTP_LOCAL;
    return ret;
}

/* Subroutine gameUpdateHttpCloseRequest - Address 0x00000BF4 */
static s32 gameUpdateHttpCloseRequest(void)
{
    s32 ret = 0;

    if (g_http.requestId >= 0) {
        ret = sceHttpDeleteRequest(g_http.requestId);
        g_http.requestId = -1;
        ret = pspMax(ret, 0);
    }
    if (g_http.connectionId >= 0) {
        ret = sceHttpDeleteConnection(g_http.connectionId);
        g_http.connectionId = -1;
        ret = pspMax(ret, 0);
    }
    return ret;
}

/* Subroutine gameUpdateHttpFetchXml - Address 0x00000C6C */
static s32 gameUpdateHttpFetchXml(void)
{
    u64 total = 0;
    s32 ret;
    s32 len;

    ret = sceHttpSendRequest(g_http.requestId, NULL, 0);
    if (ret < 0)
        goto done;
    ret = sceHttpGetStatusCode(g_http.requestId, &g_http.statusCode);
    if (ret < 0)
        goto done;
    /* no patch list for this title */
    if ((u32)(g_http.statusCode - 403) < 2) {
        g_http.contentLength = 0;
        return ret;
    }
    if (g_http.statusCode != 200)
        return SCE_GAMEUPDATE_ERROR_HTTP_BAD_RESPONSE;

    ret = sceHttpGetContentLength(g_http.requestId, &g_http.contentLength);
    if (ret < 0)
        goto done;
    if (g_http.contentLength > 0xFFFF)
        return SCE_GAMEUPDATE_ERROR_HTTP_BAD_RESPONSE;
    if (g_http.contentLength == 0)
        return ret;

    while (total < g_http.contentLength) {
        len = sceHttpReadData(g_http.requestId, g_http.buf, sizeof(g_http.buf));
        ret = len;
        if (len < 0)
            break;
        ret = gameUpdateXmlFeed(g_http.buf, len);
        if (ret < 0)
            break;
        total += (u32)len;
    }

done:
    if (ret == (s32)SCE_HTTP_ERROR_OUT_OF_MEMORY)
        return SCE_GAMEUPDATE_ERROR_HTTP_OUT_OF_MEMORY;
    if (ret < 0) {
        if (gameUpdateIsProxyEnabled())
            return SCE_GAMEUPDATE_ERROR_HTTP_PROXY;
        return SCE_GAMEUPDATE_ERROR_HTTP_CONNECTION;
    }
    return ret;
}

/* Subroutine gameUpdateHttpReset - Address 0x00000E48 */
static s32 gameUpdateHttpReset(void)
{
    g_http.templateId = -1;
    g_http.contentLength = 0;
    g_http.requestId = -1;
    g_http.connectionId = -1;
    g_http.statusCode = 0;
    return 0;
}

/* Subroutine gameUpdateHttpTermTemplate - Address 0x00000E7C */
static s32 gameUpdateHttpTermTemplate(void)
{
    s32 ret = 0;

    if (g_http.templateId >= 0) {
        ret = sceHttpDeleteTemplate(g_http.templateId);
        g_http.templateId = -1;
        ret = pspMax(ret, 0);
    }
    return ret;
}

/* Subroutine gameUpdateHttpAbort - Address 0x00000ECC */
static s32 gameUpdateHttpAbort(void)
{
    s32 ret = 0;

    if (g_http.requestId >= 0)
        ret = sceHttpAbortRequest(g_http.requestId);
    return ret;
}

/* Subroutine gameUpdateIsProxyEnabled - Address 0x00000EFC */
static s32 gameUpdateIsProxyEnabled(void)
{
    s32 info[32];

    if (sceNetApctlGetInfo(13, info) < 0 || info[0] != 1)
        return 0;
    return 1;
}

/*
 * Subroutine gameUpdateParseVersion - Address 0x00000F3C
 *
 * formats: 1 = "xx.yy", 2 = "xx.yyyy", 4 = "x.yy".
 */
static s32 gameUpdateParseVersion(const char *str, u16 *major, u16 *minor, u32 formats)
{
    const char *end;
    const char *pos;
    s32 maj;
    s32 min;

    if (!(sceNetStrlen(str) == sceNetStrlen("xx.yy") && (formats & 1))
        && !(sceNetStrlen(str) == sceNetStrlen("xx.yyyy") && (formats & 2))
        && !(sceNetStrlen(str) == sceNetStrlen("x.yy") && (formats & 4)))
        return SCE_GAMEUPDATE_ERROR_INVALID_ARGUMENT;

    end = str + sceNetStrlen(str);

    if ((formats & 3) && (sceNetLook_ctype_table(str[0]) & NET_CTYPE_DIGIT)
        && (sceNetLook_ctype_table(str[1]) & NET_CTYPE_DIGIT) && str[2] == '.') {
        maj = str[0] * 10 + str[1] - '0' * 11;
        pos = str + 3;
    } else {
        if (!(formats & 4))
            return SCE_GAMEUPDATE_ERROR_INVALID_ARGUMENT;
        if (!(sceNetLook_ctype_table(str[0]) & NET_CTYPE_DIGIT) || str[1] != '.')
            return SCE_GAMEUPDATE_ERROR_INVALID_ARGUMENT;
        pos = str + 2;
        maj = str[0] - '0';
    }

    if (!(sceNetLook_ctype_table(pos[0]) & NET_CTYPE_DIGIT) || !(sceNetLook_ctype_table(pos[1]) & NET_CTYPE_DIGIT))
        return SCE_GAMEUPDATE_ERROR_INVALID_ARGUMENT;
    min = pos[0] * 10 + pos[1] - '0' * 11;
    pos += 2;
    if (formats & 2) {
        min *= 100;
        if (pos < end) {
            if (!(sceNetLook_ctype_table(pos[0]) & NET_CTYPE_DIGIT)
                || !(sceNetLook_ctype_table(pos[1]) & NET_CTYPE_DIGIT))
                return SCE_GAMEUPDATE_ERROR_INVALID_ARGUMENT;
            min += pos[0] * 10 + pos[1] - '0' * 11;
        }
    }

    *major = maj;
    *minor = min;
    return 0;
}

/* Subroutine gameUpdateXmlInit - Address 0x0000119C */
static s32 gameUpdateXmlInit(void)
{
    s32 lang = 1;

    sceUtilityGetSystemParamInt(8, &lang);
    g_langTitleTag[7] += lang % 10;
    g_langTitleTag[6] += lang / 10;
    sceKernelMemset(&g_xml, 0, sizeof(g_xml));
    return xmlParserInit(&g_xml.parser, &g_schema, gameUpdateXmlCallback, NULL);
}

/* Subroutine gameUpdateXmlFeed - Address 0x00001250 */
static s32 gameUpdateXmlFeed(const u8 *buf, s32 len)
{
    return xmlParserFeed(&g_xml.parser, buf, len);
}

/*
 * Subroutine gameUpdateXmlCallback - Address 0x0000127C
 *
 * The list is titlepatch / tag / package / paramsfo / title.
 */
static s32 gameUpdateXmlCallback(XmlParser *parser __attribute__((unused)), s32 event, u32 depth, u32 tag,
    const char *name, const char *value, void *arg __attribute__((unused)))
{
    char hex[4];
    char *end;
    PackageNode *node;
    u16 major;
    u16 minor;
    s32 i;
    s32 ret = 0;

    switch (event) {
    case XML_EVENT_START_TAG:
        if (depth == 0 && tag == 0) {
            if (g_xml.state != 0)
                return SCE_GAMEUPDATE_ERROR_PARSER_FAILED;
            g_xml.state = 1;
        } else if (depth == 1 && tag == 0) {
            if (g_xml.state != 1)
                return SCE_GAMEUPDATE_ERROR_PARSER_FAILED;
            g_xml.state = 2;
        } else if (depth == 2 && tag == 0) {
            if (g_xml.state != 2)
                return SCE_GAMEUPDATE_ERROR_PARSER_FAILED;
            sceKernelMemset(&g_xml.package, 0, sizeof(g_xml.package));
            g_xml.state = 3;
        } else if (depth == 3 && tag == 0) {
            if (g_xml.state != 3)
                return SCE_GAMEUPDATE_ERROR_PARSER_FAILED;
            g_xml.state = 4;
        } else if (depth == 4 && tag == 0) {
            if (g_xml.state != 4)
                return SCE_GAMEUPDATE_ERROR_PARSER_FAILED;
            g_xml.state = 5;
        } else if (depth == 4 && tag == 1) {
            if (g_xml.state != 4)
                return SCE_GAMEUPDATE_ERROR_PARSER_FAILED;
            g_xml.state = 6;
        }
        break;
    case XML_EVENT_END_TAG:
        if (depth == 0 && tag == 0) {
            if (g_xml.state != 1)
                return SCE_GAMEUPDATE_ERROR_PARSER_FAILED;
            /* titleid and status */
            if ((g_xml.found & 3) != 3)
                return SCE_GAMEUPDATE_ERROR_BAD_RESPONSE;
            g_xml.state = 0;
        } else if (depth == 1 && tag == 0) {
            if (g_xml.state != 2)
                return SCE_GAMEUPDATE_ERROR_PARSER_FAILED;
            /* name */
            if (!(g_xml.found & 4))
                return SCE_GAMEUPDATE_ERROR_BAD_RESPONSE;
            g_xml.state = 1;
        } else if (depth == 2 && tag == 0) {
            if (g_xml.state != 3)
                return SCE_GAMEUPDATE_ERROR_PARSER_FAILED;
            /* version, size, sha1sum and url */
            if ((g_xml.found & 0xF0) != 0xF0)
                return SCE_GAMEUPDATE_ERROR_BAD_RESPONSE;
            if (g_ctx.appVerMajor < g_xml.package.verMajor
                || (g_ctx.appVerMajor == g_xml.package.verMajor && g_ctx.appVerMinor < g_xml.package.verMinor)) {
                if (g_ctx.newVerMajor < g_xml.package.verMajor
                    || (g_ctx.newVerMajor == g_xml.package.verMajor && g_ctx.newVerMinor < g_xml.package.verMinor)) {
                    g_ctx.newVerMajor = g_xml.package.verMajor;
                    g_ctx.newVerMinor = g_xml.package.verMinor;
                }
                if (g_ctx.reqSysVerMajor < g_xml.package.sysVerMajor
                    || (g_ctx.reqSysVerMajor == g_xml.package.sysVerMajor
                        && g_ctx.reqSysVerMinor < g_xml.package.sysVerMinor)) {
                    g_ctx.reqSysVerMajor = g_xml.package.sysVerMajor;
                    g_ctx.reqSysVerMinor = g_xml.package.sysVerMinor;
                }
                if (g_ctx.allocFunc != NULL && g_ctx.freeFunc != NULL) {
                    node = g_ctx.allocFunc(sizeof(PackageNode));
                    if (node == NULL)
                        return SCE_GAMEUPDATE_ERROR_OUT_OF_MEMORY;
                    sceKernelMemcpy(node, &g_xml.package, sizeof(PackageNode));
                    ret = gameUpdateInsertPackage(node);
                    if (ret < 0) {
                        g_ctx.freeFunc(node);
                        return ret;
                    }
                }
            }
            sceKernelMemset(&g_xml.package, 0, sizeof(g_xml.package));
            g_xml.state = 2;
            g_xml.found &= ~0x7F0;
        } else if (depth == 3 && tag == 0) {
            if (g_xml.state != 4)
                return SCE_GAMEUPDATE_ERROR_PARSER_FAILED;
            g_xml.state = 3;
        } else if (depth == 4 && tag == 0) {
            if (g_xml.state != 5)
                return SCE_GAMEUPDATE_ERROR_PARSER_FAILED;
            g_xml.state = 4;
        } else if (depth == 4 && tag == 1) {
            if (g_xml.state != 6)
                return SCE_GAMEUPDATE_ERROR_PARSER_FAILED;
            g_xml.state = 4;
        }
        break;
    case XML_EVENT_TEXT:
        if (depth == 4 && tag == 0) {
            if (g_xml.state != 5)
                return SCE_GAMEUPDATE_ERROR_PARSER_FAILED;
            /* the title in the system language takes precedence */
            if (!(g_xml.found & 0x400))
                sceNetStrncpy(g_xml.package.title, name, 127);
            g_xml.state = 4;
            g_xml.found |= 0x200;
        } else if (depth == 4 && tag == 1) {
            if (g_xml.state != 6)
                return SCE_GAMEUPDATE_ERROR_PARSER_FAILED;
            if (g_xml.found & 0x200)
                sceKernelMemset(g_xml.package.title, 0, sizeof(g_xml.package.title));
            sceNetStrncpy(g_xml.package.title, name, 127);
            g_xml.state = 4;
            g_xml.found |= 0x400;
        }
        break;
    case XML_EVENT_ATTRIBUTE:
        if (depth == 0 && tag == 0) {
            if (g_xml.state != 1)
                return SCE_GAMEUPDATE_ERROR_PARSER_FAILED;
            if (sceNetStrncasecmp(name, "titleid", sceNetStrlen("titleid") + 1) == 0) {
                /* the result of this comparison is not used */
                sceNetStrncasecmp(value, g_ctx.titleId, sceNetStrlen(g_ctx.titleId) + 1);
                g_xml.found |= 1;
            } else if (sceNetStrncasecmp(name, "status", sceNetStrlen("status") + 1) == 0) {
                if (sceNetStrncasecmp(value, "alive", sceNetStrlen("alive") + 1) == 0)
                    g_ctx.maintenance = 0;
                else
                    g_ctx.maintenance = 1;
                g_xml.found |= 2;
            }
        } else if (depth == 1 && tag == 0) {
            if (g_xml.state != 2)
                return SCE_GAMEUPDATE_ERROR_PARSER_FAILED;
            if (sceNetStrncasecmp(name, "name", sceNetStrlen("name") + 1) == 0) {
                sceNetStrncpy(g_ctx.tag, value, 16);
                g_xml.found |= 4;
            } else if (sceNetStrncasecmp(name, "min_system_ver", sceNetStrlen("min_system_ver") + 1) == 0) {
                ret = gameUpdateParseVersion(value, &major, &minor, 5);
                if (ret < 0)
                    return SCE_GAMEUPDATE_ERROR_BAD_RESPONSE;
                g_xml.found |= 8;
                if (g_ctx.reqSysVerMajor < major
                    || (g_ctx.reqSysVerMajor == major && g_ctx.reqSysVerMinor < minor)) {
                    g_ctx.reqSysVerMajor = major;
                    g_ctx.reqSysVerMinor = minor;
                }
            }
        } else if (depth == 2 && tag == 0) {
            if (g_xml.state != 3)
                return SCE_GAMEUPDATE_ERROR_PARSER_FAILED;
            if (sceNetStrncasecmp(name, "version", sceNetStrlen("version") + 1) == 0) {
                ret = gameUpdateParseVersion(value, &g_xml.package.verMajor, &g_xml.package.verMinor, 1);
                if (ret < 0)
                    return SCE_GAMEUPDATE_ERROR_BAD_RESPONSE;
                g_xml.found |= 0x10;
            } else if (sceNetStrncasecmp(name, "size", sceNetStrlen("size") + 1) == 0) {
                g_xml.package.size = sceNetStrtoull(value, &end, 10);
                if (*end != '\0')
                    return SCE_GAMEUPDATE_ERROR_BAD_RESPONSE;
                g_xml.found |= 0x20;
            } else if (sceNetStrncasecmp(name, "sha1sum", sceNetStrlen("sha1sum") + 1) == 0) {
                if (sceNetStrlen(value) != 40)
                    return SCE_GAMEUPDATE_ERROR_BAD_RESPONSE;
                for (i = 0; i < 20; i++) {
                    hex[0] = value[i * 2];
                    hex[1] = value[i * 2 + 1];
                    hex[2] = '\0';
                    g_xml.package.sha1sum[i] = sceNetStrtoul(hex, &end, 16);
                    if (*end != '\0')
                        return SCE_GAMEUPDATE_ERROR_BAD_RESPONSE;
                }
                g_xml.found |= 0x40;
            } else if (sceNetStrncasecmp(name, "url", sceNetStrlen("url") + 1) == 0) {
                sceNetStrncpy(g_xml.package.url, value, 255);
                g_xml.found |= 0x80;
            } else if (sceNetStrncasecmp(name, "psp_system_ver", sceNetStrlen("psp_system_ver") + 1) == 0) {
                ret = gameUpdateParseVersion(value, &g_xml.package.sysVerMajor, &g_xml.package.sysVerMinor, 5);
                if (ret < 0)
                    return SCE_GAMEUPDATE_ERROR_BAD_RESPONSE;
                g_xml.found |= 0x100;
            }
        }
        break;
    }
    return ret;
}

/* Subroutine gameUpdateInsertPackage - Address 0x00001BCC */
static s32 gameUpdateInsertPackage(PackageNode *node)
{
    PackageNode *cur;
    PackageNode *prev = NULL;

    for (cur = g_ctx.packages; cur != NULL; prev = cur, cur = cur->next) {
        if (node->verMajor < cur->verMajor)
            break;
        if (node->verMajor == cur->verMajor && node->verMinor < cur->verMinor)
            break;
        if (node->verMajor == cur->verMajor && node->verMinor == cur->verMinor)
            return SCE_GAMEUPDATE_ERROR_BAD_RESPONSE;
    }

    if (prev == NULL) {
        node->next = g_ctx.packages;
        g_ctx.packages = node;
    } else {
        node->next = prev->next;
        prev->next = node;
    }
    return 0;
}

/*
 * Subroutine xmlParserFeed - Address 0x00001C68
 *
 * The states: 0 outside of a tag, 1 start tag name, 2 inside a start tag, 3 text, 4 end tag name, 5 attribute
 * name, 6 attribute value.
 */
static s32 xmlParserFeed(XmlParser *parser, const u8 *buf, s32 len)
{
    char decoded[20];
    const u8 *cur = buf;
    u32 state = parser->state;
    u32 matched;
    u32 written;
    u32 consumed;
    u32 step;
    s32 pos = 0;
    s32 ret = 0;
    u8 c;

    while (pos < len) {
        switch (state) {
        case 0:
            if (*cur == '<') {
                parser->emptyTag = 0;
                parser->flags = 0;
                state = 1;
                parser->pos = 0;
                sceKernelMemset(parser->name, 0, sizeof(parser->name));
                sceKernelMemset(parser->value, 0, sizeof(parser->value));
            }
            cur++;
            pos = cur - buf;
            break;

        case 1:
            c = *cur;
            if (c == '/' && parser->pos == 0) {
                cur++;
                pos = cur - buf;
                state = 4;
                break;
            }
            goto tagName;
        case 4:
            c = *cur;
        tagName:
            if (parser->pos < 254 && c != ' ' && c != '\t' && c != '\r' && c != '\n' && c != '/' && c != '<'
                && c != '>') {
                parser->name[parser->pos] = c;
                cur++;
                pos = cur - buf;
                parser->pos++;
                break;
            }
            if (c == '/')
                parser->emptyTag = 1;
            parser->name[parser->pos] = '\0';
            if (state == 1) {
                matched = 0;
                ret = xmlParserMatchStartTag(parser, &matched);
                if (ret < 0)
                    return ret;
                state = matched ? 2 : 0;
                break;
            }
            if (state == 4) {
                matched = 0;
                ret = xmlParserMatchEndTag(parser, &matched);
                if (ret < 0)
                    return ret;
                if (matched == 1)
                    parser->depth--;
                state = 0;
            }
            cur++;
            pos = cur - buf;
            break;

        case 2:
            switch (*cur) {
            case '\t':
            case '\n':
            case '\r':
            case ' ':
            case '/':
                cur++;
                pos = cur - buf;
                break;
            case '>':
                step = parser->depth;
                parser->depth = step + 1;
                if (parser->emptyTag == 1) {
                    state = 4;
                    parser->flags = 0;
                    break;
                }
                if (parser->schema->levels[step][parser->tags[step]].hasText == 1) {
                    parser->pos = 0;
                    sceKernelMemset(parser->value, 0, sizeof(parser->value));
                    parser->utf8Need = 0;
                    parser->utf8Have = 0;
                    sceKernelMemset(parser->utf8, 0, sizeof(parser->utf8));
                    state = 3;
                } else {
                    state = 0;
                }
                cur++;
                pos = cur - buf;
                break;
            default:
                parser->pos = 0;
                parser->flags = 0;
                sceKernelMemset(parser->name, 0, sizeof(parser->name));
                state = 5;
                sceKernelMemset(parser->value, 0, sizeof(parser->value));
                break;
            }
            break;

        case 3:
            if (parser->utf8Need != 0) {
                step = len - pos;
                if (step > parser->utf8Need)
                    step = parser->utf8Need;
                sceKernelMemcpy(parser->utf8 + parser->utf8Have, cur, step);
                parser->utf8Have += step;
                parser->utf8Need -= step;
                if (parser->utf8Need != 0) {
                    cur += step;
                    pos = cur - buf;
                    break;
                }
                ret = xmlDecodeChar(decoded, 6, (u8 *)parser->utf8, parser->utf8Have, &written, &consumed);
                if (ret == (s32)SCE_XML_ERROR_BUFFER_TOO_SHORT) {
                    cur += step;
                    pos = cur - buf;
                    parser->utf8Need = consumed - parser->utf8Have;
                    break;
                }
                if (ret < 0) {
                    written = 1;
                    consumed = 1;
                    sceKernelMemcpy(decoded, parser->utf8, 1);
                } else {
                    parser->utf8Need = 0;
                    parser->utf8Have = 0;
                }
            } else {
                step = len - pos;
                if (step > 6)
                    step = 6;
                ret = xmlDecodeChar(decoded, 6, cur, step, &written, &consumed);
                if (ret == (s32)SCE_XML_ERROR_BUFFER_TOO_SHORT) {
                    sceKernelMemcpy(parser->utf8, cur, step);
                    cur += step;
                    pos = cur - buf;
                    parser->utf8Need = consumed - step;
                    parser->utf8Have = step;
                    break;
                }
                if (ret < 0) {
                    written = 1;
                    consumed = 1;
                    step = 1;
                    sceKernelMemcpy(decoded, cur, 1);
                } else {
                    step = consumed;
                }
            }

            /* a '<' (not written as an entity) ends the text */
            if (parser->pos + written < sizeof(parser->value)
                && !(written == 1 && consumed == 1 && decoded[0] == '<')) {
                sceKernelMemcpy(parser->value + parser->pos, decoded, written);
                cur += step;
                pos = cur - buf;
                parser->pos += written;
            } else {
                parser->value[parser->pos] = '\0';
                parser->pos = 0;
                sceKernelMemset(parser->name, 0, sizeof(parser->name));
                cur++;
                parser->emptyTag = 0;
                state = 1;
                pos = cur - buf;
                parser->flags = 0;
            }
            break;

        case 5:
            if (parser->pos < 254) {
                if (parser->flags != 1) {
                    c = *cur;
                    if (c != ' ' && c != '\t' && c != '\r' && c != '\n' && c != '/' && c != '=' && c != '>') {
                        parser->name[parser->pos] = c;
                        cur++;
                        pos = cur - buf;
                        parser->pos++;
                        break;
                    }
                    parser->name[parser->pos] = '\0';
                    parser->flags = 1;
                }
                switch (*cur) {
                case '\t':
                case '\n':
                case '\r':
                case ' ':
                    cur++;
                    pos = cur - buf;
                    break;
                case '/':
                    parser->emptyTag = 1;
                    cur++;
                    pos = cur - buf;
                    break;
                case '=':
                    cur++;
                    state = 6;
                    pos = cur - buf;
                    parser->pos = 0;
                    parser->flags = 0;
                    break;
                default:
                    goto attribute;
                }
                break;
            }
            goto attribute;

        case 6:
            if (parser->pos < 510) {
                if ((parser->flags & 2) && *cur != '"' && *cur != '\'') {
                    parser->value[parser->pos] = *cur;
                    cur++;
                    pos = cur - buf;
                    parser->pos++;
                    break;
                }
                switch (*cur) {
                case '\t':
                case '\n':
                case '\r':
                case ' ':
                    if (!(parser->flags & 1)) {
                        cur++;
                        pos = cur - buf;
                        continue;
                    }
                    /* fallthrough */
                case '/':
                    if (*cur == '/')
                        parser->emptyTag = 1;
                    break;
                case '>':
                    break;
                case '"':
                case '\'':
                    cur++;
                    if (parser->flags & 2)
                        parser->flags &= ~2;
                    else
                        parser->flags |= 3;
                    pos = cur - buf;
                    continue;
                default:
                    parser->flags |= 1;
                    parser->value[parser->pos] = *cur;
                    cur++;
                    pos = cur - buf;
                    parser->pos++;
                    continue;
                }
            }
            parser->value[parser->pos] = '\0';
        attribute:
            ret = parser->callback(parser, XML_EVENT_ATTRIBUTE, parser->depth, parser->tags[parser->depth],
                parser->name, parser->value, parser->arg);
            if (ret < 0)
                return ret;
            state = 2;
            break;

        default:
            parser->state = state;
            return ret;
        }
    }

    parser->state = state;
    return 0;
}

/* Subroutine xmlParserInit - Address 0x000023B4 */
static s32 xmlParserInit(XmlParser *parser, const XmlSchema *schema, XmlCallback callback, void *arg)
{
    sceKernelMemset(parser, 0, sizeof(*parser));
    parser->schema = schema;
    parser->callback = callback;
    parser->arg = arg;
    return 0;
}

/* Subroutine xmlParserMatchStartTag - Address 0x00002414 */
static s32 xmlParserMatchStartTag(XmlParser *parser, u32 *matched)
{
    const XmlTag *tags;
    s32 ret = 0;
    u32 i;

    if (parser->depth < parser->schema->maxDepth) {
        tags = parser->schema->levels[parser->depth];
        for (i = 0; sceNetStrlen(tags[i].name) != 0; i++) {
            if (sceNetStrcasecmp(tags[i].name, parser->name) == 0)
                break;
        }
        if (sceNetStrlen(tags[i].name) != 0) {
            *matched = 1;
            parser->tags[parser->depth] = i;
            ret = parser->callback(parser, XML_EVENT_START_TAG, parser->depth, i, NULL, NULL, parser->arg);
            goto end;
        }
    }
    *matched = 0;
end:
    return ret;
}

/* Subroutine xmlParserMatchEndTag - Address 0x00002520 */
static s32 xmlParserMatchEndTag(XmlParser *parser, u32 *matched)
{
    const XmlTag *tags;
    u32 tag;
    s32 ret = 0;

    if (parser->depth == 0)
        *matched = 0;
    else if (parser->schema->maxDepth < parser->depth) {
        *matched = 0;
    } else {
        tags = parser->schema->levels[parser->depth - 1];
        tag = parser->tags[parser->depth - 1];
        if (parser->emptyTag != 1 && sceNetStrcasecmp(tags[tag].name, parser->name) != 0) {
            *matched = 0;
            ret = 0;
            goto end;
        }
        *matched = 1;
        if (tags[tag].hasText == 1) {
            ret = parser->callback(parser, XML_EVENT_TEXT, parser->depth - 1, tag, parser->value, NULL,
                parser->arg);
        } else {
            ret = parser->callback(parser, XML_EVENT_END_TAG, parser->depth - 1, tag, NULL, NULL, parser->arg);
        }
    }
end:
    return ret;
}

/*
 * Subroutine xmlUnescapeString - Address 0x00002644
 *
 * Replaces the XML entities of src and adds a NUL. Without dst, only the size needed is returned in outLen.
 */
static s32 xmlUnescapeString(char *dst, u32 dstSize, const u8 *src, u32 srcLen, u32 *outLen)
{
    const u8 *end;
    s32 write = 1;
    u32 count = 0;
    u8 c;

    if (src == NULL || srcLen == 0)
        return SCE_XML_ERROR_INVALID_ARGUMENT;
    if (dst == NULL) {
        if (outLen == NULL)
            return SCE_XML_ERROR_INVALID_ARGUMENT;
        write = 0;
    }

    for (end = src + srcLen; src < end; ) {
        count++;
        if (dstSize < count && write)
            return SCE_XML_ERROR_BUFFER_TOO_SHORT;
        c = *src;
        if (c == '&') {
            if (src[1] == 'l' && src[2] == 't' && src[3] == ';') {
                if (write)
                    *dst++ = '<';
                src += 4;
                continue;
            }
            if (src[1] == 'g' && src[2] == 't' && src[3] == ';') {
                if (write)
                    *dst++ = '>';
                src += 4;
                continue;
            }
            if (src[1] == 'a' && src[2] == 'm' && src[3] == 'p' && src[4] == ';') {
                if (write)
                    *dst++ = '&';
                src += 5;
                continue;
            }
            if (src[1] == 'a' && src[2] == 'p' && src[3] == 'o' && src[4] == 's' && src[5] == ';') {
                if (write)
                    *dst++ = '\'';
                src += 6;
                continue;
            }
            if (src[1] == 'q' && src[2] == 'u' && src[3] == 'o' && src[4] == 't' && src[5] == ';') {
                if (write)
                    *dst++ = '"';
                src += 6;
                continue;
            }
        }
        src++;
        if (write)
            *dst++ = c;
    }

    count++;
    if (dstSize < count && write)
        return SCE_XML_ERROR_BUFFER_TOO_SHORT;
    if (write)
        *dst = '\0';
    if (outLen != NULL)
        *outLen = count;
    return 0;
}

/*
 * Subroutine xmlDecodeChar - Address 0x000028DC
 *
 * Decodes one UTF-8 character or XML entity of src: written is its size once decoded, consumed its size in src
 * (the size needed if it is incomplete).
 */
static s32 xmlDecodeChar(char *dst, u32 dstSize, const u8 *src, u32 srcLen, u32 *written, u32 *consumed)
{
    char unescaped[16];
    s32 write = 1;
    u32 outSize = 0;
    u32 inSize = 0;
    s32 ret;
    u8 c;

    if (src == NULL || srcLen == 0)
        return SCE_XML_ERROR_INVALID_ARGUMENT;
    if (dst == NULL) {
        if (written == NULL)
            return SCE_XML_ERROR_INVALID_ARGUMENT;
        write = 0;
    }

    c = src[0];
    if ((s8)c >= 0) {
        outSize = 1;
        inSize = 1;
        if (c == '&') {
            inSize = 4;
            if (srcLen < 4)
                goto tooShort;
            if (!(src[1] == 'l' && src[2] == 't' && src[3] == ';')
                && !(src[1] == 'g' && src[2] == 't' && src[3] == ';')) {
                inSize = 5;
                if (srcLen < 5)
                    goto tooShort;
                if (!(src[1] == 'a' && src[2] == 'm' && src[3] == 'p' && src[4] == ';')) {
                    inSize = 6;
                    if (srcLen < 6)
                        goto tooShort;
                    if (!(src[1] == 'a' && src[2] == 'p' && src[3] == 'o' && src[4] == 's' && src[5] == ';')
                        && !(src[1] == 'q' && src[2] == 'u' && src[3] == 'o' && src[4] == 't' && src[5] == ';'))
                        inSize = 1;
                }
            }
        }
        goto decode;
    }
    if ((c & 0xE0) == 0xC0 && c >= 0xC2) {
        if (srcLen < 2) {
            inSize = 2;
            goto tooShort;
        }
        if ((src[1] & 0xC0) == 0x80) {
            outSize = 2;
            inSize = 2;
            goto decode;
        }
    }
    if ((c & 0xF0) == 0xE0) {
        if (srcLen < 3) {
            inSize = 3;
            goto tooShort;
        }
        if ((src[1] & 0xC0) == 0x80 && (src[2] & 0xC0) == 0x80) {
            outSize = 3;
            inSize = 3;
            goto decode;
        }
    }
    if ((c & 0xF8) == 0xF0) {
        if (srcLen < 4) {
            inSize = 4;
            goto tooShort;
        }
        /* sizes of 0 if the sequence is invalid */
        if ((src[1] & 0xC0) == 0x80 && (src[2] & 0xC0) == 0x80 && (src[3] & 0xC0) == 0x80) {
            outSize = 4;
            inSize = 4;
        }
        goto decode;
    }
    outSize = 1;
    inSize = 1;

decode:
    ret = SCE_XML_ERROR_BUFFER_TOO_SHORT;
    if (!(dstSize < outSize && write)) {
        ret = xmlUnescapeString(unescaped, 7, src, srcLen, NULL);
        if (ret < 0)
            return ret;
        if (write)
            sceKernelMemcpy(dst, unescaped, outSize);
    }
    goto done;

tooShort:
    ret = SCE_XML_ERROR_BUFFER_TOO_SHORT;
done:
    if (written != NULL)
        *written = outSize;
    if (consumed != NULL)
        *consumed = inSize;
    return ret;
}
