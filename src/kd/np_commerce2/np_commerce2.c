/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNpCommerce2: module start-up, the environment name and the public functions.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/np_commerce2), checked against and corrected for the 6.60 module.
 */

#include "np_commerce2_int.h"

u32 g_coreInitialized = 0;
u32 g_apiInitialized = 0;
SceNpCommerce2Ctx *g_ctxList = NULL;
u32 g_ctxIdCounter = 0;
u32 g_ctxMgr = 0;
u32 g_reqIdCounter = 0;
s32 g_envFlag = 0;
char g_envStr[12];

SCE_MODULE_INFO("sceNpCommerce2", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 3);
SCE_SDK_VERSION(SDK_VERSION);

static __inline__ __attribute__((always_inline)) s32 appendPriceStr(char *dst, char *end, const char *str) {
    u32 len = sceNetStrlen(str);
    if (dst + len >= end)
        return SCE_NP_COMMERCE2_ERROR_INSUFFICIENT_BUFFER;
    sceNetStrcpy(dst, str);
    return (s32)sceNetStrlen(str);
}

static s32 createSessionGetResultChecked(
    u32 reqId, void *buf, u32 bufSize, u32 *fillSize, s32 checkBuf);
static s32 getCategoryStartWrapper(
    u32 reqId, const char *categoryId,
    const char *const *rewardIds, u32 rewardCount,
    u32 startPos, u32 maxCount, s32 isPublic);
static s32 getCategoryContentsGetResultChecked(
    u32 reqId, void *buf, u32 bufSize, u32 *fillSize, s32 checkBuf);
static s32 getProductStartWrapper(
    u32 reqId, const char *categoryId, const char *productId,
    const char *const *rewardIds, u32 rewardCount, s32 isPublic);
static s32 getProductInfoGetResultChecked(
    u32 reqId, void *buf, u32 bufSize, u32 *fillSize, s32 checkBuf);

/* Subroutine coreInitWrapper - Address 0x00001C38 */
static s32 coreInitWrapper(const char *envStr, s32 envFlag)
{
    if (g_coreInitialized != 0)
        return SCE_NP_COMMERCE2_ERROR_ALREADY_INITIALIZED;
    s32 ret = coreInit(envStr, envFlag);
    if (ret < 0)
        return ret;
    g_coreInitialized = 1;
    return 0;
}

/* Subroutine coreTermWrapper - Address 0x00001C90 */
static s32 coreTermWrapper(void)
{
    if (g_coreInitialized != 0) {
        termCoreContexts();
        g_coreInitialized = 0;
    }
    return 0;
}

/* Subroutine sceNpCommerce2_6F1FE37F - Address 0x00001CCC */
s32 sceNpCommerce2_6F1FE37F(u32 version, u32 *ctxId)
{
    s32 ret;
    CHECK_STACK(4080);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    ret = createCtxInternal(version, ctxId, 0);
end:
    return ret;
}

/* Subroutine sceNpCommerce2_8026FA46 - Address 0x00001D60 */
s32 sceNpCommerce2_8026FA46(u32 version, u32 *ctxId)
{
    if (g_coreInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    return createCtxInternal(version, ctxId, 1);
}

/* Subroutine sceNpCommerce2_5BDD4913 - Address 0x00001D94 */
s32 sceNpCommerce2_5BDD4913(void)
{
    if (g_coreInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    return destroyAllContextsInternal();
}

/* Subroutine sceNpCommerce2_F297AB9C - Address 0x00001DC4 */
s32 sceNpCommerce2_F297AB9C(u32 ctxId)
{
    s32 ret;
    CHECK_STACK(4080);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    ret = destroyCtxInternal(ctxId);
end:
    return ret;
}

/* Subroutine sceNpCommerce2_C3A3EAED - Address 0x00001E44 */
s32 sceNpCommerce2_C3A3EAED(u32 ctxId)
{
    if (g_coreInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    return destroyCtxInternal(ctxId);
}

/* Subroutine sceNpCommerce2_1888A9FE - Address 0x00001E74 */
s32 sceNpCommerce2_1888A9FE(u32 reqId)
{
    s32 ret;
    CHECK_STACK(4080);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    ret = destroyReqInternal(reqId);
end:
    return ret;
}

/* Subroutine sceNpCommerce2_C7F32242 - Address 0x00001EF4 */
s32 sceNpCommerce2_C7F32242(u32 reqId)
{
    s32 ret;
    CHECK_STACK(4080);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    ret = abortReqInternal(reqId);
end:
    return ret;
}

/* Subroutine sceNpCommerce2_4ECD4503 - Address 0x00001F74 */
s32 sceNpCommerce2_4ECD4503(u32 ctxId, u32 *reqId)
{
    s32 ret;
    CHECK_STACK(4080);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    if (reqId == NULL) {
        ret = SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
        goto end;
    }
    ret = createSessionCreateReqInternal(ctxId, reqId);
end:
    return ret;
}

/* Subroutine sceNpCommerce2_2B25F6E9 - Address 0x00002014 */
s32 sceNpCommerce2_2B25F6E9(u32 reqId)
{
    s32 ret;
    CHECK_STACK(14320);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    ret = createSessionStartInternal(reqId);
end:
    return ret;
}

/* Subroutine sceNpCommerce2_BC61FFC8 - Address 0x00002094 */
s32 sceNpCommerce2_BC61FFC8(u32 reqId, void *buf, u32 bufSize, u32 *fillSize)
{
    return createSessionGetResultChecked(reqId, buf, bufSize, fillSize, 1);
}

/* Subroutine sceNpCommerce2_48D77A66 - Address 0x000020B0 */
s32 sceNpCommerce2_48D77A66(SceNpCommerce2CreateSessionResult *res, const void *buf, u32 bufSize)
{
    if (g_coreInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    if ((buf == NULL) | (bufSize == 0))
        return SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
    return parseCreateSessionResult(res, (const u8 *)buf, bufSize);
}

/* Subroutine sceNpCommerce2_287B6FB3 - Address 0x00002100 */
s32 sceNpCommerce2_287B6FB3(const SceNpCommerce2CreateSessionResult *res, u32 idx, SceNpCommerce2CurrencyInfo *info)
{
    if (g_coreInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    if ((res == NULL) | (info == NULL))
        return SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
    return getCurrencyInfoWrapper(res, idx, info);
}

/* Subroutine sceNpCommerce2_4DB0E04F - Address 0x00002150 */
s32 sceNpCommerce2_4DB0E04F(const SceNpCommerce2CommonData *res, SceNpCommerce2WalletInfo *walletInfo)
{
    if (g_coreInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    if ((res == NULL) | (walletInfo == NULL))
        return SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
    return parseWalletInfo(res, walletInfo);
}

/* Subroutine sceNpCommerce2_6795EE19 - Address 0x000021A0 */
s32 sceNpCommerce2_6795EE19(const SceNpCommerce2CommonData *currInfo, u32 idx, SceNpCommerce2TopupAmountInfo *topupInfo)
{
    if (g_coreInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    if ((currInfo == NULL) | (topupInfo == NULL))
        return SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
    return parseTopupAmount(currInfo, idx, topupInfo);
}

/* Subroutine sceNpCommerce2_7B00DE40 - Address 0x000021F0 */
s32 sceNpCommerce2_7B00DE40(u32 ctxId, u32 *reqId)
{
    if (g_coreInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    if (reqId == NULL)
        return SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
    return deleteSessionCreateReqInternal(ctxId, reqId);
}

/* Subroutine sceNpCommerce2_DA206690 - Address 0x0000222C */
s32 sceNpCommerce2_DA206690(u32 reqId)
{
    if (g_coreInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    return deleteSessionStartInternal(reqId);
}

/* Subroutine sceNpCommerce2_AED78BDE - Address 0x0000225C */
s32 sceNpCommerce2_AED78BDE(u32 reqId, void *buf, u32 bufSize, u32 *fillSize)
{
    if (g_coreInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    return getResultInternal(reqId, (u8 *)buf, bufSize, fillSize);
}

/* Subroutine sceNpCommerce2_5D8C2D99 - Address 0x0000228C */
s32 sceNpCommerce2_5D8C2D99(u32 ctxId, u32 *reqId)
{
    s32 ret;
    CHECK_STACK(4080);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    if (reqId == NULL) {
        ret = SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
        goto end;
    }
    ret = getCategoryCreateReqInternal(ctxId, reqId);
end:
    return ret;
}

/* Subroutine sceNpCommerce2_DD6758FA - Address 0x0000232C */
s32 sceNpCommerce2_DD6758FA(u32 reqId, const char *categoryId, u32 startPos, u32 maxCount)
{
    return getCategoryStartWrapper(reqId, categoryId, NULL, 0, startPos, maxCount, 1);
}

/* Subroutine sceNpCommerce2_80A7AFDB - Address 0x00002358 */
s32 sceNpCommerce2_80A7AFDB(u32 reqId, void *buf, u32 bufSize, u32 *fillSize)
{
    return getCategoryContentsGetResultChecked(reqId, buf, bufSize, fillSize, 1);
}

/* Subroutine sceNpCommerce2_CEAB1829 - Address 0x00002374 */
s32 sceNpCommerce2_CEAB1829(SceNpCommerce2GetCategoryContentsResult *res, const void *buf, u32 bufSize)
{
    s32 ret;
    CHECK_STACK(4080);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    if ((buf == NULL) | (bufSize == 0)) {
        ret = SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
        goto end;
    }
    ret = initCategoryContentsResult(res, (const u8 *)buf, bufSize);
end:
    return ret;
}

/* Subroutine sceNpCommerce2_54FE8871 - Address 0x0000242C */
s32 sceNpCommerce2_54FE8871(const SceNpCommerce2GetCategoryContentsResult *res, SceNpCommerce2CategoryInfo *info)
{
    s32 ret;
    CHECK_STACK(4080);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    if ((res == NULL) | (info == NULL)) {
        ret = SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
        goto end;
    }
    ret = parseCategoryInfoFromResult(res, info);
end:
    return ret;
}

/* Subroutine sceNpCommerce2_B0D7AA90 - Address 0x000024D4 */
s32 sceNpCommerce2_B0D7AA90(const SceNpCommerce2GetCategoryContentsResult *res, u32 index,
    SceNpCommerce2ContentInfo *info)
{
    s32 ret;
    CHECK_STACK(4080);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    if ((res == NULL) | (info == NULL)) {
        ret = SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
        goto end;
    }
    ret = parseContentInfo(res, index, info);
end:
    return ret;
}

/* Subroutine sceNpCommerce2_57C8BD4E - Address 0x0000258C */
s32 sceNpCommerce2_57C8BD4E(const SceNpCommerce2ContentInfo *contentInfo, SceNpCommerce2CategoryInfo *info)
{
    s32 ret;
    CHECK_STACK(4080);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    if ((contentInfo == NULL) | (info == NULL)) {
        ret = SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
        goto end;
    }
    ret = parseCategoryInfoFromContent(contentInfo, info);
end:
    return ret;
}

/* Subroutine sceNpCommerce2_3D88DCCA - Address 0x00002634 */
s32 sceNpCommerce2_3D88DCCA(const SceNpCommerce2ContentInfo *contentInfo, SceNpCommerce2ProductInfo *productInfo)
{
    if (g_coreInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    if ((contentInfo == NULL) | (productInfo == NULL))
        return SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
    return parseProductInfoFromContent(contentInfo, productInfo);
}

/* Subroutine sceNpCommerce2_1D9C32C0 - Address 0x00002684 */
s32 sceNpCommerce2_1D9C32C0(const SceNpCommerce2ProductInfo *productInfo,
    SceNpCommerce2GameProductInfo *gameProductInfo)
{
    if (g_coreInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    if ((productInfo == NULL) | (gameProductInfo == NULL))
        return SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
    return parseGameProductFromContentProduct(productInfo, gameProductInfo);
}

/* Subroutine sceNpCommerce2_C5505A19 - Address 0x000026D4 */
s32 sceNpCommerce2_C5505A19(const SceNpCommerce2CategoryInfo *catInfo, SceNpCommerce2ContentRatingInfo *ratingInfo)
{
    s32 ret;
    CHECK_STACK(4080);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    if ((catInfo == NULL) | (ratingInfo == NULL)) {
        ret = SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
        goto end;
    }
    ret = parseRatingInfo(&catInfo->commonData, ratingInfo);
end:
    return ret;
}

/* Subroutine sceNpCommerce2_3755FC84 - Address 0x0000277C */
s32 sceNpCommerce2_3755FC84(const SceNpCommerce2ContentRatingInfo *ratingInfo, u32 idx,
    SceNpCommerce2ContentRatingDescriptor *desc)
{
    if (g_coreInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    if ((ratingInfo == NULL) | (desc == NULL))
        return SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
    return parseContentRatingDescriptor(ratingInfo, idx, desc);
}

/* Subroutine sceNpCommerce2_3371D5F1 - Address 0x000027CC */
s32 sceNpCommerce2_3371D5F1(u32 ctxId, u32 *reqId)
{
    s32 ret;
    CHECK_STACK(4080);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    if (reqId == NULL) {
        ret = SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
        goto end;
    }
    ret = getProductCreateReqInternal(ctxId, reqId);
end:
    return ret;
}

/* Subroutine sceNpCommerce2_005B5F20 - Address 0x0000286C */
s32 sceNpCommerce2_005B5F20(u32 reqId, const char *categoryId, const char *productId)
{
    return getProductStartWrapper(reqId, categoryId, productId, NULL, 0, 1);
}

/* Subroutine sceNpCommerce2_AA4A1E3D - Address 0x00002890 */
s32 sceNpCommerce2_AA4A1E3D(u32 reqId, void *buf, u32 bufSize, u32 *fillSize)
{
    return getProductInfoGetResultChecked(reqId, buf, bufSize, fillSize, 1);
}

/* Subroutine sceNpCommerce2_FC30C19E - Address 0x000028AC */
s32 sceNpCommerce2_FC30C19E(SceNpCommerce2GetProductInfoResult *res, const void *buf, u32 bufSize)
{
    s32 ret;
    CHECK_STACK(4080);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    if ((buf == NULL) | (bufSize == 0)) {
        ret = SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
        goto end;
    }
    ret = initProductInfoResult(res, (const u8 *)buf, bufSize);
end:
    return ret;
}

/* Subroutine sceNpCommerce2_5C691546 - Address 0x00002964 */
s32 sceNpCommerce2_5C691546(const SceNpCommerce2GetProductInfoResult *res, SceNpCommerce2ProductInfo *productInfo)
{
    if (g_coreInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    if ((res == NULL) | (productInfo == NULL))
        return SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
    return parseProductInfoFromResult(res, productInfo);
}

/* Subroutine sceNpCommerce2_993C29DB - Address 0x000029B4 */
s32 sceNpCommerce2_993C29DB(const SceNpCommerce2ProductInfo *productInfo,
    SceNpCommerce2GameProductInfo *gameProductInfo)
{
    if (g_coreInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    if ((productInfo == NULL) | (gameProductInfo == NULL))
        return SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
    return parseGameProductFromResultProduct(productInfo, gameProductInfo);
}

/* Subroutine sceNpCommerce2_6A2AE572 - Address 0x00002A04 */
s32 sceNpCommerce2_6A2AE572(const SceNpCommerce2GameProductInfo *gameProd, SceNpCommerce2ContentRatingInfo *ratingInfo)
{
    s32 ret;
    CHECK_STACK(4080);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    if ((gameProd == NULL) | (ratingInfo == NULL)) {
        ret = SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
        goto end;
    }
    ret = parseRatingInfo(&gameProd->commonData, ratingInfo);
end:
    return ret;
}

/* Subroutine sceNpCommerce2_F2278B90 - Address 0x00002AAC */
s32 sceNpCommerce2_F2278B90(const SceNpCommerce2GameProductInfo *gameProd, u32 index,
    SceNpCommerce2GameSkuInfo *skuInfo)
{
    s32 ret;
    CHECK_STACK(4080);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    if ((gameProd == NULL) | (skuInfo == NULL)) {
        ret = SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
        goto end;
    }
    ret = parseGameSkuFromProduct(gameProd, (u32)gameProd->dataType, index, skuInfo);
end:
    return ret;
}

/* Subroutine sceNpCommerce2_7EB30CAA - Address 0x00002B64 */
s32 sceNpCommerce2_7EB30CAA(u32 ctxId, void *buf, u32 bufSize, u32 *sizeOut)
{
    if (g_coreInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    if ((buf == NULL) | (bufSize == 0))
        return SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
    return getCachedSessionInternal(ctxId, buf, bufSize, sizeOut);
}

/* Subroutine createSessionGetResultChecked - Address 0x00002BB4 */
static s32 createSessionGetResultChecked(
    u32 reqId, void *buf, u32 bufSize, u32 *fillSize, s32 checkBuf)
{
    s32 ret;
    CHECK_STACK(14320);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    if ((s32)sceKernelGetCompiledSdkVersion() > SCE_NP_COMMERCE2_SDK_VER_STACK_CHECK &&
        ((checkBuf == 1) & (bufSize < SCE_NP_COMMERCE2_RECV_BUF_SIZE))) {
        ret = SCE_NP_COMMERCE2_ERROR_INSUFFICIENT_BUFFER;
        goto end;
    }
    ret = getResultInternal(reqId, (u8 *)buf, bufSize, fillSize);
end:
    return ret;
}

/* Subroutine getCategoryStartWrapper - Address 0x00002CB4 */
static s32 getCategoryStartWrapper(
    u32 reqId, const char *categoryId,
    const char *const *rewardIds, u32 rewardCount,
    u32 startPos, u32 maxCount, s32 isPublic)
{
    CHECK_STACK(14320);
    if (g_coreInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    if (categoryId == NULL)
        return SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
    if (isPublic == 1 &&
        (s32)sceKernelGetCompiledSdkVersion() > SCE_NP_COMMERCE2_SDK_VER_STACK_CHECK &&
        maxCount > SCE_NP_COMMERCE2_GETCAT_MAX_COUNT)
        return SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
    if (isPublic == 1 && sceNp_2E4769C3()) {
        char formatted[32];
        formatContentIdPrefixInline(categoryId, formatted, sizeof(formatted));
        sceKernelPrintf("%s: %s\n", "GetCategoryContents", formatted);
    }
    return getCategoryStartInternal(reqId, categoryId, rewardIds, rewardCount, startPos, maxCount);
}

/* Subroutine getCategoryContentsGetResultChecked - Address 0x00002ED0 */
static s32 getCategoryContentsGetResultChecked(
    u32 reqId, void *buf, u32 bufSize, u32 *fillSize, s32 checkBuf)
{
    s32 ret;
    CHECK_STACK(14320);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    if ((s32)sceKernelGetCompiledSdkVersion() > SCE_NP_COMMERCE2_SDK_VER_STACK_CHECK &&
        ((checkBuf == 1) & (bufSize < SCE_NP_COMMERCE2_RECV_BUF_SIZE))) {
        ret = SCE_NP_COMMERCE2_ERROR_INSUFFICIENT_BUFFER;
        goto end;
    }
    ret = getResultInternal(reqId, (u8 *)buf, bufSize, fillSize);
end:
    return ret;
}

/* Subroutine getProductStartWrapper - Address 0x00002FD0 */
static s32 getProductStartWrapper(
    u32 reqId, const char *categoryId, const char *productId,
    const char *const *rewardIds, u32 rewardCount, s32 isPublic)
{
    CHECK_STACK(14320);
    if (g_coreInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    if (productId == NULL)
        return SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
    if (isPublic == 1 && sceNp_2E4769C3()) {
        char formatted[32];
        formatContentIdPrefixInline(productId, formatted, sizeof(formatted));
        sceKernelPrintf("%s: %s\n", "GetProductInfo", formatted);
    }
    return getProductStartInternal(reqId, categoryId, productId, rewardIds, rewardCount);
}

/* Subroutine getProductInfoGetResultChecked - Address 0x000031A4 */
static s32 getProductInfoGetResultChecked(
    u32 reqId, void *buf, u32 bufSize, u32 *fillSize, s32 checkBuf)
{
    s32 ret;
    CHECK_STACK(14320);
    if (g_coreInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    if ((s32)sceKernelGetCompiledSdkVersion() > SCE_NP_COMMERCE2_SDK_VER_STACK_CHECK &&
        ((checkBuf == 1) & (bufSize < SCE_NP_COMMERCE2_RECV_BUF_SIZE))) {
        ret = SCE_NP_COMMERCE2_ERROR_INSUFFICIENT_BUFFER;
        goto end;
    }
    ret = getResultInternal(reqId, (u8 *)buf, bufSize, fillSize);
end:
    return ret;
}

/* Subroutine setEnvString - Address 0x000088C4 */
s32 setEnvString(const char *env)
{
    if (env == NULL)
        return SCE_NP_COMMERCE2_ERROR_ENV_NULL;
    if (sceNetStrlen(env) >= 9)
        return SCE_NP_COMMERCE2_ERROR_ENV_TOO_LONG;
    sceNetStrcpy(g_envStr, env);
    return 0;
}

/* Subroutine sceNpCommerce2_460A1D92 - Address 0x00008938 */
s32 sceNpCommerce2_460A1D92(char *out, u32 outSize)
{
    sceNetStrncpy(out, g_envStr, outSize);
    out[outSize - 1] = '\0';
    return 0;
}

/* Subroutine sceNpCommerce2_F0900551 - Address 0x00008980 */
s32 sceNpCommerce2_F0900551(void *ctxPtr, s32 *versionOut)
{
    SceNpCommerce2Ctx *ctx = (SceNpCommerce2Ctx *)ctxPtr;
    if (ctx->version == 1) {
        *versionOut = 1;
        return 0;
    }
    if (ctx->version == 2) {
        *versionOut = 12;
        return 0;
    }
    return SCE_NP_COMMERCE2_ERROR_INVALID_VERSION;
}

/* Subroutine sceNpCommerce2_02CADA41 - Address 0x000089B0 */
s32 sceNpCommerce2_02CADA41(void *ctx, char *username, char *password)
{
    (void)ctx;
    return sceNp_B819A0C8(username, password, NULL);
}

/* Subroutine sceNpCommerce2_D5932A6C - Address 0x000089D4 */
s32 sceNpCommerce2_D5932A6C(void *ctx, char *countryOut, u32 countrySize, u32 *langOut)
{
    char country[16];
    u32 lang;
    s32 ret;
    (void)ctx;
    ret = sceNp_A0BE3C4B(country, (s32 *)&lang);
    if (ret >= 0) {
        if (countryOut != NULL)
            sceNetStrncpy(countryOut, country, countrySize);
        if (langOut != NULL)
            *langOut = lang;
    }
    return ret;
}

/* Subroutine sceNpCommerce2_157FA8AA - Address 0x00008A50 */
s32 sceNpCommerce2_157FA8AA(char *consoleId, u32 size)
{
    s32 ret = sceNpCore_E7AED5A3(consoleId, size);
    if (ret < 0) {
        ret = SCE_NP_COMMERCE2_ERROR_CONSOLE_ID;
        goto end;
    }
end:
    return ret;
}

/* Subroutine sceNpCommerce2_B7911D82 - Address 0x00008A7C */
s32 sceNpCommerce2_B7911D82(void)
{
    return g_envFlag;
}

/* Subroutine setEnvFlag - Address 0x00008A88 */
s32 setEnvFlag(s32 flag)
{
    g_envFlag = flag;
    return 0;
}

/* Subroutine sceNpCommerce2_FC47B63C - Address 0x00008A98 */
s32 sceNpCommerce2_FC47B63C(u64 *timeOut)
{
    *timeOut = sceKernelGetSystemTimeWide();
    return 0;
}

/* Subroutine sceNpCommerce2_0E9956E3 - Address 0x00008AC8 */
s32 sceNpCommerce2_0E9956E3(void)
{
    char env[16];
    s32 ret;
    CHECK_STACK(4064);
    if (g_apiInitialized != 0)
        return SCE_NP_COMMERCE2_ERROR_ALREADY_INITIALIZED;
    ret = sceNpCore_52440ABF(env);
    if (ret < 0) return ret;
    env[8] = '\0';
    s32 envFlag = sceNp_E24DA399();
    ret = coreInitWrapper(env, envFlag);
    if (ret < 0) return ret;
    g_apiInitialized = 1;
    return 0;
}

/* Subroutine sceNpCommerce2_590A3229 - Address 0x00008B7C */
s32 sceNpCommerce2_590A3229(SceNpCommerce2SessionInfo *sessionInfoOut, const void *buf, u32 bufSize)
{
    SceNpCommerce2CreateSessionResult sessRes;
    SceNpCommerce2CurrencyInfo currInfo;
    s32 ret;
    CHECK_STACK(3936);
    if (g_apiInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
    if (((buf == NULL) | (bufSize == 0)) || sessionInfoOut == NULL)
        return SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;

    ret = sceNpCommerce2_48D77A66(&sessRes, buf, bufSize);
    if (ret < 0) return ret;
    ret = sceNpCommerce2_287B6FB3(&sessRes, 0, &currInfo);
    if (ret < 0) return ret;

    u32 sdkVer = (u32)sceKernelGetCompiledSdkVersion();
    sceKernelMemset(sessionInfoOut, 0,
        (sdkVer > SCE_NP_COMMERCE2_SDK_VER_600) ? sizeof(SceNpCommerce2SessionInfo) : 8u);
    sceKernelMemcpy(sessionInfoOut->currencyCode, currInfo.currencyCode, 3);
    sessionInfoOut->currencyCode[3] = '\0';
    sessionInfoOut->decimals = currInfo.decimals;

    if (sdkVer > SCE_NP_COMMERCE2_SDK_VER_600) {
        sceKernelMemcpy(sessionInfoOut->currencySymbol, currInfo.currencySymbol, 3);
        sessionInfoOut->currencySymbol[3] = '\0';
        sessionInfoOut->symbolPosition = currInfo.symbolPosition;
        sessionInfoOut->symbolWithSpace = currInfo.symbolWithSpace;
        sceKernelMemcpy(sessionInfoOut->thousandSeparator, currInfo.thousandSeparator, 4);
        sessionInfoOut->thousandSeparator[4] = '\0';
        sceKernelMemcpy(sessionInfoOut->decimalLetter, currInfo.decimalLetter, 4);
        sessionInfoOut->decimalLetter[4] = '\0';
    }
    return ret; /* What the currency lookup returned (positive). */
}

/* Subroutine sceNpCommerce2_05E7AFBC - Address 0x00008D18 */
s32 sceNpCommerce2_05E7AFBC(const SceNpCommerce2ContentInfo *contentInfo, SceNpCommerce2GameProductInfo *gameProd)
{
    SceNpCommerce2ProductInfo prodInfo;
    s32 ret;
    CHECK_STACK(4032);
    if (g_apiInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    ret = sceNpCommerce2_3D88DCCA(contentInfo, &prodInfo);
    if (ret < 0)
        goto end;
    ret = sceNpCommerce2_1D9C32C0(&prodInfo, gameProd);
end:
    return ret;
}

/* Subroutine sceNpCommerce2_1C952DCB - Address 0x00008DBC */
s32 sceNpCommerce2_1C952DCB(const SceNpCommerce2GetProductInfoResult *res, SceNpCommerce2GameProductInfo *gameProd)
{
    SceNpCommerce2ProductInfo prodInfo;
    s32 ret;
    CHECK_STACK(4032);
    if (g_apiInitialized == 0) {
        ret = SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;
        goto end;
    }
    ret = sceNpCommerce2_5C691546(res, &prodInfo);
    if (ret < 0)
        goto end;
    ret = sceNpCommerce2_993C29DB(&prodInfo, gameProd);
end:
    return ret;
}

/* Subroutine sceNpCommerce2_1C85ED88 - Address 0x00008E60 */
s32 sceNpCommerce2_1C85ED88(const SceNpCommerce2SessionInfo *sessionInfo, char *outBuf, u32 outBufSize, u32 price)
{
    char formatted[32];
    char numStr[32];
    char *cur = formatted;
    char *end = formatted + sizeof(formatted);
    s32 ret = 0;

    if (_sceKernelCheckThreadStack() < 4080)
        return SCE_NP_ERROR_STACK_OVERFLOW;
    if (g_apiInitialized == 0)
        return SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED;

    if (sessionInfo->symbolPosition == SCE_NP_COMMERCE2_SYM_POS_PRE) {
        char *start = cur;
        ret = appendPriceStr(cur, end, sessionInfo->currencyCode);
        if (ret < 0) return ret;
        cur += ret;
        if (sessionInfo->symbolPosition == SCE_NP_COMMERCE2_SYM_POS_PRE) {
            ret = appendPriceStr(cur, end, " ");
            if (ret < 0) return ret;
            cur += ret;
        }
        ret = (s32)(cur - start);
    }

    sceNetSprintf(numStr, "%u", price);
    numStr[31] = '\0';
    u32 numLen = sceNetStrlen(numStr);
    if (cur + numLen + (numLen - 1) / 3u + 1 >= end)
        return SCE_NP_COMMERCE2_ERROR_INSUFFICIENT_BUFFER;

    s32 intDigits = (s32)sceNetStrlen(numStr) - (s32)sessionInfo->decimals;
    if (intDigits <= 0) {
        ret = appendPriceStr(cur, end, "0");
        if (ret < 0) return ret;
        cur += ret;
    } else {
        u32 idx;
        for (idx = 0; idx < (u32)intDigits; idx++) {
            *cur++ = numStr[idx];
            *cur = '\0';
            u32 rem = (u32)intDigits - idx - 1;
            if (rem != 0 && (rem % 3u) == 0) {
                ret = appendPriceStr(cur, end, sessionInfo->thousandSeparator);
                if (ret < 0) return ret;
                cur += ret;
            }
        }
    }

    if (sessionInfo->decimals != 0 && sceNetStrlen(sessionInfo->decimalLetter) != 0) {
        ret = appendPriceStr(cur, end, sessionInfo->decimalLetter);
        if (ret < 0) return ret;
        cur += ret;
        if (intDigits > 0) {
            ret = appendPriceStr(cur, end, numStr + intDigits);
            if (ret < 0) return ret;
            cur += ret;
        } else {
            u32 zeroIdx;
            for (zeroIdx = 0; zeroIdx < (u32)(-intDigits); zeroIdx++) {
                ret = appendPriceStr(cur, end, "0");
                if (ret < 0) return ret;
                cur += ret;
            }
            ret = appendPriceStr(cur, end, numStr);
            if (ret < 0) return ret;
            cur += ret;
        }
    }

    if (sessionInfo->symbolPosition == SCE_NP_COMMERCE2_SYM_POS_POST) {
        char *start = cur;
        ret = appendPriceStr(cur, end, " ");
        if (ret < 0) return ret;
        cur += ret;
        ret = appendPriceStr(cur, end, sessionInfo->currencyCode);
        if (ret < 0) return ret;
        cur += ret;
        ret = (s32)(cur - start);
    }

    if (sceNetStrlen(formatted) >= outBufSize)
        return SCE_NP_COMMERCE2_ERROR_INSUFFICIENT_BUFFER;
    sceNetStrcpy(outBuf, formatted);
    return ret;
}

/* Subroutine sceNpCommerce2_A5A34EA4 - Address 0x000093BC */
s32 sceNpCommerce2_A5A34EA4(void)
{
    CHECK_STACK(4080);
    if (g_apiInitialized != 0) {
        coreTermWrapper();
        g_apiInitialized = 0;
        return 0;
    }
    return 0;
}

/* Subroutine sceNpCommerce2_ED85ACCE - Address 0x00009438 */
s32 sceNpCommerce2_ED85ACCE(void)
{
    CHECK_STACK(4096);
    return 0;
}

/* Subroutine sceNpCommerce2_490210E0 - Address 0x00009490 */
s32 sceNpCommerce2_490210E0(void)
{
    CHECK_STACK(4096);
    return 0;
}

/* Subroutine sceNpCommerce2_6592FE83 - Address 0x000094E8 */
s32 sceNpCommerce2_6592FE83(const SceNpCommerce2ContentRatingInfo *ratingInfo, u32 idx,
    SceNpCommerce2ContentRatingDescriptor *desc)
{
    CHECK_STACK(4080);
    return sceNpCommerce2_3755FC84(ratingInfo, idx, desc);
}
