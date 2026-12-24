/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Building and sending a campaign request. */

#include <sysmem_kernel.h>
#include <net/pspnet.h>

#include "np_campaign_int.h"

/* 0x2998: indexed by the request type */
static SceNpCampRequestFormat g_campRequestFormat[6] = {
    { 1, 1, 1, 0 }, /* unused */
    { 1, 1, 1, 0 }, /* register_console */
    { 1, 1, 0, 0 }, /* get_sku_id_list */
    { 1, 1, 1, 1 }, /* consume_umd */
    { 1, 1, 0, 0 }, /* get_own_voucher */
    { 0, 0, 1, 0 }  /* check_console */
};

static s32 campSendRequestBody(u64 *length, char *buf, SceSize bufSize, s32 type, void *data);
static s32 campSendPrintf(u64 *length, char *buf, const char *format, ...);

/* Subroutine campDoRequest - Address 0x0000065C */
s32 campDoRequest(s32 type, SceNpCampParam *param, SceNpCampResult *result)
{
    char buf[256];
    u64 length = 0;
    void *data = NULL;
    u32 i;
    s32 ret;

    /* The first pass only counts the body length, the second one sends the body. */
    for (i = 0; i < 2; i++) {
        if (i != 0) {
            ret = campHttpCreateRequest(type, length);
            if (ret < 0)
                goto end;
        }

        if (type == SCE_NP_CAMP_CONSUME_UMD || type == SCE_NP_CAMP_GET_OWN_VOUCHER)
            data = param->sku->data;

        ret = campSendRequestBody((i != 0) ? NULL : &length, buf, sizeof(buf), type, data);
        if (ret < 0)
            goto end;
    }

    ret = campHttpCheckStatus();
    if (ret < 0)
        goto end;

    ret = campResponseInit(type, result);
    if (ret < 0)
        goto end;

    for (;;) {
        ret = campHttpRead(buf, sizeof(buf));
        if (ret < 0)
            goto end;
        if (ret == 0)
            break;

        ret = campResponseFeed(buf, ret);
        if (ret < 0)
            goto end;
    }
    ret = campResponseCheck();

end:
    campHttpDeleteRequest();
    return ret;
}

/* Subroutine campInit - Address 0x000007C0 */
s32 campInit(void)
{
    return campHttpInit();
}

/* Subroutine campTerm - Address 0x000007DC */
s32 campTerm(void)
{
    return campHttpTerm();
}

/* Count the length of a piece of the body (length != NULL), or send it. */
static inline s32 campSendString(u64 *length, const char *str)
{
    s32 ret = 0;

    if (length != NULL)
        *length += sceNetStrlen(str);
    else
        ret = campHttpSend(str, sceNetStrlen(str));
    return ret;
}

/* Subroutine campSendRequestBody - Address 0x000007F8 */
static s32 campSendRequestBody(u64 *length, char *buf, SceSize bufSize, s32 type, void *data)
{
    char env[16];
    char version[16];
    u8 m1[256];
    void *ticket = NULL;
    u8 *src;
    u32 size;
    u32 chunk;
    u32 sdkVersion;
    s32 ret;

    (void)bufSize;

    if (length != NULL)
        *length = 0;

    sdkVersion = sceKernelGetCompiledSdkVersion();
    sceNetSprintf(version, "%u.%u%u", sdkVersion >> 24, (sdkVersion >> 16) & 0xFF, (sdkVersion >> 8) & 0xFF);

    ret = campSendString(length, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n");
    if (ret < 0)
        return ret;

    ret = campSendPrintf(length, buf, "<campaign platform=\"psp\" sv=\"%s\">\r\n", version);
    if (ret < 0)
        return ret;

    if (g_campRequestFormat[type].sendTicket == 1) {
        ret = campSendString(length, " <ticket>");
        if (ret < 0)
            return ret;

        ret = sceNp_9B87B19B(&ticket);
        if (ret < 0)
            return ret;

        src = ticket;
        size = ret;
        for (;;) {
            chunk = size;
            if (chunk > 186)
                chunk = 186;
            campBase64Encode(buf, src, chunk);
            src += chunk;
            ret = campSendString(length, buf);
            if (ret < 0 || size <= 186)
                break;
            size -= chunk;
        }
        if (ret < 0)
            return ret;

        ret = campSendString(length, "</ticket>\r\n");
        if (ret < 0)
            return ret;
    }

    if (g_campRequestFormat[type].sendEnv == 1) {
        ret = sceNpCore_52440ABF(env);
        if (ret < 0)
            return ret;

        ret = campSendPrintf(length, buf, " <env>%s</env>\r\n", env);
        if (ret < 0)
            return ret;
    }

    if (g_campRequestFormat[type].sendM1 == 1) {
        sceVshBridge_AAB9A9EF((type == SCE_NP_CAMP_CONSUME_UMD) ? data : NULL, 0, 0, 0, 0, 0, 0);

        ret = campSendString(length, " <m1>");
        if (ret < 0)
            return ret;

        ret = sceVshBridge_D5795664(m1);
        if (ret < 0)
            return ret;
        if (g_campRequestFormat[type].unkC == 1 && ret == 2)
            return SCE_NP_CAMP_ERROR_80551106;

        src = m1;
        size = sizeof(m1);
        for (;;) {
            chunk = size;
            if (chunk > 186)
                chunk = 186;
            campBase64Encode(buf, src, chunk);
            src += chunk;
            ret = campSendString(length, buf);
            if (ret < 0 || size <= 186)
                break;
            size -= chunk;
        }
        if (ret < 0)
            return ret;

        ret = campSendString(length, "</m1>\r\n");
        if (ret < 0)
            return ret;
    }

    if (type == SCE_NP_CAMP_GET_OWN_VOUCHER && data != NULL) {
        ret = campSendPrintf(length, buf, " <skuid>%s</skuid>\r\n", data);
        if (ret < 0)
            return ret;
    }

    return campSendString(length, "</campaign>\r\n");
}

/* Subroutine campSendPrintf - Address 0x00000D78 */
static s32 campSendPrintf(u64 *length, char *buf, const char *format, ...)
{
    __builtin_va_list args;
    s32 ret;

    __builtin_va_start(args, format);
    ret = sceNetVsprintf(buf, format, args);
    __builtin_va_end(args);
    if (ret < 0)
        return ret;

    return campSendString(length, buf);
}
