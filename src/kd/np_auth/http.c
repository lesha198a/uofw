/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* The HTTP(S) exchange which performs a ticket request. */

#include <common_imp.h>
#include <net/lib_http.h>
#include <net/lib_https.h>
#include <net/lib_parse_http.h>
#include <net/pspnet.h>
#include <usersystemlib_kernel.h>

#include "np_auth_int.h"

/* .data */
static char g_headerValue[9] = "        "; // 0x00003898
static SceNpTicketVersion g_supportedVersions[] = { { 2, 1 }, { 3, 0 }, { 0, 0 } }; // 0x000038A4

static s32 npAuthHttpSendRequest(NpAuthRequest *req, const void *body, SceSize size);
static s32 npAuthHttpRecvResponse(NpAuthRequest *req, char *buf, SceSize size);
static s32 npAuthHttpConnect(s32 *templateId, s32 *connectionId, char *buf, SceSize bufSize, char *url,
                             SceSize urlSize);
static s32 npAuthHttpConvertError(s32 requestId, s32 error);

/* Subroutine npAuthRequestProcess - Address 0x000015EC */
s32 npAuthRequestProcess(NpAuthRequest *req)
{
    SceNpTicketVersion *version;
    s32 templateId;
    s32 connectionId;
    char *buf;
    char *body;
    s32 bodyLen;
    s32 ret;
    s32 cbRet;

    cbRet = 0;
    buf = NULL;
    templateId = 0;
    connectionId = 0;
    if (req == NULL)
        return SCE_NP_AUTH_ERROR_INVALID_ARGUMENT;

    for (version = g_supportedVersions; version->major != 0; version++) {
        if (version->major == req->version.major && version->minor == req->version.minor)
            break;
    }
    if (version->major == 0) {
        ret = SCE_NP_AUTH_ERROR_UNSUPPORTED_VERSION;
        goto done;
    }

    /* The URL (0x32 bytes), followed by the body of the request and then of the response (0x800 bytes). */
    buf = npAuthMalloc(0x832);
    if (buf == NULL) {
        ret = SCE_NP_AUTH_ERROR_NO_MEMORY;
        goto done;
    }
    sceKernelMemset(buf, 0, 0x832);
    body = buf + 0x32;

    ret = npAuthHttpConnect(&templateId, &connectionId, body, 0x800, buf, 0x32);
    if (ret < 0)
        goto done;

    if (req->connectCb != NULL) {
        s32 oldGp = pspSetGp(req->connectGp);
        s32 freeSize = _sceKernelCheckThreadStack();

        if ((s32)(freeSize - npAuthGetStackSize()) > 0) {
            /* Leave the callback no more stack than the worker thread was asked to have. */
            u8 pad[freeSize - npAuthGetStackSize()];

            asm volatile("" : : "r" (pad)); /* keep the allocation */
            req->connectCb(req->id, connectionId, req->arg);
        } else {
            req->connectCb(req->id, connectionId, req->arg);
        }
        pspSetGp(oldGp);
    }

    bodyLen = npAuthRequestBuildBody(req, body, 0x800);
    ret = bodyLen;
    if (bodyLen < 0)
        goto done;

    if (sceNpAuth_61BB18B3(req->id) == NP_AUTH_STATE_ABORTED) {
        ret = SCE_NP_AUTH_ERROR_ABORTED;
        goto done;
    }

    ret = sceHttpCreateRequestWithURL(connectionId, 1, buf, (u32)bodyLen);
    if (ret < 0)
        goto done;
    req->httpRequestId = ret;

    ret = npAuthHttpSendRequest(req, body, bodyLen);
    if (ret == 0)
        ret = npAuthHttpRecvResponse(req, body, 0x800);

    if (sceNpAuth_61BB18B3(req->id) == NP_AUTH_STATE_ABORTED)
        ret = SCE_NP_AUTH_ERROR_ABORTED;

done:
    if (req->requestCb != NULL) {
        s32 freeSize = _sceKernelCheckThreadStack();
        s32 oldGp = pspSetGp(req->requestGp);

        if ((s32)(freeSize - npAuthGetStackSize()) > 0) {
            u8 pad[freeSize - npAuthGetStackSize()];

            asm volatile("" : : "r" (pad)); /* keep the allocation */
            cbRet = req->requestCb(req->id, ret, req->arg);
        } else {
            cbRet = req->requestCb(req->id, ret, req->arg);
        }
        pspSetGp(oldGp);
    }
    if (req->httpRequestId > 0) {
        sceHttpDeleteRequest(req->httpRequestId);
        req->httpRequestId = 0;
    }
    if (templateId > 0)
        sceHttpDeleteTemplate(templateId);
    if (connectionId > 0)
        sceHttpDeleteConnection(connectionId);
    if (buf != NULL)
        npAuthFree(buf);

    return cbRet;
}

/* Subroutine npAuthHttpSendRequest - Address 0x0000191C */
static s32 npAuthHttpSendRequest(NpAuthRequest *req, const void *body, SceSize size)
{
    char name[0x20];
    char value[0x30];
    char version[0x10];
    s32 i;
    s32 isLast;
    s32 ret;

    isLast = 0;
    i = 0;
    sceNetSprintf(version, "%d.%d", req->version.major, req->version.minor);
    do {
        ret = sceNpCore_5145344F(i, name, sizeof(name), value, sizeof(value));
        if (ret > 0)
            isLast = 1;
        if (ret < 0)
            return ret;
        /* The value of the first header is the ticket version. */
        if (i == 0)
            sceNetStrncpy(value, version, sizeof(value));
        i++;
        ret = sceHttpAddExtraHeader(req->httpRequestId, name, value, 0);
        if (ret < 0)
            return ret;
    } while (!isLast);

    ret = sceNpCore_9218ACF6(name, sizeof(name), g_headerValue, 4);
    if (ret < 0)
        return ret;
    ret = sceNp_B4063F7A(g_headerValue + 4);
    if (ret < 0)
        return ret;
    ret = sceHttpAddExtraHeader(req->httpRequestId, name, g_headerValue, 0);
    if (ret < 0)
        return ret;

    ret = sceHttpSendRequest(req->httpRequestId, body, size);
    if (ret < 0)
        return npAuthHttpConvertError(req->httpRequestId, ret);

    sceKernelMemset(name, 0, sizeof(name));
    sceKernelMemset(value, 0, sizeof(value));
    sceKernelMemset(g_headerValue, ' ', 4);
    sceKernelMemset(g_headerValue + 4, ' ', 4);
    return 0;
}

/* Subroutine npAuthHttpRecvResponse - Address 0x00001AD4 */
static s32 npAuthHttpRecvResponse(NpAuthRequest *req, char *buf, SceSize size)
{
    char name[0x20];
    s32 statusCode;
    char *header;
    u32 headerSize;
    const char *value;
    u32 valueLen;
    u64 contentLength;
    s32 i;
    s32 isLast;
    s32 ret;

    (void)buf;
    (void)size;

    ret = sceHttpGetStatusCode(req->httpRequestId, &statusCode);
    if (ret < 0)
        return ret;
    headerSize = 0;
    ret = sceHttpGetAllHeader(req->httpRequestId, &header, &headerSize);
    if (ret < 0)
        return ret;

    isLast = 0;
    i = 0;
    do {
        ret = sceNpCore_04096629(i, name, sizeof(name));
        if (ret > 0)
            isLast = 1;
        if (ret < 0)
            return ret;
        ret = sceParseHttpResponseHeader(header, headerSize, name, &value, &valueLen);
        if (ret < 0)
            return ret;
        ret = sceNpCore_515B65E8(i, value, valueLen);
        i++;
        if (ret < 0)
            return ret;
    } while (!isLast);

    ret = sceHttpGetContentLength(req->httpRequestId, &contentLength);
    if (ret < 0)
        return ret;
    if (contentLength - 1 > 0xFFFF)
        return SCE_NP_AUTH_ERROR_INVALID_DATA_SIZE;
    return contentLength;
}

/* Subroutine npAuthHttpReadData - Address 0x00001BF8 */
s32 npAuthHttpReadData(NpAuthRequest *req, void *buf, SceSize size)
{
    s32 total;
    s32 ret;

    if (req == NULL || req->httpRequestId == 0)
        return SCE_NP_AUTH_ERROR_INVALID_ARGUMENT;
    if (buf == NULL || size == 0)
        return SCE_NP_AUTH_ERROR_INVALID_ARGUMENT;

    total = 0;
    do {
        ret = sceHttpReadData(req->httpRequestId, buf, size);
        size -= ret;
        buf = (char *)buf + ret;
        total += ret;
        if (ret < 0)
            return npAuthHttpConvertError(req->httpRequestId, ret);
    } while (ret >= 0 && size != 0);

    if (size != 0)
        return SCE_NP_AUTH_ERROR_BUFFER_TOO_SMALL;
    return total;
}

/* Subroutine npAuthHttpConnect - Address 0x00001CC8 */
static s32 npAuthHttpConnect(s32 *templateId, s32 *connectionId, char *buf, SceSize bufSize, char *url,
                             SceSize urlSize)
{
    s32 ret;

    /* The user agent */
    ret = sceNpCore_0366DAB6(buf, bufSize);
    if (ret < 0)
        goto end;
    ret = sceHttpCreateTemplate(buf, 0, 0);
    if (ret < 0)
        goto end;
    *templateId = ret;

    ret = sceHttpSetConnectTimeOut(*templateId, 20000000);
    if (ret < 0)
        goto end;
    ret = sceHttpSetSendTimeOut(*templateId, 20000000);
    if (ret < 0)
        goto end;
    ret = sceHttpSetRecvTimeOut(*templateId, 20000000);
    if (ret < 0)
        goto end;

    if (sceNp_E24DA399() > 0) {
        ret = sceHttpsEnableOptionPrivate(*templateId, 0x40);
        if (ret < 0)
            goto end;
        ret = sceHttpsDisableOptionPrivate(*templateId, 1);
        if (ret < 0)
            goto end;
    } else {
        ret = sceHttpsEnableOptionPrivate(*templateId, 0xE5);
        if (ret < 0)
            goto end;
        ret = sceHttpsDisableOptionPrivate(*templateId, 0x1A);
        if (ret < 0)
            goto end;
    }

    ret = sceNpCore_B13D27CA(url, urlSize);
    if (ret < 0)
        goto end;
    ret = sceHttpCreateConnectionWithURL(*templateId, url, 1);
    if (ret < 0)
        goto end;
    *connectionId = ret;
    ret = 0;
    return ret;

end:
    return ret;
}

/* Subroutine npAuthHttpConvertError - Address 0x00001E0C */
static s32 npAuthHttpConvertError(s32 requestId, s32 error)
{
    s32 errNum;
    u32 detail;
    s32 ret;

    if (error != (s32)SCE_HTTP_ERROR_SSL) {
        ret = error;
        goto end;
    }
    ret = sceHttpsGetSslError(requestId, &errNum, &detail);
    if (ret < 0)
        goto end;
    if (errNum != (s32)SCE_HTTPS_ERROR_CERT) {
        ret = errNum;
        goto end;
    }

    if (detail & 0x04) {
        ret = SCE_NP_AUTH_ERROR_CERT_DETAIL_04;
        goto end;
    }
    if (detail & 0x20) {
        ret = SCE_NP_AUTH_ERROR_CERT_DETAIL_20;
        goto end;
    }
    if (detail & 0x02) {
        ret = SCE_NP_AUTH_ERROR_CERT_DETAIL_02;
        goto end;
    }
    if (detail & 0x01) {
        ret = SCE_NP_AUTH_ERROR_CERT_DETAIL_01;
        goto end;
    }
    ret = SCE_NP_AUTH_ERROR_CERT_OTHER;
end:
    return ret;
}
