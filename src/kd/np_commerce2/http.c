/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNpCommerce2: the HTTP exchange with the store server.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/np_commerce2), checked against and corrected for the 6.60 module.
 */

#include "np_commerce2_int.h"

static const char *const g_httpHeaders[8] = {
    "Content-Type",       "application/x-www-form-urlencoded",
    "Authorization",      "Basic cjI0NjpHUG9FZmJkYQ==",
    "X-MediaInformation", "PSP/480x272",
    "Accept-Language",    "ja, en, fr, es, de, it, nl, pt, ru, ko, zh, ch",
};

/* Subroutine sceNpCommerce2_CCEEA788 - Address 0x0000375C */
s32 sceNpCommerce2_CCEEA788(s32 *tmplIdOut, s32 *connIdOut, s32 enableCookie)
{
    s32 tmplId = sceHttpCreateTemplate("commerce2/1.0 (PSP (PlayStation Portable); 4.00)", 1, 0);
    s32 ret = tmplId;
    if (tmplId < 0)
        return ret;

    do {
        if (enableCookie == 1) {
            ret = sceHttpEnableCookie(tmplId);
            if (ret < 0)
                break;
        }
        ret = sceHttpSetConnectTimeOut(tmplId, 20000000);
        if (ret < 0)
            break;
        ret = sceHttpSetRecvTimeOut(tmplId, 60000000);
        if (ret < 0)
            break;
        ret = sceHttpSetSendTimeOut(tmplId, 20000000);
        if (ret < 0)
            break;

        if (sceNpCommerce2_B7911D82() <= 0) {
            ret = sceHttpsEnableOptionPrivate(tmplId, 357);
            if (ret < 0)
                break;
            ret = sceHttpsDisableOptionPrivate(tmplId, 26);
        } else {
            ret = sceHttpsEnableOptionPrivate(tmplId, 64);
            if (ret < 0)
                break;
            ret = sceHttpsDisableOptionPrivate(tmplId, 1);
        }
        if (ret >= 0) {
            *connIdOut = 0;
            *tmplIdOut = tmplId;
            return ret;
        }
    } while (0);

    if (tmplId != 0)
        sceHttpDeleteTemplate(tmplId);
    return ret;
}

/* Subroutine sceNpCommerce2_382803C8 - Address 0x000038A8 */
s32 sceNpCommerce2_382803C8(s32 tmplId, s32 storeType, s32 action, const char *dir,
                            const char *actionName, const char *cookie,
                            s32 *connIdInOut, s32 *reqIdOut, u64 contentLength)
{
    char host[64];
    char path[64];
    char env[16];
    s32 connId = *connIdInOut;
    s32 reqId;
    s32 ret;
    u32 idx;
    (void)storeType;
    (void)action;

    ret = sceNpCommerce2_460A1D92(env, 9);
    if (ret < 0)
        return ret;

    if (connId == 0) {
        sceNetSprintf(host, "%s.%s.%s", "native", env, "ac.playstation.net");
        host[63] = '\0';
        connId = sceHttpCreateConnection(tmplId, host, "https", 443, 1);
        if (connId < 0)
            return connId;
        *connIdInOut = connId;
    }

    sceNetSprintf(path, "/%s/%s%s.%s", "native", dir, actionName, "action");
    path[63] = '\0';
    reqId = sceHttpCreateRequest(connId, 1, path, contentLength);
    if (reqId < 0)
        return reqId;

    do {
        for (idx = 0; idx < 4; idx++) {
            ret = sceHttpAddExtraHeader(reqId, g_httpHeaders[2 * idx], g_httpHeaders[2 * idx + 1], 0);
            if (ret < 0)
                break;
        }
        if (ret < 0)
            break;
        if (cookie != NULL && sceNetStrlen(cookie) != 0) {
            ret = sceHttpAddExtraHeader(reqId, "Cookie", cookie, 0);
            if (ret < 0)
                break;
        }
        *reqIdOut = reqId;
        return ret;
    } while (0);

    if (reqId != 0)
        sceHttpDeleteRequest(reqId);
    return ret;
}

/* Subroutine sceNpCommerce2_4D43B84D - Address 0x00003A84 */
s32 sceNpCommerce2_4D43B84D(s32 httpReqId, u32 *buildVerInOut)
{
    s32 statusCode;
    const char *allHdr;
    u32 allHdrLen = 0;
    const char *hdrVal;
    u32 hdrValLen;
    s32 ret;

    ret = sceHttpGetStatusCode(httpReqId, &statusCode);
    if (ret < 0)
        return ret;

    if (*buildVerInOut == 0) {
        if (sceHttpGetAllHeader(httpReqId, (char **)&allHdr, &allHdrLen) >= 0 &&
            sceParseHttpResponseHeader(allHdr, allHdrLen, "X-NativeBuildVersion", &hdrVal, &hdrValLen) >= 0) {
            if (hdrValLen >= sceNetStrlen("XX.XX.XX.XX")) {
                u32 ver = 0;
                const char *cur;

                /* The four two-digit parts of "XX.XX.XX.XX". */
                for (cur = hdrVal; cur <= hdrVal + 9; cur += 3)
                    ver = 100 * ver + 10 * (s8)cur[0] + (s8)cur[1] - 528;
                *buildVerInOut = ver;
            }
        }
    }

    if (statusCode == 500 || statusCode == 503)
        return SCE_NP_COMMERCE2_ERROR_SERVER_MAINTENANCE;
    if (statusCode != 200)
        return SCE_NP_COMMERCE2_ERROR_SERVER_ERROR;
    return 0;
}

/* Subroutine sceNpCommerce2_D4C319C6 - Address 0x00003BC4 */
s32 sceNpCommerce2_D4C319C6(s32 httpReqId, u8 *bufBase, u8 *bufCur, u32 bufSize, s32 *truncatedOut)
{
    u64 contentLen = 0;
    s32 eof = 0;
    u32 totalRead = 0;
    u32 expectedLen = 0;
    u32 avail;
    u32 toRead;
    s32 ret;
    u8 probe;

    *truncatedOut = 0;
    sceHttpGetContentLength(httpReqId, &contentLen);
    if ((u32)(contentLen >> 32) != 0)
        return SCE_NP_COMMERCE2_ERROR_CONTENT_LEN_OVERFLOW;

    u32 headerUsed = (u32)(bufCur - bufBase);
    avail = bufSize - headerUsed;
    toRead = avail;
    if ((u32)contentLen != 0) {
        expectedLen = (u32)contentLen - headerUsed;
        toRead = (expectedLen < avail) ? expectedLen : avail;
    }

    while (toRead != 0) {
        ret = sceHttpReadData(httpReqId, bufCur, toRead);
        if (ret < 0)
            return ret;
        if (ret == 0) {
            eof = 1;
            break;
        }
        bufCur += ret;
        toRead -= (u32)ret;
        totalRead += (u32)ret;
    }

    if (contentLen != 0) {
        if (expectedLen < avail) {
            if (totalRead != expectedLen)
                return SCE_NP_COMMERCE2_ERROR_UNEXPECTED_EOF;
        } else {
            *truncatedOut = 1;
        }
        return (s32)totalRead;
    }

    if (eof == 1)
        return (s32)totalRead;

    ret = sceHttpReadData(httpReqId, &probe, 1);
    if (ret < 0)
        return ret;
    if (ret != 0)
        *truncatedOut = 1;
    return (s32)totalRead;
}

/* Subroutine sceNpCommerce2_CBA487E9 - Address 0x00003D44 */
s32 sceNpCommerce2_CBA487E9(s32 tmplId, s32 connId)
{
    if (connId != 0)
        sceHttpDeleteConnection(connId);
    if (tmplId != 0)
        sceHttpDeleteTemplate(tmplId);
    return 0;
}

/* Subroutine sceNpCommerce2_80A1A7A0 - Address 0x00003D98 */
s32 sceNpCommerce2_80A1A7A0(s32 httpReqId)
{
    return sceHttpDeleteRequest(httpReqId);
}

/* Subroutine sceNpCommerce2_AE614CC6 - Address 0x00003DB4 */
s32 sceNpCommerce2_AE614CC6(s32 httpReqId, const void *data, u32 size)
{
    return sceHttpSendRequest(httpReqId, data, size);
}

/* Subroutine sceNpCommerce2_44B8A9A9 - Address 0x00003DD0 */
s32 sceNpCommerce2_44B8A9A9(s32 httpReqId, void *buf, u32 size)
{
    u8 *cur = (u8 *)buf;
    u32 rem = size;
    u32 total = 0;
    s32 ret;

    while (rem != 0) {
        ret = sceHttpReadData(httpReqId, cur, rem);
        if (ret < 0)
            goto end;
        if (ret == 0) {
            ret = (s32)total;
            goto end;
        }
        cur += ret;
        rem -= (u32)ret;
        total += (u32)ret;
    }
    ret = (s32)total;
end:
    return ret;
}

/* Subroutine sceNpCommerce2_63B96D73 - Address 0x00003E50 */
s32 sceNpCommerce2_63B96D73(s32 httpReqId)
{
    return sceHttpAbortRequest(httpReqId);
}

/* Subroutine sceNpCommerce2_75DF99A9 - Address 0x00003E6C */
s32 sceNpCommerce2_75DF99A9(s32 tmplId, s32 *connIdInOut)
{
    (void)tmplId;
    if (*connIdInOut != 0)
        sceHttpDeleteConnection(*connIdInOut);
    *connIdInOut = 0;
    return 0;
}

/* Subroutine sceNpCommerce2_66EC0829 - Address 0x00003EB0 */
s32 sceNpCommerce2_66EC0829(char *out, u32 outSize, const char *in, u32 inLen, u32 *outLen)
{
    (void)inLen;
    return sceUriEscape(out, outLen, outSize, in);
}
