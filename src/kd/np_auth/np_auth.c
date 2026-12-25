/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNpAuth: requests authentication tickets from the PlayStation Network. This file holds the memory pool, the
 * exported request API and the worker thread.
 */

#include <common_imp.h>
#include <modulemgr_user.h>
#include <threadman_kernel.h>
#include <usersystemlib_kernel.h>
#include <interruptman.h>

#include "np_auth_int.h"

SCE_MODULE_INFO("sceNpAuth", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 3);
SCE_SDK_VERSION(SDK_VERSION);

/* .data */
static SceUID g_vplId = -1; // 0x00003890
static s32 g_maxAllocSize = -1; // 0x00003894

/* .bss */
static SceUID g_mbxId; // 0x00003900
static SceSize g_stackSize; // 0x00003904
static SceUID g_threadId; // 0x00003908
s32 g_isInit; // 0x0000390C

static s32 npAuthWorkerThread(SceSize args, void *argp);

/* Subroutine npAuthMemInit - Address 0x00000000 */
static s32 npAuthMemInit(SceUID partitionId, SceSize size, const char *name)
{
    s32 ret;

    ret = sceKernelCreateVpl(name, partitionId, 0, size, NULL);
    if (ret >= 0) {
        g_vplId = ret;
        g_maxAllocSize = 0;
    }
    return ret;
}

/* Subroutine npAuthMemEnd - Address 0x00000044 */
static void npAuthMemEnd(void)
{
    if (g_vplId > 0) {
        sceKernelDeleteVpl(g_vplId);
        g_vplId = -1;
    }
}

/* Subroutine npAuthMemGetStat - Address 0x00000080 */
static s32 npAuthMemGetStat(SceNpAuthMemoryStat *stat)
{
    SceKernelVplInfo info;
    s32 ret;

    if (stat == NULL)
        return SCE_NP_AUTH_ERROR_MEMSTAT_INVALID_ARGUMENT;

    info.size = sizeof(info);
    ret = sceKernelReferVplStatus(g_vplId, &info);
    if (ret >= 0) {
        sceKernelMemset(stat, 0, sizeof(*stat));
        stat->npMaxMemSize = g_maxAllocSize;
        stat->npFreeMemSize = info.freeSize;
        stat->npMemSize = info.poolSize;
        ret = 0;
    }
    return ret;
}

/* Subroutine npAuthMalloc - Address 0x00000104 */
void *npAuthMalloc(SceSize size)
{
    SceKernelVplInfo info;
    void *data;
    void *ptr;

    ptr = NULL;
    if (sceKernelTryAllocateVpl(g_vplId, size, &data) >= 0) {
        info.size = sizeof(info);
        if (sceKernelReferVplStatus(g_vplId, &info) == 0) {
            if (g_maxAllocSize < info.poolSize - info.freeSize)
                g_maxAllocSize = info.poolSize - info.freeSize;
        }
        ptr = data;
    }
    return ptr;
}

/* Subroutine npAuthFree - Address 0x00000178 */
void npAuthFree(void *ptr)
{
    if (ptr != NULL)
        sceKernelFreeVpl(g_vplId, ptr);
}

/* Stops the worker thread and releases everything, shared by the initialization failure path and the termination. */
static inline void npAuthStop(void)
{
    NpAuthRequest req;

    g_stackSize = 0;
    npAuthMemEnd();

    sceKernelMemset(&req, 0, sizeof(req));
    req.msg.id = 0;
    if (g_mbxId > 0)
        sceKernelSendMbx(g_mbxId, &req.msg);

    if (g_threadId > 0) {
        if (sceKernelWaitThreadEnd(g_threadId, NULL) >= 0)
            sceKernelDeleteThread(g_threadId);
        sceNetFreeThreadinfo(g_threadId);
        g_threadId = 0;
    }

    if (g_mbxId > 0) {
        sceKernelDeleteMbx(g_mbxId);
        g_mbxId = 0;
    }
}

/* Subroutine sceNpAuth_A1DE86F8 - Address 0x000001A0 */
s32 sceNpAuth_A1DE86F8(SceSize poolSize, SceSize stackSize, s32 threadPriority)
{
    SceKernelThreadOptParam opt;
    s32 partitionId;
    s32 ret;

    if (_sceKernelCheckThreadStack() < 0xFD0)
        return SCE_NP_AUTH_ERROR_STACK_OVERFLOW;
    if (stackSize < 0x3800)
        return SCE_NP_AUTH_ERROR_STACK_SIZE_TOO_SMALL;

    ret = SCE_NP_AUTH_ERROR_ALREADY_INITIALIZED;
    if (g_isInit <= 0) {
        ret = sceKernelCreateMbx("SceNpAuthWorker", 0, NULL);
        if (ret >= 0) {
            g_mbxId = ret;
            ret = sceKernelQueryMemoryInfo(&g_isInit, &partitionId, NULL);
            if (ret >= 0) {
                ret = npAuthMemInit(partitionId, poolSize, "SceAuthMain");
                if (ret >= 0) {
                    g_stackSize = stackSize;
                    sceKernelMemset(&opt, 0, sizeof(opt));
                    opt.size = sizeof(opt);
                    opt.stackMpid = partitionId;
                    ret = sceKernelCreateThread("SceNpAuthWorker", npAuthWorkerThread, threadPriority, stackSize, 0,
                                                &opt);
                    if (ret >= 0) {
                        g_threadId = ret;
                        ret = sceKernelStartThread(ret, 0, NULL);
                        if (ret >= 0) {
                            g_isInit = 1;
                            return 0;
                        }
                    }
                }
            }
        }
    }

    npAuthStop();
    return ret;
}

static inline s32 npAuthSetCookie(s32 id, const void *cookie, SceSize cookieSize)
{
    NpAuthRequest *req;

    if (g_isInit == 0)
        return SCE_NP_AUTH_ERROR_NOT_INITIALIZED;

    req = npAuthRequestFind(id, NULL);
    if (req == NULL)
        return SCE_NP_AUTH_ERROR_NOT_FOUND;

    return npAuthRequestSetCookie(req, cookie, cookieSize);
}

static inline s32 npAuthSetEntitlement(s32 id, const char *entitlementId, u32 consumedCount)
{
    NpAuthRequest *req;

    if (g_isInit == 0)
        return SCE_NP_AUTH_ERROR_NOT_INITIALIZED;

    req = npAuthRequestFind(id, NULL);
    if (req == NULL)
        return SCE_NP_AUTH_ERROR_NOT_FOUND;

    return npAuthRequestSetEntitlement(req, entitlementId, consumedCount);
}

/* The state of a request only moves forward. */
static inline void npAuthSetState(NpAuthRequest *req, u8 state)
{
    s32 intr;

    intr = sceKernelCpuSuspendIntr();
    if (req->state <= state)
        req->state = state;
    sceKernelCpuResumeIntr(intr);
}

/* Subroutine sceNpAuth_CD86A656 - Address 0x000003A8 */
s32 sceNpAuth_CD86A656(SceNpAuthRequestParam *param)
{
    char loginId[0x50];
    char password[0x30];
    s32 id;
    s32 ret;

    id = 0;
    if (_sceKernelCheckThreadStack() < 0xF70)
        return SCE_NP_AUTH_ERROR_STACK_OVERFLOW;
    if (param == NULL || param->size != sizeof(*param))
        return SCE_NP_AUTH_ERROR_INVALID_ARGUMENT;
    if (g_isInit == 0)
        return SCE_NP_AUTH_ERROR_NOT_INITIALIZED;

    ret = sceNpAuth_CE85B3B8(&id, &param->version, param->serviceId, 0);
    if (ret < 0)
        goto error;

    ret = sceNp_B819A0C8(loginId, password, 0);
    if (ret < 0)
        goto error;

    ret = sceNpAuth_B714FBDD(id, loginId, password);
    if (ret < 0)
        goto error;

    if (param->cookie != NULL) {
        ret = npAuthSetCookie(id, param->cookie, param->cookieSize);
        if (ret < 0)
            goto error;
    }

    if (param->entitlementId != NULL) {
        ret = npAuthSetEntitlement(id, param->entitlementId, param->consumedCount);
        if (ret < 0)
            goto error;
    }

    ret = sceNpAuth_DAD65284(id, NULL, param->callback, param->arg);
    if (ret < 0)
        goto error;

    return id;

error:
    if (id != 0)
        sceNpAuth_72BB0467(id);
    return ret;
}

/* Subroutine sceNpAuth_72BB0467 - Address 0x00000568 */
s32 sceNpAuth_72BB0467(s32 id)
{
    if (_sceKernelCheckThreadStack() < 0xFE0)
        return SCE_NP_AUTH_ERROR_STACK_OVERFLOW;
    if (g_isInit == 0)
        return SCE_NP_AUTH_ERROR_NOT_INITIALIZED;

    return npAuthRequestDestroy(id);
}

/* Subroutine sceNpAuth_D99455DD - Address 0x000005C4 */
s32 sceNpAuth_D99455DD(s32 id)
{
    NpAuthRequest *req;
    s32 ret;

    ret = 0;
    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NP_AUTH_ERROR_STACK_OVERFLOW;
    if (g_isInit == 0)
        return SCE_NP_AUTH_ERROR_NOT_INITIALIZED;
    if (id == 0)
        return SCE_NP_AUTH_ERROR_INVALID_ARGUMENT;

    req = npAuthRequestFind(id, NULL);
    if (req == NULL)
        return SCE_NP_AUTH_ERROR_NOT_FOUND;

    switch (sceNpAuth_61BB18B3(id)) {
    case NP_AUTH_STATE_RUNNING:
        npAuthSetState(req, NP_AUTH_STATE_ABORTED);
        if (req->httpRequestId != 0)
            ret = sceHttpAbortRequest(req->httpRequestId);
        break;
    case NP_AUTH_STATE_CREATED:
    case NP_AUTH_STATE_QUEUED:
        npAuthSetState(req, NP_AUTH_STATE_ABORTED);
        break;
    default:
        ret = SCE_NP_AUTH_ERROR_ABORTED;
        break;
    }
    return ret;
}

/* Subroutine sceNpAuth_CE85B3B8 - Address 0x000006F0 */
s32 sceNpAuth_CE85B3B8(s32 *id, SceNpTicketVersion *version, const char *serviceId, s32 unk)
{
    if (g_isInit == 0)
        return SCE_NP_AUTH_ERROR_NOT_INITIALIZED;
    if (id == NULL)
        return SCE_NP_AUTH_ERROR_INVALID_ARGUMENT;

    return npAuthRequestCreate(id, version, serviceId, unk);
}

/* Subroutine sceNpAuth_B714FBDD - Address 0x0000072C */
s32 sceNpAuth_B714FBDD(s32 id, const char *loginId, const char *password)
{
    NpAuthRequest *req;

    if (g_isInit == 0)
        return SCE_NP_AUTH_ERROR_NOT_INITIALIZED;

    req = npAuthRequestFind(id, NULL);
    if (req == NULL)
        return SCE_NP_AUTH_ERROR_NOT_FOUND;

    return npAuthRequestSetLogin(req, loginId, password);
}

/* Subroutine sceNpAuth_DAD65284 - Address 0x000007A0 */
s32 sceNpAuth_DAD65284(s32 id, SceNpAuthConnectCallback connectCb, SceNpAuthRequestCallback requestCb, void *arg)
{
    NpAuthRequest *req;
    s32 intr;
    s32 ret;

    if (g_isInit == 0)
        return SCE_NP_AUTH_ERROR_NOT_INITIALIZED;
    if (id == 0 || requestCb == NULL)
        return SCE_NP_AUTH_ERROR_INVALID_ARGUMENT;

    req = npAuthRequestFind(id, NULL);
    if (req == NULL)
        return SCE_NP_AUTH_ERROR_NOT_FOUND;

    intr = sceKernelCpuSuspendIntr();
    req->connectCb = connectCb;
    if (sceKernelGetModuleGPByAddress(connectCb, &req->connectGp) < 0)
        req->connectGp = pspGetGp();
    req->requestCb = requestCb;
    if (sceKernelGetModuleGPByAddress(requestCb, &req->requestGp) < 0)
        req->requestGp = pspGetGp();
    req->msg.id = id;
    req->arg = arg;
    req->msg.req = req;
    sceKernelCpuResumeIntr(intr);

    ret = sceKernelSendMbx(g_mbxId, &req->msg);
    if (ret >= 0)
        npAuthSetState(req, NP_AUTH_STATE_QUEUED);
    return ret;
}

/* Subroutine sceNpAuth_61BB18B3 - Address 0x000008F0 */
s32 sceNpAuth_61BB18B3(s32 id)
{
    NpAuthRequest *req;
    s32 intr;
    s32 state;

    if (g_isInit == 0)
        return SCE_NP_AUTH_ERROR_NOT_INITIALIZED;
    if (id == 0)
        return SCE_NP_AUTH_ERROR_INVALID_ARGUMENT;

    req = npAuthRequestFind(id, NULL);
    if (req == NULL)
        return SCE_NP_AUTH_ERROR_NOT_FOUND;

    intr = sceKernelCpuSuspendIntr();
    state = req->state;
    sceKernelCpuResumeIntr(intr);
    return state;
}

/* Subroutine npAuthGetStackSize - Address 0x00000960 */
SceSize npAuthGetStackSize(void)
{
    return g_stackSize;
}

/* Subroutine sceNpAuth_4EC1F667 - Address 0x0000096C */
void sceNpAuth_4EC1F667(void)
{
    if (_sceKernelCheckThreadStack() < 0xFF0)
        return;
    if (g_isInit == 0)
        return;

    while (g_requestList != NULL) {
        sceNpAuth_D99455DD(g_requestList->id);
        npAuthRequestDestroy(g_requestList->id);
    }
    npAuthStop();
    g_isInit = 0;
}

/* Subroutine sceNpAuth_3F1C1F70 - Address 0x00000A84 */
s32 sceNpAuth_3F1C1F70(s32 id, void *buf, SceSize size)
{
    NpAuthRequest *req;

    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NP_AUTH_ERROR_STACK_OVERFLOW;
    if (g_isInit == 0)
        return SCE_NP_AUTH_ERROR_NOT_INITIALIZED;
    if (id == 0 || buf == NULL || size == 0)
        return SCE_NP_AUTH_ERROR_INVALID_ARGUMENT;

    req = npAuthRequestFind(id, NULL);
    if (req == NULL)
        return SCE_NP_AUTH_ERROR_NOT_FOUND;

    return npAuthHttpReadData(req, buf, size);
}

/* Subroutine sceNpAuth_F4531ADC - Address 0x00000B3C */
s32 sceNpAuth_F4531ADC(SceNpAuthMemoryStat *stat)
{
    if (_sceKernelCheckThreadStack() < 0xFF0)
        return SCE_NP_AUTH_ERROR_STACK_OVERFLOW;
    if (g_isInit == 0)
        return SCE_NP_AUTH_ERROR_NOT_INITIALIZED;

    return npAuthMemGetStat(stat);
}

/* Subroutine npAuthWorkerThread - Address 0x00000B98 */
static s32 npAuthWorkerThread(SceSize args, void *argp)
{
    NpAuthMsg *msg;
    s32 ret;

    (void)args;
    (void)argp;

    msg = NULL;
    while (sceKernelReceiveMbx(g_mbxId, (void **)&msg, NULL) >= 0) {
        if (msg->id == 0)
            break;

        if (msg->req != NULL)
            npAuthSetState(msg->req, NP_AUTH_STATE_RUNNING);
        ret = npAuthRequestProcess(msg->req);
        if (msg->req != NULL)
            npAuthSetState(msg->req, NP_AUTH_STATE_DONE);

        if (ret == 1)
            npAuthRequestDestroy(msg->req->id);
    }
    return 0;
}
