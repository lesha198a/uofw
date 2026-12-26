/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * Internal declarations of sceNpCommerce2.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2, sys661/kernel/src/np_commerce2).
 */

#ifndef NP_COMMERCE2_INT_H
#define NP_COMMERCE2_INT_H

#include <common_imp.h>
#include <np.h>
#include <np_commerce2.h>
#include <np_core.h>
#include <rtc.h>
#include <sysmem_kernel.h>
#include <threadman_kernel.h>
#include <usersystemlib_kernel.h>
#include <interruptman.h>
#include <net/lib_http.h>
#include <net/lib_parse_http.h>
#include <net/lib_parse_uri.h>
#include <net/pspnet.h>

/* Imports without a header. */
s32 sceKernelPrintf(const char *format, ...);
s32 sceHttpEnableCookie(s32 templateId);
s32 sceHttpCreateConnection(s32 templateId, const char *host, const char *scheme, u16 port, s32 keepAlive);
s32 sceHttpCreateRequest(s32 connectionId, s32 method, const char *path, u64 contentLength);
s32 sceHttpAddExtraHeader(s32 id, const char *name, const char *value, s32 mode);
s32 sceHttpGetAllHeader(s32 requestId, char **header, u32 *headerSize);

typedef struct SceNpCommerce2Req {
    struct SceNpCommerce2Req *next;           /* +0x00 */
    u32 refCount;                        /* +0x04 */
    u32 reqId;                           /* +0x08 */
    u32 flags;                           /* +0x0C: bit0=deleted, bit1=aborted */
    s32 httpReqId;                       /* +0x10 */
    u16 action;                          /* +0x14 */
    u16 pad;                             /* +0x16 */
} SceNpCommerce2Req; /* 24 bytes */

typedef struct SceNpCommerce2Ctx {
    struct SceNpCommerce2Ctx *next;           /* +0x00 */
    u32 refCount;                        /* +0x04 */
    u32 version;                         /* +0x08 */
    u32 ctxId;                           /* +0x0C */
    u32 flags;                           /* +0x10: bit0=deleted */
    u32 reserved;                        /* +0x14 */
    s32 httpTmplId;                      /* +0x18 */
    s32 httpConnId;                      /* +0x1C */
    SceNpCommerce2Req *reqList;               /* +0x20 */
    u8 sessionBuf[1024];                 /* +0x24 */
    u32 sessionLen;                      /* +0x424 */
    u32 storeType;                       /* +0x428 */
    u32 pad;                             /* +0x42C */
    u64 lastActivityTime;                /* +0x430 */
    u32 isInternal;                      /* +0x438 */
    u32 buildVersion;                    /* +0x43C */
    char country[4];                     /* +0x440 */
    char lang[4];                        /* +0x444 */
} SceNpCommerce2Ctx; /* 1096 bytes */

typedef struct Commerce2FormField {
    u32 len;
    const char *str;
} Commerce2FormField;

typedef struct SkuParseSpec {
    const void *hdrCopy;                 /* +0x00 */
    u32 flagMask;                        /* +0x04 */
    u32 *outFlags;                       /* +0x08 */
    const char **outSkuId;               /* +0x0C */
    u32 *outSkuType;                     /* +0x10 */
    u32 *outCountUntilExpiration;        /* +0x14 */
    u32 *outTimeUntilExpiration;         /* +0x18 */
    u32 *outPurchasability;              /* +0x1C */
    u32 *outAnnotation;                  /* +0x20 */
    u32 *outDownloadable;                /* +0x24 */
    u32 *outPrice;                       /* +0x28 */
    u32 *outRegularPrice;                /* +0x2C */
    u32 *outDiscountPrice;               /* +0x30 */
    u32 *outSalesType;                   /* +0x34 */
    u32 *outFirstPlayExpiration;         /* +0x38 */
} SkuParseSpec; /* 60 bytes */

typedef struct DesContext {
    u32 roundKeys[32];                   /* +0x00..+0x7F */
    u8 iv[8];                            /* +0x80..+0x87 */
    u32 pad[2];                          /* +0x88..+0x8F */
} DesContext; /* 144 bytes */

#define SCE_NP_COMMERCE2_SDK_VER_STACK_CHECK  0x0505000F
#define SCE_NP_COMMERCE2_SDK_VER_600          0x05FFFFFFu
#define SCE_NP_COMMERCE2_SDK_VER_603          0x0602FFFFu

/* Public functions of SDKs after 5.05 check the free stack. */
#define CHECK_STACK(minStack) \
    do { \
        if ((s32)sceKernelGetCompiledSdkVersion() > SCE_NP_COMMERCE2_SDK_VER_STACK_CHECK && \
            _sceKernelCheckThreadStack() < (minStack)) \
            return SCE_NP_ERROR_STACK_OVERFLOW; \
    } while (0)

extern u32 g_coreInitialized;
extern u32 g_apiInitialized;
extern SceNpCommerce2Ctx *g_ctxList;
extern u32 g_ctxIdCounter;
extern u32 g_ctxMgr;
extern u32 g_reqIdCounter;
extern s32 g_envFlag;
extern char g_envStr[12];

s32 sendCreateSessionHttp(
    s32 storeType, s32 tmplId, s32 *connIdInOut, u16 action,
    s32 *httpReqIdInOut, u32 version, const char *username,
    const char *password, const char *consoleId);
s32 sendDeleteSessionHttp(
    s32 storeType, s32 tmplId, s32 *connIdInOut, u16 action, s32 *httpReqIdInOut);
s32 sendGetCategoryHttp(
    s32 storeType, s32 tmplId, s32 *connIdInOut, u16 action,
    s32 *httpReqIdInOut, const char *categoryId,
    const char *const *rewardIds, u32 rewardCount,
    u32 startPos, u32 maxCount);
s32 sendGetProductHttp(
    s32 storeType, s32 tmplId, s32 *connIdInOut, u16 action,
    s32 *httpReqIdInOut, const char *categoryId,
    const char *productId, const char *const *rewardIds,
    u32 rewardCount);
s32 setEnvString(const char *env);
s32 setEnvFlag(s32 flag);
s32 createCtxInternal(u32 version, u32 *ctxIdOut, s32 isInternal);
s32 getResultInternal(u32 reqId, u8 *buf, u32 bufSize, u32 *fillSizeOut);
s32 createSessionStartInternal(u32 reqId);
s32 getCategoryStartInternal(
    u32 reqId, const char *categoryId,
    const char *const *rewardIds, u32 rewardCount,
    u32 startPos, u32 maxCount);
s32 coreInit(const char *envStr, s32 envFlag);
s32 termCoreContexts(void);
s32 destroyAllContextsInternal(void);
s32 destroyCtxInternal(u32 ctxId);
s32 destroyReqInternal(u32 reqId);
s32 abortReqInternal(u32 reqId);
s32 createSessionCreateReqInternal(u32 ctxId, u32 *reqIdOut);
s32 deleteSessionCreateReqInternal(u32 ctxId, u32 *reqIdOut);
s32 deleteSessionStartInternal(u32 reqId);
s32 getCategoryCreateReqInternal(u32 ctxId, u32 *reqIdOut);
s32 getProductCreateReqInternal(u32 ctxId, u32 *reqIdOut);
s32 getProductStartInternal(
    u32 reqId, const char *categoryId, const char *productId,
    const char *const *rewardIds, u32 rewardCount);
s32 getCachedSessionInternal(
    u32 ctxId, void *buf, u32 bufSize, u32 *sizeOut);
s32 parseContentRatingDescriptor(
    const SceNpCommerce2ContentRatingInfo *ratingInfo, u32 index,
    SceNpCommerce2ContentRatingDescriptor *out);
s32 parseAccountInfo(
    const SceNpCommerce2CommonData *base, SceNpCommerce2AccountInfo *out);
s32 parseSessionResultEx(
    SceNpCommerce2SessionResultEx *out, const u8 *buf, u32 bufSize);
s32 checkSessionExpiredError(
    const u8 *buf, u32 bufSize, s32 *expiredOut);
s32 parseCreateSessionResult(
    SceNpCommerce2CreateSessionResult *out, const u8 *buf, u32 bufSize);
s32 getCurrencyInfoWrapper(
    const SceNpCommerce2CreateSessionResult *res, u32 index, SceNpCommerce2CurrencyInfo *out);
s32 parseWalletInfo(
    const SceNpCommerce2CommonData *base, SceNpCommerce2WalletInfo *out);
s32 parseTopupAmount(
    const SceNpCommerce2CommonData *base, u32 index, SceNpCommerce2TopupAmountInfo *out);
s32 initCategoryContentsResult(
    SceNpCommerce2GetCategoryContentsResult *out, const u8 *buf, u32 bufSize);
s32 parseCategoryInfoFromResult(
    const SceNpCommerce2GetCategoryContentsResult *res, SceNpCommerce2CategoryInfo *out);
s32 parseContentInfo(
    const SceNpCommerce2GetCategoryContentsResult *res, u32 index, SceNpCommerce2ContentInfo *out);
s32 parseGameProductFromResultProduct(
    const SceNpCommerce2ProductInfo *prodInfo, SceNpCommerce2GameProductInfo *out);
s32 parseProductInfoFromContent(
    const SceNpCommerce2ContentInfo *contentInfo, SceNpCommerce2ProductInfo *out);
s32 parseRatingInfo(
    const SceNpCommerce2CommonData *parentCommon, SceNpCommerce2ContentRatingInfo *out);
s32 parseGameProductFromContentProduct(
    const SceNpCommerce2ProductInfo *prodInfo, SceNpCommerce2GameProductInfo *out);
s32 initProductInfoResult(
    SceNpCommerce2GetProductInfoResult *out, const u8 *buf, u32 bufSize);
s32 parseProductInfoFromResult(
    const SceNpCommerce2GetProductInfoResult *res, SceNpCommerce2ProductInfo *out);
s32 parseCategoryInfoFromContent(
    const SceNpCommerce2ContentInfo *contentInfo, SceNpCommerce2CategoryInfo *out);
s32 parseGameSkuFromProduct(
    const SceNpCommerce2GameProductInfo *gameProd, u32 dataType, u32 index,
    SceNpCommerce2GameSkuInfo *out);

static __inline__ __attribute__((always_inline)) u16 bswap16(u16 val) {
    return (u16)((val >> 8) | (val << 8));
}

static __inline__ __attribute__((always_inline)) u32 bswap32(u32 val) {
    return ((val & 0x000000FFu) << 24) |
           ((val & 0x0000FF00u) <<  8) |
           ((val & 0x00FF0000u) >>  8) |
           ((val & 0xFF000000u) >> 24);
}

static __inline__ __attribute__((always_inline)) u32 rotr32(u32 val, u32 shift) {
    return (val >> shift) | (val << (32 - shift));
}

static __inline__ __attribute__((always_inline)) const char *emptyResponseStr(const u8 *bufHead) {
    return (const char *)(bufHead + 4);
}

static __inline__ __attribute__((always_inline)) void initCommonData(
    SceNpCommerce2CommonData *common, u32 version, const u8 *bufHead,
    u32 bufSize, const u8 *data, u32 dataSize) {
    sceKernelMemset(common, 0, sizeof(SceNpCommerce2CommonData));
    common->version = version;
    common->bufHead = bufHead;
    common->bufSize = bufSize;
    common->data = data;
    common->dataSize = dataSize;
}

static __inline__ __attribute__((always_inline)) void initChildCommonData(
    SceNpCommerce2CommonData *common, u32 version, const u8 *bufHead,
    const u8 *data, u32 dataSize) {
    sceKernelMemset(common, 0, sizeof(SceNpCommerce2CommonData));
    common->version = version;
    common->bufHead = bufHead;
    common->data = data;
    common->dataSize = dataSize;
}

static __inline__ __attribute__((always_inline)) const char *formatContentIdPrefixInline(
    const char *src, char *dst, u32 dstSize) {
    const char *cur = src;
    char ch;
    u32 len, maxLen;

    if (*cur != '\0' && *cur != '-') {
        cur++;
        while (*cur != '\0' && *cur != '-')
            cur++;
    }
    ch = *cur;
    if (ch != '\0') {
        cur++;
        ch = *cur;
    }
    if (ch != '\0' && ch != '-') {
        cur++;
        while (*cur != '\0' && *cur != '-')
            cur++;
    }
    len = (u32)(cur - src);
    maxLen = dstSize - 1;
    if (len > maxLen)
        len = maxLen;
    sceKernelMemcpy(dst, src, len);
    dst[len] = '\0';
    return dst;
}

static __inline__ __attribute__((always_inline)) void refreshIdleConnection(SceNpCommerce2Ctx *ctx) {
    u64 now;
    if (sceNpCommerce2_FC47B63C(&now) >= 0) {
        u64 elapsed = now - ctx->lastActivityTime;
        if (elapsed > 9999999ULL)
            sceNpCommerce2_75DF99A9(ctx->httpTmplId, &ctx->httpConnId);
    }
}

#endif /* NP_COMMERCE2_INT_H */
