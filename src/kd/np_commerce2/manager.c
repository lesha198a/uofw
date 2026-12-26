/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNpCommerce2: the lists of contexts and requests and their reference counts.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/np_commerce2), checked against and corrected for the 6.60 module.
 */

#include "np_commerce2_int.h"

/* Subroutine sceNpCommerce2_2AFD0CC7 - Address 0x000032A4 */
s32 sceNpCommerce2_2AFD0CC7(void *mgr, void *ctxPtr, u32 *ctxIdOut, s32 isInternal)
{
    SceNpCommerce2Ctx *ctx = (SceNpCommerce2Ctx *)ctxPtr;
    SceNpCommerce2Ctx *cur;
    u32 count = 0;
    u32 maxCount = (isInternal == 1) ? 4u : 1u;
    s32 intr;
    s32 ret = SCE_NP_COMMERCE2_ERROR_CTX_MAX;
    (void)mgr;

    intr = sceKernelCpuSuspendIntr();
    for (cur = g_ctxList; cur != NULL; cur = cur->next) {
        if ((s32)cur->isInternal == isInternal)
            count++;
    }
    if (count < maxCount) {
        u32 nextId = (g_ctxIdCounter == 0xFFFFu) ? 1u : (g_ctxIdCounter + 1u);
        while (nextId != g_ctxIdCounter) {
            s32 found = 0;
            for (cur = g_ctxList; cur != NULL; cur = cur->next) {
                if (cur->ctxId == nextId) {
                    found = 1;
                    break;
                }
            }
            if (!found)
                break;
            nextId = (nextId == 0xFFFFu) ? 1u : (nextId + 1u);
        }
        ret = SCE_NP_COMMERCE2_ERROR_CTX_ID_EXHAUSTED;
        if (nextId != g_ctxIdCounter) {
            ctx->isInternal = (u32)isInternal;
            ctx->next = g_ctxList;
            g_ctxList = ctx;
            ctx->ctxId = nextId;
            *ctxIdOut = nextId;
            g_ctxIdCounter = nextId;
            ret = 0;
        }
    }
    sceKernelCpuResumeIntr(intr);
    return ret;
}

/* Subroutine sceNpCommerce2_8139E653 - Address 0x000033E4 */
s32 sceNpCommerce2_8139E653(void *mgr, u32 ctxId)
{
    SceNpCommerce2Ctx *cur, *prev = NULL;
    s32 intr;
    s32 ret = SCE_NP_COMMERCE2_ERROR_CTX_NOT_FOUND;
    (void)mgr;

    intr = sceKernelCpuSuspendIntr();
    cur = g_ctxList;
    while (cur != NULL && cur->ctxId != ctxId) {
        prev = cur;
        cur = cur->next;
    }
    if (cur != NULL) {
        if (prev != NULL)
            prev->next = cur->next;
        else
            g_ctxList = cur->next;
        cur->next = NULL;

        cur->flags |= 1u;
        if (cur->refCount == 0 && cur->reqList == NULL) {
            if (cur->httpTmplId != 0)
                sceNpCommerce2_CBA487E9(cur->httpTmplId, cur->httpConnId);
            cur->httpTmplId = 0;
            sceNetFreeInternal(cur);
        }
        ret = 0;
    }
    sceKernelCpuResumeIntr(intr);
    return ret;
}

/* Subroutine sceNpCommerce2_0A6AB496 - Address 0x000034DC */
s32 sceNpCommerce2_0A6AB496(void *mgr, u32 ctxId, void **ctxOut, s32 checkDeleted)
{
    SceNpCommerce2Ctx *cur;
    s32 intr;
    s32 ret = SCE_NP_COMMERCE2_ERROR_CTX_NOT_FOUND;
    (void)mgr;

    intr = sceKernelCpuSuspendIntr();
    cur = g_ctxList;
    while (cur != NULL && cur->ctxId != ctxId)
        cur = cur->next;

    if (cur != NULL && (!checkDeleted || (cur->flags & 1u) == 0)) {
        cur->refCount++;
        *ctxOut = cur;
        ret = 0;
    }
    sceKernelCpuResumeIntr(intr);
    return ret;
}

/* Subroutine sceNpCommerce2_51A88E18 - Address 0x000035A4 */
void sceNpCommerce2_51A88E18(void *ctxPtr)
{
    SceNpCommerce2Ctx *ctx = (SceNpCommerce2Ctx *)ctxPtr;
    if ((ctx->flags & 1u) != 0 && ctx->refCount == 0 && ctx->reqList == NULL) {
        if (ctx->httpTmplId != 0)
            sceNpCommerce2_CBA487E9(ctx->httpTmplId, ctx->httpConnId);
        ctx->httpTmplId = 0;
        sceNetFreeInternal(ctx);
    }
}

/* Subroutine sceNpCommerce2_77BE411B - Address 0x00003614 */
void sceNpCommerce2_77BE411B(void *mgr, void *ctxPtr)
{
    SceNpCommerce2Ctx *ctx = (SceNpCommerce2Ctx *)ctxPtr;
    s32 intr;
    (void)mgr;

    intr = sceKernelCpuSuspendIntr();
    ctx->refCount--;
    if ((ctx->flags & 1u) != 0 && ctx->refCount == 0 && ctx->reqList == NULL) {
        if (ctx->httpTmplId != 0)
            sceNpCommerce2_CBA487E9(ctx->httpTmplId, ctx->httpConnId);
        ctx->httpTmplId = 0;
        sceNetFreeInternal(ctx);
    }
    sceKernelCpuResumeIntr(intr);
}

/* Subroutine sceNpCommerce2_8E80E661 - Address 0x000036A0 */
s32 sceNpCommerce2_8E80E661(void *mgr)
{
    u32 ids[5];
    u32 count = 0;
    u32 idx;
    SceNpCommerce2Ctx *cur;
    s32 intr;

    intr = sceKernelCpuSuspendIntr();
    for (cur = g_ctxList; cur != NULL && count < 5; cur = cur->next)
        ids[count++] = cur->ctxId;
    sceKernelCpuResumeIntr(intr);

    for (idx = 0; idx < count; idx++) {
        sceNpCommerce2_73F9CD9E(mgr, ids[idx]);
        sceNpCommerce2_8139E653(mgr, ids[idx]);
    }
    return 0;
}

/* Subroutine sceNpCommerce2_06618C81 - Address 0x00005034 */
s32 sceNpCommerce2_06618C81(void *mgr, void *reqPtr, u32 ctxId, u32 *reqIdOut)
{
    SceNpCommerce2Req *req = (SceNpCommerce2Req *)reqPtr;
    SceNpCommerce2Ctx *ctx = NULL;
    SceNpCommerce2Req *cur;
    u32 count = 0;
    s32 intr;
    s32 ret;

    intr = sceKernelCpuSuspendIntr();
    ret = sceNpCommerce2_0A6AB496(mgr, ctxId, (void **)&ctx, 1);
    if (ret >= 0) {
        for (cur = ctx->reqList; cur != NULL; cur = cur->next)
            count++;
        u32 maxReqs = (ctx->isInternal == 1) ? 8u : 1u;
        ret = SCE_NP_COMMERCE2_ERROR_REQ_MAX;
        if (count < maxReqs) {
            u32 nextId = (g_reqIdCounter == 0xFFFFu) ? 1u : (g_reqIdCounter + 1u);
            while (nextId != g_reqIdCounter) {
                SceNpCommerce2Ctx *lookupCtx = NULL;
                s32 findRet = sceNpCommerce2_0A6AB496(mgr, ctxId, (void **)&lookupCtx, 0);
                if (findRet >= 0) {
                    SceNpCommerce2Req *iter = lookupCtx->reqList;
                    while (iter != NULL && (u16)iter->reqId != (u16)nextId)
                        iter = iter->next;
                    if (iter == NULL)
                        findRet = SCE_NP_COMMERCE2_ERROR_REQ_NOT_FOUND;
                }
                if (lookupCtx != NULL)
                    sceNpCommerce2_77BE411B(mgr, lookupCtx);
                if (findRet < 0)
                    break;
                nextId = (nextId == 0xFFFFu) ? 1u : (nextId + 1u);
            }
            ret = SCE_NP_COMMERCE2_ERROR_REQ_ID_EXHAUSTED;
            if (nextId != g_reqIdCounter) {
                u32 fullId = (ctxId << 16) | (u16)nextId;
                g_reqIdCounter = nextId;
                req->next = ctx->reqList;
                req->reqId = fullId;
                ctx->reqList = req;
                *reqIdOut = fullId;
                ret = 0;
            }
        }
    }
    if (ctx != NULL)
        sceNpCommerce2_77BE411B(mgr, ctx);
    sceKernelCpuResumeIntr(intr);
    return ret;
}

/* Subroutine sceNpCommerce2_02C307C0 - Address 0x00005248 */
s32 sceNpCommerce2_02C307C0(void *mgr, u32 reqId)
{
    SceNpCommerce2Ctx *ctx = NULL;
    SceNpCommerce2Req *cur, *prev = NULL;
    s32 intr;
    s32 ret;

    intr = sceKernelCpuSuspendIntr();
    ret = sceNpCommerce2_0A6AB496(mgr, reqId >> 16, (void **)&ctx, 0);
    if (ret >= 0) {
        cur = ctx->reqList;
        while (cur != NULL && cur->reqId != reqId) {
            prev = cur;
            cur = cur->next;
        }
        if (cur != NULL) {
            if (prev != NULL)
                prev->next = cur->next;
            else
                ctx->reqList = cur->next;
            cur->next = NULL;
        }
        sceNpCommerce2_77BE411B(mgr, ctx);
        ret = SCE_NP_COMMERCE2_ERROR_REQ_NOT_FOUND;
        if (cur != NULL) {
            if (cur->httpReqId != 0) {
                sceNpCommerce2_63B96D73(cur->httpReqId);
                cur->flags |= 2u;
            }
            cur->flags |= 1u;
            if (cur->refCount == 0 && (cur->flags & 1u) != 0) {
                if (cur->httpReqId != 0)
                    sceNpCommerce2_80A1A7A0(cur->httpReqId);
                cur->httpReqId = 0;
                sceNetFreeInternal(cur);
            }
            ret = 0;
        }
    }
    sceKernelCpuResumeIntr(intr);
    return ret;
}

/* Subroutine sceNpCommerce2_73F9CD9E - Address 0x00005398 */
s32 sceNpCommerce2_73F9CD9E(void *mgr, u32 ctxId)
{
    SceNpCommerce2Ctx *ctx = NULL;
    u32 ids[8];
    u32 count = 0;
    u32 idx;
    s32 intr;
    s32 ret;

    intr = sceKernelCpuSuspendIntr();
    ret = sceNpCommerce2_0A6AB496(mgr, ctxId, (void **)&ctx, 0);
    if (ret < 0) {
        sceKernelCpuResumeIntr(intr);
        return ret;
    }
    SceNpCommerce2Req *cur;
    for (cur = ctx->reqList; cur != NULL && count < 8; cur = cur->next)
        ids[count++] = cur->reqId;
    sceNpCommerce2_77BE411B(mgr, ctx);
    sceKernelCpuResumeIntr(intr);

    for (idx = 0; idx < count; idx++)
        sceNpCommerce2_02C307C0(mgr, ids[idx]);
    return ret;
}

/* Subroutine sceNpCommerce2_851E7844 - Address 0x00005488 */
s32 sceNpCommerce2_851E7844(void *mgr, u32 reqId, void **reqOut)
{
    SceNpCommerce2Ctx *ctx = NULL;
    SceNpCommerce2Req *found = NULL;
    s32 intr;
    s32 ret;

    intr = sceKernelCpuSuspendIntr();
    ret = sceNpCommerce2_0A6AB496(mgr, reqId >> 16, (void **)&ctx, 0);
    if (ret >= 0) {
        SceNpCommerce2Req *cur = ctx->reqList;
        while (cur != NULL && (u16)cur->reqId != (u16)reqId)
            cur = cur->next;
        if (cur != NULL)
            found = cur;
        else
            ret = SCE_NP_COMMERCE2_ERROR_REQ_NOT_FOUND;
    }
    if (ctx != NULL)
        sceNpCommerce2_77BE411B(mgr, ctx);
    if (ret >= 0) {
        found->refCount++;
        *reqOut = found;
    }
    sceKernelCpuResumeIntr(intr);
    return ret;
}

/* Subroutine sceNpCommerce2_8642C532 - Address 0x00005588 */
void sceNpCommerce2_8642C532(void *mgr, void *reqPtr)
{
    SceNpCommerce2Req *req = (SceNpCommerce2Req *)reqPtr;
    s32 intr;
    (void)mgr;

    intr = sceKernelCpuSuspendIntr();
    req->refCount--;
    if (req->refCount == 0 && (req->flags & 1u) != 0) {
        if (req->httpReqId != 0)
            sceNpCommerce2_80A1A7A0(req->httpReqId);
        req->httpReqId = 0;
        sceNetFreeInternal(req);
    }
    sceKernelCpuResumeIntr(intr);
}
