/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNpCommerce2: the URL-encoded bodies of the four requests sent to the store server.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/np_commerce2), checked against and corrected for the 6.60 module.
 */

#include "np_commerce2_int.h"

/* Read-only tables */
static const char *const g_actionNames[4] = {
    "crSess",
    "delSess",
    "getCat",
    "getProd",
};

static const char *const g_dirNames[9] = {
    "",
    "store/",
    "store/",
    "store/",
    "store/",
    "reg/",
    "cam/",
    "upgrade/",
    "pwd/",
};

static const Commerce2FormField g_formFields[] = {
    {  1, "&" },                    /* 0 */
    {  1, "," },                    /* 1 */
    {  8, "version=" },             /* 2 */
    {  9, "username=" },            /* 3 */
    {  9, "password=" },            /* 4 */
    { 10, "consoleId=" },           /* 5 */
    { 11, "categoryId=" },          /* 6 */
    { 14, "startPosition=" },       /* 7 */
    { 18, "maxCountOfResults=" },   /* 8 */
    { 10, "productId=" },           /* 9 */
    { 10, "storeType=" },           /* 10 */
};

static const Commerce2FormField g_rewardIdField = { 9, "rewardId=" };


static s32 buildOrSendCreateSessionBody(
    s32 sendMode, s32 httpReqId, u64 *lenOut,
    u32 version, const char *username,
    const char *password, const char *consoleId);
static s32 buildOrSendGetCategoryBody(
    s32 sendMode, s32 httpReqId, u64 *lenOut,
    s32 storeType, const char *categoryId,
    const char *const *rewardIds, u32 rewardCount,
    u32 startPos, u32 maxCount);
static s32 buildOrSendGetProductBody(
    s32 sendMode, s32 httpReqId, u64 *lenOut,
    s32 storeType, const char *categoryId,
    const char *productId, const char *const *rewardIds,
    u32 rewardCount);
static s32 sendUintFormField(
    s32 httpReqId, s32 fieldIdx, u32 val, s32 prependAmp);

/* Subroutine resolveActionPath - Address 0x00000878 */
static s32 resolveActionPath(
    s32 storeType, u16 action, const char **dirOut, const char **nameOut)
{
    char envBuf[12];
    s32 ret;

    if (action >= 87)
        return SCE_NP_COMMERCE2_ERROR_INVALID_ACTION;
    if ((u32)(storeType - 1) >= 8u)
        return SCE_NP_COMMERCE2_ERROR_INVALID_STORE_TYPE;

    ret = sceNpCommerce2_460A1D92(envBuf, 9);
    if (ret >= 0) {
        *dirOut = g_dirNames[storeType];
        *nameOut = (action < 5) ? g_actionNames[action - 1] : ""; /* as the original: action 0 is never passed */
    }
    return ret;
}

/* Subroutine sendCreateSessionHttp - Address 0x0000093C */
s32 sendCreateSessionHttp(
    s32 storeType, s32 tmplId, s32 *connIdInOut, u16 action,
    s32 *httpReqIdInOut, u32 version, const char *username,
    const char *password, const char *consoleId)
{
    u64 contentLen = 0;
    const char *dir = NULL;
    const char *name = NULL;
    s32 pass;
    s32 ret;

    for (pass = 0; pass < 2; pass++) {
        ret = buildOrSendCreateSessionBody(pass != 0, *httpReqIdInOut, &contentLen,
                                           version, username, password, consoleId);
        if (ret < 0)
            return ret;
        if (pass == 0) {
            ret = resolveActionPath(storeType, action, &dir, &name);
            if (ret >= 0)
                ret = sceNpCommerce2_382803C8(tmplId, storeType, action, dir, name, NULL,
                                              connIdInOut, httpReqIdInOut, contentLen);
            if (ret < 0)
                return ret;
        }
    }
    return 0;
}

/* Subroutine sendDeleteSessionHttp - Address 0x00000A70 */
s32 sendDeleteSessionHttp(
    s32 storeType, s32 tmplId, s32 *connIdInOut, u16 action, s32 *httpReqIdInOut)
{
    const char *dir = NULL;
    const char *name = NULL;
    s32 ret = resolveActionPath(storeType, action, &dir, &name);
    if (ret >= 0)
        ret = sceNpCommerce2_382803C8(tmplId, storeType, action, dir, name, NULL,
                                      connIdInOut, httpReqIdInOut, 0);
    if (ret >= 0) {
        s32 sendRet = sceNpCommerce2_AE614CC6(*httpReqIdInOut, NULL, 0);
        return (sendRet < 0) ? sendRet : 0;
    }
    return ret;
}

/* Subroutine sendGetCategoryHttp - Address 0x00000B34 */
s32 sendGetCategoryHttp(
    s32 storeType, s32 tmplId, s32 *connIdInOut, u16 action,
    s32 *httpReqIdInOut, const char *categoryId,
    const char *const *rewardIds, u32 rewardCount,
    u32 startPos, u32 maxCount)
{
    u64 contentLen = 0;
    const char *dir = NULL;
    const char *name = NULL;
    s32 pass;
    s32 ret;

    for (pass = 0; pass < 2; pass++) {
        ret = buildOrSendGetCategoryBody(pass != 0, *httpReqIdInOut, &contentLen,
                                         storeType, categoryId, rewardIds, rewardCount,
                                         startPos, maxCount);
        if (ret < 0)
            return ret;
        if (pass == 0) {
            ret = resolveActionPath(storeType, action, &dir, &name);
            if (ret >= 0)
                ret = sceNpCommerce2_382803C8(tmplId, storeType, action, dir, name, NULL,
                                              connIdInOut, httpReqIdInOut, contentLen);
            if (ret < 0)
                return ret;
        }
    }
    return 0;
}

/* Subroutine sendGetProductHttp - Address 0x00000C74 */
s32 sendGetProductHttp(
    s32 storeType, s32 tmplId, s32 *connIdInOut, u16 action,
    s32 *httpReqIdInOut, const char *categoryId,
    const char *productId, const char *const *rewardIds,
    u32 rewardCount)
{
    u64 contentLen = 0;
    const char *dir = NULL;
    const char *name = NULL;
    s32 pass;
    s32 ret;

    for (pass = 0; pass < 2; pass++) {
        ret = buildOrSendGetProductBody(pass != 0, *httpReqIdInOut, &contentLen,
                                        storeType, categoryId, productId, rewardIds, rewardCount);
        if (ret < 0)
            return ret;
        if (pass == 0) {
            ret = resolveActionPath(storeType, action, &dir, &name);
            if (ret >= 0)
                ret = sceNpCommerce2_382803C8(tmplId, storeType, action, dir, name, NULL,
                                              connIdInOut, httpReqIdInOut, contentLen);
            if (ret < 0)
                return ret;
        }
    }
    return 0;
}

/* Subroutine buildOrSendCreateSessionBody - Address 0x00000DAC */
static s32 buildOrSendCreateSessionBody(
    s32 sendMode, s32 httpReqId, u64 *lenOut,
    u32 version, const char *username,
    const char *password, const char *consoleId)
{
    char escBuf[784];
    char numBuf[16];
    s64 total = 0;
    s32 ret;

    if (sendMode == 1) {
        ret = sendUintFormField(httpReqId, 2, version, 0);
    } else {
        s32 printed = sceNetSprintf(numBuf, "%u", version);
        ret = (printed < 16) ? (s32)(printed + g_formFields[2].len) : (s32)SCE_NP_COMMERCE2_ERROR_FORMAT;
    }
    if (ret < 0)
        return ret;
    total += ret;

    ret = sceNpCommerce2_66EC0829(escBuf, 769, username, sceNetStrlen(username), NULL);
    if (ret < 0)
        return ret;
    if (sendMode == 1) {
        ret = sceNpCommerce2_AE614CC6(httpReqId, g_formFields[0].str, g_formFields[0].len);
        if (ret < 0) return ret;
        ret = sceNpCommerce2_AE614CC6(httpReqId, g_formFields[3].str, g_formFields[3].len);
        if (ret < 0) return ret;
        ret = sceNpCommerce2_AE614CC6(httpReqId, escBuf, sceNetStrlen(escBuf));
    } else {
        ret = (s32)(g_formFields[3].len + sceNetStrlen(escBuf) + 1);
    }
    if (ret < 0)
        return ret;
    total += ret;

    ret = sceNpCommerce2_66EC0829(escBuf, 769, password, sceNetStrlen(password), NULL);
    if (ret < 0)
        return ret;
    if (sendMode == 1) {
        ret = sceNpCommerce2_AE614CC6(httpReqId, g_formFields[0].str, g_formFields[0].len);
        if (ret < 0) return ret;
        ret = sceNpCommerce2_AE614CC6(httpReqId, g_formFields[4].str, g_formFields[4].len);
        if (ret < 0) return ret;
        ret = sceNpCommerce2_AE614CC6(httpReqId, escBuf, sceNetStrlen(escBuf));
    } else {
        ret = (s32)(g_formFields[4].len + sceNetStrlen(escBuf) + 1);
    }
    if (ret < 0)
        return ret;
    total += ret;

    if (sendMode == 1) {
        ret = sceNpCommerce2_AE614CC6(httpReqId, g_formFields[0].str, g_formFields[0].len);
        if (ret < 0) return ret;
        ret = sceNpCommerce2_AE614CC6(httpReqId, g_formFields[5].str, g_formFields[5].len);
        if (ret < 0) return ret;
        ret = sceNpCommerce2_AE614CC6(httpReqId, consoleId, sceNetStrlen(consoleId));
    } else {
        ret = (s32)(g_formFields[5].len + sceNetStrlen(consoleId) + 1);
    }
    if (ret < 0)
        return ret;
    total += ret;

    if (sendMode != 1)
        *lenOut = (u64)total;
    return 0;
}

/* Subroutine buildOrSendGetCategoryBody - Address 0x0000109C */
static s32 buildOrSendGetCategoryBody(
    s32 sendMode, s32 httpReqId, u64 *lenOut,
    s32 storeType, const char *categoryId,
    const char *const *rewardIds, u32 rewardCount,
    u32 startPos, u32 maxCount)
{
    char escBuf[784];
    char numBuf[16];
    s32 hasReward = (rewardIds != NULL && rewardCount != 0);
    s64 total = 0;
    s32 ret;

    if (hasReward)
        storeType = 1;

    sceNetSprintf(escBuf, "%u", (u32)storeType);
    if (sendMode == 1) {
        ret = sceNpCommerce2_AE614CC6(httpReqId, g_formFields[10].str, g_formFields[10].len);
        if (ret < 0) return ret;
        ret = sceNpCommerce2_AE614CC6(httpReqId, escBuf, sceNetStrlen(escBuf));
    } else {
        ret = (s32)(g_formFields[10].len + sceNetStrlen(escBuf));
    }
    if (ret < 0)
        return ret;
    total += ret;

    ret = sceNpCommerce2_66EC0829(escBuf, 769, categoryId, sceNetStrlen(categoryId), NULL);
    if (ret < 0)
        return ret;
    if (sendMode == 1) {
        ret = sceNpCommerce2_AE614CC6(httpReqId, g_formFields[0].str, g_formFields[0].len);
        if (ret < 0) return ret;
        ret = sceNpCommerce2_AE614CC6(httpReqId, g_formFields[6].str, g_formFields[6].len);
        if (ret < 0) return ret;
        ret = sceNpCommerce2_AE614CC6(httpReqId, escBuf, sceNetStrlen(escBuf));
    } else {
        ret = (s32)(g_formFields[6].len + sceNetStrlen(escBuf) + 1);
    }
    if (ret < 0)
        return ret;
    total += ret;

    if (hasReward) {
        ret = sceNpCommerce2_66EC0829(escBuf, 769, rewardIds[0], sceNetStrlen(rewardIds[0]), NULL);
        if (ret < 0)
            return ret;
        if (sendMode == 1) {
            ret = sceNpCommerce2_AE614CC6(httpReqId, g_formFields[0].str, g_formFields[0].len);
            if (ret < 0) return ret;
            ret = sceNpCommerce2_AE614CC6(httpReqId, g_rewardIdField.str, g_rewardIdField.len);
            if (ret < 0) return ret;
            ret = sceNpCommerce2_AE614CC6(httpReqId, escBuf, sceNetStrlen(escBuf));
        } else {
            ret = (s32)(g_rewardIdField.len + sceNetStrlen(escBuf) + 1);
        }
        if (ret < 0)
            return ret;
        total += ret;
    }

    if (sendMode == 1) {
        ret = sendUintFormField(httpReqId, 7, startPos, 1);
    } else {
        s32 printed = sceNetSprintf(numBuf, "%u", startPos);
        ret = (printed < 16) ? (s32)(printed + g_formFields[7].len + 1) : (s32)SCE_NP_COMMERCE2_ERROR_FORMAT;
    }
    if (ret < 0)
        return ret;
    total += ret;

    if (sendMode == 1) {
        ret = sendUintFormField(httpReqId, 8, maxCount, 1);
    } else {
        s32 printed = sceNetSprintf(numBuf, "%u", maxCount);
        ret = (printed < 16) ? (s32)(printed + g_formFields[8].len + 1) : (s32)SCE_NP_COMMERCE2_ERROR_FORMAT;
    }
    if (ret < 0)
        return ret;
    total += ret;

    if (sendMode != 1)
        *lenOut = (u64)total;
    return 0;
}

/* Subroutine buildOrSendGetProductBody - Address 0x00001450 */
static s32 buildOrSendGetProductBody(
    s32 sendMode, s32 httpReqId, u64 *lenOut,
    s32 storeType, const char *categoryId,
    const char *productId, const char *const *rewardIds,
    u32 rewardCount)
{
    char escBuf[784];
    s32 hasReward = (rewardIds != NULL && rewardCount != 0);
    s64 total = 0;
    s32 ret;

    if (hasReward)
        storeType = 1;

    sceNetSprintf(escBuf, "%u", (u32)storeType);
    if (sendMode == 1) {
        ret = sceNpCommerce2_AE614CC6(httpReqId, g_formFields[10].str, g_formFields[10].len);
        if (ret < 0) return ret;
        ret = sceNpCommerce2_AE614CC6(httpReqId, escBuf, sceNetStrlen(escBuf));
    } else {
        ret = (s32)(g_formFields[10].len + sceNetStrlen(escBuf));
    }
    if (ret < 0)
        return ret;
    total += ret;

    ret = sceNpCommerce2_66EC0829(escBuf, 769, productId, sceNetStrlen(productId), NULL);
    if (ret < 0)
        return ret;
    if (sendMode == 1) {
        ret = sceNpCommerce2_AE614CC6(httpReqId, g_formFields[0].str, g_formFields[0].len);
        if (ret < 0) return ret;
        ret = sceNpCommerce2_AE614CC6(httpReqId, g_formFields[9].str, g_formFields[9].len);
        if (ret < 0) return ret;
        ret = sceNpCommerce2_AE614CC6(httpReqId, escBuf, sceNetStrlen(escBuf));
    } else {
        ret = (s32)(g_formFields[9].len + sceNetStrlen(escBuf) + 1);
    }
    if (ret < 0)
        return ret;
    total += ret;

    if (categoryId != NULL && categoryId[0] != '\0') {
        ret = sceNpCommerce2_66EC0829(escBuf, 769, categoryId, sceNetStrlen(categoryId), NULL);
        if (ret < 0)
            return ret;
        if (sendMode == 1) {
            ret = sceNpCommerce2_AE614CC6(httpReqId, g_formFields[0].str, g_formFields[0].len);
            if (ret < 0) return ret;
            ret = sceNpCommerce2_AE614CC6(httpReqId, g_formFields[6].str, g_formFields[6].len);
            if (ret < 0) return ret;
            ret = sceNpCommerce2_AE614CC6(httpReqId, escBuf, sceNetStrlen(escBuf));
        } else {
            ret = (s32)(g_formFields[6].len + sceNetStrlen(escBuf) + 1);
        }
        if (ret < 0)
            return ret;
        total += ret;
    }

    if (hasReward) {
        ret = sceNpCommerce2_66EC0829(escBuf, 769, rewardIds[0], sceNetStrlen(rewardIds[0]), NULL);
        if (ret < 0)
            return ret;
        if (sendMode == 1) {
            ret = sceNpCommerce2_AE614CC6(httpReqId, g_formFields[0].str, g_formFields[0].len);
            if (ret < 0) return ret;
            ret = sceNpCommerce2_AE614CC6(httpReqId, g_rewardIdField.str, g_rewardIdField.len);
            if (ret < 0) return ret;
            ret = sceNpCommerce2_AE614CC6(httpReqId, escBuf, sceNetStrlen(escBuf));
        } else {
            ret = (s32)(g_rewardIdField.len + sceNetStrlen(escBuf) + 1);
        }
        if (ret < 0)
            return ret;
        total += ret;
    }

    if (sendMode != 1)
        *lenOut = (u64)total;
    return 0;
}

/* Subroutine sendUintFormField - Address 0x000017F4 */
static s32 sendUintFormField(
    s32 httpReqId, s32 fieldIdx, u32 val, s32 prependAmp)
{
    char numBuf[16];
    s32 ret;

    if (prependAmp == 1) {
        ret = sceNpCommerce2_AE614CC6(httpReqId, g_formFields[0].str, g_formFields[0].len);
        if (ret < 0)
            return ret;
    }
    ret = sceNpCommerce2_AE614CC6(httpReqId, g_formFields[fieldIdx].str, g_formFields[fieldIdx].len);
    if (ret < 0)
        return ret;

    s32 printed = sceNetSprintf(numBuf, "%u", val);
    if (printed >= 16)
        return SCE_NP_COMMERCE2_ERROR_FORMAT;
    return sceNpCommerce2_AE614CC6(httpReqId, numBuf, sceNetStrlen(numBuf));
}
