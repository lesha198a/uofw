/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNpCommerce2: the client of the PlayStation Store "Commerce2" service.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/np_commerce2), checked against and corrected for the 6.60 module.
 */

#ifndef NP_COMMERCE2_H
#define NP_COMMERCE2_H

#include <common/types.h>

/* Errors. */
#define SCE_NP_COMMERCE2_ERROR_NOT_INITIALIZED             0x80550F01
#define SCE_NP_COMMERCE2_ERROR_ALREADY_INITIALIZED         0x80550F02
#define SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT            0x80550F03
#define SCE_NP_COMMERCE2_ERROR_UNSUPPORTED_VERSION         0x80550F04
#define SCE_NP_COMMERCE2_ERROR_CTX_MAX                     0x80550F05
#define SCE_NP_COMMERCE2_ERROR_INVALID_INDEX               0x80550F06
#define SCE_NP_COMMERCE2_ERROR_OUT_OF_MEMORY               0x80550F0B
#define SCE_NP_COMMERCE2_ERROR_CTX_NOT_FOUND               0x80550F0C
#define SCE_NP_COMMERCE2_ERROR_CTX_ID_EXHAUSTED            0x80550F0D
#define SCE_NP_COMMERCE2_ERROR_REQ_NOT_FOUND               0x80550F0E
#define SCE_NP_COMMERCE2_ERROR_REQ_ID_EXHAUSTED            0x80550F0F
#define SCE_NP_COMMERCE2_ERROR_ABORTED                     0x80550F10
#define SCE_NP_COMMERCE2_ERROR_FORMAT                      0x80550F11
#define SCE_NP_COMMERCE2_ERROR_RESPONSE_BUF_TOO_SMALL      0x80550F12
#define SCE_NP_COMMERCE2_ERROR_UNEXPECTED_EOF              0x80550F13
#define SCE_NP_COMMERCE2_ERROR_INVALID_RESPONSE            0x80550F14
#define SCE_NP_COMMERCE2_ERROR_CONSOLE_ID                  0x80550F15
#define SCE_NP_COMMERCE2_ERROR_SERVER_MAINTENANCE          0x80550F16
#define SCE_NP_COMMERCE2_ERROR_SERVER_ERROR                0x80550F17
#define SCE_NP_COMMERCE2_ERROR_INSUFFICIENT_BUFFER         0x80550F18
#define SCE_NP_COMMERCE2_ERROR_REQ_MAX                     0x80550F19
#define SCE_NP_COMMERCE2_ERROR_INVALID_ACTION              0x80550F81
#define SCE_NP_COMMERCE2_ERROR_INVALID_VERSION             0x80550F83
#define SCE_NP_COMMERCE2_ERROR_TLV_NOT_FOUND               0x80550F87
#define SCE_NP_COMMERCE2_ERROR_TLV_SHORT_HEADER            0x80550F88
#define SCE_NP_COMMERCE2_ERROR_TLV_SHORT_MIN               0x80550F89
#define SCE_NP_COMMERCE2_ERROR_TLV_TRUNCATED               0x80550F8A
#define SCE_NP_COMMERCE2_ERROR_ENV_NULL                    0x80550F8B
#define SCE_NP_COMMERCE2_ERROR_ENV_TOO_LONG                0x80550F8C
#define SCE_NP_COMMERCE2_ERROR_CONTENT_LEN_OVERFLOW        0x80550F90
#define SCE_NP_COMMERCE2_ERROR_NO_CACHED_SESSION           0x80550F91
#define SCE_NP_COMMERCE2_ERROR_SESSION_EXPIRED             0x80550F93
#define SCE_NP_COMMERCE2_ERROR_INVALID_STORE_TYPE          0x80550F96
#define SCE_NP_COMMERCE2_ERROR_SERVER_BASE                 0x80551000
#define SCE_NP_COMMERCE2_ERROR_SERVER_CODE_2B              0x8055102B
#define SCE_NP_COMMERCE2_ERROR_SERVER_CODE_41              0x80551041

#define SCE_NP_COMMERCE2_RECV_BUF_SIZE                (256 * 1024)
#define SCE_NP_COMMERCE2_GETCAT_MAX_COUNT             60u

#define SCE_NP_COMMERCE2_SYM_POS_PRE                  0u
#define SCE_NP_COMMERCE2_SYM_POS_POST                 1u

#define SCE_NP_COMMERCE2_CONTENT_RATING_DESC_TYPE_ICON 1u
#define SCE_NP_COMMERCE2_CONTENT_RATING_DESC_TYPE_TEXT 2u

#define SCE_NP_COMMERCE2_CAT_DATA_TYPE_THIN           0
#define SCE_NP_COMMERCE2_CAT_DATA_TYPE_NORMAL         1
#define SCE_NP_COMMERCE2_GAME_PRODUCT_DATA_TYPE_THIN  0
#define SCE_NP_COMMERCE2_GAME_PRODUCT_DATA_TYPE_NORMAL 1
#define SCE_NP_COMMERCE2_GAME_SKU_DATA_TYPE_THIN      0
#define SCE_NP_COMMERCE2_GAME_SKU_DATA_TYPE_NORMAL    1

#define SCE_NP_COMMERCE2_EPOCH_TICK_OFFSET            62135596800000000ULL

/* Structures. */

typedef struct SceNpCommerce2ResponseHeader {
    u32 version;                /* +0x00 */
    char emptyStr[4];           /* +0x04 */
    u32 bodySize;               /* +0x08 */
    u32 isTruncated;            /* +0x0C */
    u32 buildVersion;           /* +0x10 */
    char country[4];            /* +0x14 */
    char lang[4];               /* +0x18 */
    char decimalLetter[4];      /* +0x1C */
    char thousandSeparator[4];  /* +0x20 */
    u32 reserved[5];            /* +0x24..+0x37 */
} SceNpCommerce2ResponseHeader; /* 56 bytes */

typedef struct SceNpCommerce2CommonData {
    u32 version;                /* +0x00 */
    const u8 *bufHead;          /* +0x04 */
    u32 bufSize;                /* +0x08 */
    const u8 *data;             /* +0x0C */
    u32 dataSize;               /* +0x10 */
    const u8 *subData;          /* +0x14 */
    u32 overflow;               /* +0x18 */
    u32 reserved[3];            /* +0x1C..+0x27 */
} SceNpCommerce2CommonData;     /* 40 bytes */

typedef struct SceNpCommerce2Range {
    u32 startPosition;          /* +0x00 */
    u32 count;                  /* +0x04 */
    u32 totalCountOfResults;    /* +0x08 */
} SceNpCommerce2Range;          /* 12 bytes */

typedef struct SceNpCommerce2CreateSessionResult {
    SceNpCommerce2CommonData commonData; /* +0x00 */
    u32 countOfCurrencyInfo;             /* +0x28 */
} SceNpCommerce2CreateSessionResult;     /* 44 bytes */

typedef struct SceNpCommerce2SessionResultEx {
    SceNpCommerce2CommonData commonData; /* +0x00 */
    u32 countOfCurrencyInfo;             /* +0x28 */
    u32 countOfServiceInfo;              /* +0x2C */
    u32 countOfPaymentMethod;            /* +0x30 */
    const char *noticeText;              /* +0x34 */
} SceNpCommerce2SessionResultEx;         /* 56 bytes */

typedef struct SceNpCommerce2AccountInfo {
    SceNpCommerce2CommonData commonData; /* +0x00 */
    char accountIdHex[20];               /* +0x28 */
    const char *onlineId;                /* +0x3C */
    const char *countryCode;             /* +0x40 */
    const char *langCode;                /* +0x44 */
    u32 walletBalance;                   /* +0x48 */
    const char *accountName;             /* +0x4C */
    u32 isSubAccount;                    /* +0x50 */
    u32 spendingLimit;                   /* +0x54 */
} SceNpCommerce2AccountInfo;             /* 88 bytes */

typedef struct SceNpCommerce2CurrencyInfo {
    SceNpCommerce2CommonData commonData; /* +0x00 */
    const char *currencyCode;            /* +0x28 */
    const char *currencySymbol;          /* +0x2C */
    u16 decimals;                        /* +0x30 */
    u16 pad;                             /* +0x32 */
    u32 minTopupAmount;                  /* +0x34 */
    u32 maxWalletBalance;                /* +0x38 */
    u32 countOfTopupAmount;              /* +0x3C */
    u32 symbolPosition;                  /* +0x40 */
    u32 symbolWithSpace;                 /* +0x44 */
    u32 currencyAttr;                    /* +0x48 */
    const char *thousandSeparator;       /* +0x4C */
    const char *decimalLetter;           /* +0x50 */
} SceNpCommerce2CurrencyInfo;            /* 84 bytes */

typedef struct SceNpCommerce2WalletInfo {
    SceNpCommerce2CommonData commonData; /* +0x00 */
    u32 isCreditCardRegistered;          /* +0x28 */
} SceNpCommerce2WalletInfo;              /* 44 bytes */

typedef struct SceNpCommerce2TopupAmountInfo {
    SceNpCommerce2CommonData commonData; /* +0x00 */
    u32 amount;                          /* +0x28 */
} SceNpCommerce2TopupAmountInfo;         /* 44 bytes */

typedef struct SceNpCommerce2ContentRatingDescriptor {
    SceNpCommerce2CommonData commonData; /* +0x00 */
    u32 descriptorType;                  /* +0x28 */
    const char *imageUrl;                /* +0x2C */
    const char *contentRatingDescription;/* +0x30 */
} SceNpCommerce2ContentRatingDescriptor; /* 52 bytes */

typedef struct SceNpCommerce2ContentRatingInfo {
    SceNpCommerce2CommonData commonData; /* +0x00 */
    const char *ratingSystemId;          /* +0x28 */
    const char *imageUrl;                /* +0x2C */
    u32 countOfContentRatingDescriptor;  /* +0x30 */
} SceNpCommerce2ContentRatingInfo;       /* 52 bytes */

typedef struct SceNpCommerce2CategoryInfo {
    SceNpCommerce2CommonData commonData; /* +0x00 */
    s32 dataType;                        /* +0x28 */
    const char *categoryId;              /* +0x2C */
    u64 releaseDate;                     /* +0x30 */
    const char *categoryName;            /* +0x38 */
    const char *categoryDescription;     /* +0x3C */
    const char *imageUrl;                /* +0x40 */
    const char *spName;                  /* +0x44 */
    u32 countOfSubCategory;              /* +0x48 */
    u32 countOfProduct;                  /* +0x4C */
} SceNpCommerce2CategoryInfo;            /* 80 bytes */

typedef struct SceNpCommerce2GameProductInfo {
    SceNpCommerce2CommonData commonData; /* +0x00 */
    s32 dataType;                        /* +0x28 */
    const char *productId;               /* +0x2C */
    u32 countOfSku;                      /* +0x30 */
    u32 pad;                             /* +0x34 */
    u64 releaseDate;                     /* +0x38 */
    const char *productName;             /* +0x40 */
    const char *productShortDescription; /* +0x44 */
    const char *imageUrl;                /* +0x48 */
    const char *spName;                  /* +0x4C */
    const char *productLongDescription;  /* +0x50 */
    const char *legalDescription;        /* +0x54 */
    u32 productAttr;                     /* +0x58 */
    u32 reserved[9];                     /* +0x5C..+0x7F */
} SceNpCommerce2GameProductInfo;         /* 128 bytes (88 bytes pre-6.03) */

typedef struct SceNpCommerce2GameSkuInfo {
    SceNpCommerce2CommonData commonData; /* +0x00 */
    s32 dataType;                        /* +0x28 */
    const char *skuId;                   /* +0x2C */
    u32 skuType;                         /* +0x30 */
    u32 countUntilExpiration;            /* +0x34 */
    u32 timeUntilExpiration;             /* +0x38 */
    u32 purchasabilityFlag;              /* +0x3C */
    u32 annotation;                      /* +0x40 */
    u32 downloadable;                    /* +0x44 */
    u32 price;                           /* +0x48 */
    const char *skuName;                 /* +0x4C */
    const char *productId;               /* +0x50 */
    const char *contentLinkUrl;          /* +0x54 */
    u32 countOfRewardInfo;               /* +0x58 */
    u32 skuAttr;                         /* +0x5C */
    u32 salesType;                       /* +0x60 */
    u32 firstPlayExpiration;             /* +0x64 */
    u32 countOfApplicableRewardInfo;     /* +0x68 */
    u32 countOfGameSkuEntitlementInfo;   /* +0x6C */
    u32 reserved[3];                     /* +0x70..+0x7B */
} SceNpCommerce2GameSkuInfo;             /* 124 bytes (88 bytes pre-6.00) */

typedef struct SceNpCommerce2GetCategoryContentsResult {
    SceNpCommerce2CommonData commonData; /* +0x00 */
    SceNpCommerce2Range rangeOfContents; /* +0x28 */
} SceNpCommerce2GetCategoryContentsResult; /* 52 bytes */

typedef struct SceNpCommerce2GetProductInfoResult {
    SceNpCommerce2CommonData commonData; /* +0x00 */
} SceNpCommerce2GetProductInfoResult;    /* 40 bytes */

typedef struct SceNpCommerce2ContentInfo {
    SceNpCommerce2CommonData commonData; /* +0x00 */
    u32 contentType;                     /* +0x28 */
} SceNpCommerce2ContentInfo;             /* 44 bytes */

typedef struct SceNpCommerce2ProductInfo {
    SceNpCommerce2CommonData commonData; /* +0x00 */
    u32 productType;                     /* +0x28 */
} SceNpCommerce2ProductInfo;             /* 44 bytes */

typedef struct SceNpCommerce2SessionInfo {
    char currencyCode[4];                /* +0x00 */
    u32 decimals;                        /* +0x04 */
    char currencySymbol[4];              /* +0x08 */
    u32 symbolPosition;                  /* +0x0C */
    u32 symbolWithSpace;                 /* +0x10 */
    char thousandSeparator[5];           /* +0x14 */
    char decimalLetter[5];               /* +0x19 */
    u8 padding[2];                       /* +0x1E */
    u32 reserved[4];                     /* +0x20..+0x2F */
} SceNpCommerce2SessionInfo;             /* 48 bytes (8 bytes pre-6.00) */

/* Functions. The library exports them by NID only; the names are unknown. */

s32 sceNpCommerce2_005B5F20(u32 reqId, const char *categoryId, const char *productId);
s32 sceNpCommerce2_02C307C0(void *mgr, u32 reqId);
s32 sceNpCommerce2_02CADA41(void *ctx, char *username, char *password);
s32 sceNpCommerce2_05E7AFBC(const SceNpCommerce2ContentInfo *contentInfo, SceNpCommerce2GameProductInfo *gameProd);
s32 sceNpCommerce2_06618C81(void *mgr, void *reqPtr, u32 ctxId, u32 *reqIdOut);
s32 sceNpCommerce2_0A6AB496(void *mgr, u32 ctxId, void **ctxOut, s32 checkDeleted);
s32 sceNpCommerce2_0E9956E3(void);
s32 sceNpCommerce2_157FA8AA(char *consoleId, u32 size);
s32 sceNpCommerce2_1888A9FE(u32 reqId);
s32 sceNpCommerce2_1C85ED88(const SceNpCommerce2SessionInfo *sessionInfo, char *outBuf, u32 outBufSize, u32 price);
s32 sceNpCommerce2_1C952DCB(const SceNpCommerce2GetProductInfoResult *res, SceNpCommerce2GameProductInfo *gameProd);
s32 sceNpCommerce2_1D9C32C0(const SceNpCommerce2ProductInfo *productInfo,
    SceNpCommerce2GameProductInfo *gameProductInfo);
s32 sceNpCommerce2_22CEC5E2(char *out, s32 outSize, u64 val, s32 isDecimal);
s32 sceNpCommerce2_287B6FB3(const SceNpCommerce2CreateSessionResult *res, u32 idx, SceNpCommerce2CurrencyInfo *info);
s32 sceNpCommerce2_2AFD0CC7(void *mgr, void *ctxPtr, u32 *ctxIdOut, s32 isInternal);
s32 sceNpCommerce2_2B25F6E9(u32 reqId);
s32 sceNpCommerce2_3371D5F1(u32 ctxId, u32 *reqId);
s32 sceNpCommerce2_3546C737(const u8 *buf, u32 bufLen, u16 tag, u16 *valLenOut, u32 *countOut, s32 allowTrunc);
s32 sceNpCommerce2_3755FC84(const SceNpCommerce2ContentRatingInfo *ratingInfo, u32 idx,
    SceNpCommerce2ContentRatingDescriptor *desc);
s32 sceNpCommerce2_382803C8(s32 tmplId, s32 storeType, s32 action, const char *dir,
                            const char *actionName, const char *cookie,
                            s32 *connIdInOut, s32 *reqIdOut, u64 contentLength);
s32 sceNpCommerce2_3D88DCCA(const SceNpCommerce2ContentInfo *contentInfo, SceNpCommerce2ProductInfo *productInfo);
s32 sceNpCommerce2_3F6D413C(const u8 *buf, u32 bufLen, u16 tag, u16 *valLenOut, u32 *countOut);
void sceNpCommerce2_4484DB5A(const char *src, char *dst, u32 dstSize);
s32 sceNpCommerce2_44B8A9A9(s32 httpReqId, void *buf, u32 size);
s32 sceNpCommerce2_460A1D92(char *out, u32 outSize);
s32 sceNpCommerce2_48D77A66(SceNpCommerce2CreateSessionResult *res, const void *buf, u32 bufSize);
s32 sceNpCommerce2_490210E0(void);
s32 sceNpCommerce2_4D43B84D(s32 httpReqId, u32 *buildVerInOut);
s32 sceNpCommerce2_4DB0E04F(const SceNpCommerce2CommonData *res, SceNpCommerce2WalletInfo *walletInfo);
s32 sceNpCommerce2_4ECD4503(u32 ctxId, u32 *reqId);
void sceNpCommerce2_51A88E18(void *ctxPtr);
s32 sceNpCommerce2_54FE8871(const SceNpCommerce2GetCategoryContentsResult *res, SceNpCommerce2CategoryInfo *info);
s32 sceNpCommerce2_57C8BD4E(const SceNpCommerce2ContentInfo *contentInfo, SceNpCommerce2CategoryInfo *info);
s32 sceNpCommerce2_590A3229(SceNpCommerce2SessionInfo *sessionInfoOut, const void *buf, u32 bufSize);
s32 sceNpCommerce2_5BDD4913(void);
s32 sceNpCommerce2_5C691546(const SceNpCommerce2GetProductInfoResult *res, SceNpCommerce2ProductInfo *productInfo);
s32 sceNpCommerce2_5D8C2D99(u32 ctxId, u32 *reqId);
s32 sceNpCommerce2_63B96D73(s32 httpReqId);
s32 sceNpCommerce2_6592FE83(const SceNpCommerce2ContentRatingInfo *ratingInfo, u32 idx,
    SceNpCommerce2ContentRatingDescriptor *desc);
s32 sceNpCommerce2_66EC0829(char *out, u32 outSize, const char *in, u32 inLen, u32 *outLen);
s32 sceNpCommerce2_6795EE19(const SceNpCommerce2CommonData *currInfo, u32 idx,
    SceNpCommerce2TopupAmountInfo *topupInfo);
s32 sceNpCommerce2_69FEA1C8(const u8 *buf, u32 bufLen, u16 tag, u16 *valLenOut, SceNpCommerce2Range *rangeOut,
    s32 allowTrunc);
s32 sceNpCommerce2_6A2AE572(const SceNpCommerce2GameProductInfo *gameProd, SceNpCommerce2ContentRatingInfo *ratingInfo);
s32 sceNpCommerce2_6F1FE37F(u32 version, u32 *ctxId);
s32 sceNpCommerce2_73F9CD9E(void *mgr, u32 ctxId);
s32 sceNpCommerce2_75DF99A9(s32 tmplId, s32 *connIdInOut);
void sceNpCommerce2_77BE411B(void *mgr, void *ctxPtr);
s32 sceNpCommerce2_7B00DE40(u32 ctxId, u32 *reqId);
s32 sceNpCommerce2_7EB30CAA(u32 ctxId, void *buf, u32 bufSize, u32 *sizeOut);
s32 sceNpCommerce2_8026FA46(u32 version, u32 *ctxId);
s32 sceNpCommerce2_80A1A7A0(s32 httpReqId);
s32 sceNpCommerce2_80A7AFDB(u32 reqId, void *buf, u32 bufSize, u32 *fillSize);
s32 sceNpCommerce2_8139E653(void *mgr, u32 ctxId);
s32 sceNpCommerce2_851E7844(void *mgr, u32 reqId, void **reqOut);
void sceNpCommerce2_8642C532(void *mgr, void *reqPtr);
s32 sceNpCommerce2_8E80E661(void *mgr);
s32 sceNpCommerce2_993C29DB(const SceNpCommerce2ProductInfo *productInfo,
    SceNpCommerce2GameProductInfo *gameProductInfo);
s32 sceNpCommerce2_A5A34EA4(void);
s32 sceNpCommerce2_AA4A1E3D(u32 reqId, void *buf, u32 bufSize, u32 *fillSize);
s32 sceNpCommerce2_ADAA054C(u8 *buf, u32 bufSize, u32 bodyLen, s32 isTruncated);
s32 sceNpCommerce2_AE614CC6(s32 httpReqId, const void *data, u32 size);
s32 sceNpCommerce2_AED78BDE(u32 reqId, void *buf, u32 bufSize, u32 *fillSize);
s32 sceNpCommerce2_B0D7AA90(const SceNpCommerce2GetCategoryContentsResult *res, u32 index,
    SceNpCommerce2ContentInfo *info);
s32 sceNpCommerce2_B7911D82(void);
s32 sceNpCommerce2_BC61FFC8(u32 reqId, void *buf, u32 bufSize, u32 *fillSize);
s32 sceNpCommerce2_C27FEAB1(void *ctxPtr, s32 httpReqId, s32 action, u8 *statusOut, u8 *buf, u32 bufSize);
s32 sceNpCommerce2_C3A3EAED(u32 ctxId);
s32 sceNpCommerce2_C5505A19(const SceNpCommerce2CategoryInfo *catInfo, SceNpCommerce2ContentRatingInfo *ratingInfo);
s32 sceNpCommerce2_C7F32242(u32 reqId);
s32 sceNpCommerce2_CBA487E9(s32 tmplId, s32 connId);
s32 sceNpCommerce2_CCEEA788(s32 *tmplIdOut, s32 *connIdOut, s32 enableCookie);
s32 sceNpCommerce2_CEAB1829(SceNpCommerce2GetCategoryContentsResult *res, const void *buf, u32 bufSize);
s32 sceNpCommerce2_D4C319C6(s32 httpReqId, u8 *bufBase, u8 *bufCur, u32 bufSize, s32 *truncatedOut);
s32 sceNpCommerce2_D5932A6C(void *ctx, char *countryOut, u32 countrySize, u32 *langOut);
s32 sceNpCommerce2_DA206690(u32 reqId);
s32 sceNpCommerce2_DD6758FA(u32 reqId, const char *categoryId, u32 startPos, u32 maxCount);
s32 sceNpCommerce2_E3455E27(const u8 *buf, u32 bufLen, u16 tag, u16 minLen, u16 *valLenOut);
void sceNpCommerce2_E3EC9E14(const char *tag, const char *const *ids, u32 count);
s32 sceNpCommerce2_ED85ACCE(void);
s32 sceNpCommerce2_EE7255FE(s32 unused, u8 *outToken);
s32 sceNpCommerce2_F0900551(void *ctxPtr, s32 *versionOut);
s32 sceNpCommerce2_F2278B90(const SceNpCommerce2GameProductInfo *gameProd, u32 index,
    SceNpCommerce2GameSkuInfo *skuInfo);
s32 sceNpCommerce2_F297AB9C(u32 ctxId);
s32 sceNpCommerce2_F8D175FA(u8 *buf, u32 bufSize, const char *country, const char *lang);
s32 sceNpCommerce2_FC30C19E(SceNpCommerce2GetProductInfoResult *res, const void *buf, u32 bufSize);
s32 sceNpCommerce2_FC47B63C(u64 *timeOut);
s32 sceNpCommerce2_FC687AC7(const u8 *buf, u32 bufLen, u16 tag, u16 minLen, u16 *valLenOut, s32 allowTrunc);

#endif /* NP_COMMERCE2_H */
