/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNpCore: the strings of the PlayStation Network authentication protocol (URL, HTTP headers, parameter names,
 * user agent, console ID), and the checks of the server's response headers.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2, sys661/kernel/src/np_core),
 * checked against and corrected for the 6.60 module.
 */

#include <common_imp.h>
#include <np_core.h>
#include <openpsid_kernel.h>
#include <sysmem_sysclib.h>

SCE_MODULE_INFO("sceNpCore", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 1);
SCE_SDK_VERSION(SDK_VERSION);

/* Imports without a prototype in include/. The first one is sceKernelGetNpEnv(). */
s32 SysMemForKernel_7FF2F35A(char *env);
s32 sceOpenPSIDGetPSID(SceConsoleId *consoleId, s32 mode);

typedef struct {
    SceSize len;
    const char *str;
} NpString;

typedef struct {
    const char *name;
    const char *value;
} NpHeader;

/* The request parameter given to sceNpCore_8AFAB4A0(). */
typedef struct {
    u32 unk0; // 0
    u32 id; // 4
    u32 unk8; // 8
} NpParam;

static s32 checkResponseHeader(u32 index, const char *value, SceSize len);
static s32 clearEnv(void);
static s32 getFirstValue(char *buf, SceSize size);
static s32 getParamName(const NpParam *param, char *buf, SceSize size);
static s32 getRequestHeader(u32 index, char *name, SceSize nameSize, char *value, SceSize valueSize);
static s32 getPlatformHeader(char *name, SceSize nameSize, char *value, SceSize valueSize);
static s32 getAuthUrl(char *buf, SceSize size);
static s32 getUserAgent(char *buf, SceSize size);
static s32 getConsoleIdString(char *buf, SceSize size);
static s32 getResponseHeaderName(u32 index, char *buf, SceSize size);
static s32 parseStatus(const char *str, SceSize len);

static const NpString g_userAgent = { 20, "Lediatio Lunto Ritna" }; // 0x00000D90

static const NpString g_paramNames[] = { // 0x00000D98
    { 5, "type=" },
    { 7, "&first=" },
    { 11, "&serviceid=" },
    { 9, "&loginid=" },
    { 10, "&password=" },
    { 15, "&entitlementid=" },
    { 15, "&consumedcount=" },
    { 8, "&cookie=" },
    { 11, "&consoleid=" },
};

static const NpString g_firstValue = { 4, "true" }; // 0x00000DE0

static const NpHeader g_requestHeaders[] = { // 0x00000DE8
    { "X-I-5-Version", "2.1" },
    { "Content-Type", "application/x-www-form-urlencoded" },
    { "Accept-Language", "ja, en, fr, es, de, it, nl, pt, ru, ko, zh, ch" },
};

static const NpHeader g_responseHeaders[] = { // 0x00000E00
    { "Content-Type", "application/x-i-5-ticket" },
    { "X-I-5-Version", "2.1" },
    { "X-I-5-Status", "OK" },
};

static const NpString g_statusPrefix = { 11, "NG; reason=" }; // 0x00000E18

static const NpString g_platformHeaderName = { 18, "X-Platform-Version" }; // 0x00000E20

static char g_npEnv[9]; // 0x00000E30

/* Subroutine sceNpCore_57E15796 - Address 0x00000000 */
s32 sceNpCore_57E15796(void)
{
    s32 oldK1 = pspShiftK1();
    s32 ret = clearEnv();
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceNpCore_52440ABF - Address 0x0000002C */
s32 sceNpCore_52440ABF(char *env)
{
    s32 oldK1 = pspShiftK1();

    if (env == NULL || !pspK1PtrOk(env)) {
        pspSetK1(oldK1);
        return SCE_NP_CORE_ERROR_INVALID_ARGUMENT;
    }
    s32 ret = SysMemForKernel_7FF2F35A(env);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceNpCore_243690EE - Address 0x00000084 */
s32 sceNpCore_243690EE(char *buf, SceSize size)
{
    s32 oldK1 = pspShiftK1();

    if (buf == NULL || !pspK1DynBufOk(buf, size)) {
        pspSetK1(oldK1);
        return SCE_NP_CORE_ERROR_INVALID_ARGUMENT;
    }
    s32 ret = getFirstValue(buf, size);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceNpCore_8AFAB4A0 - Address 0x000000E8 */
s32 sceNpCore_8AFAB4A0(const void *param, char *buf, SceSize size)
{
    s32 oldK1 = pspShiftK1();

    if (param == NULL || buf == NULL || !pspK1StaBufOk(param, sizeof(NpParam))
        || !pspK1DynBufOk(buf, size)) {
        pspSetK1(oldK1);
        return SCE_NP_CORE_ERROR_INVALID_ARGUMENT;
    }
    s32 ret = getParamName(param, buf, size);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceNpCore_5145344F - Address 0x00000168 */
s32 sceNpCore_5145344F(u32 index, char *name, SceSize nameSize, char *value, SceSize valueSize)
{
    s32 oldK1 = pspShiftK1();

    if (name == NULL || !pspK1DynBufOk(name, nameSize) || value == NULL || !pspK1DynBufOk(value, valueSize)) {
        pspSetK1(oldK1);
        return SCE_NP_CORE_ERROR_INVALID_ARGUMENT;
    }
    s32 ret = getRequestHeader(index, name, nameSize, value, valueSize);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceNpCore_9218ACF6 - Address 0x000001E8 */
s32 sceNpCore_9218ACF6(char *name, SceSize nameSize, char *value, SceSize valueSize)
{
    s32 oldK1 = pspShiftK1();

    if (name == NULL || !pspK1DynBufOk(name, nameSize) || value == NULL || !pspK1DynBufOk(value, valueSize)) {
        pspSetK1(oldK1);
        return SCE_NP_CORE_ERROR_INVALID_ARGUMENT;
    }
    s32 ret = getPlatformHeader(name, nameSize, value, valueSize);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceNpCore_B13D27CA - Address 0x00000268 */
s32 sceNpCore_B13D27CA(char *buf, SceSize size)
{
    s32 oldK1 = pspShiftK1();

    if (buf == NULL || !pspK1DynBufOk(buf, size)) {
        pspSetK1(oldK1);
        return SCE_NP_CORE_ERROR_INVALID_ARGUMENT;
    }
    s32 ret = getAuthUrl(buf, size);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceNpCore_0366DAB6 - Address 0x000002CC */
s32 sceNpCore_0366DAB6(char *buf, SceSize size)
{
    s32 oldK1 = pspShiftK1();

    if (buf == NULL || !pspK1DynBufOk(buf, size)) {
        pspSetK1(oldK1);
        return SCE_NP_CORE_ERROR_INVALID_ARGUMENT;
    }
    s32 ret = getUserAgent(buf, size);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceNpCore_E7AED5A3 - Address 0x00000330 */
s32 sceNpCore_E7AED5A3(char *buf, SceSize size)
{
    s32 oldK1 = pspShiftK1();

    if (buf == NULL || !pspK1DynBufOk(buf, size)) {
        pspSetK1(oldK1);
        return SCE_NP_CORE_ERROR_INVALID_ARGUMENT;
    }
    s32 ret = getConsoleIdString(buf, size);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceNpCore_04096629 - Address 0x00000394 */
s32 sceNpCore_04096629(u32 index, char *buf, SceSize size)
{
    s32 oldK1 = pspShiftK1();

    if (buf == NULL || !pspK1DynBufOk(buf, size)) {
        pspSetK1(oldK1);
        return SCE_NP_CORE_ERROR_INVALID_ARGUMENT;
    }
    s32 ret = getResponseHeaderName(index, buf, size);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceNpCore_515B65E8 - Address 0x000003F8 */
s32 sceNpCore_515B65E8(u32 index, const char *value, SceSize len)
{
    s32 oldK1 = pspShiftK1();

    if (value == NULL || !pspK1DynBufOk(value, len)) {
        pspSetK1(oldK1);
        return SCE_NP_CORE_ERROR_INVALID_ARGUMENT;
    }
    s32 ret = checkResponseHeader(index, value, len);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine checkResponseHeader - Address 0x0000045C */
static s32 checkResponseHeader(u32 index, const char *value, SceSize len)
{
    const NpHeader *header;
    s32 ret = 0;

    if (index >= 3) {
        ret = SCE_NP_CORE_ERROR_INVALID_INDEX;
        goto end;
    }
    header = &g_responseHeaders[index];
    if (strncmp("X-I-5-Version", header->name, strlen(header->name) + 1) == 0)
        goto end;
    if (unlikely(len == strlen(header->value))) {
        if (strncmp(header->value, value, len) != 0)
            goto status;
        goto end;
    }
status:
    if (strncmp("X-I-5-Status", header->name, strlen(header->name) + 1) == 0) {
        ret = parseStatus(value, len);
        if (ret == 0)
            ret = SCE_NP_CORE_ERROR_HEADER_MISMATCH;
    }
end:
    return ret;
}

/* Subroutine clearEnv - Address 0x0000055C */
static s32 clearEnv(void)
{
    s32 ret = SysMemForKernel_7FF2F35A(g_npEnv);
    if (ret >= 0)
        g_npEnv[8] = '\0';
    return ret;
}

/* Subroutine getFirstValue - Address 0x00000590 */
static s32 getFirstValue(char *buf, SceSize size)
{
    if (g_firstValue.len >= size)
        return SCE_NP_CORE_ERROR_BUFFER_TOO_SMALL;
    strcpy(buf, g_firstValue.str);
    return g_firstValue.len;
}

/* Subroutine getParamName - Address 0x000005D8 */
static s32 getParamName(const NpParam *param, char *buf, SceSize size)
{
    s32 ret;

    if (param->id >= 9) {
        ret = SCE_NP_CORE_ERROR_INVALID_INDEX;
        goto end;
    }
    if (g_paramNames[param->id].len >= size) {
        ret = SCE_NP_CORE_ERROR_BUFFER_TOO_SMALL;
        goto end;
    }
    strcpy(buf, g_paramNames[param->id].str);
    ret = g_paramNames[param->id].len;
end:
    return ret;
}

/* Subroutine getRequestHeader - Address 0x00000658 */
static s32 getRequestHeader(u32 index, char *name, SceSize nameSize, char *value, SceSize valueSize)
{
    const NpHeader *header;
    s32 ret;

    if (index >= 3) {
        ret = SCE_NP_CORE_ERROR_INVALID_INDEX;
        goto end;
    }
    header = &g_requestHeaders[index];
    if (strlen(header->name) >= nameSize) {
        ret = SCE_NP_CORE_ERROR_BUFFER_TOO_SMALL;
        goto end;
    }
    strcpy(name, header->name);
    if (strlen(header->value) >= valueSize) {
        ret = SCE_NP_CORE_ERROR_BUFFER_TOO_SMALL;
        goto end;
    }
    strcpy(value, header->value);
    ret = 0;
    if (index + 1 >= 3)
        ret = 1;
end:
    return ret;
}

/* Subroutine getPlatformHeader - Address 0x00000728 */
static s32 getPlatformHeader(char *name, SceSize nameSize, char *value, SceSize valueSize)
{
    s32 ret = 0;

    if (g_platformHeaderName.len >= nameSize) {
        ret = SCE_NP_CORE_ERROR_BUFFER_TOO_SMALL;
        goto end;
    }
    strcpy(name, g_platformHeaderName.str);
    if (valueSize < 3) {
        ret = SCE_NP_CORE_ERROR_BUFFER_TOO_SMALL;
        goto end;
    }
    __builtin_memcpy(value, "PSP", 3);
end:
    return ret;
}

/* Subroutine getAuthUrl - Address 0x000007B4 */
static s32 getAuthUrl(char *buf, SceSize size)
{
    if (size < 50)
        return SCE_NP_CORE_ERROR_BUFFER_TOO_SMALL;
    return sprintf(buf, "https://auth.%s.ac.playstation.net/nav/auth", g_npEnv);
}

/* Subroutine getUserAgent - Address 0x000007F8 */
static s32 getUserAgent(char *buf, SceSize size)
{
    if (g_userAgent.len >= size)
        return SCE_NP_CORE_ERROR_BUFFER_TOO_SMALL;
    strcpy(buf, g_userAgent.str);
    return g_userAgent.len;
}

/* Subroutine getConsoleIdString - Address 0x00000840 */
static s32 getConsoleIdString(char *buf, SceSize size)
{
    SceConsoleId consoleId;
    char *cur = buf;
    u32 i;
    s32 ret;
    s32 len;

    if (size < 65)
        return SCE_NP_CORE_ERROR_BUFFER_TOO_SMALL;
    ret = sceOpenPSIDGetPSID(&consoleId, 1);
    if (ret < 0)
        return ret;
    for (i = 0; i < sizeof(SceConsoleId); i++) {
        len = sprintf(cur, "%02x", ((u8 *)&consoleId)[i]);
        cur += len;
    }
    len = sprintf(cur, "%016llx%016llx", 0LL, 0LL);
    cur += len;
    return cur - buf;
}

/* Subroutine getResponseHeaderName - Address 0x000008F8 */
static s32 getResponseHeaderName(u32 index, char *buf, SceSize size)
{
    const NpHeader *header;
    s32 ret;

    if (index >= 3) {
        ret = SCE_NP_CORE_ERROR_INVALID_INDEX;
        goto end;
    }
    header = &g_responseHeaders[index];
    if (strlen(header->name) >= size) {
        ret = SCE_NP_CORE_ERROR_BUFFER_TOO_SMALL;
        goto end;
    }
    strcpy(buf, header->name);
    ret = 0;
    if (index + 1 >= 3)
        ret = 1;
end:
    return ret;
}

/* Subroutine parseStatus - Address 0x0000098C */
static s32 parseStatus(const char *str, SceSize len)
{
    char *end;
    const char *num;
    u32 code;
    s32 ret = 0;

    if (len < g_statusPrefix.len + 2)
        return 0;
    if (unlikely(strncmp(str, g_statusPrefix.str, g_statusPrefix.len) == 0)) {
        num = str + g_statusPrefix.len;
        code = strtol(num, &end, 16);
        ret = code;
        if (num != end) {
            if (code < 0x100)
                ret = code | SCE_NP_CORE_ERROR_SERVER_STATUS;
            else
                ret = SCE_NP_CORE_ERROR_INVALID_STATUS;
        }
    }
    return ret;
}
