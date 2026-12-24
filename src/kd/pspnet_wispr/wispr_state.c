/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* The thread of the library and the handlers of its states. */

#include <common_imp.h>
#include <threadman_kernel.h>
#include <usersystemlib_kernel.h>
#include <net/psp_net_error.h>

#include "pspnet_wispr_int.h"

typedef s32 (*WisprStateHandler)(WisprContext *ctx, s32 prevState, s32 *state, s32 *event);

/* Subroutine wisprStateIdle - Address 0x00000698 */
static s32 wisprStateIdle(WisprContext *ctx, s32 prevState __attribute__((unused)), s32 *state, s32 *event)
{
    u32 bits;

    ctx->error = 0;
    sceKernelMemset(&ctx->provider, 0, sizeof(ctx->provider) + sizeof(ctx->userName) + sizeof(ctx->password)
        + sizeof(ctx->unkB68));
    sceKernelMemset(&ctx->info, 0, sizeof(ctx->info));
    sceKernelWaitEventFlag(ctx->eventFlagId, 0xFFFFFFFF, SCE_KERNEL_EW_OR | SCE_KERNEL_EW_CLEAR_PAT, &bits, NULL);
    if (!(bits & WISPR_EVF_EXIT)) {
        if (bits & WISPR_EVF_ABORT) {
            *state = SCE_NET_WISPR_STATE_IDLE;
            *event = SCE_NET_WISPR_EVENT_ABORTED;
            ctx->flags |= WISPR_FLAG_IDLE;
        } else if (bits & WISPR_EVF_LOGIN) {
            *state = SCE_NET_WISPR_STATE_DETECT;
            *event = SCE_NET_WISPR_EVENT_LOGIN_START;
        } else if (bits & WISPR_EVF_LOGOFF) {
            *state = SCE_NET_WISPR_STATE_LOGOFF;
            *event = SCE_NET_WISPR_EVENT_LOGOFF_START;
        }
    } else
        ctx->flags |= WISPR_FLAG_EXIT;
    return 0;
}

/* Subroutine wisprStateDetect - Address 0x00000780 */
static s32 wisprStateDetect(WisprContext *ctx, s32 prevState __attribute__((unused)), s32 *state, s32 *event)
{
    s32 result = WISPR_RESULT_CONTINUE;
    s32 ret;

    ret = wisprLoadNetParam(ctx);
    if (ret >= 0) {
        ret = wisprHttpDetect(ctx, &result);
        if (sceKernelPollEventFlag(ctx->eventFlagId, WISPR_EVF_ABORT, SCE_KERNEL_EW_OR | SCE_KERNEL_EW_CLEAR_PAT,
                                   NULL) == 0) {
            *state = SCE_NET_WISPR_STATE_IDLE;
            *event = SCE_NET_WISPR_EVENT_ABORTED;
        } else if (ret >= 0) {
            switch (result) {
            case WISPR_RESULT_ABORTED:
                *state = SCE_NET_WISPR_STATE_IDLE;
                *event = SCE_NET_WISPR_EVENT_ABORTED;
                break;
            case WISPR_RESULT_CONNECTED:
                *state = SCE_NET_WISPR_STATE_IDLE;
                *event = SCE_NET_WISPR_EVENT_CONNECTED;
                break;
            default:
                *state = SCE_NET_WISPR_STATE_LOGIN;
                *event = SCE_NET_WISPR_EVENT_LOGIN_REQUIRED;
                break;
            }
        } else {
            *state = SCE_NET_WISPR_STATE_IDLE;
            *event = SCE_NET_WISPR_EVENT_ERROR;
            ctx->error = ret;
        }
    } else {
        *state = SCE_NET_WISPR_STATE_IDLE;
        *event = SCE_NET_WISPR_EVENT_ERROR;
        ctx->error = ret;
    }
    if (*state == SCE_NET_WISPR_STATE_IDLE)
        ctx->flags |= WISPR_FLAG_IDLE;
    return 0;
}

/* Subroutine wisprStateLogin - Address 0x00000860 */
static s32 wisprStateLogin(WisprContext *ctx, s32 prevState __attribute__((unused)), s32 *state, s32 *event)
{
    s32 result = WISPR_RESULT_CONTINUE;
    s32 ret;

    ret = wisprHttpLogin(ctx, &result);
    if (sceKernelPollEventFlag(ctx->eventFlagId, WISPR_EVF_ABORT, SCE_KERNEL_EW_OR | SCE_KERNEL_EW_CLEAR_PAT,
                               NULL) == 0) {
        *state = SCE_NET_WISPR_STATE_IDLE;
        *event = SCE_NET_WISPR_EVENT_ABORTED;
    } else if (ret >= 0) {
        switch (result) {
        case WISPR_RESULT_ABORTED:
            *state = SCE_NET_WISPR_STATE_IDLE;
            *event = SCE_NET_WISPR_EVENT_ABORTED;
            break;
        case WISPR_RESULT_AUTH_FAILED:
            ret = SCE_NET_WISPR_ERROR_AUTH_FAILED;
            *state = SCE_NET_WISPR_STATE_IDLE;
            *event = SCE_NET_WISPR_EVENT_ERROR;
            ctx->error = ret;
            break;
        default:
            *state = SCE_NET_WISPR_STATE_IDLE;
            *event = SCE_NET_WISPR_EVENT_CONNECTED;
            break;
        }
    } else {
        *state = SCE_NET_WISPR_STATE_IDLE;
        *event = SCE_NET_WISPR_EVENT_ERROR;
        ctx->error = ret;
    }
    if (*state == SCE_NET_WISPR_STATE_IDLE)
        ctx->flags |= WISPR_FLAG_IDLE;
    return 0;
}

/* Subroutine wisprStateLogoff - Address 0x00000930 */
static s32 wisprStateLogoff(WisprContext *ctx, s32 prevState __attribute__((unused)), s32 *state, s32 *event)
{
    s32 result = WISPR_RESULT_CONTINUE;
    s32 ret;

    ret = wisprLoadNetParam(ctx);
    if (ret >= 0) {
        ret = wisprHttpLogoff(ctx, &result);
        if (sceKernelPollEventFlag(ctx->eventFlagId, WISPR_EVF_ABORT, SCE_KERNEL_EW_OR | SCE_KERNEL_EW_CLEAR_PAT,
                                   NULL) == 0) {
            *state = SCE_NET_WISPR_STATE_IDLE;
            *event = SCE_NET_WISPR_EVENT_ABORTED;
        } else if (ret >= 0) {
            if (result == WISPR_RESULT_ABORTED) {
                *state = SCE_NET_WISPR_STATE_IDLE;
                *event = SCE_NET_WISPR_EVENT_ABORTED;
            } else {
                *state = SCE_NET_WISPR_STATE_IDLE;
                *event = SCE_NET_WISPR_EVENT_LOGGED_OFF;
            }
        } else {
            *state = SCE_NET_WISPR_STATE_IDLE;
            *event = SCE_NET_WISPR_EVENT_ERROR;
            ctx->error = ret;
        }
    } else {
        *state = SCE_NET_WISPR_STATE_IDLE;
        *event = SCE_NET_WISPR_EVENT_ERROR;
        ctx->error = ret;
    }
    if (*state == SCE_NET_WISPR_STATE_IDLE)
        ctx->flags |= WISPR_FLAG_IDLE;
    return 0;
}

/* The handlers, indexed by SCE_NET_WISPR_STATE_* (0x2C00). */
static const WisprStateHandler g_stateHandlers[4] = {
    wisprStateIdle,
    wisprStateDetect,
    wisprStateLogin,
    wisprStateLogoff
};

/* Subroutine wisprThread - Address 0x00000A04 */
s32 wisprThread(SceSize args __attribute__((unused)), void *argp)
{
    WisprContext *ctx = *(WisprContext **)argp;
    s32 prevState = SCE_NET_WISPR_STATE_IDLE;
    s32 state;
    s32 event;

    for (;;) {
        g_stateHandlers[ctx->state](ctx, prevState, &state, &event);
        prevState = ctx->state;
        if (prevState == SCE_NET_WISPR_STATE_IDLE && (ctx->flags & WISPR_FLAG_EXIT))
            break;
        ctx->state = state;
        ctx->event = event;
        wisprNotify(prevState);
    }
    return 0;
}
