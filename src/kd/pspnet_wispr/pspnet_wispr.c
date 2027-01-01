/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNetWispr_Library (pspnet_wispr.prx): logs in to and off from WISPr hotspots. This file holds the exports,
 * the creation of the thread and the notification of the user's callback.
 */

#include <common_imp.h>
#include <threadman_kernel.h>
#include <usersystemlib_kernel.h>
#include <net/psp_net_error.h>
#include <net/pspnet.h>

#include "pspnet_wispr_int.h"

SCE_MODULE_INFO("sceNetWispr_Library", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 1);
SCE_SDK_VERSION(SDK_VERSION);

static s32 wisprInit(SceNetWisprCallback callback, SceUID stackMpid, SceSize stackSize, s32 priority, void *arg);
static void wisprTerm(void);
static s32 wisprStartLogin(s32 netConfId);
static s32 wisprStartLogoff(s32 netConfId);
static s32 wisprAbort(void);

static s32 g_wisprInit; // 0x2EA0
static WisprContext g_wisprCtx; // 0x2EA4

/* Subroutine sceNetWisprInit - Address 0x00000000 */
s32 sceNetWisprInit(SceNetWisprCallback callback, SceUID stackMpid, SceSize stackSize, s32 priority, void *arg)
{
    s32 ret;

    if (g_wisprInit == 1) {
        ret = SCE_NET_WISPR_ERROR_ALREADY_INITIALIZED;
        goto end;
    }

    ret = wisprInit(callback, stackMpid, stackSize, priority, arg);
    if (ret < 0)
        goto end;

    g_wisprInit = 1;
    ret = 0;
    return ret;

end:
    return ret;
}

/* Subroutine sceNetWisprTerm - Address 0x0000005C */
void sceNetWisprTerm(void)
{
    if (g_wisprInit != 0) {
        wisprTerm();
        g_wisprInit = 0;
    }
}

/* Subroutine sceNetWisprStart - Address 0x00000094 */
s32 sceNetWisprStart(s32 netConfId)
{
    if (g_wisprInit == 0)
        return SCE_NET_WISPR_ERROR_NOT_INITIALIZED;

    return wisprStartLogin(netConfId);
}

/* Subroutine sceNetWisprStop - Address 0x000000C4 */
s32 sceNetWisprStop(void)
{
    if (g_wisprInit == 0)
        return SCE_NET_WISPR_ERROR_NOT_INITIALIZED;

    return wisprAbort();
}

/* Subroutine sceNetWisprLogoffStart - Address 0x000000F4 */
s32 sceNetWisprLogoffStart(s32 netConfId)
{
    if (g_wisprInit == 0)
        return SCE_NET_WISPR_ERROR_NOT_INITIALIZED;

    return wisprStartLogoff(netConfId);
}

/* Subroutine wisprInit - Address 0x00000124 */
static s32 wisprInit(SceNetWisprCallback callback, SceUID stackMpid, SceSize stackSize, s32 priority, void *arg)
{
    SceKernelThreadOptParam opt;
    WisprContext *ctx;
    s32 ret;

    ctx = &g_wisprCtx;
    ret = wisprHttpInit(ctx);
    if (ret < 0)
        goto failed;

    sceKernelMemset(ctx, 0, sizeof(*ctx));
    ctx->callbackArg = arg;
    ctx->flags |= WISPR_FLAG_IDLE;
    ctx->threadId = -1;
    ctx->callback = callback;
    ctx->semaId = -1;
    ctx->eventFlagId = -1;

    ret = sceKernelCreateSema("SceNetWispr", 0, 1, 1, NULL);
    if (ret < 0)
        goto failed;
    ctx->semaId = ret;

    ret = sceKernelCreateEventFlag("SceNetWispr", 0, 0, NULL);
    if (ret < 0)
        goto failed;
    ctx->eventFlagId = ret;

    sceKernelMemset(&opt, 0, sizeof(opt));
    opt.size = sizeof(opt);
    opt.stackMpid = stackMpid;
    ret = sceKernelCreateThread("SceNetWispr", wisprThread, priority, stackSize, 0, &opt);
    if (ret < 0)
        goto failed;
    ctx->threadId = ret;

    ret = sceKernelStartThread(ret, sizeof(ctx), &ctx);
    if (ret < 0)
        goto failed;

    return ret;

failed:
    if (ctx->threadId >= 0) {
        sceKernelTerminateThread(ctx->threadId);
        sceKernelDeleteThread(ctx->threadId);
        sceNetFreeThreadinfo(ctx->threadId);
        ctx->threadId = -1;
    }
    if (ctx->eventFlagId >= 0) {
        sceKernelDeleteEventFlag(ctx->eventFlagId);
        ctx->eventFlagId = -1;
    }
    if (ctx->semaId >= 0) {
        sceKernelDeleteSema(ctx->semaId);
        ctx->semaId = -1;
    }
    wisprHttpTerm(ctx);
    return ret;
}

/* Subroutine wisprTerm - Address 0x00000310 */
static void wisprTerm(void)
{
    WisprContext *ctx = &g_wisprCtx;

    if (!(ctx->flags & WISPR_FLAG_IDLE))
        sceNetWisprStop();

    sceKernelSetEventFlag(ctx->eventFlagId, WISPR_EVF_EXIT);
    if (ctx->threadId >= 0) {
        if (sceKernelWaitThreadEnd(ctx->threadId, NULL) < 0)
            return;
        sceKernelDeleteThread(ctx->threadId);
        sceNetFreeThreadinfo(ctx->threadId);
        ctx->threadId = -1;
    }
    if (ctx->eventFlagId >= 0) {
        sceKernelDeleteEventFlag(ctx->eventFlagId);
        ctx->eventFlagId = -1;
    }
    if (ctx->semaId >= 0) {
        sceKernelDeleteSema(ctx->semaId);
        ctx->semaId = -1;
    }
    wisprHttpTerm(ctx);
}

/* Subroutine wisprLoadNetParam - Address 0x000003D0 */
s32 wisprLoadNetParam(WisprContext *ctx)
{
    s32 data[32];
    s32 ret;

    ret = sceUtility_netparam_internal_67C2105B(ctx->netConfId, 0x18, data); /* provider */
    if (ret < 0)
        return ret;
    if (data[0] < 1 || data[0] > 3)
        return SCE_NET_WISPR_ERROR_INVALID_PROVIDER;
    ctx->provider = data[0];

    ret = sceUtility_netparam_internal_67C2105B(ctx->netConfId, 0x19, data); /* user name */
    if (ret < 0)
        return ret;
    sceNetStrncpy(ctx->userName, (char *)data, sizeof(ctx->userName));
    ctx->userName[sizeof(ctx->userName) - 1] = '\0';

    ret = sceUtility_netparam_internal_67C2105B(ctx->netConfId, 0x1A, data); /* password */
    if (ret < 0)
        return ret;
    sceNetStrncpy(ctx->password, (char *)data, sizeof(ctx->password));
    ctx->password[sizeof(ctx->password) - 1] = '\0';

    ret = sceUtility_netparam_internal_67C2105B(ctx->netConfId, 0x1B, data);
    if (ret < 0)
        return ret;
    ctx->unkB68 = data[0];

    return ret;
}

/* Subroutine wisprStartLogin - Address 0x000004A8 */
static s32 wisprStartLogin(s32 netConfId)
{
    WisprContext *ctx = &g_wisprCtx;
    s32 ret;

    if (!(ctx->flags & WISPR_FLAG_IDLE))
        return SCE_NET_WISPR_ERROR_BUSY;

    ctx->flags &= ~WISPR_FLAG_IDLE;
    ret = sceUtilityCheckNetParam(netConfId);
    if (ret < 0) {
        ctx->flags |= WISPR_FLAG_IDLE;
        return ret;
    }

    ctx->netConfId = netConfId;
    sceKernelSetEventFlag(ctx->eventFlagId, WISPR_EVF_LOGIN);
    return ret;
}

/* Subroutine wisprStartLogoff - Address 0x00000530 */
static s32 wisprStartLogoff(s32 netConfId)
{
    WisprContext *ctx = &g_wisprCtx;
    s32 ret;

    if (!(ctx->flags & WISPR_FLAG_IDLE))
        return SCE_NET_WISPR_ERROR_BUSY;

    ctx->flags &= ~WISPR_FLAG_IDLE;
    ret = sceUtilityCheckNetParam(netConfId);
    if (ret < 0) {
        ctx->flags |= WISPR_FLAG_IDLE;
        return ret;
    }

    ctx->netConfId = netConfId;
    sceKernelSetEventFlag(ctx->eventFlagId, WISPR_EVF_LOGOFF);
    return ret;
}

/* Subroutine wisprAbort - Address 0x000005B8 */
static s32 wisprAbort(void)
{
    WisprContext *ctx = &g_wisprCtx;

    wisprHttpAbort(ctx);
    sceKernelSetEventFlag(ctx->eventFlagId, WISPR_EVF_ABORT);
    return 0;
}

/* Subroutine wisprNotify - Address 0x000005F4 */
s32 wisprNotify(s32 prevState)
{
    WisprContext *ctx = &g_wisprCtx;

    sceKernelWaitSema(ctx->semaId, 1, NULL);
    if (ctx->callback != NULL) {
        s32 oldGp = pspSetGp(ctx->callbackGp);

        ctx->callback(prevState, ctx->state, ctx->event,
                      ctx->event == SCE_NET_WISPR_EVENT_ERROR ? ctx->error : 0, &ctx->info, ctx->callbackArg);
        pspSetGp(oldGp);
    }
    sceKernelSignalSema(ctx->semaId, 1);
    return 0;
}
