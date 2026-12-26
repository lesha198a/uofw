/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNpCommerce2: contexts, requests and the steps of a request.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/np_commerce2), checked against and corrected for the 6.60 module.
 */

#include "np_commerce2_int.h"

static s32 createReqInternal(u32 ctxId, u16 action, u32 *reqIdOut);
static s32 postProcessResponse(
    SceNpCommerce2Ctx *ctx, SceNpCommerce2Req *req, u8 *buf, u32 bufSize, u32 respSize);

/* Subroutine createCtxInternal - Address 0x00003ED8 */
s32 createCtxInternal(u32 version, u32 *ctxIdOut, s32 isInternal)
{
    if (version >= 3u)
        return SCE_NP_COMMERCE2_ERROR_UNSUPPORTED_VERSION;
    if (ctxIdOut == NULL)
        return SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;

    SceNpCommerce2Ctx *ctx = (SceNpCommerce2Ctx *)sceNetMallocInternal(sizeof(SceNpCommerce2Ctx));
    s32 ret = SCE_NP_COMMERCE2_ERROR_OUT_OF_MEMORY;
    if (ctx != NULL) {
        sceKernelMemset(ctx, 0, sizeof(SceNpCommerce2Ctx));
        ctx->version = version;
        ctx->storeType = (ctx->isInternal == 1) ? 1u : 3u;

        ret = sceNpCommerce2_CCEEA788(&ctx->httpTmplId, &ctx->httpConnId, isInternal);
        if (ret >= 0) {
            ret = sceNpCommerce2_2AFD0CC7(&g_ctxMgr, ctx, ctxIdOut, isInternal);
            if (ret >= 0)
                return ret;
        }
        if (ctx->httpTmplId != 0)
            sceNpCommerce2_CBA487E9(ctx->httpTmplId, ctx->httpConnId);
        sceNetFreeInternal(ctx);
    }
    return ret;
}

/* Subroutine getResultInternal - Address 0x00003FF4 */
s32 getResultInternal(u32 reqId, u8 *buf, u32 bufSize, u32 *fillSizeOut)
{
    SceNpCommerce2Ctx *ctx = NULL;
    SceNpCommerce2Req *req = NULL;
    u8 serverStatus = 0;
    s32 isTrunc = 0;
    s32 expired = 0;
    s32 ret;

    do {
        if (buf == NULL || bufSize == 0 || fillSizeOut == NULL) {
            ret = SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
            break;
        }

        ret = sceNpCommerce2_0A6AB496(&g_ctxMgr, reqId >> 16, (void **)&ctx, 1);
        if (ret < 0)
            break;
        ret = sceNpCommerce2_851E7844(&g_ctxMgr, reqId, (void **)&req);
        if (ret < 0)
            break;

        if ((req->action == 3 || req->action == 4) && ctx->isInternal != 1 &&
            bufSize < SCE_NP_COMMERCE2_RECV_BUF_SIZE) {
            ret = SCE_NP_COMMERCE2_ERROR_INSUFFICIENT_BUFFER;
            break;
        }

        ret = sceNpCommerce2_4D43B84D(req->httpReqId, &ctx->buildVersion);
        if (ret < 0)
            break;

        s32 hdrLen = sceNpCommerce2_C27FEAB1(ctx, req->httpReqId, req->action, &serverStatus, buf, bufSize);
        if (hdrLen < 0) {
            ret = hdrLen;
            break;
        }

        s32 bodyLen = sceNpCommerce2_D4C319C6(req->httpReqId, buf, buf + hdrLen, bufSize, &isTrunc);
        if (bodyLen < 0) {
            ret = bodyLen;
            break;
        }

        if (isTrunc == 1) {
            u16 act = req->action;
            if (act != 3 && act != 5 && act != 7 && act != 53 && act != 54 && act != 55 && act != 76) {
                ret = SCE_NP_COMMERCE2_ERROR_RESPONSE_BUF_TOO_SMALL;
                break;
            }
        }

        ret = sceNpCommerce2_ADAA054C(buf, bufSize, (u32)bodyLen, isTrunc);
        if (ret < 0)
            break;

        *fillSizeOut = (u32)(hdrLen + bodyLen);
        if (serverStatus == 0) {
            postProcessResponse(ctx, req, buf, bufSize, *fillSizeOut);
            ret = 0;
            break;
        }

        ret = SCE_NP_COMMERCE2_ERROR_SERVER_BASE | (u32)serverStatus;
        if (req->action == 38 && ret == (s32)(SCE_NP_COMMERCE2_ERROR_SERVER_BASE | 1)) {
            ret = SCE_NP_COMMERCE2_ERROR_SERVER_CODE_41;
            break;
        }
        if ((req->action == 23 || req->action == 64) && ret == (s32)(SCE_NP_COMMERCE2_ERROR_SERVER_BASE | 1)) {
            ret = SCE_NP_COMMERCE2_ERROR_SERVER_CODE_2B;
            break;
        }

        checkSessionExpiredError(buf, *fillSizeOut, &expired);
        if (expired == 1)
            ret = SCE_NP_COMMERCE2_ERROR_SESSION_EXPIRED;
    } while (0);

    if (req != NULL) {
        if (req->flags & 2u)
            ret = SCE_NP_COMMERCE2_ERROR_ABORTED;
        sceNpCommerce2_8642C532(&g_ctxMgr, req);
    }
    if (ctx != NULL)
        sceNpCommerce2_77BE411B(&g_ctxMgr, ctx);
    return ret;
}

/* Subroutine createSessionStartInternal - Address 0x000042F4 */
s32 createSessionStartInternal(u32 reqId)
{
    SceNpCommerce2Ctx *ctx = NULL;
    SceNpCommerce2Req *req = NULL;
    char consoleId[80];
    char password[48];
    char username[80];
    s32 version;
    s32 ret;

    do {
        ret = sceNpCommerce2_0A6AB496(&g_ctxMgr, reqId >> 16, (void **)&ctx, 1);
        if (ret < 0) break;
        ret = sceNpCommerce2_851E7844(&g_ctxMgr, reqId, (void **)&req);
        if (ret < 0) break;
        ret = sceNpCommerce2_F0900551(ctx, &version);
        if (ret < 0) break;
        ret = sceNpCommerce2_02CADA41(ctx, username, password);
        if (ret < 0) break;
        ret = sceNpCommerce2_157FA8AA(consoleId, 65);
        if (ret < 0) break;

        refreshIdleConnection(ctx);
        ret = sendCreateSessionHttp((s32)ctx->storeType, ctx->httpTmplId, &ctx->httpConnId,
                                    req->action, &req->httpReqId, (u32)version,
                                    username, password, consoleId);
        if (ret >= 0)
            sceNpCommerce2_FC47B63C(&ctx->lastActivityTime);
    } while (0);

    if (req != NULL) {
        if (req->flags & 2u)
            ret = SCE_NP_COMMERCE2_ERROR_ABORTED;
        sceNpCommerce2_8642C532(&g_ctxMgr, req);
    }
    if (ctx != NULL)
        sceNpCommerce2_77BE411B(&g_ctxMgr, ctx);
    return ret;
}

/* Subroutine getCategoryStartInternal - Address 0x000044B0 */
s32 getCategoryStartInternal(
    u32 reqId, const char *categoryId,
    const char *const *rewardIds, u32 rewardCount,
    u32 startPos, u32 maxCount)
{
    SceNpCommerce2Ctx *ctx = NULL;
    SceNpCommerce2Req *req = NULL;
    s32 ret;

    do {
        ret = sceNpCommerce2_0A6AB496(&g_ctxMgr, reqId >> 16, (void **)&ctx, 1);
        if (ret < 0) break;
        ret = sceNpCommerce2_851E7844(&g_ctxMgr, reqId, (void **)&req);
        if (ret < 0) break;

        if (ctx->isInternal == 0 && maxCount > SCE_NP_COMMERCE2_GETCAT_MAX_COUNT) {
            ret = SCE_NP_COMMERCE2_ERROR_INVALID_ARGUMENT;
            break;
        }

        refreshIdleConnection(ctx);
        ret = sendGetCategoryHttp((s32)ctx->storeType, ctx->httpTmplId, &ctx->httpConnId,
                                  req->action, &req->httpReqId, categoryId,
                                  rewardIds, rewardCount, startPos, maxCount);
        if (ret >= 0)
            sceNpCommerce2_FC47B63C(&ctx->lastActivityTime);
    } while (0);

    if (req != NULL) {
        if (req->flags & 2u)
            ret = SCE_NP_COMMERCE2_ERROR_ABORTED;
        sceNpCommerce2_8642C532(&g_ctxMgr, req);
    }
    if (ctx != NULL)
        sceNpCommerce2_77BE411B(&g_ctxMgr, ctx);
    return ret;
}

/* Subroutine coreInit - Address 0x0000466C */
s32 coreInit(const char *envStr, s32 envFlag)
{
    s32 ret = setEnvString(envStr);
    if (ret >= 0) {
        ret = setEnvFlag(envFlag);
        if (ret >= 0) {
            sceKernelMemset(&g_ctxMgr, 0, sizeof(g_ctxMgr));
            return 0;
        }
    }
    return ret;
}

/* Subroutine termCoreContexts - Address 0x000046C0 */
s32 termCoreContexts(void)
{
    return sceNpCommerce2_8E80E661(&g_ctxMgr);
}

/* Subroutine destroyAllContextsInternal - Address 0x000046E0 */
s32 destroyAllContextsInternal(void)
{
    return sceNpCommerce2_8E80E661(&g_ctxMgr);
}

/* Subroutine destroyCtxInternal - Address 0x00004700 */
s32 destroyCtxInternal(u32 ctxId)
{
    SceNpCommerce2Ctx *ctx = NULL;
    s32 ret = sceNpCommerce2_0A6AB496(&g_ctxMgr, ctxId, (void **)&ctx, 1);
    if (ret >= 0)
        ret = sceNpCommerce2_8139E653(&g_ctxMgr, ctxId);
    if (ctx != NULL)
        sceNpCommerce2_77BE411B(&g_ctxMgr, ctx);
    return ret;
}

/* Subroutine destroyReqInternal - Address 0x00004790 */
s32 destroyReqInternal(u32 reqId)
{
    SceNpCommerce2Ctx *ctx = NULL;
    SceNpCommerce2Req *req = NULL;
    s32 ret = sceNpCommerce2_0A6AB496(&g_ctxMgr, reqId >> 16, (void **)&ctx, 1);
    if (ret >= 0) {
        ret = sceNpCommerce2_851E7844(&g_ctxMgr, reqId, (void **)&req);
        if (ret >= 0) {
            sceNpCommerce2_02C307C0(&g_ctxMgr, reqId);
            ret = 0;
        }
    }
    if (req != NULL)
        sceNpCommerce2_8642C532(&g_ctxMgr, req);
    if (ctx != NULL)
        sceNpCommerce2_77BE411B(&g_ctxMgr, ctx);
    return ret;
}

/* Subroutine abortReqInternal - Address 0x0000485C */
s32 abortReqInternal(u32 reqId)
{
    SceNpCommerce2Ctx *ctx = NULL;
    SceNpCommerce2Req *req = NULL;
    s32 ret = sceNpCommerce2_0A6AB496(&g_ctxMgr, reqId >> 16, (void **)&ctx, 1);
    if (ret >= 0) {
        ret = sceNpCommerce2_851E7844(&g_ctxMgr, reqId, (void **)&req);
        if (ret >= 0) {
            sceNpCommerce2_63B96D73(req->httpReqId);
            req->flags |= 2u;
            ret = 0;
        }
    }
    if (req != NULL)
        sceNpCommerce2_8642C532(&g_ctxMgr, req);
    if (ctx != NULL)
        sceNpCommerce2_77BE411B(&g_ctxMgr, ctx);
    return ret;
}

/* Subroutine createSessionCreateReqInternal - Address 0x0000493C */
s32 createSessionCreateReqInternal(u32 ctxId, u32 *reqIdOut)
{
    return createReqInternal(ctxId, 1, reqIdOut);
}

/* Subroutine deleteSessionCreateReqInternal - Address 0x00004960 */
s32 deleteSessionCreateReqInternal(u32 ctxId, u32 *reqIdOut)
{
    return createReqInternal(ctxId, 2, reqIdOut);
}

/* Subroutine deleteSessionStartInternal - Address 0x00004984 */
s32 deleteSessionStartInternal(u32 reqId)
{
    SceNpCommerce2Ctx *ctx = NULL;
    SceNpCommerce2Req *req = NULL;
    s32 ret;

    do {
        ret = sceNpCommerce2_0A6AB496(&g_ctxMgr, reqId >> 16, (void **)&ctx, 1);
        if (ret < 0) break;
        ret = sceNpCommerce2_851E7844(&g_ctxMgr, reqId, (void **)&req);
        if (ret < 0) break;

        refreshIdleConnection(ctx);
        ret = sendDeleteSessionHttp((s32)ctx->storeType, ctx->httpTmplId, &ctx->httpConnId,
                                    req->action, &req->httpReqId);
        if (ret >= 0) {
            sceNpCommerce2_FC47B63C(&ctx->lastActivityTime);
            ctx->sessionLen = 0;
        }
    } while (0);

    if (req != NULL) {
        if (req->flags & 2u)
            ret = SCE_NP_COMMERCE2_ERROR_ABORTED;
        sceNpCommerce2_8642C532(&g_ctxMgr, req);
    }
    if (ctx != NULL)
        sceNpCommerce2_77BE411B(&g_ctxMgr, ctx);
    return ret;
}

/* Subroutine getCategoryCreateReqInternal - Address 0x00004AE0 */
s32 getCategoryCreateReqInternal(u32 ctxId, u32 *reqIdOut)
{
    return createReqInternal(ctxId, 3, reqIdOut);
}

/* Subroutine getProductCreateReqInternal - Address 0x00004B04 */
s32 getProductCreateReqInternal(u32 ctxId, u32 *reqIdOut)
{
    return createReqInternal(ctxId, 4, reqIdOut);
}

/* Subroutine getProductStartInternal - Address 0x00004B28 */
s32 getProductStartInternal(
    u32 reqId, const char *categoryId, const char *productId,
    const char *const *rewardIds, u32 rewardCount)
{
    SceNpCommerce2Ctx *ctx = NULL;
    SceNpCommerce2Req *req = NULL;
    s32 ret;

    do {
        ret = sceNpCommerce2_0A6AB496(&g_ctxMgr, reqId >> 16, (void **)&ctx, 1);
        if (ret < 0) break;
        ret = sceNpCommerce2_851E7844(&g_ctxMgr, reqId, (void **)&req);
        if (ret < 0) break;

        refreshIdleConnection(ctx);
        ret = sendGetProductHttp((s32)ctx->storeType, ctx->httpTmplId, &ctx->httpConnId,
                                 req->action, &req->httpReqId, categoryId,
                                 productId, rewardIds, rewardCount);
        if (ret >= 0)
            sceNpCommerce2_FC47B63C(&ctx->lastActivityTime);
    } while (0);

    if (req != NULL) {
        if (req->flags & 2u)
            ret = SCE_NP_COMMERCE2_ERROR_ABORTED;
        sceNpCommerce2_8642C532(&g_ctxMgr, req);
    }
    if (ctx != NULL)
        sceNpCommerce2_77BE411B(&g_ctxMgr, ctx);
    return ret;
}

/* Subroutine getCachedSessionInternal - Address 0x00004CC0 */
s32 getCachedSessionInternal(
    u32 ctxId, void *buf, u32 bufSize, u32 *sizeOut)
{
    SceNpCommerce2Ctx *ctx = NULL;
    s32 ret = sceNpCommerce2_0A6AB496(&g_ctxMgr, ctxId, (void **)&ctx, 1);
    if (ret >= 0) {
        if (ctx->sessionLen == 0) {
            ret = SCE_NP_COMMERCE2_ERROR_NO_CACHED_SESSION;
        } else if (bufSize < ctx->sessionLen) {
            ret = SCE_NP_COMMERCE2_ERROR_INSUFFICIENT_BUFFER;
        } else {
            sceKernelMemcpy(buf, ctx->sessionBuf, ctx->sessionLen);
            *sizeOut = ctx->sessionLen;
        }
    }
    if (ctx != NULL)
        sceNpCommerce2_77BE411B(&g_ctxMgr, ctx);
    return ret;
}

/* Subroutine createReqInternal - Address 0x00004DA0 */
static s32 createReqInternal(u32 ctxId, u16 action, u32 *reqIdOut)
{
    SceNpCommerce2Ctx *ctx = NULL;
    SceNpCommerce2Req *req = NULL;
    s32 ret = sceNpCommerce2_0A6AB496(&g_ctxMgr, ctxId, (void **)&ctx, 1);
    if (ret >= 0) {
        req = (SceNpCommerce2Req *)sceNetMallocInternal(sizeof(SceNpCommerce2Req));
        if (req == NULL) {
            ret = SCE_NP_COMMERCE2_ERROR_OUT_OF_MEMORY;
        } else {
            sceKernelMemset(req, 0, sizeof(SceNpCommerce2Req));
            req->action = action;
            ret = sceNpCommerce2_06618C81(&g_ctxMgr, req, ctxId, reqIdOut);
            if (ret < 0)
                sceNetFreeInternal(req);
        }
    }
    if (ctx != NULL)
        sceNpCommerce2_77BE411B(&g_ctxMgr, ctx);
    return ret;
}

/* Subroutine postProcessResponse - Address 0x00004EA8 */
static s32 postProcessResponse(
    SceNpCommerce2Ctx *ctx, SceNpCommerce2Req *req, u8 *buf, u32 bufSize, u32 respSize)
{
    SceNpCommerce2AccountInfo acctInfo;
    SceNpCommerce2SessionResultEx sessRes;
    u16 action = req->action;

    if (action == 49 || action == 1 || action == 66) {
        s32 ret;
        if (action == 49)
            ret = parseSessionResultEx(&sessRes, buf, respSize);
        else
            ret = parseCreateSessionResult((SceNpCommerce2CreateSessionResult *)&sessRes, buf, respSize);
        if (ret >= 0 && parseAccountInfo(&sessRes.commonData, &acctInfo) >= 0) {
            sceNetStrncpy(ctx->country, acctInfo.countryCode, 4);
            ctx->country[3] = '\0';
            sceNetStrncpy(ctx->lang, acctInfo.langCode, 4);
            ctx->country[3] = '\0'; /* The original ends the country again here, not the language. */
            sceNpCommerce2_F8D175FA(buf, bufSize, ctx->country, ctx->lang);
        }
        action = req->action;
    }

    if (action == 49 || action == 1 || action == 29 || action == 61 || action == 66) {
        if (respSize <= 1024u) {
            ctx->sessionLen = respSize;
            sceKernelMemcpy(ctx->sessionBuf, buf, respSize);
        } else {
            ctx->sessionLen = 0;
        }
    }
    return 0;
}
