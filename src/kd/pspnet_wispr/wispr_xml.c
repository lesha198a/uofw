/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* A small parser for the WISPAccessGatewayParam XML of the gateway, and the queries on its result. */

#include <common_imp.h>
#include <usersystemlib_kernel.h>
#include <net/psp_net_error.h>
#include <net/pspnet.h>

#include "pspnet_wispr_int.h"

/* Element names per depth; index 0 is unused, each list ends with "". */
static const char *const g_tagNames[3][14] = { // 0x2C10
    { "XXX", "WISPAccessGatewayParam", "" },
    { "XXX", "Redirect", "Proxy", "AuthenticationReply", "AuthenticationPollReply", "LogoffReply",
      "AbortLoginReply", "" },
    { "XXX", "AccessProcedure", "AccessLocation", "LocationName", "LoginURL", "AbortLoginURL", "MessageType",
      "ResponseCode", "NextURL", "Delay", "ReplyMessage", "LoginResultsURL", "LogoffURL", "" }
};

static WisprParser g_parser; // 0x3F1C
static WisprReply *g_reply; // 0x4128
static s32 g_tagIdx[3]; // 0x412C, name index of the open element of each depth

static s32 wisprXmlEndTag(s32 *matched);
static s32 wisprXmlStoreElement(s32 tag);
static s32 wisprResponseCodeError(u32 responseCode);
static s32 wisprReplyCheck(WisprReply *reply, s32 replyTag, s32 messageType);
static s32 wisprReplyTypeError(s32 replyTag);

/* Subroutine wisprXmlParse - Address 0x00001470 */
s32 wisprXmlParse(char *data, s32 len)
{
    char *p = data;
    s32 state = g_parser.state;
    s32 matched;
    s32 idx;
    char c;

    while (p - data < len) {
        switch (state) {
        case 0: /* text outside of the elements */
            if (*p == '<') {
                state = 1;
                g_parser.pos = 0;
                sceKernelMemset(g_parser.tag, 0, sizeof(g_parser.tag));
            }
            p++;
            break;

        case 1: /* after '<' */
            if (*p == '/' && g_parser.pos == 0) {
                state = 4;
                p++;
                break;
            }
            /* fall through */
        case 4: /* name of a closing tag */
            if (g_parser.pos < sizeof(g_parser.tag)
                && (c = *p) != ' ' && c != '\t' && c != '<' && c != '>') {
                g_parser.tag[g_parser.pos++] = c;
                p++;
                break;
            }
            g_parser.tag[g_parser.pos] = '\0';
            if (state == 1) {
                /* The delimiter is looked at again in the new state. */
                matched = 0;
                if ((u32)g_parser.depth < 3) {
                    for (idx = 1; sceNetStrlen(g_tagNames[g_parser.depth][idx]) != 0; idx++) {
                        if (sceNetStrcasecmp(g_tagNames[g_parser.depth][idx], g_parser.tag) == 0)
                            break;
                    }
                    if (sceNetStrlen(g_tagNames[g_parser.depth][idx]) != 0) {
                        matched = 1;
                        g_tagIdx[g_parser.depth] = idx;
                    } else {
                        matched = 0;
                    }
                }
                state = matched ? 2 : 0;
                break;
            }
            if (state == 4) {
                matched = 0;
                wisprXmlEndTag(&matched);
                if (matched == 1)
                    g_parser.depth--;
                state = 0;
            }
            p++;
            break;

        case 2: /* skip the rest of an opening tag */
            if (*p == '>') {
                state = 0;
                if (++g_parser.depth == 3) {
                    state = 3;
                    g_parser.pos = 0;
                    sceKernelMemset(g_parser.tag, 0, sizeof(g_parser.tag));
                }
            }
            p++;
            break;

        case 3: /* text of an element */
            if (g_parser.pos < sizeof(g_parser.text) && (c = *p) != '<') {
                g_parser.text[g_parser.pos++] = c;
                p++;
            } else {
                u32 pos = g_parser.pos;

                g_parser.pos = 0;
                g_parser.text[pos] = '\0';
                p++;
                state = 1;
                sceKernelMemset(g_parser.tag, 0, sizeof(g_parser.tag));
            }
            break;

        default:
            g_parser.state = state;
            return 0;
        }
    }
    g_parser.state = state;
    return 0;
}

/* Subroutine wisprXmlInit - Address 0x00001798 */
s32 wisprXmlInit(void *buf, SceSize size)
{
    if (size < sizeof(WisprReply))
        return SCE_NET_WISPR_ERROR_INVALID_BUFLEN;

    g_reply = buf;
    sceKernelMemset(&g_parser, 0, sizeof(g_parser));
    sceKernelMemset(g_reply, 0, sizeof(*g_reply));
    sceKernelMemset(g_tagIdx, 0, sizeof(g_tagIdx));
    return 0;
}

/* Subroutine wisprXmlGetReply - Address 0x00001814 */
static s32 wisprXmlGetReply(WisprReply **reply)
{
    *reply = g_reply;
    return 0;
}

/* Subroutine wisprXmlEndTag - Address 0x00001828 */
static s32 wisprXmlEndTag(s32 *matched)
{
    if ((u32)(g_parser.depth - 1) < 3) {
        s32 idx = g_tagIdx[g_parser.depth - 1];

        if (sceNetStrcasecmp(g_tagNames[g_parser.depth - 1][idx], g_parser.tag) == 0) {
            *matched = 1;
            switch (g_parser.depth - 1) {
            case 0:
                g_reply->rootTag = idx;
                break;
            case 1:
                g_reply->replyTag = idx;
                break;
            case 2:
                wisprXmlStoreElement(idx);
                break;
            }
        } else {
            *matched = 0;
        }
    } else {
        *matched = 0;
    }
    return 0;
}

/* Subroutine wisprXmlStoreElement - Address 0x0000191C */
static s32 wisprXmlStoreElement(s32 tag)
{
    s32 i;

    switch (tag) {
    case WISPR_TAG_MESSAGE_TYPE:
        g_reply->messageTypeTag = tag;
        g_reply->messageType = sceNetStrtoul(g_parser.text, NULL, 10);
        break;
    case WISPR_TAG_RESPONSE_CODE:
        g_reply->responseCodeTag = tag;
        g_reply->responseCode = sceNetStrtoul(g_parser.text, NULL, 10);
        break;
    case 1:
    case 2:
    case 3:
    case WISPR_TAG_LOGIN_URL:
    case 5:
    case 8:
    case 9:
    case WISPR_TAG_REPLY_MESSAGE:
    case 11:
    case WISPR_TAG_LOGOFF_URL:
        for (i = 0; i < 7; i++) {
            if (g_reply->elements[i].tag == 0)
                break;
        }
        if (i != 7) {
            g_reply->elements[i].tag = tag;
            sceNetStrncpy(g_reply->elements[i].value, g_parser.text, sizeof(g_parser.text));
            g_reply->elements[i].value[254] = '\0';
        }
        break;
    }
    return 0;
}

/* Looks up the first element with this name; value is left alone if there is none. */
static inline void wisprReplyFindElement(WisprReply *reply, s32 tag, char **value, s32 *found)
{
    s32 i;

    *found = 0;
    for (i = 0; i < 7; i++) {
        if (reply->elements[i].tag == tag)
            break;
    }
    if (i != 7) {
        *value = reply->elements[i].value;
        *found = 1;
    } else {
        *found = 0;
    }
}

/* Subroutine wisprReplyGetLoginUrl - Address 0x00001A24 */
s32 wisprReplyGetLoginUrl(char **loginUrl)
{
    WisprReply *reply;
    s32 found;
    s32 ret;

    *loginUrl = NULL;
    ret = wisprXmlGetReply(&reply);
    if (ret < 0)
        return ret;
    ret = wisprReplyCheck(reply, WISPR_REPLY_REDIRECT, 100);
    if (ret < 0)
        return ret;
    if (reply->responseCode != 0)
        return wisprResponseCodeError(reply->responseCode);

    wisprReplyFindElement(reply, WISPR_TAG_LOGIN_URL, loginUrl, &found);
    return found ? 0 : SCE_NET_WISPR_ERROR_NO_LOGIN_URL;
}

/* Subroutine wisprReplyGetAuthResult - Address 0x00001B00 */
s32 wisprReplyGetAuthResult(s32 *result, s32 *responseCode, char **replyMessage, char **logoffUrl)
{
    WisprReply *reply;
    s32 found;
    s32 ret;

    *replyMessage = NULL;
    *logoffUrl = NULL;
    ret = wisprXmlGetReply(&reply);
    if (ret < 0)
        return ret;
    ret = wisprReplyCheck(reply, WISPR_REPLY_AUTH, 120);
    if (ret < 0)
        return ret;

    wisprReplyFindElement(reply, WISPR_TAG_REPLY_MESSAGE, replyMessage, &found);
    if (!found)
        *replyMessage = NULL;

    *responseCode = reply->responseCode;
    if (reply->responseCode == 50) {
        wisprReplyFindElement(reply, WISPR_TAG_LOGOFF_URL, logoffUrl, &found);
        if (!found)
            *logoffUrl = NULL;
    } else {
        *result = WISPR_RESULT_AUTH_FAILED;
    }
    return 0;
}

/* Subroutine wisprResponseCodeError - Address 0x00001C74 */
static s32 wisprResponseCodeError(u32 responseCode)
{
    switch (responseCode) {
    case 0:
        return SCE_NET_WISPR_ERROR_RC_NO_ERROR;
    case 50:
        return SCE_NET_WISPR_ERROR_RC_LOGIN_SUCCEEDED;
    case 100:
        return SCE_NET_WISPR_ERROR_RC_LOGIN_FAILED;
    case 102:
        return SCE_NET_WISPR_ERROR_RC_RADIUS_ERROR;
    case 105:
        return SCE_NET_WISPR_ERROR_RC_ADMIN_ERROR;
    case 150:
        return SCE_NET_WISPR_ERROR_RC_LOGOFF_SUCCEEDED;
    case 151:
        return SCE_NET_WISPR_ERROR_RC_LOGIN_ABORTED;
    case 200:
        return SCE_NET_WISPR_ERROR_RC_PROXY;
    case 201:
        return SCE_NET_WISPR_ERROR_RC_AUTH_PENDING;
    case 255:
        return SCE_NET_WISPR_ERROR_RC_GATEWAY_ERROR;
    default:
        return SCE_NET_WISPR_ERROR_RC_UNKNOWN;
    }
}

/* Subroutine wisprReplyCheck - Address 0x00001D44 */
static s32 wisprReplyCheck(WisprReply *reply, s32 replyTag, s32 messageType)
{
    if (reply->rootTag != 1) /* WISPAccessGatewayParam */
        return SCE_NET_WISPR_ERROR_NOT_WISPR_REPLY;
    if (reply->replyTag != replyTag)
        return wisprReplyTypeError(reply->replyTag);
    if (reply->messageTypeTag != WISPR_TAG_MESSAGE_TYPE)
        return SCE_NET_WISPR_ERROR_NO_MESSAGE_TYPE;
    if (reply->messageType != messageType) {
        switch (reply->messageType) {
        case 100:
            return SCE_NET_WISPR_ERROR_MSG_INITIAL_REDIRECT;
        case 110:
            return SCE_NET_WISPR_ERROR_MSG_PROXY;
        case 120:
            return SCE_NET_WISPR_ERROR_MSG_AUTH;
        case 130:
            return SCE_NET_WISPR_ERROR_MSG_LOGOFF;
        case 140:
            return SCE_NET_WISPR_ERROR_MSG_AUTH_POLL;
        default:
            return SCE_NET_WISPR_ERROR_MSG_UNKNOWN;
        case 150:
            return SCE_NET_WISPR_ERROR_MSG_ABORT_LOGIN;
        }
    }
    if (reply->responseCodeTag != WISPR_TAG_RESPONSE_CODE)
        return SCE_NET_WISPR_ERROR_NO_RESPONSE_CODE;
    return 0;
}

/* Subroutine wisprReplyTypeError - Address 0x00001E40 */
static s32 wisprReplyTypeError(s32 replyTag)
{
    switch (replyTag) {
    case WISPR_REPLY_REDIRECT:
        return SCE_NET_WISPR_ERROR_GOT_REDIRECT;
    case 0:
    default:
        return SCE_NET_WISPR_ERROR_GOT_UNKNOWN_REPLY;
    case 2:
        return SCE_NET_WISPR_ERROR_GOT_PROXY;
    case WISPR_REPLY_AUTH:
        return SCE_NET_WISPR_ERROR_GOT_AUTH_REPLY;
    case 4:
        return SCE_NET_WISPR_ERROR_GOT_AUTH_POLL_REPLY;
    case 5:
        return SCE_NET_WISPR_ERROR_GOT_LOGOFF_REPLY;
    case 6:
        return SCE_NET_WISPR_ERROR_GOT_ABORT_LOGIN_REPLY;
    }
}
