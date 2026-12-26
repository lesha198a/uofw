/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNpCommerce2: the response header and the tag-length-value blocks.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/np_commerce2), checked against and corrected for the 6.60 module.
 */

#include "np_commerce2_int.h"

/* Subroutine sceNpCommerce2_C27FEAB1 - Address 0x00007AC8 */
s32 sceNpCommerce2_C27FEAB1(void *ctxPtr, s32 httpReqId, s32 action, u8 *statusOut, u8 *buf, u32 bufSize)
{
    SceNpCommerce2Ctx *ctx = (SceNpCommerce2Ctx *)ctxPtr;
    SceNpCommerce2ResponseHeader header;
    u8 rawStatus[4];
    s32 ret;
    (void)action;

    if (bufSize < 60)
        return SCE_NP_COMMERCE2_ERROR_RESPONSE_BUF_TOO_SMALL;

    sceKernelMemset(&header, 0, sizeof(header));
    header.version = ctx->version;
    header.buildVersion = ctx->buildVersion;
    sceNetStrncpy(header.country, ctx->country, 4);
    header.country[3] = '\0';
    sceNetStrncpy(header.lang, ctx->lang, 4);
    header.lang[3] = '\0';
    sceNetStrncpy(header.decimalLetter, ".", 4);
    header.decimalLetter[3] = '\0';
    sceNetStrncpy(header.thousandSeparator, ",", 4);
    header.thousandSeparator[3] = '\0';
    sceKernelMemcpy(buf, &header, sizeof(header));

    ret = sceNpCommerce2_44B8A9A9(httpReqId, rawStatus, 4);
    if (ret < 0)
        return ret;
    if (ret < 4)
        return SCE_NP_COMMERCE2_ERROR_UNEXPECTED_EOF;

    *statusOut = rawStatus[1];
    rawStatus[2] = 0;
    rawStatus[3] = 0;
    sceKernelMemcpy(buf + 56, rawStatus, 4);
    return 60;
}

/* Subroutine sceNpCommerce2_ADAA054C - Address 0x00007CA8 */
s32 sceNpCommerce2_ADAA054C(u8 *buf, u32 bufSize, u32 bodyLen, s32 isTruncated)
{
    SceNpCommerce2ResponseHeader hdr;
    if (bufSize < sizeof(hdr))
        return SCE_NP_COMMERCE2_ERROR_RESPONSE_BUF_TOO_SMALL;
    sceKernelMemcpy(&hdr, buf, sizeof(hdr));
    hdr.bodySize = bodyLen + 4;
    hdr.isTruncated = (u32)isTruncated;
    sceKernelMemcpy(buf, &hdr, sizeof(hdr));
    return 0;
}

/* Subroutine sceNpCommerce2_F8D175FA - Address 0x00007D38 */
s32 sceNpCommerce2_F8D175FA(u8 *buf, u32 bufSize, const char *country, const char *lang)
{
    SceNpCommerce2ResponseHeader hdr;
    if (bufSize < sizeof(hdr))
        return SCE_NP_COMMERCE2_ERROR_RESPONSE_BUF_TOO_SMALL;
    sceKernelMemcpy(&hdr, buf, sizeof(hdr));
    sceNetStrncpy(hdr.country, country, 4);
    hdr.country[3] = '\0';
    sceNetStrncpy(hdr.lang, lang, 4);
    hdr.lang[3] = '\0';
    sceKernelMemcpy(buf, &hdr, sizeof(hdr));
    return 0;
}

/* Subroutine sceNpCommerce2_FC687AC7 - Address 0x00007DE4 */
s32 sceNpCommerce2_FC687AC7(const u8 *buf, u32 bufLen, u16 tag, u16 minLen, u16 *valLenOut, s32 allowTrunc)
{
    const u8 *cur = buf;
    while (1) {
        u16 rawTag, rawLen, parsedTag, parsedLen;
        if (bufLen < (u32)(cur - buf) + 4u)
            return SCE_NP_COMMERCE2_ERROR_TLV_NOT_FOUND;

        sceKernelMemcpy(&rawTag, cur, 2);
        parsedTag = (u16)(bswap16(rawTag) & 0x0FFFu);
        sceKernelMemcpy(&rawLen, cur + 2, 2);
        parsedLen = bswap16(rawLen);
        cur += 4;

        if (parsedTag == tag) {
            if (bufLen < (u32)(cur - buf) + (u32)minLen)
                return SCE_NP_COMMERCE2_ERROR_TLV_SHORT_HEADER;
            if (parsedLen < minLen)
                return SCE_NP_COMMERCE2_ERROR_TLV_SHORT_MIN;
            if (bufLen < (u32)(cur - buf) + (u32)parsedLen && !allowTrunc)
                return SCE_NP_COMMERCE2_ERROR_TLV_TRUNCATED;
            if (valLenOut != NULL)
                *valLenOut = parsedLen;
            return (s32)(cur - buf);
        }
        cur += parsedLen;
    }
}

/* Subroutine sceNpCommerce2_3546C737 - Address 0x00007F14 */
s32 sceNpCommerce2_3546C737(const u8 *buf, u32 bufLen, u16 tag, u16 *valLenOut, u32 *countOut, s32 allowTrunc)
{
    const u8 *cur = buf;
    while (1) {
        u16 blockLen, rawTag, rawCount;
        s32 foundOff;
        if (bufLen < (u32)(cur - buf))
            return SCE_NP_COMMERCE2_ERROR_TLV_NOT_FOUND;
        foundOff = sceNpCommerce2_FC687AC7(cur, bufLen - (u32)(cur - buf), 1, 4, &blockLen, allowTrunc);
        if (foundOff < 0)
            return foundOff;
        const u8 *entry = cur + foundOff;
        sceKernelMemcpy(&rawTag, entry, 2);
        rawTag = (u16)(bswap16(rawTag) & 0x0FFFu);
        sceKernelMemcpy(&rawCount, entry + 2, 2);
        rawCount = bswap16(rawCount);
        if (rawTag == tag) {
            if (valLenOut != NULL)
                *valLenOut = (u16)(blockLen - 4);
            if (countOut != NULL)
                *countOut = rawCount;
            return (s32)((entry - buf) + 4);
        }
        cur = entry + blockLen;
    }
}

/* Subroutine sceNpCommerce2_69FEA1C8 - Address 0x00008044 */
s32 sceNpCommerce2_69FEA1C8(const u8 *buf, u32 bufLen, u16 tag, u16 *valLenOut, SceNpCommerce2Range *rangeOut,
    s32 allowTrunc)
{
    const u8 *cur = buf;
    while (1) {
        u16 blockLen, rawTag, rawCount, rawStart, rawTotal;
        s32 foundOff;
        if (bufLen < (u32)(cur - buf))
            return SCE_NP_COMMERCE2_ERROR_TLV_NOT_FOUND;
        foundOff = sceNpCommerce2_FC687AC7(cur, bufLen - (u32)(cur - buf), 2, 8, &blockLen, allowTrunc);
        if (foundOff < 0)
            return foundOff;
        const u8 *entry = cur + foundOff;
        sceKernelMemcpy(&rawTag, entry, 2);
        rawTag = (u16)(bswap16(rawTag) & 0x0FFFu);
        sceKernelMemcpy(&rawCount, entry + 2, 2);
        rawCount = bswap16(rawCount);
        sceKernelMemcpy(&rawStart, entry + 4, 2);
        rawStart = bswap16(rawStart);
        sceKernelMemcpy(&rawTotal, entry + 6, 2);
        rawTotal = bswap16(rawTotal);
        if (rawTag == tag) {
            if (valLenOut != NULL)
                *valLenOut = (u16)(blockLen - 8);
            if (rangeOut != NULL) {
                sceKernelMemset(rangeOut, 0, sizeof(SceNpCommerce2Range));
                rangeOut->startPosition = rawStart;
                rangeOut->count = rawCount;
                rangeOut->totalCountOfResults = rawTotal;
            }
            return (s32)((entry - buf) + 8);
        }
        cur = entry + blockLen;
    }
}

/* Subroutine sceNpCommerce2_E3455E27 - Address 0x000081DC */
s32 sceNpCommerce2_E3455E27(const u8 *buf, u32 bufLen, u16 tag, u16 minLen, u16 *valLenOut)
{
    return sceNpCommerce2_FC687AC7(buf, bufLen, tag, minLen, valLenOut, 0);
}

/* Subroutine sceNpCommerce2_3F6D413C - Address 0x00008200 */
s32 sceNpCommerce2_3F6D413C(const u8 *buf, u32 bufLen, u16 tag, u16 *valLenOut, u32 *countOut)
{
    return sceNpCommerce2_3546C737(buf, bufLen, tag, valLenOut, countOut, 0);
}
