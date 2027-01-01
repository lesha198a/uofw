/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* The messages of the exchange with the DNAS server: HTTP headers, message headers and their contents. */

#include <common_imp.h>
#include <dnas_core.h>
#include <rtc.h>
#include <sysmem_sysclib.h>

#include "libdnas_core_int.h"

struct { u8 b[2000]; } g_result; // 0x48F8

/* Subroutine dnasBuildHttpHeader - Address 0x0000174C */
s32 dnasBuildHttpHeader(SceDnasContext *ctx, s32 contentLength, char *buf, SceSize size)
{
    s32 pos;
    s32 len;
    SceDnasHttpResponse *http = &ctx->http;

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
    pos += len;
    size -= len;

    if (size < 0x1A)
        return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
    len = sprintf(buf + pos, "%s %s\r\n", "Content-Type:", "image/gif");
    if (len < 0)
        return SCE_DNAS_CORE_ERROR_SPRINTF;
    pos += len;
    size -= len;

    if (size < 0x17)
        return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
    len = sprintf(buf + pos, "%s %d\r\n", "Content-Length:", contentLength);
    if (len < 0)
        return SCE_DNAS_CORE_ERROR_SPRINTF;
    pos += len;
    size -= len;

    if (size < 0x2D)
        return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
    len = 0;
    if (ctx->type == 0)
        len = sprintf(buf + pos, "%s %s\r\n", "User-Agent:", "open sesame asdfjkl");
    else if (ctx->type == 1)
        len = sprintf(buf + pos, "%s %s\r\n", "User-Agent:", "abra cadabra jugemjugem");
    if (len < 0)
        return SCE_DNAS_CORE_ERROR_SPRINTF;
    pos += len;
    size -= len;

    if (http->cookie[0] != '\0') {
        if (strlen(http->cookie) + 10 >= size)
            return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
        len = sprintf(buf + pos, "%s %s\r\n", "Cookie:", http->cookie);
        if (len < 0)
            return SCE_DNAS_CORE_ERROR_SPRINTF;
        pos += len;
        size -= len;
    }
    http->cookie[0] = '\0';

    if (size < 3)
        return SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
    __builtin_strcpy(buf + pos, "\r\n");
    return pos + 2;
}

/* Subroutine dnasParseHttpResponse - Address 0x00001A04 */
s32 dnasParseHttpResponse(SceDnasHttpResponse *http, char *buf, SceSize size)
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
    if (!(look_ctype_table(buf[5]) & 4))
        return SCE_DNAS_CORE_ERROR_HTTP_STATUS_LINE;
    if (buf[6] != '.')
        return SCE_DNAS_CORE_ERROR_HTTP_STATUS_LINE;
    if (!(look_ctype_table(buf[7]) & 4))
        return SCE_DNAS_CORE_ERROR_HTTP_STATUS_LINE;
    if (buf[8] != ' ')
        return SCE_DNAS_CORE_ERROR_HTTP_STATUS_LINE;
    if (buf[5] != '1' || (u8)(buf[7] - '0') >= 2)
        return SCE_DNAS_CORE_ERROR_HTTP_STATUS_LINE;
    line = buf + 9;
    if (len - 9 < 0)
        return SCE_DNAS_CORE_ERROR_HTTP_MALFORMED;
    if (len - 9 < 3)
        return SCE_DNAS_CORE_ERROR_HTTP_MALFORMED;

    redirect = 0;
    if (strncmp(line, "200", 3) != 0) {
        if (strncmp(line, "302", 3) != 0)
            return SCE_DNAS_CORE_ERROR_HTTP_STATUS;
        redirect = 1;
    }

    remaining = size - strlen(buf) - 2;
    value = end + 2;
    if (remaining < 0)
        return SCE_DNAS_CORE_ERROR_HTTP_MALFORMED;
    line = value;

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

    if (!redirect) {
        if (http->contentLength <= 0)
            return SCE_DNAS_CORE_ERROR_NO_CONTENT_LENGTH;
        if (http->contentLength >= 0x800)
            return SCE_DNAS_CORE_ERROR_CONTENT_LENGTH;
        return size - remaining;
    }
    if (http->location[0] == '\0')
        return SCE_DNAS_CORE_ERROR_NO_LOCATION;
    return SCE_DNAS_CORE_ERROR_REDIRECT;
}

/* Subroutine dnasParseMessage - Address 0x00001E00 */
s32 dnasParseMessage(s32 state, SceDnasContext *ctx, const u8 *msg, u32 *msgSize)
{
    SceDnasMessage header;
    s32 ret;
    u32 size;

    ret = 0;
    __builtin_memcpy(&header.magic, msg, sizeof(header.magic));
    header.unk4 = msg[4];
    header.unk5 = msg[5];
    __builtin_memcpy(&header.unk6, msg + 6, sizeof(header.unk6));
    header.type = msg[11];
    __builtin_memcpy(header.hash, msg + 12, sizeof(header.hash));
    __builtin_memcpy(&header.size, msg + 44, sizeof(header.size));
    if (msgSize != NULL)
        *msgSize = header.size;

    if (header.magic != SCE_DNAS_MESSAGE_MAGIC) {
        ret = SCE_DNAS_CORE_ERROR_MESSAGE_MAGIC;
        goto end;
    }
    if (header.unk5 != 0) {
        ret = SCE_DNAS_CORE_ERROR_MESSAGE_UNK5;
        goto end;
    }
    if (header.unk6 != 0) {
        ret = SCE_DNAS_CORE_ERROR_MESSAGE_UNK6;
        goto end;
    }

    switch (header.type) {
    case SCE_DNAS_MESSAGE_CHALLENGE:
        if (state != DNAS_STATE_CHALLENGE_DONE) {
            ret = SCE_DNAS_CORE_ERROR_MESSAGE_TYPE;
            goto end;
        }
        if (header.size != 0x120) {
            ret = SCE_DNAS_CORE_ERROR_MESSAGE_SIZE;
            goto end;
        }
        __builtin_memcpy(ctx->hash, header.hash, sizeof(ctx->hash));
        ret = header.size;
        break;
    case SCE_DNAS_MESSAGE_RESULT:
        if (state != DNAS_STATE_RESULT_DONE) {
            ret = SCE_DNAS_CORE_ERROR_MESSAGE_TYPE;
            goto end;
        }
        size = header.size;
        if (size > 2000) {
            ret = SCE_DNAS_CORE_ERROR_MESSAGE_SIZE;
            goto end;
        }
        if (memcmp(ctx->hash, header.hash, sizeof(header.hash)) != 0) {
            ret = SCE_DNAS_CORE_ERROR_MESSAGE_HASH;
            goto end;
        }
        ret = size;
        break;
    case SCE_DNAS_MESSAGE_ERROR:
        if (state != DNAS_STATE_CHALLENGE_DONE && state != DNAS_STATE_RESULT_DONE) {
            ret = SCE_DNAS_CORE_ERROR_INVALID_STATE;
            goto end;
        }
        if (header.size != 4) {
            ret = SCE_DNAS_CORE_ERROR_MESSAGE_SIZE;
            goto end;
        }
        __builtin_memcpy(&ret, msg + sizeof(header), sizeof(ret));
        break;
    default:
        ret = SCE_DNAS_CORE_ERROR_MESSAGE_TYPE;
        break;
    }
end:
    return ret;
}

/* Subroutine dnasBuildMessageHeader - Address 0x000020F0 */
s32 dnasBuildMessageHeader(u8 *msg, SceDnasWord type, SceDnasHash hash, u32 size)
{
    SceDnasMessage header;

    header.magic = SCE_DNAS_MESSAGE_MAGIC;
    header.unk4 = 0;
    header.unk5 = 0;
    header.unk6 = 0;
    __builtin_memcpy(header.unk8, &type, sizeof(type));
    __builtin_memcpy(header.hash, &hash, sizeof(hash));
    header.size = size;

    __builtin_memcpy(msg, &header.magic, sizeof(header.magic));
    msg[4] = header.unk4;
    msg[5] = header.unk5;
    __builtin_memcpy(msg + 6, &header.unk6, sizeof(header.unk6));
    __builtin_memcpy(msg + 8, header.unk8, sizeof(header.unk8));
    msg[11] = header.type;
    __builtin_memcpy(msg + 12, header.hash, sizeof(header.hash));
    __builtin_memcpy(msg + 44, &header.size, sizeof(header.size));
    return 0;
}

/* Subroutine dnasCheckResultReply - Address 0x000022F0 */
s32 dnasCheckResultReply(s32 state, SceDnasContext *ctx, u8 *buf, SceSize size)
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
        goto end;
    }
    bodySize = size - ret;
    body = buf + ret;
    if (ctx->http.contentLength < bodySize || bodySize > 0x800) {
        ret = SCE_DNAS_CORE_ERROR_BODY_TOO_LONG;
        goto end;
    }
    if (bodySize < ctx->http.contentLength || bodySize < 0x30) {
        ret = SCE_DNAS_CORE_ERROR_BODY_TOO_SHORT;
        goto end;
    }
    ret = dnasParseMessage(state, ctx, body, NULL);
    if (ret < 0) {
        goto end;
    }
    len = ret;
    body += sizeof(SceDnasMessage);

    ret = sceMcctrl_9618EE57(ctx->mcState, body, len);
    if (ret < 0) {
        goto end;
    }
    if (ret >= 2000) {
        ret = SCE_DNAS_CORE_ERROR_MESSAGE_SIZE;
        goto end;
    }
    ctx->decryptedSize = ret;

    ret = sceMcctrl_61550814(ctx->mcState, body, len, (u8 *)&g_result, ret);
    if (ret < 0) {
        goto end;
    }
    __builtin_memcpy(&time, &g_result, sizeof(time));
    ret = sceRtcGetTick(&time, &tick);
    if (ret < 0) {
        goto end;
    }
    ret = sceRtc_driver_66054C2A(&tick);
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine dnasBuildProxyRequest - Address 0x000024BC */
s32 dnasBuildProxyRequest(SceDnasContext *ctx, char *buf, SceSize size)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (strlen(ctx->hostname) + 0x19 >= size) {
        ret = SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
        goto end;
    }
    ret = sprintf(buf, "%s %s:%s %s\r\n\r\n", "CONNECT", ctx->hostname, "443", "HTTP/1.0");
    if (ret < 0)
        ret = SCE_DNAS_CORE_ERROR_SPRINTF;
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine dnasCheckProxyReply - Address 0x0000256C */
s32 dnasCheckProxyReply(SceDnasContext *ctx __attribute__((unused)), char *buf, SceSize size)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (size < 12)
        ret = SCE_DNAS_CORE_ERROR_PROXY_REPLY;
    else if (memcmp(buf + 9, "200", 3) != 0)
        ret = SCE_DNAS_CORE_ERROR_PROXY_STATUS;
    else
        ret = 0;
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine dnasBuildConnectRequest - Address 0x000025CC */
s32 dnasBuildConnectRequest(SceDnasContext *ctx, u8 *buf, SceSize size)
{
    s32 oldK1;
    s32 ret;
    s32 status;
    s32 pos;
    SceDnasWord type;
    SceDnasHash hash;
    u8 pub[0xB0];

    oldK1 = pspShiftK1();
    memset(&ctx->http, 0, sizeof(ctx->http));
    ret = dnasBuildHttpHeader(ctx, 0xE0, (char *)buf, size);
    if (ret < 0)
        goto end;
    if (size - ret < 0xE0) {
        ret = SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
        goto end;
    }
    __builtin_memset(&type, 0, sizeof(type));
    type.type = SCE_DNAS_MESSAGE_CONNECT;
    __builtin_memset(&hash, 0, sizeof(hash));
    dnasBuildMessageHeader(buf + ret, type, hash, sizeof(pub));
    pos = ret + sizeof(SceDnasMessage);
    status = sceMcctrl_1EDFD6BB(ctx->mcState, pub);
    if (status < 0) {
        ret = status;
        goto end;
    }
    __builtin_memcpy(buf + pos, pub, sizeof(pub));
    ret += 0xE0;
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine dnasCheckChallengeReply - Address 0x00002768 */
s32 dnasCheckChallengeReply(s32 state, SceDnasContext *ctx, u8 *buf, SceSize size)
{
    s32 oldK1;
    s32 ret;
    s32 bodySize;
    u8 *body;
    u8 peer[0x120];

    oldK1 = pspShiftK1();
    ret = dnasParseHttpResponse(&ctx->http, (char *)buf, size);
    if (ret < 0) {
        goto end;
    }
    bodySize = size - ret;
    body = buf + ret;
    if (ctx->http.contentLength < bodySize) {
        ret = SCE_DNAS_CORE_ERROR_BODY_TOO_LONG;
        goto end;
    }
    if (bodySize < ctx->http.contentLength) {
        ret = SCE_DNAS_CORE_ERROR_BODY_TOO_SHORT;
        goto end;
    }
    if (bodySize != 0x150 && bodySize != 0x34) {
        ret = SCE_DNAS_CORE_ERROR_CONTENT_LENGTH;
        goto end;
    }
    ret = dnasParseMessage(state, ctx, body, NULL);
    if (ret < 0) {
        goto end;
    }
    __builtin_memcpy(peer, body + sizeof(SceDnasMessage), sizeof(peer));
    ret = sceMcctrl_7CAC25B2(ctx->mcState, peer, (u8 *)&ctx->data1, (u8 *)&ctx->data2, (u8 *)&ctx->data3,
                             ctx->answer);
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine dnasBuildResponseRequest - Address 0x000028E8 */
s32 dnasBuildResponseRequest(SceDnasContext *ctx, u8 *buf, SceSize size)
{
    s32 oldK1;
    s32 ret;
    s32 pos;
    s32 len;
    SceDnasWord type;
    SceDnasHash hash;

    oldK1 = pspShiftK1();
    len = dnasBuildHttpHeader(ctx, 0x160, (char *)buf, size);
    if (len < 0) {
        ret = len;
        goto end;
    }
    if (size - len < 0x160) {
        ret = SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW;
        goto end;
    }
    __builtin_memset(&type, 0, sizeof(type));
    __builtin_memcpy(&hash, ctx->hash, sizeof(hash));
    type.type = SCE_DNAS_MESSAGE_RESPONSE;
    dnasBuildMessageHeader(buf + len, type, hash, sizeof(ctx->answer));
    pos = len + sizeof(SceDnasMessage);
    __builtin_memcpy(buf + pos, ctx->answer, sizeof(ctx->answer));
    ret = len + 0x160;
end:
    pspSetK1(oldK1);
    return ret;
}
