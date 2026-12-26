/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNpCommerce2: parsing of the data returned by the store server.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/np_commerce2), checked against and corrected for the 6.60 module.
 */

#include "np_commerce2_int.h"

static s32 parseResponseHeader(
    const u8 *buf, u32 bufSize, u32 *versionOut, u32 *bodyLenOut, u32 *truncOut);
static s32 findIndexedArrayItem(
    const u8 *buf, u32 bufLen, u16 tag, u16 minLen, u32 index, u16 *itemLenOut);
static s32 findIndexedRangeItem(
    const u8 *buf, u32 bufLen, u16 tag, u16 minLen, u32 index, u16 *itemLenOut, s32 allowTrunc);
static s32 clampRangeCount(
    const SceNpCommerce2CommonData *common, u16 tag, u16 minLen, SceNpCommerce2Range *range);
static s32 parseCurrencyInfo(
    const SceNpCommerce2CreateSessionResult *res, u32 index, SceNpCommerce2CurrencyInfo *out);
static s32 parseCategoryInfoBody(
    const u8 *payload, u32 len, const u8 *bufHead, u32 ver, s32 dataType,
    SceNpCommerce2CategoryInfo *out);
static s32 parseGameProductInfoBody(
    const u8 *payload, u32 len, const u8 *bufHead, u32 ver, s32 dataType,
    SceNpCommerce2GameProductInfo *out);
static s32 parseContentRatingInfoBody(
    const u8 *payload, u32 len, const u8 *bufHead, u32 ver,
    SceNpCommerce2ContentRatingInfo *out);
static s32 parseGameSkuInfoBody(
    const u8 *payload, u32 len, const u8 *bufHead, u32 ver, s32 dataType,
    SceNpCommerce2GameSkuInfo *out);

/* Subroutine parseContentRatingDescriptor - Address 0x00005608 */
s32 parseContentRatingDescriptor(
    const SceNpCommerce2ContentRatingInfo *ratingInfo, u32 index,
    SceNpCommerce2ContentRatingDescriptor *out)
{
    const u8 *src = ratingInfo->commonData.subData;
    u32 rem = ratingInfo->commonData.dataSize - (u32)(src - ratingInfo->commonData.data);
    u16 len, optLen;
    s32 foundOff = findIndexedArrayItem(src, rem, 23, 8, index, &len);
    if (foundOff < 0)
        return foundOff;

    const u8 *payload = src + foundOff;
    sceKernelMemset(out, 0, sizeof(SceNpCommerce2ContentRatingDescriptor));
    initChildCommonData(&out->commonData, ratingInfo->commonData.version,
                        ratingInfo->commonData.bufHead, payload, len);
    out->imageUrl = emptyResponseStr(ratingInfo->commonData.bufHead);
    out->contentRatingDescription = emptyResponseStr(ratingInfo->commonData.bufHead);

    u32 descType;
    sceKernelMemcpy(&descType, payload, 4);
    descType = bswap32(descType);
    out->descriptorType = descType;
    const u8 *tail = payload + 4;
    out->commonData.subData = tail;

    if (descType == SCE_NP_COMMERCE2_CONTENT_RATING_DESC_TYPE_ICON) {
        out->imageUrl = emptyResponseStr(out->commonData.bufHead);
        s32 ret = sceNpCommerce2_E3455E27(tail, len - 4u, 16, 0, &optLen);
        if (ret >= 0 && optLen != 0)
            out->imageUrl = (const char *)(tail + ret);
        return ret;
    }
    if (descType == SCE_NP_COMMERCE2_CONTENT_RATING_DESC_TYPE_TEXT) {
        out->contentRatingDescription = emptyResponseStr(out->commonData.bufHead);
        s32 ret = sceNpCommerce2_E3455E27(tail, len - 4u, 14, 0, &optLen);
        if (ret >= 0 && optLen != 0)
            out->contentRatingDescription = (const char *)(tail + ret);
        return ret;
    }
    return foundOff;
}

/* Subroutine parseAccountInfo - Address 0x000057C8 */
s32 parseAccountInfo(
    const SceNpCommerce2CommonData *base, SceNpCommerce2AccountInfo *out)
{
    const u8 *src = base->data;
    u16 len;
    u16 optLen;
    s32 foundOff = sceNpCommerce2_E3455E27(src, base->dataSize, 94, 50, &len);
    if (foundOff < 0)
        return foundOff;

    const u8 *payload = src + foundOff;
    sceKernelMemset(out, 0, sizeof(SceNpCommerce2AccountInfo));
    initChildCommonData(&out->commonData, base->version, base->bufHead, payload, len);

    u32 rawAcct[2];
    sceKernelMemcpy(rawAcct, payload, 8);
    u64 acctId = ((u64)bswap32(rawAcct[0]) << 32) | bswap32(rawAcct[1]);
    sceNpCommerce2_22CEC5E2(out->accountIdHex, 17, acctId, 0);
    out->onlineId = (const char *)(payload + 8);
    out->countryCode = (const char *)(payload + 25);
    out->langCode = (const char *)(payload + 28);

    u32 rawWord;
    sceKernelMemcpy(&rawWord, payload + 34, 4);
    out->walletBalance = bswap32(rawWord);
    sceKernelMemcpy(&rawWord, payload + 38, 4);
    out->isSubAccount = (bswap32(rawWord) != 0);
    sceKernelMemcpy(&rawWord, payload + 42, 4);
    out->spendingLimit = bswap32(rawWord);

    const u8 *tail = payload + 46;
    out->commonData.subData = tail;
    out->accountName = emptyResponseStr(out->commonData.bufHead);
    foundOff = sceNpCommerce2_E3455E27(tail, len - (u32)(tail - payload), 93, 0, &optLen);
    if (foundOff >= 0 && optLen != 0)
        out->accountName = (const char *)(tail + foundOff);
    return foundOff;
}

/* Subroutine parseSessionResultEx - Address 0x0000599C */
s32 parseSessionResultEx(
    SceNpCommerce2SessionResultEx *out, const u8 *buf, u32 bufSize)
{
    u32 ver, bodyLen;
    u16 optLen;
    s32 hdrOff = parseResponseHeader(buf, bufSize, &ver, &bodyLen, NULL);
    if (hdrOff < 0)
        return hdrOff;

    const u8 *body = buf + hdrOff;
    sceKernelMemset(out, 0, sizeof(SceNpCommerce2SessionResultEx));
    initCommonData(&out->commonData, ver, buf, (u32)hdrOff + bodyLen, body, bodyLen);
    out->noticeText = emptyResponseStr(buf);

    s32 ret = sceNpCommerce2_E3455E27(body, bodyLen, 164, 0, &optLen);
    if (ret >= 0 && optLen != 0)
        out->noticeText = (const char *)(body + ret);
    if (ret < 0 && ret != (s32)SCE_NP_COMMERCE2_ERROR_TLV_NOT_FOUND)
        return ret;
    if (ret != (s32)SCE_NP_COMMERCE2_ERROR_TLV_NOT_FOUND)
        return 0;

    ret = sceNpCommerce2_3F6D413C(body, bodyLen, 22, NULL, &out->countOfCurrencyInfo);
    if (ret < 0)
        return ret;
    ret = sceNpCommerce2_3F6D413C(body, bodyLen, 100, NULL, &out->countOfServiceInfo);
    if (ret < 0)
        return ret;
    ret = sceNpCommerce2_3F6D413C(body, bodyLen, 88, NULL, &out->countOfPaymentMethod);
    if (ret < 0)
        return ret;
    return 0;
}

/* Subroutine checkSessionExpiredError - Address 0x00005B14 */
s32 checkSessionExpiredError(
    const u8 *buf, u32 bufSize, s32 *expiredOut)
{
    u32 ver, bodyLen;
    u32 count = 0;
    s32 hdrOff = parseResponseHeader(buf, bufSize, &ver, &bodyLen, NULL);
    if (hdrOff < 0)
        return hdrOff;
    *expiredOut = (sceNpCommerce2_3F6D413C(buf + hdrOff, bodyLen, 120, NULL, &count) >= 0) ? 1 : 0;
    return 0;
}

/* Subroutine parseCreateSessionResult - Address 0x00005B8C */
s32 parseCreateSessionResult(
    SceNpCommerce2CreateSessionResult *out, const u8 *buf, u32 bufSize)
{
    u32 ver, bodyLen;
    s32 hdrOff = parseResponseHeader(buf, bufSize, &ver, &bodyLen, NULL);
    if (hdrOff < 0)
        return hdrOff;

    const u8 *body = buf + hdrOff;
    sceKernelMemset(out, 0, sizeof(SceNpCommerce2CreateSessionResult));
    initCommonData(&out->commonData, ver, buf, (u32)hdrOff + bodyLen, body, bodyLen);

    s32 ret = sceNpCommerce2_3F6D413C(body, bodyLen, 22, NULL, &out->countOfCurrencyInfo);
    return (ret < 0) ? ret : 0;
}

/* Subroutine getCurrencyInfoWrapper - Address 0x00005C60 */
s32 getCurrencyInfoWrapper(
    const SceNpCommerce2CreateSessionResult *res, u32 index, SceNpCommerce2CurrencyInfo *out)
{
    return parseCurrencyInfo(res, index, out);
}

/* Subroutine parseWalletInfo - Address 0x00005C7C */
s32 parseWalletInfo(
    const SceNpCommerce2CommonData *base, SceNpCommerce2WalletInfo *out)
{
    const u8 *src = base->data;
    u16 len;
    s32 foundOff = sceNpCommerce2_E3455E27(src, base->dataSize, 87, 4, &len);
    if (foundOff < 0)
        return foundOff;

    const u8 *payload = src + foundOff;
    sceKernelMemset(out, 0, sizeof(SceNpCommerce2WalletInfo));
    initChildCommonData(&out->commonData, base->version, base->bufHead, payload, len);
    u32 rawWord;
    sceKernelMemcpy(&rawWord, payload, 4);
    out->commonData.subData = payload + 4;
    out->isCreditCardRegistered = (bswap32(rawWord) != 0);
    return foundOff;
}

/* Subroutine parseTopupAmount - Address 0x00005D5C */
s32 parseTopupAmount(
    const SceNpCommerce2CommonData *base, u32 index, SceNpCommerce2TopupAmountInfo *out)
{
    const u8 *src = base->subData;
    u32 rem = base->dataSize - (u32)(base->subData - base->data);
    u16 len;
    s32 foundOff = findIndexedArrayItem(src, rem, 21, 4, index, &len);
    if (foundOff < 0)
        return foundOff;

    const u8 *payload = src + foundOff;
    sceKernelMemset(out, 0, sizeof(SceNpCommerce2TopupAmountInfo));
    initChildCommonData(&out->commonData, base->version, base->bufHead, payload, len);
    u32 rawWord;
    sceKernelMemcpy(&rawWord, payload, 4);
    out->amount = bswap32(rawWord);
    return foundOff;
}

/* Subroutine initCategoryContentsResult - Address 0x00005E44 */
s32 initCategoryContentsResult(
    SceNpCommerce2GetCategoryContentsResult *out, const u8 *buf, u32 bufSize)
{
    u32 ver, bodyLen, isTrunc;
    s32 hdrOff = parseResponseHeader(buf, bufSize, &ver, &bodyLen, &isTrunc);
    if (hdrOff < 0)
        return hdrOff;

    const u8 *body = buf + hdrOff;
    sceKernelMemset(out, 0, sizeof(SceNpCommerce2GetCategoryContentsResult));
    initCommonData(&out->commonData, ver, buf, (u32)hdrOff + bodyLen, body, bodyLen);
    out->commonData.overflow = isTrunc;

    s32 ret = sceNpCommerce2_69FEA1C8(body, bodyLen, 42, NULL, &out->rangeOfContents, (s32)isTrunc);
    if (ret < 0)
        return ret;
    ret = clampRangeCount(&out->commonData, 42, 4, &out->rangeOfContents);
    return (ret < 0) ? ret : 0;
}

/* Subroutine parseCategoryInfoFromResult - Address 0x00005F50 */
s32 parseCategoryInfoFromResult(
    const SceNpCommerce2GetCategoryContentsResult *res, SceNpCommerce2CategoryInfo *out)
{
    const u8 *src = res->commonData.data;
    u16 len;
    s32 foundOff = sceNpCommerce2_E3455E27(src, res->commonData.dataSize, 27, 89, &len);
    if (foundOff < 0)
        return foundOff;
    return parseCategoryInfoBody(src + foundOff, len, res->commonData.bufHead,
                                 res->commonData.version, SCE_NP_COMMERCE2_CAT_DATA_TYPE_NORMAL, out);
}

/* Subroutine parseContentInfo - Address 0x00005FC4 */
s32 parseContentInfo(
    const SceNpCommerce2GetCategoryContentsResult *res, u32 index, SceNpCommerce2ContentInfo *out)
{
    const u8 *src = res->commonData.data;
    u16 len;
    s32 foundOff = findIndexedRangeItem(src, res->commonData.dataSize, 42, 4, index, &len,
        (s32)res->commonData.overflow);
    if (foundOff < 0)
        return foundOff;

    const u8 *payload = src + foundOff;
    sceKernelMemset(out, 0, sizeof(SceNpCommerce2ContentInfo));
    initChildCommonData(&out->commonData, res->commonData.version, res->commonData.bufHead, payload, len);
    u32 rawWord;
    sceKernelMemcpy(&rawWord, payload, 4);
    out->commonData.subData = payload + 4;
    out->contentType = bswap32(rawWord);
    return foundOff;
}

/* Subroutine parseCategoryInfoFromContent - Address 0x000060A8 */
s32 parseCategoryInfoFromContent(
    const SceNpCommerce2ContentInfo *contentInfo, SceNpCommerce2CategoryInfo *out)
{
    const u8 *src = contentInfo->commonData.subData;
    u32 rem = contentInfo->commonData.dataSize - (u32)(src - contentInfo->commonData.data);
    u16 len;
    s32 foundOff = sceNpCommerce2_E3455E27(src, rem, 26, 89, &len);
    if (foundOff < 0)
        return foundOff;
    return parseCategoryInfoBody(src + foundOff, len, contentInfo->commonData.bufHead,
                                 contentInfo->commonData.version, SCE_NP_COMMERCE2_CAT_DATA_TYPE_THIN, out);
}

/* Subroutine parseProductInfoFromContent - Address 0x0000612C */
s32 parseProductInfoFromContent(
    const SceNpCommerce2ContentInfo *contentInfo, SceNpCommerce2ProductInfo *out)
{
    const u8 *src = contentInfo->commonData.subData;
    u32 rem = contentInfo->commonData.dataSize - (u32)(src - contentInfo->commonData.data);
    u16 len;
    s32 foundOff = sceNpCommerce2_E3455E27(src, rem, 40, 4, &len);
    if (foundOff < 0)
        return foundOff;

    const u8 *payload = src + foundOff;
    sceKernelMemset(out, 0, sizeof(SceNpCommerce2ProductInfo));
    initChildCommonData(&out->commonData, contentInfo->commonData.version,
                        contentInfo->commonData.bufHead, payload, len);
    u32 rawWord;
    sceKernelMemcpy(&rawWord, payload, 4);
    out->commonData.subData = payload + 4;
    out->productType = bswap32(rawWord);
    return foundOff;
}

/* Subroutine parseGameProductFromContentProduct - Address 0x00006218 */
s32 parseGameProductFromContentProduct(
    const SceNpCommerce2ProductInfo *prodInfo, SceNpCommerce2GameProductInfo *out)
{
    const u8 *src = prodInfo->commonData.subData;
    u32 rem = prodInfo->commonData.dataSize - (u32)(src - prodInfo->commonData.data);
    u16 len;
    s32 foundOff = sceNpCommerce2_E3455E27(src, rem, 33, 81, &len);
    if (foundOff < 0)
        return foundOff;
    return parseGameProductInfoBody(src + foundOff, len, prodInfo->commonData.bufHead,
                                    prodInfo->commonData.version, SCE_NP_COMMERCE2_GAME_PRODUCT_DATA_TYPE_THIN, out);
}

/* Subroutine parseRatingInfo - Address 0x0000629C */
s32 parseRatingInfo(
    const SceNpCommerce2CommonData *parentCommon, SceNpCommerce2ContentRatingInfo *out)
{
    const u8 *src = parentCommon->subData;
    u32 rem = parentCommon->dataSize - (u32)(src - parentCommon->data);
    u16 len;
    s32 foundOff = sceNpCommerce2_E3455E27(src, rem, 24, 12, &len);
    if (foundOff < 0)
        return foundOff;
    return parseContentRatingInfoBody(src + foundOff, len, parentCommon->bufHead,
                                      parentCommon->version, out);
}

/* Subroutine initProductInfoResult - Address 0x0000631C */
s32 initProductInfoResult(
    SceNpCommerce2GetProductInfoResult *out, const u8 *buf, u32 bufSize)
{
    u32 ver, bodyLen;
    s32 hdrOff = parseResponseHeader(buf, bufSize, &ver, &bodyLen, NULL);
    if (hdrOff < 0)
        return hdrOff;

    const u8 *body = buf + hdrOff;
    sceKernelMemset(out, 0, sizeof(SceNpCommerce2GetProductInfoResult));
    initCommonData(&out->commonData, ver, buf, (u32)hdrOff + bodyLen, body, bodyLen);
    return 0;
}

/* Subroutine parseProductInfoFromResult - Address 0x000063D0 */
s32 parseProductInfoFromResult(
    const SceNpCommerce2GetProductInfoResult *res, SceNpCommerce2ProductInfo *out)
{
    const u8 *src = res->commonData.data;
    u16 len;
    s32 foundOff = sceNpCommerce2_E3455E27(src, res->commonData.dataSize, 41, 4, &len);
    if (foundOff < 0)
        return foundOff;

    const u8 *payload = src + foundOff;
    sceKernelMemset(out, 0, sizeof(SceNpCommerce2ProductInfo));
    initChildCommonData(&out->commonData, res->commonData.version, res->commonData.bufHead, payload, len);
    u32 rawWord;
    sceKernelMemcpy(&rawWord, payload, 4);
    out->commonData.subData = payload + 4;
    out->productType = bswap32(rawWord);
    return foundOff;
}

/* Subroutine parseGameProductFromResultProduct - Address 0x000064AC */
s32 parseGameProductFromResultProduct(
    const SceNpCommerce2ProductInfo *prodInfo, SceNpCommerce2GameProductInfo *out)
{
    const u8 *src = prodInfo->commonData.subData;
    u32 rem = prodInfo->commonData.dataSize - (u32)(src - prodInfo->commonData.data);
    u16 len;
    s32 foundOff = sceNpCommerce2_E3455E27(src, rem, 34, 93, &len);
    if (foundOff < 0)
        return foundOff;
    return parseGameProductInfoBody(src + foundOff, len, prodInfo->commonData.bufHead,
                                    prodInfo->commonData.version, SCE_NP_COMMERCE2_GAME_PRODUCT_DATA_TYPE_NORMAL, out);
}

/* Subroutine parseGameSkuFromProduct - Address 0x00006530 */
s32 parseGameSkuFromProduct(
    const SceNpCommerce2GameProductInfo *gameProd, u32 dataType, u32 index,
    SceNpCommerce2GameSkuInfo *out)
{
    const u8 *src = gameProd->commonData.subData;
    u32 rem = gameProd->commonData.dataSize - (u32)(src - gameProd->commonData.data);
    u16 len;
    s32 foundOff;
    if (dataType == SCE_NP_COMMERCE2_GAME_PRODUCT_DATA_TYPE_NORMAL) {
        foundOff = findIndexedArrayItem(src, rem, 29, 89, index, &len);
        if (foundOff < 0)
            return foundOff;
        return parseGameSkuInfoBody(src + foundOff, len, gameProd->commonData.bufHead,
                                    gameProd->commonData.version, SCE_NP_COMMERCE2_GAME_SKU_DATA_TYPE_NORMAL, out);
    } else {
        foundOff = sceNpCommerce2_E3455E27(src, rem, 28, 85, &len);
        if (foundOff < 0)
            return foundOff;
        return parseGameSkuInfoBody(src + foundOff, len, gameProd->commonData.bufHead,
                                    gameProd->commonData.version, SCE_NP_COMMERCE2_GAME_SKU_DATA_TYPE_THIN, out);
    }
}

/* Subroutine parseResponseHeader - Address 0x000065F8 */
static s32 parseResponseHeader(
    const u8 *buf, u32 bufSize, u32 *versionOut, u32 *bodyLenOut, u32 *truncOut)
{
    SceNpCommerce2ResponseHeader hdr;
    u8 status[4];

    if (bufSize < 60)
        return SCE_NP_COMMERCE2_ERROR_INVALID_RESPONSE;

    sceKernelMemcpy(&hdr, buf, sizeof(hdr));
    sceKernelMemcpy(status, buf + 56, 4);
    if (bufSize < hdr.bodySize + 56u)
        return SCE_NP_COMMERCE2_ERROR_INVALID_RESPONSE;

    *bodyLenOut = hdr.bodySize - 4u;
    if (versionOut != NULL)
        *versionOut = hdr.version;
    if (truncOut != NULL)
        *truncOut = hdr.isTruncated;
    return 60;
}

/* Subroutine findIndexedArrayItem - Address 0x000066C0 */
static s32 findIndexedArrayItem(
    const u8 *buf, u32 bufLen, u16 tag, u16 minLen, u32 index, u16 *itemLenOut)
{
    u16 arrLen;
    u32 count;
    s32 startOff = sceNpCommerce2_3F6D413C(buf, bufLen, tag, &arrLen, &count);
    if (startOff < 0)
        return startOff;
    if (index >= count)
        return SCE_NP_COMMERCE2_ERROR_INVALID_INDEX;

    const u8 *arrStart = buf + startOff;
    const u8 *cur = arrStart;
    u16 itemLen = 0;
    u32 idx;
    for (idx = 0; idx <= index; idx++) {
        if (idx != 0)
            cur += itemLen;
        s32 itemOff = sceNpCommerce2_E3455E27(cur, arrLen - (u32)(cur - arrStart), tag, minLen, &itemLen);
        if (itemOff < 0)
            return itemOff;
        cur += itemOff;
    }
    *itemLenOut = itemLen;
    return (s32)(cur - buf);
}

/* Subroutine findIndexedRangeItem - Address 0x000067BC */
static s32 findIndexedRangeItem(
    const u8 *buf, u32 bufLen, u16 tag, u16 minLen, u32 index, u16 *itemLenOut, s32 allowTrunc)
{
    SceNpCommerce2Range range;
    s32 startOff = sceNpCommerce2_69FEA1C8(buf, bufLen, tag, NULL, &range, allowTrunc);
    if (startOff < 0)
        return startOff;
    if (index >= range.count)
        return SCE_NP_COMMERCE2_ERROR_INVALID_INDEX;

    const u8 *cur = buf + startOff;
    u16 itemLen = 0;
    u32 idx;
    for (idx = 0; idx <= index; idx++) {
        if (idx != 0)
            cur += itemLen;
        s32 itemOff = sceNpCommerce2_E3455E27(cur, bufLen - (u32)(cur - buf), tag, minLen, &itemLen);
        if (itemOff < 0)
            return itemOff;
        cur += itemOff;
    }
    *itemLenOut = itemLen;
    return (s32)(cur - buf);
}

/* Subroutine clampRangeCount - Address 0x000068C4 */
static s32 clampRangeCount(
    const SceNpCommerce2CommonData *common, u16 tag, u16 minLen, SceNpCommerce2Range *range)
{
    u16 itemLen;
    u32 idx;
    s32 ret = 0;
    for (idx = 0; idx < range->count; idx++) {
        ret = findIndexedRangeItem(common->data, common->dataSize, tag, minLen, idx, &itemLen, (s32)common->overflow);
        if (ret < 0) {
            if (idx != 0) {
                range->count = idx;
                return 0;
            }
            return ret;
        }
    }
    return ret;
}

/* Subroutine parseCurrencyInfo - Address 0x00006994 */
static s32 parseCurrencyInfo(
    const SceNpCommerce2CreateSessionResult *res, u32 index, SceNpCommerce2CurrencyInfo *out)
{
    const u8 *src = res->commonData.data;
    u16 itemLen, thousandLen, decimalLen;
    s32 foundOff = findIndexedArrayItem(src, res->commonData.dataSize, 22, 42, index, &itemLen);
    if (foundOff < 0)
        return foundOff;

    const u8 *payload = src + foundOff;
    sceKernelMemset(out, 0, sizeof(SceNpCommerce2CurrencyInfo));
    initChildCommonData(&out->commonData, res->commonData.version, res->commonData.bufHead, payload, itemLen);
    out->currencyCode = (const char *)payload;
    out->currencySymbol = (const char *)(payload + 4);

    u16 rawDecimals;
    u32 rawMinTopup, rawMaxWallet, rawSymPos, rawSymSpace, rawAttr;
    sceKernelMemcpy(&rawDecimals, payload + 8, 2);
    out->decimals = bswap16(rawDecimals);
    sceKernelMemcpy(&rawMinTopup, payload + 10, 4);
    out->minTopupAmount = bswap32(rawMinTopup);
    sceKernelMemcpy(&rawMaxWallet, payload + 14, 4);
    out->maxWalletBalance = bswap32(rawMaxWallet);
    sceKernelMemcpy(&rawSymPos, payload + 18, 4);
    out->symbolPosition = bswap32(rawSymPos);
    sceKernelMemcpy(&rawSymSpace, payload + 22, 4);
    out->symbolWithSpace = bswap32(rawSymSpace);
    sceKernelMemcpy(&rawAttr, payload + 26, 4);
    out->currencyAttr = bswap32(rawAttr);

    const u8 *tail = payload + 30;
    out->commonData.subData = tail;
    u32 rem = itemLen - (u32)(tail - out->commonData.data);

    s32 ret = sceNpCommerce2_3F6D413C(tail, rem, 21, NULL, &out->countOfTopupAmount);
    if (ret < 0)
        return ret;

    out->thousandSeparator = emptyResponseStr(out->commonData.bufHead);
    ret = sceNpCommerce2_E3455E27(tail, itemLen - (u32)(tail - out->commonData.data), 125, 0, &thousandLen);
    if (ret >= 0 && thousandLen != 0)
        out->thousandSeparator = (const char *)(tail + ret);
    if (ret < 0)
        return ret;

    out->decimalLetter = emptyResponseStr(out->commonData.bufHead);
    ret = sceNpCommerce2_E3455E27(tail, itemLen - (u32)(tail - out->commonData.data), 126, 0, &decimalLen);
    if (ret >= 0 && decimalLen != 0)
        out->decimalLetter = (const char *)(tail + ret);
    return ret;
}

/* Subroutine parseCategoryInfoBody - Address 0x00006BE0 */
static s32 parseCategoryInfoBody(
    const u8 *payload, u32 len, const u8 *bufHead, u32 ver, s32 dataType,
    SceNpCommerce2CategoryInfo *out)
{
    u16 optLen;
    sceKernelMemset(out, 0, sizeof(SceNpCommerce2CategoryInfo));
    initChildCommonData(&out->commonData, ver, bufHead, payload, len);
    out->dataType = dataType;
    out->categoryId = (const char *)payload;

    u32 rawDate[2];
    sceKernelMemcpy(rawDate, payload + 57, 8);
    u64 epochMs = ((u64)bswap32(rawDate[0]) << 32) | bswap32(rawDate[1]);
    if (epochMs != 0) {
        out->releaseDate = epochMs * 1000ULL + SCE_NP_COMMERCE2_EPOCH_TICK_OFFSET;
    } else {
        sceKernelMemset(&out->releaseDate, 0, sizeof(out->releaseDate));
    }

    const u8 *tail = payload + 65;
    if (dataType == SCE_NP_COMMERCE2_CAT_DATA_TYPE_NORMAL) {
        u32 rawWord;
        sceKernelMemcpy(&rawWord, payload + 65, 4);
        out->countOfSubCategory = bswap32(rawWord);
        sceKernelMemcpy(&rawWord, payload + 69, 4);
        out->countOfProduct = bswap32(rawWord);
        tail = payload + 73;
    }

    out->commonData.subData = tail;
    u32 rem = len - (u32)(tail - payload);
    out->categoryName = emptyResponseStr(out->commonData.bufHead);
    s32 ret = sceNpCommerce2_E3455E27(tail, rem, 6, 0, &optLen);
    if (ret < 0) return 0;
    if (optLen != 0) out->categoryName = (const char *)(tail + ret);

    out->categoryDescription = emptyResponseStr(out->commonData.bufHead);
    ret = sceNpCommerce2_E3455E27(tail, rem, 11, 0, &optLen);
    if (ret < 0) return 0;
    if (optLen != 0) out->categoryDescription = (const char *)(tail + ret);

    out->imageUrl = emptyResponseStr(out->commonData.bufHead);
    ret = sceNpCommerce2_E3455E27(tail, rem, 16, 0, &optLen);
    if (ret < 0) return 0;
    if (optLen != 0) out->imageUrl = (const char *)(tail + ret);

    out->spName = emptyResponseStr(out->commonData.bufHead);
    ret = sceNpCommerce2_E3455E27(tail, rem, 4, 0, &optLen);
    if (ret >= 0 && optLen != 0)
        out->spName = (const char *)(tail + ret);
    return 0;
}

/* Subroutine parseGameProductInfoBody - Address 0x00006E98 */
static s32 parseGameProductInfoBody(
    const u8 *payload, u32 len, const u8 *bufHead, u32 ver, s32 dataType,
    SceNpCommerce2GameProductInfo *out)
{
    SceNpCommerce2ResponseHeader hdrCopy;
    u16 optLen;
    sceKernelMemcpy(&hdrCopy, bufHead, sizeof(hdrCopy));
    s32 isSdk603 = ((u32)sceKernelGetCompiledSdkVersion() > SCE_NP_COMMERCE2_SDK_VER_603);
    sceKernelMemset(out, 0, isSdk603 ? sizeof(SceNpCommerce2GameProductInfo) : 88u);
    initChildCommonData(&out->commonData, ver, bufHead, payload, len);
    out->dataType = dataType;
    out->productId = (const char *)payload;

    u32 rawWord;
    sceKernelMemcpy(&rawWord, payload + 49, 4);
    out->countOfSku = bswap32(rawWord);

    u32 rawDate[2];
    sceKernelMemcpy(rawDate, payload + 53, 8);
    u64 epochMs = ((u64)bswap32(rawDate[0]) << 32) | bswap32(rawDate[1]);
    if (epochMs != 0) {
        out->releaseDate = epochMs * 1000ULL + SCE_NP_COMMERCE2_EPOCH_TICK_OFFSET;
    } else {
        sceKernelMemset(&out->releaseDate, 0, sizeof(out->releaseDate));
    }

    sceKernelMemcpy(&rawWord, payload + 73, 4);
    u32 rawFlags = bswap32(rawWord);
    if (isSdk603) {
        if ((s32)rawFlags < 0)
            out->productAttr |= 1u;
        if (rawFlags & 0x40000000u)
            out->productAttr |= 2u;
        if (rawFlags & 0x20000000u)
            out->productAttr |= 4u;
    }

    const u8 *tail = payload + 77;
    u32 rem = (u16)(len - 77);
    out->commonData.subData = tail;

    out->productName = emptyResponseStr(out->commonData.bufHead);
    s32 ret = sceNpCommerce2_E3455E27(tail, rem, 7, 0, &optLen);
    if (ret >= 0 && optLen != 0) out->productName = (const char *)(tail + ret);
    if (ret >= 0) {
        out->productShortDescription = emptyResponseStr(out->commonData.bufHead);
        ret = sceNpCommerce2_E3455E27(tail, rem, 12, 0, &optLen);
        if (ret >= 0 && optLen != 0) out->productShortDescription = (const char *)(tail + ret);
        if (ret >= 0) {
            out->imageUrl = emptyResponseStr(out->commonData.bufHead);
            ret = sceNpCommerce2_E3455E27(tail, rem, 16, 0, &optLen);
            if (ret >= 0 && optLen != 0) out->imageUrl = (const char *)(tail + ret);
            if (ret >= 0) {
                out->spName = emptyResponseStr(out->commonData.bufHead);
                ret = sceNpCommerce2_E3455E27(tail, rem, 4, 0, &optLen);
                if (ret >= 0 && optLen != 0) out->spName = (const char *)(tail + ret);
            }
        }
    }

    if (ret >= 0 && dataType == SCE_NP_COMMERCE2_GAME_PRODUCT_DATA_TYPE_NORMAL) {
        u32 fullRem = len - 77u;
        out->productLongDescription = emptyResponseStr(out->commonData.bufHead);
        ret = sceNpCommerce2_E3455E27(tail, fullRem, 13, 0, &optLen);
        if (ret >= 0 && optLen != 0) out->productLongDescription = (const char *)(tail + ret);
        if (ret >= 0) {
            out->legalDescription = emptyResponseStr(out->commonData.bufHead);
            ret = sceNpCommerce2_E3455E27(tail, fullRem, 119, 0, &optLen);
            if (ret >= 0 && optLen != 0) out->legalDescription = (const char *)(tail + ret);
            if (ret >= 0 || ret == (s32)SCE_NP_COMMERCE2_ERROR_TLV_NOT_FOUND)
                return 0;
        }
    }
    return ret;
}

/* Subroutine parseContentRatingInfoBody - Address 0x000072F8 */
static s32 parseContentRatingInfoBody(
    const u8 *payload, u32 len, const u8 *bufHead, u32 ver,
    SceNpCommerce2ContentRatingInfo *out)
{
    u16 optLen;
    sceKernelMemset(out, 0, sizeof(SceNpCommerce2ContentRatingInfo));
    initChildCommonData(&out->commonData, ver, bufHead, payload, len);
    out->ratingSystemId = (const char *)payload;
    out->imageUrl = emptyResponseStr(bufHead);
    const u8 *tail = payload + 17;
    out->commonData.subData = tail;

    s32 ret = sceNpCommerce2_E3455E27(tail, len - 17u, 16, 0, &optLen);
    if (ret >= 0 && optLen != 0)
        out->imageUrl = (const char *)(tail + ret);
    if (ret < 0)
        return ret;
    return sceNpCommerce2_3F6D413C(tail, len - 17u, 23, NULL, &out->countOfContentRatingDescriptor);
}

/* Subroutine parseSkuFixedFields - Address 0x000073FC */
static s32 parseSkuFixedFields(
    const u8 *payload, const SkuParseSpec *spec, s32 isOldSdk)
{
    u32 rawWord;
    u32 extraAttr = 0;
    const u8 *cur = payload + 61;

    *spec->outSkuId = (const char *)payload;
    sceKernelMemcpy(&rawWord, payload + 57, 4);
    rawWord = bswap32(rawWord);
    *spec->outSkuType = (rawWord == 2) ? 2u : 1u;

    sceKernelMemcpy(&rawWord, cur, 4);
    *spec->outCountUntilExpiration = bswap32(rawWord);
    cur += 4;

    sceKernelMemcpy(&rawWord, cur, 4);
    *spec->outTimeUntilExpiration = bswap32(rawWord);
    cur += 4;

    if (spec->outPurchasability != NULL) {
        sceKernelMemcpy(&rawWord, cur, 4);
        *spec->outPurchasability = bswap32(rawWord);
    }
    cur += 4;

    if (spec->outAnnotation != NULL) {
        sceKernelMemcpy(&rawWord, cur, 4);
        *spec->outAnnotation = bswap32(rawWord);
    }
    cur += 4;

    sceKernelMemcpy(&rawWord, cur, 4);
    *spec->outDownloadable = (bswap32(rawWord) != 0);
    cur += 4;

    if (spec->flagMask & 4u) {
        sceKernelMemcpy(&rawWord, cur, 4);
        extraAttr = bswap32(rawWord);
    }
    cur += 4;

    if (spec->outPrice != NULL) {
        sceKernelMemcpy(&rawWord, cur, 4);
        *spec->outPrice = bswap32(rawWord);
    }
    cur += 4;

    if (spec->outRegularPrice != NULL) {
        sceKernelMemcpy(&rawWord, cur, 4);
        *spec->outRegularPrice = bswap32(rawWord);
    }
    cur += 4;

    if (spec->outDiscountPrice != NULL) {
        sceKernelMemcpy(&rawWord, cur, 4);
        *spec->outDiscountPrice = bswap32(rawWord);
    }
    cur += 4;

    if (!isOldSdk && spec->outSalesType != NULL) {
        sceKernelMemcpy(&rawWord, cur, 4);
        *spec->outSalesType = bswap32(rawWord);
    }
    cur += 4;

    if (!isOldSdk && spec->outFirstPlayExpiration != NULL) {
        sceKernelMemcpy(&rawWord, cur, 4);
        *spec->outFirstPlayExpiration = bswap32(rawWord);
    }
    cur += 4;

    if (!isOldSdk) {
        if (spec->outPurchasability != NULL && *spec->outPurchasability != 0)
            *spec->outFlags |= 1u;
        if (spec->outDownloadable != NULL && *spec->outDownloadable != 0)
            *spec->outFlags |= 2u;
        if (extraAttr != 0)
            *spec->outFlags |= 4u;
    }
    return (s32)(cur - payload);
}

/* Subroutine parseGameSkuInfoBody - Address 0x00007714 */
static s32 parseGameSkuInfoBody(
    const u8 *payload, u32 len, const u8 *bufHead, u32 ver, s32 dataType,
    SceNpCommerce2GameSkuInfo *out)
{
    SceNpCommerce2ResponseHeader hdrCopy;
    SkuParseSpec spec;
    u16 optLen;
    s32 isSdk600;

    sceKernelMemcpy(&hdrCopy, bufHead, sizeof(hdrCopy));
    isSdk600 = ((u32)sceKernelGetCompiledSdkVersion() > SCE_NP_COMMERCE2_SDK_VER_600);
    sceKernelMemset(out, 0, isSdk600 ? sizeof(SceNpCommerce2GameSkuInfo) : 88u);
    initChildCommonData(&out->commonData, ver, bufHead, payload, len);
    out->dataType = dataType;

    sceKernelMemset(&spec, 0, sizeof(spec));
    spec.hdrCopy                 = &hdrCopy;
    spec.flagMask                = 7;
    spec.outFlags                = &out->skuAttr;
    spec.outSkuId                = &out->skuId;
    spec.outSkuType              = &out->skuType;
    spec.outCountUntilExpiration = &out->countUntilExpiration;
    spec.outTimeUntilExpiration  = &out->timeUntilExpiration;
    spec.outPurchasability       = &out->purchasabilityFlag;
    spec.outAnnotation           = &out->annotation;
    spec.outDownloadable         = &out->downloadable;
    spec.outPrice                = &out->price;
    spec.outSalesType            = &out->salesType;
    spec.outFirstPlayExpiration  = &out->firstPlayExpiration;

    s32 fixedLen = parseSkuFixedFields(payload, &spec, !isSdk600);
    if (fixedLen < 0)
        return fixedLen;

    const u8 *tail = payload + fixedLen + 36;
    u32 rem = len - (u32)(tail - payload);
    out->commonData.subData = tail;

    if (dataType == SCE_NP_COMMERCE2_GAME_SKU_DATA_TYPE_THIN) {
        out->skuName = emptyResponseStr(out->commonData.bufHead);
        s32 ret = sceNpCommerce2_E3455E27(tail, rem, 8, 0, &optLen);
        if (ret >= 0 && optLen != 0)
            out->skuName = (const char *)(tail + ret);
        if (ret < 0)
            return ret;
    } else if (dataType == SCE_NP_COMMERCE2_GAME_SKU_DATA_TYPE_NORMAL) {
        u32 skuType = out->skuType;
        u32 shortRem = (u16)rem;
        out->skuName = emptyResponseStr(out->commonData.bufHead);
        s32 ret = sceNpCommerce2_E3455E27(tail, shortRem, 8, 0, &optLen);
        if (ret >= 0 && optLen != 0)
            out->skuName = (const char *)(tail + ret);
        if (ret < 0)
            return ret;

        out->productId = emptyResponseStr(out->commonData.bufHead);
        ret = sceNpCommerce2_E3455E27(tail, shortRem, 56, 0, &optLen);
        if (ret >= 0 && optLen != 0)
            out->productId = (const char *)(tail + ret);
        if (ret < 0)
            return ret;

        out->contentLinkUrl = emptyResponseStr(out->commonData.bufHead);
        if (skuType == 2) {
            out->contentLinkUrl = emptyResponseStr(out->commonData.bufHead);
            ret = sceNpCommerce2_E3455E27(tail, shortRem, 18, 0, &optLen);
            if (ret >= 0 && optLen != 0)
                out->contentLinkUrl = (const char *)(tail + ret);
            if (ret < 0)
                return ret;
        }
    }

    if (!isSdk600)
        return 0;

    s32 ret = sceNpCommerce2_3F6D413C(tail, rem, 128, NULL, &out->countOfRewardInfo);
    if (ret < 0 && ret != (s32)SCE_NP_COMMERCE2_ERROR_TLV_NOT_FOUND)
        return ret;
    ret = sceNpCommerce2_3F6D413C(tail, rem, 149, NULL, &out->countOfApplicableRewardInfo);
    if (ret < 0 && ret != (s32)SCE_NP_COMMERCE2_ERROR_TLV_NOT_FOUND)
        return ret;
    if (dataType == SCE_NP_COMMERCE2_GAME_SKU_DATA_TYPE_NORMAL) {
        ret = sceNpCommerce2_3F6D413C(tail, rem, 156, NULL, &out->countOfGameSkuEntitlementInfo);
        if (ret < 0 && ret != (s32)SCE_NP_COMMERCE2_ERROR_TLV_NOT_FOUND)
            return ret;
    }
    return 0;
}
