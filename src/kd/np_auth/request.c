/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* The list of ticket requests and the parameters which make up their HTTP body. */

#include <common_imp.h>
#include <interruptman.h>
#include <net/lib_parse_uri.h>
#include <net/pspnet.h>
#include <usersystemlib_kernel.h>

#include "np_auth_int.h"

/* .bss */
NpAuthRequest *g_requestList; // 0x00003910
static s32 g_lastRequestId; // 0x00003914

static s32 npAuthRequestAddParam(NpAuthRequest *req, u32 paramId, const void *data, SceSize len);
static s32 npAuthRequestRemoveParam(NpAuthRequest *req, u32 paramId);

/* Frees a request which isn't in the list, with its parameters. */
static inline void npAuthRequestDelete(NpAuthRequest *req)
{
    NpAuthParam *param;

    if (req != NULL) {
        while (req->paramHead != NULL) {
            param = req->paramHead;
            req->paramHead = param->next;
            npAuthFree(param);
        }
        npAuthFree(req);
    }
}

/* The first unused request ID after the last one given out; interrupts must be suspended. */
static inline s32 npAuthRequestNewId(void)
{
    s32 id;

    id = g_lastRequestId == NP_AUTH_REQUEST_ID_MAX ? 1 : g_lastRequestId + 1;
    while (id != g_lastRequestId) {
        if (npAuthRequestFind(id, NULL) == NULL) {
            g_lastRequestId = id;
            return id;
        }
        id = id != NP_AUTH_REQUEST_ID_MAX ? id + 1 : 1;
    }
    return SCE_NP_AUTH_ERROR_TOO_MANY_REQUESTS;
}

/* Subroutine npAuthRequestCreate - Address 0x00000CA0 */
s32 npAuthRequestCreate(s32 *id, SceNpTicketVersion *version, const char *serviceId, s32 unk)
{
    NpAuthRequest *req;
    SceSize len;
    s32 ret;
    s32 newId;
    s32 intr;

    len = 0;
    if (serviceId != NULL)
        len = sceNetStrlen(serviceId);
    if (len - 1 >= SCE_NP_AUTH_SERVICE_ID_MAX_LEN)
        return SCE_NP_AUTH_ERROR_INVALID_SERVICE_ID;

    req = npAuthMalloc(sizeof(NpAuthRequest));
    if (req == NULL)
        return SCE_NP_AUTH_ERROR_NO_MEMORY;

    sceKernelMemset(req, 0, sizeof(NpAuthRequest));
    sceKernelMemcpy(&req->version, version, sizeof(SceNpTicketVersion));
    req->unk10 = unk;
    req->state = NP_AUTH_STATE_CREATED;
    req->hasEntitlement = 0;

    ret = npAuthRequestAddParam(req, NP_AUTH_PARAM_SERVICE_ID, serviceId, len);
    if (ret >= 0) {
        intr = sceKernelCpuSuspendIntr();
        newId = npAuthRequestNewId();
        if (newId >= 0) {
            *id = newId;
            req->next = g_requestList;
            req->id = newId;
            g_requestList = req;
            sceKernelCpuResumeIntr(intr);
            return ret;
        }
        sceKernelCpuResumeIntr(intr);
        ret = newId;
    }
    npAuthRequestDelete(req);
    return ret;
}

/* Subroutine npAuthRequestDestroy - Address 0x00000E74 */
s32 npAuthRequestDestroy(s32 id)
{
    NpAuthRequest *req;
    NpAuthRequest *prev = NULL;
    s32 state;
    s32 intr;

    intr = sceKernelCpuSuspendIntr();
    req = npAuthRequestFind(id, &prev);
    if (req == NULL) {
        sceKernelCpuResumeIntr(intr);
        return SCE_NP_AUTH_ERROR_NOT_FOUND;
    }

    state = sceNpAuth_61BB18B3(id);
    if (state >= NP_AUTH_STATE_QUEUED && state <= NP_AUTH_STATE_ABORTED) {
        sceKernelCpuResumeIntr(intr);
        return SCE_NP_AUTH_ERROR_BUSY;
    }

    if (prev == NULL)
        g_requestList = g_requestList->next;
    else
        prev->next = req->next;
    sceKernelCpuResumeIntr(intr);

    npAuthRequestDelete(req);
    return 0;
}

/* Subroutine npAuthRequestFind - Address 0x00000F64 */
NpAuthRequest *npAuthRequestFind(s32 id, NpAuthRequest **prev)
{
    NpAuthRequest *req;
    NpAuthRequest *last;

    req = g_requestList;
    last = NULL;
    while (req != NULL) {
        if (req->id == id)
            break;
        last = req;
        req = req->next;
    }
    if (prev != NULL)
        *prev = last;
    return req;
}

/* Subroutine npAuthRequestBuildBody - Address 0x00000FA0 */
s32 npAuthRequestBuildBody(NpAuthRequest *req, char *buf, SceSize size)
{
    char name[0x20];
    char str[0x10];
    u32 len;
    NpAuthParam *param;
    s32 ret;
    s32 total;

    if (req == NULL) {
        ret = SCE_NP_AUTH_ERROR_INVALID_ARGUMENT;
        goto error;
    }

    if (!(req->paramMask & (1 << NP_AUTH_PARAM_0))) {
        sceNetSprintf(str, "%u", req->hasEntitlement);
        ret = npAuthRequestAddParam(req, NP_AUTH_PARAM_0, str, sceNetStrlen(str));
        if (ret != 0)
            goto error;
    }

    if (req->unk10) {
        ret = sceNpCore_243690EE(buf, size);
        if (ret < 0)
            goto error;
        ret = npAuthRequestAddParam(req, NP_AUTH_PARAM_1, buf, ret);
        if (ret < 0 && ret != (s32)SCE_NP_AUTH_ERROR_PARAM_ALREADY_SET)
            goto error;
        req->unk10 = 0;
    } else {
        ret = npAuthRequestRemoveParam(req, NP_AUTH_PARAM_1);
        if (ret < 0 && ret != (s32)SCE_NP_AUTH_ERROR_NOT_FOUND)
            goto error;
    }

    if (!(req->paramMask & (1 << NP_AUTH_PARAM_8))) {
        ret = sceNpCore_E7AED5A3(buf, size);
        if (ret < 0)
            goto error;
        ret = npAuthRequestAddParam(req, NP_AUTH_PARAM_8, buf, 0x40);
        if (ret < 0)
            goto error;
    }

    total = 0;
    for (param = req->paramHead; param != NULL; param = param->next) {
        ret = sceNpCore_8AFAB4A0(param, name, sizeof(name));
        if (ret < 0)
            goto error;
        len = ret;
        if (len >= size) {
            ret = SCE_NP_AUTH_ERROR_NO_MEMORY;
            goto error;
        }
        sceNetStrncpy(buf, name, len);
        buf += len;
        size -= len;
        total += len;
        ret = sceUriEscape(buf, &len, size, param->data);
        len--;
        total += len;
        buf += len;
        size -= len;
        if (ret < 0)
            goto error;
    }

    sceKernelMemset(name, 0, sizeof(name));
    return total;

error:
    sceKernelMemset(name, 0, sizeof(name));
    return ret;
}

/* Subroutine npAuthRequestSetLogin - Address 0x000011DC */
s32 npAuthRequestSetLogin(NpAuthRequest *req, const char *loginId, const char *password)
{
    SceSize loginIdLen;
    SceSize passwordLen;
    s32 ret;

    if (loginId != NULL)
        loginIdLen = sceNetStrlen(loginId);
    else
        loginIdLen = 0;
    passwordLen = 0;
    if (password != NULL)
        passwordLen = sceNetStrlen(password);

    if (req == NULL) {
        ret = SCE_NP_AUTH_ERROR_INVALID_ARGUMENT;
        goto end;
    }
    if (loginIdLen == 0 || passwordLen == 0) {
        ret = SCE_NP_AUTH_ERROR_INVALID_CREDENTIAL;
        goto end;
    }

    ret = npAuthRequestAddParam(req, NP_AUTH_PARAM_LOGIN_ID, loginId, loginIdLen);
    if (ret < 0)
        goto end;
    ret = npAuthRequestAddParam(req, NP_AUTH_PARAM_PASSWORD, password, passwordLen);
end:
    return ret;
}

/* Subroutine npAuthRequestSetEntitlement - Address 0x000012AC */
s32 npAuthRequestSetEntitlement(NpAuthRequest *req, const char *entitlementId, u32 consumedCount)
{
    char str[0x10];
    SceSize len;
    s32 ret;

    len = 0;
    if (entitlementId != NULL)
        len = sceNetStrlen(entitlementId);

    if (req == NULL) {
        ret = SCE_NP_AUTH_ERROR_INVALID_ARGUMENT;
        goto end;
    }
    if (len - 1 >= SCE_NP_AUTH_ENTITLEMENT_ID_SIZE) {
        ret = SCE_NP_AUTH_ERROR_INVALID_ENTITLEMENT_ID;
        goto end;
    }

    req->hasEntitlement = 1;
    ret = npAuthRequestAddParam(req, NP_AUTH_PARAM_ENTITLEMENT_ID, entitlementId, len);
    if (ret < 0)
        goto end;
    sceNetSprintf(str, "%u", consumedCount);
    ret = npAuthRequestAddParam(req, NP_AUTH_PARAM_CONSUMED_COUNT, str, sceNetStrlen(str));
end:
    return ret;
}

/* Subroutine npAuthRequestSetCookie - Address 0x0000136C */
s32 npAuthRequestSetCookie(NpAuthRequest *req, const void *cookie, SceSize cookieSize)
{
    if (req == NULL)
        return SCE_NP_AUTH_ERROR_INVALID_ARGUMENT;
    if (cookie == NULL || cookieSize == 0 || cookieSize > SCE_NP_AUTH_COOKIE_MAX_SIZE)
        return SCE_NP_AUTH_ERROR_INVALID_DATA_SIZE;
    return npAuthRequestAddParam(req, NP_AUTH_PARAM_COOKIE, cookie, cookieSize);
}

/* Subroutine npAuthRequestAddParam - Address 0x000013D0 */
static s32 npAuthRequestAddParam(NpAuthRequest *req, u32 paramId, const void *data, SceSize len)
{
    char name[0x20];
    NpAuthParam *param;
    s32 ret;

    if (req == NULL || data == NULL || paramId >= NP_AUTH_PARAM_NUM) {
        ret = SCE_NP_AUTH_ERROR_INVALID_ARGUMENT;
        goto end;
    }
    if (req->paramMask & (1 << paramId)) {
        ret = SCE_NP_AUTH_ERROR_PARAM_ALREADY_SET;
        goto end;
    }
    param = npAuthMalloc(sizeof(NpAuthParam) + len + 1);
    if (param == NULL) {
        ret = SCE_NP_AUTH_ERROR_NO_MEMORY;
        goto end;
    }

    param->next = NULL;
    param->id = paramId;
    param->len = len;
    sceKernelMemcpy(param->data, data, len);
    param->data[len] = '\0';

    ret = sceNpCore_8AFAB4A0(param, name, sizeof(name));
    if (ret < 0)
        goto end;

    /* A name starting with '&' goes to the end of the list, any other one to its start. */
    if (name[0] == '&') {
        if (req->paramHead == NULL)
            req->paramHead = param;
        else
            req->paramTail->next = param;
        req->paramTail = param;
    } else {
        if (req->paramTail == NULL)
            req->paramTail = param;
        param->next = req->paramHead;
        req->paramHead = param;
    }
    req->paramMask |= 1 << paramId;
    ret = 0;

end:
    sceKernelMemset(name, 0, sizeof(name));
    return ret;
}

/* Subroutine npAuthRequestRemoveParam - Address 0x00001528 */
static s32 npAuthRequestRemoveParam(NpAuthRequest *req, u32 paramId)
{
    NpAuthParam *param;
    NpAuthParam *prev;

    if (req == NULL || paramId >= NP_AUTH_PARAM_NUM)
        return SCE_NP_AUTH_ERROR_INVALID_ARGUMENT;

    prev = NULL;
    for (param = req->paramHead; param != NULL; param = param->next) {
        if (param->id == paramId) {
            if (prev == NULL)
                req->paramHead = param->next;
            else
                prev->next = param->next;
            if (param->next == NULL)
                req->paramTail = prev;
            npAuthFree(param);
            req->paramMask &= ~(1 << paramId);
            return 0;
        }
        prev = param;
    }
    return SCE_NP_AUTH_ERROR_NOT_FOUND;
}
