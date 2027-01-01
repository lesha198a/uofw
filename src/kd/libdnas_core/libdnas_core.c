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

/* Subroutine sceDNASCoreGetProductCode - Address 0x00000000 */
s32 sceDNASCoreGetProductCode(u16 *productCode)
{
    s32 oldK1;
    SceUID modId;
    ScePsCode psCode;
    s32 modResult;
    s32 ret;

    oldK1 = pspShiftK1();
    if (productCode == NULL || !pspK1PtrOk(productCode)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }

    ret = sceKernelSearchModuleByName("sceChkreg");
    if (ret == (s32)SCE_ERROR_KERNEL_UNKNOWN_MODULE) {
        ret = sceKernelLoadModuleForKernel("flash0:/kd/chkreg.prx", 0, NULL);
        if (ret < 0)
            goto end;
        modId = ret;
        ret = sceKernelStartModule(modId, 0, NULL, &modResult, NULL);
    } else {
        if (ret < 0)
            goto end;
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
end:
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
        goto end;
    }
    g_proxySize = ret;
    g_proxyPos = 0;
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDNASCoreCheckProxyResponse - Address 0x00000190 */
s32 sceDNASCoreCheckProxyResponse(void)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (g_proxySize >= sizeof(g_proxyBuf)) {
        g_state = DNAS_STATE_ERROR;
        ret = SCE_DNAS_CORE_ERROR_DATA_TOO_LONG;
    } else {
        ret = dnasCheckProxyReply(&g_ctx, g_proxyBuf, g_proxySize);
        if (ret < 0)
            g_state = DNAS_STATE_ERROR;
    }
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
        ret = SCE_DNAS_CORE_ERROR_INVALID_STATE;
        goto end;
    }
    ret = dnasBuildConnectRequest(&g_ctx, g_dataBuf, sizeof(g_dataBuf));
    if (ret < 0) {
        g_state = DNAS_STATE_ERROR;
        goto end;
    }
    g_state = DNAS_STATE_CONNECT_MADE;
    g_dataSize = ret;
    g_dataPos = 0;
end:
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
        ret = SCE_DNAS_CORE_ERROR_INVALID_STATE;
        goto end;
    }
    ret = dnasBuildResponseRequest(&g_ctx, g_dataBuf, sizeof(g_dataBuf));
    if (ret < 0) {
        g_state = DNAS_STATE_ERROR;
        goto end;
    }
    g_state = DNAS_STATE_RESPONSE_MADE;
    g_dataSize = ret;
    g_dataPos = 0;
end:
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
        ret = SCE_DNAS_CORE_ERROR_INVALID_STATE;
        goto end;
    }
    ret = dnasCheckResultReply(g_state, &g_ctx, g_dataBuf, g_dataSize);
    if (ret < 0) {
        g_state = DNAS_STATE_ERROR;
        goto end;
    }
    sceKernelSetDNAS(1);
end:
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
    g_proxySize = 0;
    g_redirected = 0;
    memset((u8 *)&g_ctx, 0, sizeof(g_ctx));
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
    u32 regionWord;
    s32 modResult;
    ScePsCode psCode;
    SceGameInfo *info;
    s32 ret;

    oldK1 = pspShiftK1();
    if (g_state != DNAS_STATE_NONE && g_state != DNAS_STATE_INIT) {
        ret = SCE_DNAS_CORE_ERROR_INVALID_STATE;
        goto end;
    }

    memset(g_dataBuf, 0, sizeof(g_dataBuf));
    memset(g_proxyBuf, 0, sizeof(g_proxyBuf));
    memset((u8 *)&g_ctx, 0, sizeof(g_ctx));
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
            if (g_ctx.type == 0) {
                sprintf(g_ctx.hostname, "%04x.%s", (u8)psCode.productCode, "pspgate1.dnas.playstation.org");
                sprintf(g_ctx.path, "%s%04x", "/dnas-scei/psp-connect_", (u8)psCode.productCode);
            } else if (g_ctx.type == 1) {
                __builtin_strcpy(g_ctx.hostname, "pspdnas-ld02.rd.scei.sony.co.jp");
                __builtin_strcpy(g_ctx.path, "/dnas-scei/psp-connect_debug");
            }
        }
    }

    if (g_ctx.chkregId > 0) {
        sceKernelStopModule(g_ctx.chkregId, 0, NULL, NULL, NULL);
        ret = sceKernelUnloadModule(g_ctx.chkregId);
        g_ctx.chkregId = -1;
    }
    if (ret < 0) {
        goto end;
    }

    info = sceKernelGetGameInfo();
    regionWord = 0;
    switch ((u32)region) {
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
        goto end;
    }
    ret = sceKernelGetDNAS() == 1;
    g_state = DNAS_STATE_INIT;
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDNASCoreGetHostnameBase - Address 0x000009FC */
s32 sceDNASCoreGetHostnameBase(char *hostname)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!dnasK1BufOk(hostname, 0x80)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    memset(hostname, 0, 0x80);
    __builtin_memcpy(hostname, "pspgate1.dnas.playstation.org", sizeof("pspgate1.dnas.playstation.org") - 1);
    ret = 0;
end:
    pspSetK1(oldK1);
    return ret;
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
        ret = SCE_DNAS_CORE_ERROR_INVALID_STATE;
        goto end;
    }
    if (!dnasK1BufOk(hostname, 0x80)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    memset(hostname, 0, 0x80);

    ret = dnasCheckChallengeReply(g_state, &g_ctx, g_dataBuf, g_dataSize);
    if (ret != (s32)SCE_DNAS_CORE_ERROR_REDIRECT && ret < 0) {
        g_state = DNAS_STATE_ERROR;
        goto end;
    }
    if (ret == (s32)SCE_DNAS_CORE_ERROR_REDIRECT) {
        if (g_redirected != 0) {
            g_state = DNAS_STATE_ERROR;
            ret = SCE_DNAS_CORE_ERROR_REDIRECT_TWICE;
            goto end;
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
                        ret = SCE_DNAS_CORE_ERROR_INVALID_ARGUMENT;
                        goto end;
                    }
                    __builtin_memcpy(hostname, g_ctx.hostname, sizeof(g_ctx.hostname));
                    g_redirected = 1;
                    g_state = DNAS_STATE_INIT;
                    ret = 0;
                    goto end;
                }
            }
        }
        g_state = DNAS_STATE_ERROR;
        ret = SCE_DNAS_CORE_ERROR_REDIRECT_URL;
        goto end;
    } else if (ret < 0) {
        g_state = DNAS_STATE_ERROR;
    } else {
        g_state = DNAS_STATE_CHALLENGE_OK;
    }
end:
    pspSetK1(oldK1);
    return ret;
}

/* Copies the next part of the request in g_dataBuf to the caller; a call with nothing left ends the reading. */
static s32 dnasReadData(u8 *buf, SceSize size)
{
    s32 ret;

    if (buf == NULL || size == 0)
        return SCE_DNAS_CORE_ERROR_INVALID_ARGUMENT;
    if (g_state != DNAS_STATE_CONNECT_MADE && g_state != DNAS_STATE_RESPONSE_MADE
        && g_state != DNAS_STATE_CONNECT_READ && g_state != DNAS_STATE_RESPONSE_READ)
        return SCE_DNAS_CORE_ERROR_INVALID_STATE;
    if (g_dataPos > g_dataSize) {
        g_state = DNAS_STATE_ERROR;
        return SCE_DNAS_CORE_ERROR_INVALID_STATE;
    }
    if (size + g_dataPos >= g_dataSize)
        size = g_dataSize - g_dataPos;
    if (size == 0) {
        if (g_state == DNAS_STATE_CONNECT_READ) {
            g_state = DNAS_STATE_CONNECT_DONE;
            ret = 0;
        } else if (g_state == DNAS_STATE_RESPONSE_READ) {
            g_state = DNAS_STATE_RESPONSE_DONE;
            ret = 0;
        } else {
            g_state = DNAS_STATE_ERROR;
            ret = SCE_DNAS_CORE_ERROR_INVALID_STATE;
        }
        g_dataSize = 0;
        g_dataPos = 0;
        return ret;
    }
    memcpy(buf, g_dataBuf + g_dataPos, size);
    g_dataPos += size;
    ret = size;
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
    return ret;
}

/* Appends a part of the server's reply to g_dataBuf; a call without data ends the reply. */
static s32 dnasWriteData(const u8 *data, SceSize size)
{
    u8 *end;

    if (g_state == DNAS_STATE_CONNECT_DONE || g_state == DNAS_STATE_CHALLENGE_WRITE)
        g_state = DNAS_STATE_CHALLENGE_WRITE;
    else
        g_state = DNAS_STATE_RESULT_WRITE;

    if (data == NULL || size == 0) {
        if (g_dataPos >= sizeof(g_dataBuf) - 1) {
            g_state = DNAS_STATE_ERROR;
            return SCE_DNAS_CORE_ERROR_DATA_TOO_LONG;
        }
        end = g_dataBuf + g_dataPos;
        *end = 0;
        switch (g_state) {
        case DNAS_STATE_CHALLENGE_WRITE:
            g_state = DNAS_STATE_CHALLENGE_DONE;
            break;
        case DNAS_STATE_RESULT_WRITE:
            g_state = DNAS_STATE_RESULT_DONE;
            break;
        default:
            return SCE_DNAS_CORE_ERROR_INVALID_STATE;
        }
        g_dataSize = g_dataPos;
        g_dataPos = 0;
        return 0;
    }
    if (size + g_dataPos >= sizeof(g_dataBuf) - 1) {
        g_state = DNAS_STATE_ERROR;
        return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
    }
    memcpy(g_dataBuf + g_dataPos, data, size);
    g_dataPos += size;
    return size;
}

/* Subroutine sceDNASCoreGetResponse - Address 0x00000D74 */
s32 sceDNASCoreGetResponse(u8 *buf, SceSize size)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (g_state != DNAS_STATE_RESPONSE_MADE && g_state != DNAS_STATE_RESPONSE_READ) {
        ret = SCE_DNAS_CORE_ERROR_INVALID_STATE;
        goto end;
    }
    if (!dnasK1BufOk(buf, size)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    ret = dnasReadData(buf, size);
end:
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
        ret = SCE_DNAS_CORE_ERROR_INVALID_STATE;
        goto end;
    }
    if (!dnasK1BufOk(data, size)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    ret = dnasWriteData(data, size);
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDNASCoreGetHostname - Address 0x000010E8 */
s32 sceDNASCoreGetHostname(char *hostname)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!dnasK1BufOk(hostname, 0x80)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    memset(hostname, 0, 0x80);
    __builtin_memcpy(hostname, g_ctx.hostname, sizeof(g_ctx.hostname));
    ret = 0;
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDNASCoreSetProxyResponse - Address 0x00001230 */
s32 sceDNASCoreSetProxyResponse(const u8 *data, SceSize size)
{
    char *end;
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!dnasK1BufOk(data, size)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    if (data == NULL || size == 0) {
        if (g_proxyPos >= sizeof(g_proxyBuf) - 1) {
            g_state = DNAS_STATE_ERROR;
            ret = SCE_DNAS_CORE_ERROR_DATA_TOO_LONG;
            goto end;
        }
        end = g_proxyBuf + g_proxyPos;
        *end = '\0';
        g_proxySize = g_proxyPos;
        g_proxyPos = 0;
        ret = 0;
        goto end;
    }
    if (size + g_proxyPos >= sizeof(g_proxyBuf) - 1) {
        g_state = DNAS_STATE_ERROR;
        ret = SCE_DNAS_CORE_ERROR_PROXY_OVERFLOW;
        goto end;
    }
    memcpy(g_proxyBuf + g_proxyPos, data, size);
    g_proxyPos += size;
    ret = size;
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDNASCoreSetChallenge - Address 0x00001348 */
s32 sceDNASCoreSetChallenge(const u8 *data, SceSize size)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (g_state != DNAS_STATE_CONNECT_DONE && g_state != DNAS_STATE_CHALLENGE_WRITE) {
        ret = SCE_DNAS_CORE_ERROR_INVALID_STATE;
        goto end;
    }
    if (!dnasK1BufOk(data, size)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    ret = dnasWriteData(data, size);
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDNASCoreGetProxyRequest - Address 0x0000147C */
s32 sceDNASCoreGetProxyRequest(u8 *buf, SceSize size)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!dnasK1BufOk(buf, size)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    if (buf == NULL || size == 0) {
        ret = SCE_DNAS_CORE_ERROR_INVALID_ARGUMENT;
        goto end;
    }
    if (g_proxyPos > g_proxySize) {
        g_state = DNAS_STATE_ERROR;
        ret = SCE_DNAS_CORE_ERROR_INVALID_STATE;
        goto end;
    }
    if (size + g_proxyPos >= g_proxySize)
        size = g_proxySize - g_proxyPos;
    if (size == 0) {
        g_proxyPos = 0;
        g_proxySize = 0;
        ret = 0;
        goto end;
    }
    memcpy(buf, g_proxyBuf + g_proxyPos, size);
    g_proxyPos += size;
    ret = size;
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceDNASCoreGetConnect - Address 0x0000156C */
s32 sceDNASCoreGetConnect(u8 *buf, SceSize size)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (g_state != DNAS_STATE_CONNECT_MADE && g_state != DNAS_STATE_CONNECT_READ) {
        ret = SCE_DNAS_CORE_ERROR_INVALID_STATE;
        goto end;
    }
    if (!dnasK1BufOk(buf, size)) {
        ret = SCE_ERROR_PRIV_REQUIRED;
        goto end;
    }
    ret = dnasReadData(buf, size);
end:
    pspSetK1(oldK1);
    return ret;
}
