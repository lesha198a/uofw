/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * DNAS authentication library: builds and checks the HTTP messages of the exchange with the DNAS server
 * (optionally through an HTTP proxy) for the user-mode caller, which does the networking itself.
 */

#include <chkreg.h>
#include <common_imp.h>
#include <dnas_core.h>
#include <modulemgr_kernel.h>
#include <rtc.h>
#include <sysmem_kernel.h>
#include <sysmem_sysclib.h>

#include "libdnas_core_int.h"

SCE_MODULE_INFO("sceDNASCore_lib", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_LOAD
    | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 1);
SCE_SDK_VERSION(0x06060002);

s32 g_redirected; // 0x2FE0
u32 g_proxySize; // 0x2FE4
u32 g_proxyPos; // 0x2FE8
u32 g_dataSize; // 0x2FEC
u32 g_dataPos; // 0x2FF0
u32 g_state; // 0x2FF4
SceDnasContext g_ctx; // 0x2FF8
char g_proxyBuf[0x80]; // 0x3878
u8 g_dataBuf[0x1000]; // 0x38F8
u8 g_resultBuf[2000]; // 0x48F8

static s32 dnasCheckResultReply(s32 state, SceDnasContext *ctx, u8 *buf, SceSize size);
static s32 dnasBuildProxyRequest(SceDnasContext *ctx, char *buf, SceSize size);
static s32 dnasCheckProxyReply(SceDnasContext *ctx, char *buf, SceSize size);
static s32 dnasBuildConnectRequest(SceDnasContext *ctx, u8 *buf, SceSize size);
static s32 dnasCheckChallengeReply(s32 state, SceDnasContext *ctx, u8 *buf, SceSize size);
static s32 dnasBuildResponseRequest(SceDnasContext *ctx, u8 *buf, SceSize size);

/* Subroutine sceDNASCoreGetProductCode - Address 0x00000000 */
s32 sceDNASCoreGetProductCode(u16 *productCode)
{
    s32 oldK1;
    SceUID modId;
    s32 modResult;
    ScePsCode psCode;
    s32 ret;

    oldK1 = pspShiftK1();
    if (productCode == NULL || !pspK1PtrOk(productCode)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    ret = sceKernelSearchModuleByName("sceChkreg");
    if (ret == (s32)SCE_ERROR_KERNEL_UNKNOWN_MODULE) {
        modId = sceKernelLoadModuleForKernel("flash0:/kd/chkreg.prx", 0, NULL);
        if (modId < 0) {
            pspSetK1(oldK1);
            return modId;
        }
        ret = sceKernelStartModule(modId, 0, NULL, &modResult, NULL);
    } else {
        modId = -1;
    }

    if (ret >= 0) {
        ret = sceChkregGetPsCode(&psCode);
        if (ret >= 0)
            *productCode = psCode.productCode;
    }

    if (modId >= 0) {
        sceKernelStopModule(modId, 0, NULL, NULL, NULL);
        ret = sceKernelUnloadModule(modId);
    }

    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDNASCoreMakeProxyRequest - Address 0x00000110 */
s32 sceDNASCoreMakeProxyRequest(void)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = dnasBuildProxyRequest(&g_ctx, g_proxyBuf, sizeof(g_proxyBuf));
    if (ret < 0) {
        g_state = DNAS_STATE_ERROR;
        pspSetK1(oldK1);
        return ret;
    }
    g_proxySize = ret;
    g_proxyPos = 0;
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDNASCoreCheckProxyResponse - Address 0x00000190 */
s32 sceDNASCoreCheckProxyResponse(void)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = SCE_DNAS_CORE_ERROR_DATA_TOO_LONG;
    if (g_proxySize < sizeof(g_proxyBuf)) {
        ret = dnasCheckProxyReply(&g_ctx, g_proxyBuf, g_proxySize);
        if (ret >= 0) {
            pspSetK1(oldK1);
            return ret;
        }
    }
    g_state = DNAS_STATE_ERROR;
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDNASCoreMakeConnect - Address 0x0000021C */
s32 sceDNASCoreMakeConnect(void)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (g_state != DNAS_STATE_INIT) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_INVALID_STATE;
    }
    ret = dnasBuildConnectRequest(&g_ctx, g_dataBuf, sizeof(g_dataBuf));
    if (ret < 0) {
        g_state = DNAS_STATE_ERROR;
        pspSetK1(oldK1);
        return ret;
    }
    g_state = DNAS_STATE_CONNECT_MADE;
    g_dataSize = ret;
    g_dataPos = 0;
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDNASCoreMakeResponse - Address 0x000002CC */
s32 sceDNASCoreMakeResponse(void)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (g_state != DNAS_STATE_CHALLENGE_OK) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_INVALID_STATE;
    }
    ret = dnasBuildResponseRequest(&g_ctx, g_dataBuf, sizeof(g_dataBuf));
    if (ret < 0) {
        g_state = DNAS_STATE_ERROR;
        pspSetK1(oldK1);
        return ret;
    }
    g_state = DNAS_STATE_RESPONSE_MADE;
    g_dataSize = ret;
    g_dataPos = 0;
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDNASCoreCheckResult - Address 0x0000037C */
s32 sceDNASCoreCheckResult(void)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (g_state != DNAS_STATE_RESULT_DONE) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_INVALID_STATE;
    }
    ret = dnasCheckResultReply(g_state, &g_ctx, g_dataBuf, g_dataSize);
    if (ret < 0) {
        g_state = DNAS_STATE_ERROR;
        pspSetK1(oldK1);
        return ret;
    }
    sceKernelSetDNAS(1);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDNASCoreTerm - Address 0x0000044C */
s32 sceDNASCoreTerm(void)
{
    s32 oldK1;

    oldK1 = pspShiftK1();
    g_state = DNAS_STATE_NONE;
    g_dataPos = 0;
    g_dataSize = 0;
    g_proxyPos = 0;
    g_redirected = 0;
    g_proxySize = 0;
    memset(&g_ctx, 0, sizeof(g_ctx));
    sceMcctrl_877CD3A5();
    if (g_ctx.chkregId > 0) {
        sceKernelStopModule(g_ctx.chkregId, 0, NULL, NULL, NULL);
        sceKernelUnloadModule(g_ctx.chkregId);
        g_ctx.chkregId = -1;
    }
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceDNASCoreCheckGameInfoFlag - Address 0x00000504 */
s32 sceDNASCoreCheckGameInfoFlag(void)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = sceKernelGetDNAS();
    pspSetK1(oldK1);
    return ret == 1;
}

/* Subroutine sceDNASCoreInit - Address 0x00000538 */
s32 sceDNASCoreInit(s32 type, s32 region)
{
    s32 oldK1;
    s32 modResult;
    ScePsCode psCode;
    SceGameInfo *info;
    u32 regionWord;
    s32 ret;

    oldK1 = pspShiftK1();
    if (g_state != DNAS_STATE_NONE && g_state != DNAS_STATE_INIT) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_INVALID_STATE;
    }

    memset(g_dataBuf, 0, sizeof(g_dataBuf));
    memset(g_proxyBuf, 0, sizeof(g_proxyBuf));
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_dataPos = 0;
    g_dataSize = 0;
    g_proxyPos = 0;
    g_proxySize = 0;
    g_redirected = 0;
    g_ctx.type = type;

    ret = sceKernelSearchModuleByName("sceChkreg");
    if (ret == (s32)SCE_ERROR_KERNEL_UNKNOWN_MODULE) {
        ret = sceKernelLoadModuleForKernel("flash0:/kd/chkreg.prx", 0, NULL);
        if (ret >= 0) {
            g_ctx.chkregId = ret;
            ret = sceKernelStartModule(ret, 0, NULL, &modResult, NULL);
        }
    } else if (ret >= 0) {
        g_ctx.chkregId = -1;
    }

    if (ret >= 0) {
        ret = sceChkregGetPsCode(&psCode);
        if (ret >= 0) {
            switch (g_ctx.type) {
            case 0:
                sprintf(g_ctx.hostname, "%04x.%s", (u8)psCode.productCode, "pspgate1.dnas.playstation.org");
                sprintf(g_ctx.path, "%s%04x", "/dnas-scei/psp-connect_", (u8)psCode.productCode);
                break;
            case 1:
                __builtin_strcpy(g_ctx.hostname, "pspdnas-ld02.rd.scei.sony.co.jp");
                __builtin_strcpy(g_ctx.path, "/dnas-scei/psp-connect_debug");
                break;
            }
        }
    }

    if (g_ctx.chkregId > 0) {
        sceKernelStopModule(g_ctx.chkregId, 0, NULL, NULL, NULL);
        ret = sceKernelUnloadModule(g_ctx.chkregId);
        g_ctx.chkregId = -1;
    }
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }

    info = sceKernelGetGameInfo();
    regionWord = 0;
    switch (region) {
    case 0:
        regionWord = pspWsbw(1);
        break;
    case 1:
        regionWord = pspWsbw(0x80000001);
        break;
    case 2:
        regionWord = pspWsbw(0x80000002);
        break;
    case 3:
        regionWord = pspWsbw(0x80000003);
        break;
    }
    __builtin_memcpy(&g_ctx.data1.region, &regionWord, sizeof(regionWord));
    __builtin_memcpy(g_ctx.data2.umdData, info->umd_data_string, sizeof(g_ctx.data2.umdData));
    __builtin_memcpy(g_ctx.data2.productString, info->param_product_string, sizeof(g_ctx.data2.productString));
    __builtin_memcpy(g_ctx.data3.qtgp2, info->QTGP2, sizeof(g_ctx.data3.qtgp2));

    ret = sceMcctrl_3EF531DB();
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    ret = sceKernelGetDNAS() == 1;
    g_state = DNAS_STATE_INIT;
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDNASCoreGetHostnameBase - Address 0x000009FC */
s32 sceDNASCoreGetHostnameBase(char *hostname)
{
    s32 oldK1;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(hostname, 0x80)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    memset(hostname, 0, 0x80);
    __builtin_memcpy(hostname, "pspgate1.dnas.playstation.org", sizeof("pspgate1.dnas.playstation.org") - 1);
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceDNASCoreCheckChallenge - Address 0x00000AE4 */
s32 sceDNASCoreCheckChallenge(char *hostname)
{
    s32 oldK1;
    s32 ret;
    char *host;
    char *path;

    oldK1 = pspShiftK1();
    if (g_state != DNAS_STATE_CHALLENGE_DONE) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_INVALID_STATE;
    }
    if (!pspK1StaBufOk(hostname, 0x80)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    memset(hostname, 0, 0x80);

    ret = dnasCheckChallengeReply(g_state, &g_ctx, g_dataBuf, g_dataSize);
    if (ret == (s32)SCE_DNAS_CORE_ERROR_REDIRECT || ret >= 0) {
        if (ret == (s32)SCE_DNAS_CORE_ERROR_REDIRECT) {
            if (g_redirected != 0) {
                g_state = DNAS_STATE_ERROR;
                pspSetK1(oldK1);
                return SCE_DNAS_CORE_ERROR_REDIRECT_TWICE;
            }
            host = strstr(g_ctx.http.location, "https://");
            if (host != NULL) {
                host += 8;
                path = strchr(host, '/');
                if (path != NULL) {
                    *path++ = '\0';
                    if (strlen(path) < 0x7F && strlen(host) < 0x7F) {
                        strncpy(g_ctx.hostname, host, sizeof(g_ctx.hostname));
                        sprintf(g_ctx.path, "/%s", path);
                        memset(g_ctx.http.location, 0, sizeof(g_ctx.http.location));
                        if (hostname == NULL) {
                            pspSetK1(oldK1);
                            return SCE_DNAS_CORE_ERROR_INVALID_ARGUMENT;
                        }
                        __builtin_memcpy(hostname, g_ctx.hostname, sizeof(g_ctx.hostname));
                        g_redirected = 1;
                        g_state = DNAS_STATE_INIT;
                        pspSetK1(oldK1);
                        return 0;
                    }
                }
            }
            g_state = DNAS_STATE_ERROR;
            pspSetK1(oldK1);
            return SCE_DNAS_CORE_ERROR_REDIRECT_URL;
        }
        if (ret >= 0) {
            g_state = DNAS_STATE_CHALLENGE_OK;
            pspSetK1(oldK1);
            return ret;
        }
    }
    g_state = DNAS_STATE_ERROR;
    pspSetK1(oldK1);
    return ret;
}

/* Copies the next part of the request in g_dataBuf to the caller; a call with nothing left ends the reading. */
static inline s32 dnasReadData(u8 *buf, SceSize size)
{
    if (buf == NULL || size == 0)
        return SCE_DNAS_CORE_ERROR_INVALID_ARGUMENT;
    if (g_state != DNAS_STATE_CONNECT_MADE && g_state != DNAS_STATE_RESPONSE_MADE
        && g_state != DNAS_STATE_CONNECT_READ && g_state != DNAS_STATE_RESPONSE_READ)
        return SCE_DNAS_CORE_ERROR_INVALID_STATE;
    if (g_dataSize < g_dataPos) {
        g_state = DNAS_STATE_ERROR;
        return SCE_DNAS_CORE_ERROR_INVALID_STATE;
    }
    if (size + g_dataPos >= g_dataSize)
        size = g_dataSize - g_dataPos;
    if (size == 0) {
        if (g_state == DNAS_STATE_CONNECT_READ) {
            g_state = DNAS_STATE_CONNECT_DONE;
            g_dataPos = 0;
            g_dataSize = 0;
            return 0;
        }
        if (g_state == DNAS_STATE_RESPONSE_READ) {
            g_state = DNAS_STATE_RESPONSE_DONE;
            g_dataPos = 0;
            g_dataSize = 0;
            return 0;
        }
        g_state = DNAS_STATE_ERROR;
        g_dataPos = 0;
        g_dataSize = 0;
        return SCE_DNAS_CORE_ERROR_INVALID_STATE;
    }
    memcpy(buf, g_dataBuf + g_dataPos, size);
    g_dataPos += size;
    switch (g_state) {
    case DNAS_STATE_CONNECT_MADE:
    case DNAS_STATE_CONNECT_READ:
        g_state = DNAS_STATE_CONNECT_READ;
        break;
    case DNAS_STATE_RESPONSE_MADE:
    case DNAS_STATE_RESPONSE_READ:
        g_state = DNAS_STATE_RESPONSE_READ;
        break;
    default:
        g_state = DNAS_STATE_ERROR;
        return SCE_DNAS_CORE_ERROR_INVALID_STATE;
    }
    return size;
}

/* Appends a part of the server's reply to g_dataBuf; a call without data ends the reply. */
static inline s32 dnasWriteData(const u8 *data, SceSize size)
{
    if (g_state == DNAS_STATE_CONNECT_DONE || g_state == DNAS_STATE_CHALLENGE_WRITE)
        g_state = DNAS_STATE_CHALLENGE_WRITE;
    else
        g_state = DNAS_STATE_RESULT_WRITE;

    if (data == NULL || size == 0) {
        if (g_dataPos < sizeof(g_dataBuf) - 1) {
            g_dataBuf[g_dataPos] = 0;
            if (g_state == DNAS_STATE_CHALLENGE_WRITE) {
                g_state = DNAS_STATE_CHALLENGE_DONE;
                g_dataSize = g_dataPos;
                g_dataPos = 0;
                return 0;
            }
            if (g_state == DNAS_STATE_RESULT_WRITE) {
                g_state = DNAS_STATE_RESULT_DONE;
                g_dataSize = g_dataPos;
                g_dataPos = 0;
                return 0;
            }
            return SCE_DNAS_CORE_ERROR_INVALID_STATE;
        }
        g_state = DNAS_STATE_ERROR;
        return SCE_DNAS_CORE_ERROR_DATA_TOO_LONG;
    }
    if (size + g_dataPos < sizeof(g_dataBuf) - 1) {
        memcpy(g_dataBuf + g_dataPos, data, size);
        g_dataPos += size;
        return size;
    }
    g_state = DNAS_STATE_ERROR;
    return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
}

/* Subroutine sceDNASCoreGetResponse - Address 0x00000D74 */
s32 sceDNASCoreGetResponse(u8 *buf, SceSize size)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (g_state != DNAS_STATE_RESPONSE_MADE && g_state != DNAS_STATE_RESPONSE_READ) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_INVALID_STATE;
    }
    if (!pspK1DynBufOk(buf, size)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = dnasReadData(buf, size);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDNASCoreSetResult - Address 0x00000F54 */
s32 sceDNASCoreSetResult(const u8 *data, SceSize size)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (g_state != DNAS_STATE_RESPONSE_DONE && g_state != DNAS_STATE_RESULT_WRITE) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_INVALID_STATE;
    }
    if (!pspK1DynBufOk(data, size)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = dnasWriteData(data, size);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDNASCoreGetHostname - Address 0x000010E8 */
s32 sceDNASCoreGetHostname(char *hostname)
{
    s32 oldK1;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(hostname, 0x80)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    memset(hostname, 0, 0x80);
    __builtin_memcpy(hostname, g_ctx.hostname, sizeof(g_ctx.hostname));
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceDNASCoreSetProxyResponse - Address 0x00001230 */
s32 sceDNASCoreSetProxyResponse(const u8 *data, SceSize size)
{
    s32 oldK1;

    oldK1 = pspShiftK1();
    if (!pspK1DynBufOk(data, size)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (data == NULL || size == 0) {
        if (g_proxyPos < sizeof(g_proxyBuf) - 1) {
            g_proxySize = g_proxyPos;
            g_proxyBuf[g_proxyPos] = '\0';
            g_proxyPos = 0;
            pspSetK1(oldK1);
            return 0;
        }
        g_state = DNAS_STATE_ERROR;
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_DATA_TOO_LONG;
    }
    if (size + g_proxyPos < sizeof(g_proxyBuf) - 1) {
        memcpy(g_proxyBuf + g_proxyPos, data, size);
        g_proxyPos += size;
        pspSetK1(oldK1);
        return size;
    }
    g_state = DNAS_STATE_ERROR;
    pspSetK1(oldK1);
    return SCE_DNAS_CORE_ERROR_PROXY_OVERFLOW;
}

/* Subroutine sceDNASCoreSetChallenge - Address 0x00001348 */
s32 sceDNASCoreSetChallenge(const u8 *data, SceSize size)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (g_state != DNAS_STATE_CONNECT_DONE && g_state != DNAS_STATE_CHALLENGE_WRITE) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_INVALID_STATE;
    }
    if (!pspK1DynBufOk(data, size)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = dnasWriteData(data, size);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDNASCoreGetProxyRequest - Address 0x0000147C */
s32 sceDNASCoreGetProxyRequest(u8 *buf, SceSize size)
{
    s32 oldK1;

    oldK1 = pspShiftK1();
    if (!pspK1DynBufOk(buf, size)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (buf == NULL || size == 0) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_INVALID_ARGUMENT;
    }
    if (size + g_proxyPos >= g_proxySize)
        size = g_proxySize - g_proxyPos;
    if (g_proxySize < g_proxyPos) {
        g_state = DNAS_STATE_ERROR;
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_INVALID_STATE;
    }
    if (size == 0) {
        g_proxyPos = 0;
        g_proxySize = 0;
        pspSetK1(oldK1);
        return 0;
    }
    memcpy(buf, g_proxyBuf + g_proxyPos, size);
    g_proxyPos += size;
    pspSetK1(oldK1);
    return size;
}

/* Subroutine sceDNASCoreGetConnect - Address 0x0000156C */
s32 sceDNASCoreGetConnect(u8 *buf, SceSize size)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (g_state != DNAS_STATE_CONNECT_MADE && g_state != DNAS_STATE_CONNECT_READ) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_INVALID_STATE;
    }
    if (!pspK1DynBufOk(buf, size)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = dnasReadData(buf, size);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine dnasBuildHttpHeader - Address 0x0000174C */
static s32 dnasBuildHttpHeader(SceDnasContext *ctx, s32 contentLength, char *buf, SceSize size)
{
    s32 pos;
    s32 len;

    if (strlen(ctx->path) + 0x10 >= size)
        return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
    pos = sprintf(buf, "%s %s %s\r\n", "POST", ctx->path, "HTTP/1.0");
    if (pos < 0)
        return SCE_DNAS_CORE_ERROR_SPRINTF;
    size -= pos;

    if (strlen(ctx->hostname) + 8 >= size)
        return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
    len = sprintf(buf + pos, "%s %s\r\n", "Host:", ctx->hostname);
    if (len < 0)
        return SCE_DNAS_CORE_ERROR_SPRINTF;
    size -= len;
    pos += len;

    if (size < 0x1A)
        return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
    len = sprintf(buf + pos, "%s %s\r\n", "Content-Type:", "image/gif");
    if (len < 0)
        return SCE_DNAS_CORE_ERROR_SPRINTF;
    size -= len;
    pos += len;

    if (size < 0x17)
        return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
    len = sprintf(buf + pos, "%s %d\r\n", "Content-Length:", contentLength);
    if (len < 0)
        return SCE_DNAS_CORE_ERROR_SPRINTF;
    size -= len;
    pos += len;

    if (size < 0x2D)
        return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
    switch (ctx->type) {
    case 0:
        len = sprintf(buf + pos, "%s %s\r\n", "User-Agent:", "open sesame asdfjkl");
        break;
    case 1:
        len = sprintf(buf + pos, "%s %s\r\n", "User-Agent:", "abra cadabra jugemjugem");
        break;
    default:
        len = 0;
        break;
    }
    if (len < 0)
        return SCE_DNAS_CORE_ERROR_SPRINTF;
    pos += len;
    size -= len;

    if (ctx->http.cookie[0] != '\0') {
        if (strlen(ctx->http.cookie) + 10 >= size)
            return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
        len = sprintf(buf + pos, "%s %s\r\n", "Cookie:", ctx->http.cookie);
        if (len < 0)
            return SCE_DNAS_CORE_ERROR_SPRINTF;
        size -= len;
        pos += len;
    }
    ctx->http.cookie[0] = '\0';

    if (size < 3)
        return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
    __builtin_strcpy(buf + pos, "\r\n");
    return pos + 2;
}

/* Subroutine dnasParseHttpResponse - Address 0x00001A04 */
static s32 dnasParseHttpResponse(SceDnasHttpResponse *http, char *buf, SceSize size)
{
    char *end;
    char *line;
    char *colon;
    char *value;
    s32 len;
    s32 nameLen;
    s32 remaining;
    s32 redirect;

    if (size >= 0x1000)
        return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
    if (size == 0)
        return SCE_DNAS_CORE_ERROR_EMPTY_REPLY;
    memset(http, 0, sizeof(*http));

    end = strstr(buf, "\r\n");
    if (end == NULL)
        return SCE_DNAS_CORE_ERROR_HTTP_MALFORMED;
    *end = '\0';
    len = strlen(buf);
    if (len + 2U > 0x400)
        return SCE_DNAS_CORE_ERROR_LINE_TOO_LONG;
    if (len < 9)
        return SCE_DNAS_CORE_ERROR_HTTP_MALFORMED;
    if (strncmp(buf, "HTTP/", 5) != 0)
        return SCE_DNAS_CORE_ERROR_HTTP_STATUS_LINE;
    if (!(look_ctype_table(buf[5]) & 4) || buf[6] != '.')
        return SCE_DNAS_CORE_ERROR_HTTP_STATUS_LINE;
    if (!(look_ctype_table(buf[7]) & 4) || buf[8] != ' ')
        return SCE_DNAS_CORE_ERROR_HTTP_STATUS_LINE;
    if (buf[5] != '1' || (u8)(buf[7] - '0') >= 2)
        return SCE_DNAS_CORE_ERROR_HTTP_STATUS_LINE;
    if (len - 9 < 0)
        return SCE_DNAS_CORE_ERROR_HTTP_MALFORMED;
    if (len - 9 < 3)
        return SCE_DNAS_CORE_ERROR_HTTP_MALFORMED;

    redirect = 0;
    if (strncmp(buf + 9, "200", 3) != 0) {
        if (strncmp(buf + 9, "302", 3) != 0)
            return SCE_DNAS_CORE_ERROR_HTTP_STATUS;
        redirect = 1;
    }

    remaining = size - strlen(buf) - 2;
    line = end + 2;
    if (remaining < 0)
        return SCE_DNAS_CORE_ERROR_HTTP_MALFORMED;

    for (;;) {
        end = strstr(line, "\r\n");
        if (end == NULL)
            return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
        *end = '\0';
        len = strlen(line);
        remaining = remaining - len - 2;
        if (remaining < 0)
            return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
        if (len == 0)
            break;
        if (len > 0x400)
            return SCE_DNAS_CORE_ERROR_LINE_TOO_LONG;
        colon = strchr(line, ':');
        if (colon == NULL)
            return SCE_DNAS_CORE_ERROR_HTTP_HEADER;
        *colon = '\0';
        value = colon + 1;
        while (*value == ' ' || *value == '\t')
            value++;

        nameLen = strlen(line);
        if (strncmp(line, "Content-Type:", nameLen) == 0) {
            if (strncmp(value, "image/gif", strlen(value)) != 0)
                return SCE_DNAS_CORE_ERROR_CONTENT_TYPE;
        } else if (strncmp(line, "Content-Length:", nameLen) == 0) {
            http->contentLength = strtol(value, NULL, 10);
        } else if (strncmp(line, "Set-Cookie:", nameLen) == 0) {
            strncpy(http->cookie, value, sizeof(http->cookie));
        } else if (redirect && strncmp(line, "Location:", nameLen) == 0) {
            strncpy(http->location, value, sizeof(http->location));
        }
        line = end + 2;
    }

    if (redirect) {
        if (http->location[0] == '\0')
            return SCE_DNAS_CORE_ERROR_NO_LOCATION;
        return SCE_DNAS_CORE_ERROR_REDIRECT;
    }
    if (http->contentLength <= 0)
        return SCE_DNAS_CORE_ERROR_NO_CONTENT_LENGTH;
    if (http->contentLength >= 0x800)
        return SCE_DNAS_CORE_ERROR_CONTENT_LENGTH;
    return size - remaining;
}

/* Subroutine dnasParseMessage - Address 0x00001E00 */
static s32 dnasParseMessage(s32 state, SceDnasContext *ctx, const u8 *msg, u32 *msgSize)
{
    SceDnasMessage header;
    s32 ret;

    ret = 0;
    __builtin_memcpy(&header, msg, sizeof(header));
    if (msgSize != NULL)
        *msgSize = header.size;

    if (header.magic != SCE_DNAS_MESSAGE_MAGIC) {
        ret = SCE_DNAS_CORE_ERROR_MESSAGE_MAGIC;
        return ret;
    }
    if (header.unk5 != 0) {
        ret = SCE_DNAS_CORE_ERROR_MESSAGE_UNK5;
        return ret;
    }
    if (header.unk6 != 0) {
        ret = SCE_DNAS_CORE_ERROR_MESSAGE_UNK6;
        return ret;
    }

    switch (header.type.b[3]) {
    case SCE_DNAS_MESSAGE_CHALLENGE:
        if (state != DNAS_STATE_CHALLENGE_DONE) {
            ret = SCE_DNAS_CORE_ERROR_MESSAGE_TYPE;
            return ret;
        }
        if (header.size != 0x120) {
            ret = SCE_DNAS_CORE_ERROR_MESSAGE_SIZE;
            return ret;
        }
        ctx->hash = header.hash;
        ret = header.size;
        break;
    case SCE_DNAS_MESSAGE_RESULT:
        if (state != DNAS_STATE_RESULT_DONE) {
            ret = SCE_DNAS_CORE_ERROR_MESSAGE_TYPE;
            return ret;
        }
        if (header.size > 2000) {
            ret = SCE_DNAS_CORE_ERROR_MESSAGE_SIZE;
            return ret;
        }
        if (memcmp(&ctx->hash, &header.hash, sizeof(header.hash)) != 0) {
            ret = SCE_DNAS_CORE_ERROR_MESSAGE_HASH;
            return ret;
        }
        ret = header.size;
        break;
    case SCE_DNAS_MESSAGE_ERROR:
        if (state != DNAS_STATE_CHALLENGE_DONE && state != DNAS_STATE_RESULT_DONE) {
            ret = SCE_DNAS_CORE_ERROR_INVALID_STATE;
            return ret;
        }
        if (header.size != 4) {
            ret = SCE_DNAS_CORE_ERROR_MESSAGE_SIZE;
            return ret;
        }
        __builtin_memcpy(&ret, msg + sizeof(header), sizeof(ret));
        break;
    default:
        ret = SCE_DNAS_CORE_ERROR_MESSAGE_TYPE;
        break;
    }
    return ret;
}

/* Subroutine dnasBuildMessageHeader - Address 0x000020F0 */
static s32 dnasBuildMessageHeader(u8 *msg, SceDnasWord type, SceDnasHash hash, u32 size)
{
    SceDnasMessage header;

    header.magic = SCE_DNAS_MESSAGE_MAGIC;
    header.unk4 = 0;
    header.unk5 = 0;
    header.unk6 = 0;
    header.type = type;
    header.hash = hash;
    header.size = size;
    __builtin_memcpy(msg, &header, sizeof(header));
    return 0;
}

/* Subroutine dnasCheckResultReply - Address 0x000022F0 */
static s32 dnasCheckResultReply(s32 state, SceDnasContext *ctx, u8 *buf, SceSize size)
{
    s32 oldK1;
    s32 ret;
    s32 bodySize;
    s32 len;
    u8 *body;
    pspTime time;
    u64 tick;

    oldK1 = pspShiftK1();
    ret = dnasParseHttpResponse(&ctx->http, (char *)buf, size);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    bodySize = size - ret;
    body = buf + ret;
    if (ctx->http.contentLength < bodySize || bodySize > 0x800) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_BODY_TOO_LONG;
    }
    if (bodySize < ctx->http.contentLength || bodySize < 0x30) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_BODY_TOO_SHORT;
    }
    len = dnasParseMessage(state, ctx, body, NULL);
    if (len < 0) {
        pspSetK1(oldK1);
        return len;
    }
    body += sizeof(SceDnasMessage);

    ret = sceMcctrl_9618EE57(ctx->mcState, body, len);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    if (ret >= 2000) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_MESSAGE_SIZE;
    }
    ctx->decryptedSize = ret;

    ret = sceMcctrl_61550814(ctx->mcState, body, len, g_resultBuf, ret);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    __builtin_memcpy(&time, g_resultBuf, sizeof(time));
    ret = sceRtcGetTick(&time, &tick);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    ret = sceRtc_driver_66054C2A(&tick);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine dnasBuildProxyRequest - Address 0x000024BC */
static s32 dnasBuildProxyRequest(SceDnasContext *ctx, char *buf, SceSize size)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (strlen(ctx->hostname) + 0x19 >= size) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
    }
    ret = sprintf(buf, "%s %s:%s %s\r\n\r\n", "CONNECT", ctx->hostname, "443", "HTTP/1.0");
    if (ret < 0)
        ret = SCE_DNAS_CORE_ERROR_SPRINTF;
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine dnasCheckProxyReply - Address 0x0000256C */
static s32 dnasCheckProxyReply(SceDnasContext *ctx __attribute__((unused)), char *buf, SceSize size)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = SCE_DNAS_CORE_ERROR_PROXY_REPLY;
    if (size >= 12) {
        ret = SCE_DNAS_CORE_ERROR_PROXY_STATUS;
        if (memcmp(buf + 9, "200", 3) == 0)
            ret = 0;
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine dnasBuildConnectRequest - Address 0x000025CC */
static s32 dnasBuildConnectRequest(SceDnasContext *ctx, u8 *buf, SceSize size)
{
    s32 oldK1;
    s32 ret;
    s32 len;
    SceDnasWord type;
    SceDnasHash hash;
    u8 pub[0xB0];

    oldK1 = pspShiftK1();
    memset(&ctx->http, 0, sizeof(ctx->http));
    len = dnasBuildHttpHeader(ctx, 0xE0, (char *)buf, size);
    if (len < 0) {
        pspSetK1(oldK1);
        return len;
    }
    if (size - len < 0xE0) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
    }
    __builtin_memset(&type, 0, sizeof(type));
    type.b[3] = SCE_DNAS_MESSAGE_CONNECT;
    __builtin_memset(&hash, 0, sizeof(hash));
    dnasBuildMessageHeader(buf + len, type, hash, sizeof(pub));
    ret = sceMcctrl_1EDFD6BB(ctx->mcState, pub);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    __builtin_memcpy(buf + len + sizeof(SceDnasMessage), pub, sizeof(pub));
    pspSetK1(oldK1);
    return len + 0xE0;
}

/* Subroutine dnasCheckChallengeReply - Address 0x00002768 */
static s32 dnasCheckChallengeReply(s32 state, SceDnasContext *ctx, u8 *buf, SceSize size)
{
    s32 oldK1;
    s32 ret;
    s32 bodySize;
    u8 *body;
    u8 peer[0x120];

    oldK1 = pspShiftK1();
    ret = dnasParseHttpResponse(&ctx->http, (char *)buf, size);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    bodySize = size - ret;
    body = buf + ret;
    if (ctx->http.contentLength < bodySize) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_BODY_TOO_LONG;
    }
    if (bodySize < ctx->http.contentLength) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_BODY_TOO_SHORT;
    }
    if (bodySize != 0x150 && bodySize != 0x34) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_CONTENT_LENGTH;
    }
    ret = dnasParseMessage(state, ctx, body, NULL);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    __builtin_memcpy(peer, body + sizeof(SceDnasMessage), sizeof(peer));
    ret = sceMcctrl_7CAC25B2(ctx->mcState, peer, (u8 *)&ctx->data1, (u8 *)&ctx->data2, (u8 *)&ctx->data3,
                             ctx->answer);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine dnasBuildResponseRequest - Address 0x000028E8 */
static s32 dnasBuildResponseRequest(SceDnasContext *ctx, u8 *buf, SceSize size)
{
    s32 oldK1;
    s32 len;
    SceDnasWord type;

    oldK1 = pspShiftK1();
    len = dnasBuildHttpHeader(ctx, 0x160, (char *)buf, size);
    if (len < 0) {
        pspSetK1(oldK1);
        return len;
    }
    if (size - len < 0x160) {
        pspSetK1(oldK1);
        return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
    }
    __builtin_memset(&type, 0, sizeof(type));
    type.b[3] = SCE_DNAS_MESSAGE_RESPONSE;
    dnasBuildMessageHeader(buf + len, type, ctx->hash, sizeof(ctx->answer));
    __builtin_memcpy(buf + len + sizeof(SceDnasMessage), ctx->answer, sizeof(ctx->answer));
    pspSetK1(oldK1);
    return len + 0x160;
}
