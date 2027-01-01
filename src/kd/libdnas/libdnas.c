/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* DNAS library: the user API of libdnas.prx and the thread which runs the authentication state machine. */

#include "libdnas_int.h"

SCE_MODULE_INFO("sceDNAS_Library", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 1);
SCE_SDK_VERSION(0x06030002);

/* DNAS_LIB_CMD_* */
typedef union {
    u32 value; // DNAS_LIB_CMD_*
    struct {
        _Bool start : 1;
        _Bool stop : 1;
        _Bool term : 1;
    };
} SceDnasCommand; // size = 4

/* 0x00003C60 */
SceDnasStateFunc g_dnasStateFuncs[] = {
    dnasStateIdle, dnasStateConnect, dnasStateChallenge, dnasStateResponse, dnasStateResult
};

/* 0x00003C80 */
s32 g_dnasInit;

/* 0x00003C84 */
SceDnasLibContext g_dnasContext;

/* Subroutine sceDNASInit - Address 0x00000000 */
s32 sceDNASInit(s32 type, s32 priority)
{
    s32 ret = 0;
    SceDnasLibContext *ctx = &g_dnasContext;

    if (g_dnasInit != 0)
        return SCE_DNAS_LIB_ERROR_BUSY;

    sceKernelMemset(&g_dnasContext, 0, sizeof(SceDnasLibContext));
    g_dnasContext.ssl = NULL;
    g_dnasContext.sslCtx = NULL;
    g_dnasContext.sock = -1;
    g_dnasContext.resolverId = -1;
    g_dnasContext.type = type;

    ret = dnasSslInit(&g_dnasContext);
    if (ret < 0)
        goto error;

    ret = sceKernelCreateEventFlag("SceDNASInternal", 0x200, 0, NULL);
    if (ret < 0)
        goto error;
    g_dnasContext.cmdEvfId = ret;

    ret = sceKernelCreateEventFlag("SceDNASExternal", 0, 0, NULL);
    if (ret < 0)
        goto error;
    g_dnasContext.evfId = ret;

    ret = sceKernelCreateThread("SceDNAS", dnasThread, priority, 0x1C00, 0, NULL);
    if (ret < 0)
        goto error;
    g_dnasContext.thid = ret;

    ret = sceKernelStartThread(g_dnasContext.thid, sizeof(ctx), &ctx);
    if (ret < 0)
        goto error;

    ret = sceDNASCoreCheckGameInfoFlag();
    g_dnasInit = 1;
    return ret;

error:
    if (g_dnasContext.thid >= 0) {
        sceNetFreeThreadinfo(g_dnasContext.thid);
        sceKernelTerminateDeleteThread(g_dnasContext.thid);
        g_dnasContext.thid = -1;
    }
    if (g_dnasContext.cmdEvfId >= 0) {
        sceKernelDeleteEventFlag(g_dnasContext.cmdEvfId);
        g_dnasContext.cmdEvfId = -1;
    }
    if (g_dnasContext.evfId >= 0) {
        sceKernelDeleteEventFlag(g_dnasContext.evfId);
        g_dnasContext.evfId = -1;
    }
    dnasSslTerm(&g_dnasContext);
    g_dnasInit = 0;
    return ret;
}

/* Subroutine sceDNASNetStart - Address 0x000002D8 */
s32 sceDNASNetStart(void)
{
    s32 ret = 0;
    u32 bits;
    SceDnasCommand outBits;

    if (g_dnasInit == 0)
        return SCE_DNAS_LIB_ERROR_NOT_INITIALIZED;

    bits = DNAS_LIB_CMD_START;
    outBits.value = 0;
    ret = sceKernelPollEventFlag(g_dnasContext.cmdEvfId, bits, SCE_KERNEL_EW_OR, &outBits.value);
    if (ret == 0) {
        if (outBits.start) {
            ret = SCE_DNAS_LIB_ERROR_BUSY;
            goto out;
        }
    } else if (ret != (s32)SCE_ERROR_KERNEL_EVENT_FLAG_POLL_FAILED && ret < 0) {
        goto out;
    }
    ret = 0;
    g_dnasContext.region = 0;
    sceKernelSetEventFlag(g_dnasContext.cmdEvfId, DNAS_LIB_CMD_START);
out:
    return ret;
}

/* Subroutine sceDNASInternalStart - Address 0x000003EC */
s32 sceDNASInternalStart(s32 region)
{
    s32 ret = 0;
    u32 bits;
    SceDnasCommand outBits;

    if (g_dnasInit == 0)
        return SCE_DNAS_LIB_ERROR_NOT_INITIALIZED;
    if (region == 0)
        return SCE_DNAS_LIB_ERROR_INVALID_ARGUMENT;

    bits = DNAS_LIB_CMD_START;
    outBits.value = 0;
    ret = sceKernelPollEventFlag(g_dnasContext.cmdEvfId, bits, SCE_KERNEL_EW_OR, &outBits.value);
    if (ret == 0) {
        if (outBits.start) {
            ret = SCE_DNAS_LIB_ERROR_BUSY;
            goto out;
        }
    } else if (ret != (s32)SCE_ERROR_KERNEL_EVENT_FLAG_POLL_FAILED && ret < 0) {
        goto out;
    }
    ret = 0;
    g_dnasContext.region = region;
    sceKernelSetEventFlag(g_dnasContext.cmdEvfId, DNAS_LIB_CMD_START);
out:
    return ret;
}

/* Subroutine sceDNASStop - Address 0x00000528 */
s32 sceDNASStop(void)
{
    if (g_dnasInit == 0)
        return SCE_DNAS_LIB_ERROR_NOT_INITIALIZED;

    sceKernelSetEventFlag(g_dnasContext.cmdEvfId, DNAS_LIB_CMD_STOP);
    if (g_dnasContext.resolverId >= 0)
        sceNetResolverStop(g_dnasContext.resolverId);
    if (g_dnasContext.sock >= 0)
        sceNetInetSocketAbort(g_dnasContext.sock);
    return 0;
}

/* Subroutine sceDNASGetEventFlag - Address 0x000005F0 */
s32 sceDNASGetEventFlag(SceUID *evfId)
{
    if (g_dnasInit == 0)
        return SCE_DNAS_LIB_ERROR_NOT_INITIALIZED;
    if (evfId == NULL)
        return SCE_DNAS_LIB_ERROR_INVALID_ARGUMENT;

    *evfId = g_dnasContext.evfId;
    return 0;
}

/* Subroutine sceDNASTerm - Address 0x00000674 */
void sceDNASTerm(void)
{
    if (g_dnasInit > 0) {
        sceKernelSetEventFlag(g_dnasContext.cmdEvfId, DNAS_LIB_CMD_TERM);
        if (g_dnasContext.resolverId >= 0)
            sceNetResolverStop(g_dnasContext.resolverId);
        if (g_dnasContext.sock >= 0)
            sceNetInetSocketAbort(g_dnasContext.sock);
        if (g_dnasContext.thid >= 0) {
            sceKernelWaitThreadEnd(g_dnasContext.thid, NULL);
            sceNetFreeThreadinfo(g_dnasContext.thid);
            sceKernelTerminateDeleteThread(g_dnasContext.thid);
            g_dnasContext.thid = -1;
        }
        if (g_dnasContext.evfId >= 0) {
            sceKernelDeleteEventFlag(g_dnasContext.evfId);
            g_dnasContext.evfId = -1;
        }
        if (g_dnasContext.cmdEvfId >= 0) {
            sceKernelDeleteEventFlag(g_dnasContext.cmdEvfId);
            g_dnasContext.cmdEvfId = -1;
        }
        sceDNASCoreTerm();
        dnasSslTerm(&g_dnasContext);
        g_dnasInit = 0;
    }
}

/* Subroutine sceDNASGetState - Address 0x00000814 */
s32 sceDNASGetState(s32 *state, s32 *result)
{
    if (g_dnasInit < 1)
        return SCE_DNAS_LIB_ERROR_NOT_INITIALIZED;

    *state = g_dnasContext.state;
    *result = g_dnasContext.result;
    return 0;
}

/* Subroutine sceDNASGetProductCode - Address 0x00000890 */
s32 sceDNASGetProductCode(u16 *productCode)
{
    return sceDNASCoreGetProductCode(productCode);
}

/* Subroutine dnasResetSession - Address 0x000008C8 */
void dnasResetSession(SceDnasLibContext *ctx)
{
    ctx->result = 0;
    ctx->useProxy = 0;
    ctx->redirectCount = 0;
    ctx->sslError = 0;
    sceKernelMemset(ctx->hostname, 0, sizeof(ctx->hostname));
    ctx->isResolved = 0;
}

/* Subroutine dnasPollStop - Address 0x00000938 */
s32 dnasPollStop(SceDnasLibContext *ctx, s32 *request, u32 waitMode)
{
    u32 bits;
    s32 ret;
    u32 mode;
    SceDnasCommand outBits;

    bits = DNAS_LIB_CMD_STOP | DNAS_LIB_CMD_TERM;
    outBits.value = 0;
    mode = waitMode | SCE_KERNEL_EW_OR;
    ret = sceKernelPollEventFlag(ctx->cmdEvfId, bits, mode, &outBits.value);
    if (ret == 0) {
        if (outBits.term) {
            *request = DNAS_LIB_CMD_TERM;
            return ret;
        }
        if (outBits.stop) {
            *request = DNAS_LIB_CMD_STOP;
            return ret;
        }
    } else if (ret == (s32)SCE_ERROR_KERNEL_EVENT_FLAG_POLL_FAILED) {
        ret = 0;
    }
    *request = 0;
    return ret;
}

/* Subroutine dnasThread - Address 0x00000A4C */
s32 dnasThread(SceSize args, void *argp)
{
    s32 prevState;
    SceDnasLibContext *ctx;
    s32 ret;
    s32 nextState;
    u32 eventBits;
    s32 request;

    (void)args;

    ctx = *(SceDnasLibContext **)argp;
    prevState = DNAS_LIB_STATE_IDLE;
    ctx->state = DNAS_LIB_STATE_IDLE;
    while (1) {
        g_dnasStateFuncs[ctx->state](ctx, prevState, &nextState, &eventBits);
        ret = dnasPollStop(ctx, &request, SCE_KERNEL_EW_CLEAR_ALL);
        if (ret < 0) {
            eventBits = SCE_DNAS_EVENT_ERROR;
            nextState = DNAS_LIB_STATE_IDLE;
            ctx->result = ret;
        } else if (request != 0) {
            dnasSslClose(ctx);
            if (ctx->sock >= 0)
                dnasCloseSocket(ctx);
            if (ctx->resolverId >= 0) {
                sceNetResolverDelete(ctx->resolverId);
                ctx->resolverId = -1;
            }
            dnasResetSession(ctx);
            ctx->result = 0;
            if (request == DNAS_LIB_CMD_TERM)
                break;
            if (request == DNAS_LIB_CMD_STOP) {
                eventBits = SCE_DNAS_EVENT_STOPPED;
                nextState = DNAS_LIB_STATE_IDLE;
            }
        }
        prevState = ctx->state;
        ctx->state = nextState;
        ctx->eventBits = eventBits;
        sceKernelSetEventFlag(ctx->evfId, ctx->eventBits);
        if (ctx->state == DNAS_LIB_STATE_IDLE) {
            dnasSslClose(ctx);
            sceDNASCoreTerm();
        }
    }
    return 0;
}

/* Subroutine dnasStateIdle - Address 0x00000C38 */
void dnasStateIdle(SceDnasLibContext *ctx, s32 prevState, s32 *nextState, u32 *eventBits)
{
    u32 bits;
    s32 ret;
    SceDnasCommand outBits;

    (void)prevState;

    bits = DNAS_LIB_CMD_START | DNAS_LIB_CMD_STOP | DNAS_LIB_CMD_TERM;
    outBits.value = 0;
    ret = sceKernelWaitEventFlag(ctx->cmdEvfId, bits, SCE_KERNEL_EW_OR | SCE_KERNEL_EW_CLEAR_ALL, &outBits.value, NULL);
    if (ret < 0) {
        *nextState = DNAS_LIB_STATE_IDLE;
        *eventBits = SCE_DNAS_EVENT_ERROR;
        ctx->result = ret;
    } else if (outBits.term) {
        sceKernelSetEventFlag(ctx->cmdEvfId, DNAS_LIB_CMD_TERM);
        ctx->result = 0;
    } else if (outBits.stop) {
        dnasResetSession(ctx);
        *nextState = DNAS_LIB_STATE_IDLE;
        *eventBits = SCE_DNAS_EVENT_STOPPED;
    } else if (outBits.start) {
        ret = sceDNASCoreInit(ctx->type, ctx->region);
        if (ret < 0) {
            *nextState = DNAS_LIB_STATE_IDLE;
            *eventBits = SCE_DNAS_EVENT_ERROR;
            ctx->result = ret;
        } else {
            *nextState = DNAS_LIB_STATE_CONNECT;
            *eventBits = SCE_DNAS_EVENT_STARTED;
        }
    }
}

/* Subroutine dnasStateConnect - Address 0x00000DE0 */
void dnasStateConnect(SceDnasLibContext *ctx, s32 prevState, s32 *nextState, u32 *eventBits)
{
    s32 ret = 0;

    if (prevState != DNAS_LIB_STATE_IDLE && prevState != DNAS_LIB_STATE_CHALLENGE) {
        *nextState = DNAS_LIB_STATE_IDLE;
        *eventBits = SCE_DNAS_EVENT_ERROR;
        ctx->result = SCE_DNAS_LIB_ERROR_BAD_STATE;
        return;
    }

    ret = dnasSendConnect(ctx);
    if (ret < 0) {
        *nextState = DNAS_LIB_STATE_IDLE;
        *eventBits = SCE_DNAS_EVENT_ERROR;
        ctx->result = ret;
    } else {
        *nextState = DNAS_LIB_STATE_CHALLENGE;
        *eventBits = SCE_DNAS_EVENT_CONNECT_SENT;
        ctx->result = 0;
    }
}

/* Subroutine dnasStateChallenge - Address 0x00000EC8 */
void dnasStateChallenge(SceDnasLibContext *ctx, s32 prevState, s32 *nextState, u32 *eventBits)
{
    s32 ret = 0;
    s32 redirect = 0;

    if (prevState != DNAS_LIB_STATE_CONNECT) {
        *nextState = DNAS_LIB_STATE_IDLE;
        *eventBits = SCE_DNAS_EVENT_ERROR;
        ctx->result = SCE_DNAS_LIB_ERROR_BAD_STATE;
        return;
    }

    ret = dnasRecvChallenge(ctx, &redirect);
    if (ret < 0) {
        *nextState = DNAS_LIB_STATE_IDLE;
        *eventBits = SCE_DNAS_EVENT_ERROR;
        ctx->result = ret;
        return;
    }
    if (redirect != 0) {
        dnasSslClose(ctx);
        *nextState = DNAS_LIB_STATE_CONNECT;
        *eventBits = SCE_DNAS_EVENT_REDIRECT;
    } else {
        dnasSslSaveSession(ctx);
        *nextState = DNAS_LIB_STATE_RESPONSE;
        *eventBits = SCE_DNAS_EVENT_CHALLENGE_DONE;
    }
    ctx->result = 0;
}

/* Subroutine dnasStateResponse - Address 0x00000FF4 */
void dnasStateResponse(SceDnasLibContext *ctx, s32 prevState, s32 *nextState, u32 *eventBits)
{
    s32 ret = 0;

    if (prevState != DNAS_LIB_STATE_CHALLENGE) {
        *nextState = DNAS_LIB_STATE_IDLE;
        *eventBits = SCE_DNAS_EVENT_ERROR;
        ctx->result = SCE_DNAS_LIB_ERROR_BAD_STATE;
        return;
    }

    ret = dnasSendResponse(ctx);
    if (ret < 0) {
        *nextState = DNAS_LIB_STATE_IDLE;
        *eventBits = SCE_DNAS_EVENT_ERROR;
        ctx->result = ret;
    } else {
        *nextState = DNAS_LIB_STATE_RESULT;
        *eventBits = SCE_DNAS_EVENT_RESPONSE_SENT;
        ctx->result = 0;
    }
}

/* Subroutine dnasStateResult - Address 0x000010D0 */
void dnasStateResult(SceDnasLibContext *ctx, s32 prevState, s32 *nextState, u32 *eventBits)
{
    s32 ret = 0;

    if (prevState != DNAS_LIB_STATE_RESPONSE) {
        *nextState = DNAS_LIB_STATE_IDLE;
        *eventBits = SCE_DNAS_EVENT_ERROR;
        ctx->result = SCE_DNAS_LIB_ERROR_BAD_STATE;
        return;
    }

    ret = dnasRecvResult(ctx);
    if (ret < 0) {
        *nextState = DNAS_LIB_STATE_IDLE;
        *eventBits = SCE_DNAS_EVENT_ERROR;
        ctx->result = ret;
    } else {
        dnasSslClose(ctx);
        *nextState = DNAS_LIB_STATE_IDLE;
        *eventBits = SCE_DNAS_EVENT_DONE;
        ctx->result = 0;
    }
}
