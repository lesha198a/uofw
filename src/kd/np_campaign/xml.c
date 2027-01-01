/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* A small streaming XML parser. */

#include <sysmem_kernel.h>
#include <net/pspnet.h>

#include "np_campaign_int.h"

static s32 campXmlStartElement(SceNpCampXmlParser *parser, s32 *found);
static s32 campXmlEndElement(SceNpCampXmlParser *parser, s32 *matched);
static s32 campXmlDecode(char *dst, u32 dstSize, const u8 *src, s32 srcLen, u32 *outSize);
static s32 campXmlDecodeChar(char *dst, u32 dstSize, const u8 *src, u32 srcLen, u32 *outLen, u32 *inLen);

/* Subroutine campXmlParse - Address 0x000013C8 */
s32 campXmlParse(SceNpCampXmlParser *parser, char *data, s32 size)
{
    u8 *p = (u8 *)data;
    s32 state = parser->state;
    s32 ret = 0;
    s32 found;
    u32 outLen;
    u32 inLen;
    u32 n;
    char buf[16];
    u8 c;

    while (p - (u8 *)data < size) {
        switch (state) {
        case 0:
            if (*p == '<') {
                parser->closing = 0;
                parser->flags = 0;
                state = 1;
                parser->len = 0;
                sceKernelMemset(parser->name, 0, sizeof(parser->name));
                sceKernelMemset(parser->value, 0, sizeof(parser->value));
                p++;
            } else
                p++;
            break;

        case 1:
            c = *p;
            if (c == '/' && parser->len == 0) {
                p++;
                state = 4;
                break;
            }
        collectName:
            if (parser->len < sizeof(parser->name) - 1 && c != ' ' && c != '\t' && c != '\r' && c != '\n'
                && c != '/' && c != '<' && c != '>') {
                parser->name[parser->len] = c;
                p++;
                parser->len++;
                break;
            }
            if (c == '/')
                parser->closing = 1;
            parser->name[parser->len] = 0;
            if (state == 1) {
                found = 0;
                ret = campXmlStartElement(parser, &found);
                if (ret < 0)
                    return ret;
                state = found ? 2 : 0;
            } else if (state == 4) {
                found = 0;
                ret = campXmlEndElement(parser, &found);
                if (ret < 0)
                    return ret;
                if (found == 1)
                    parser->depth--;
                state = 0;
                p++;
            } else
                p++;
            break;

        case 2:
            switch (*p) {
            case '>': {
                u32 depth = parser->depth;

                parser->depth = depth + 1;
                state = 4;
                if (parser->closing == 1) {
                    parser->flags = 0;
                    break;
                }
                state = 0;
                if (parser->schema->levels[depth][parser->index[depth]].hasText == 1) {
                    parser->len = 0;
                    sceKernelMemset(parser->value, 0, sizeof(parser->value));
                    parser->entityRemain = 0;
                    parser->entityLen = 0;
                    state = 3;
                    sceKernelMemset(parser->entity, 0, sizeof(parser->entity));
                    p++;
                    break;
                }
            }
            /* fall through */
            case '\t':
            case '\n':
            case '\r':
            case ' ':
            case '/':
                p++;
                break;
            default:
                parser->len = 0;
                parser->flags = 0;
                state = 5;
                sceKernelMemset(parser->name, 0, sizeof(parser->name));
                sceKernelMemset(parser->value, 0, sizeof(parser->value));
                break;
            }
            break;

        case 3:
            if (parser->entityRemain != 0) {
                n = parser->entityRemain;
                if ((u32)(size - (p - (u8 *)data)) < n)
                    n = size - (p - (u8 *)data);
                sceKernelMemcpy(parser->entity + parser->entityLen, p, n);
                parser->entityLen += n;
                parser->entityRemain -= n;
                if (parser->entityRemain != 0) {
                    p += n;
                    break;
                }
                ret = campXmlDecodeChar(buf, 6, (u8 *)parser->entity, parser->entityLen, &outLen, &inLen);
                if (ret == (s32)SCE_NP_CAMP_ERROR_XML_NEED_MORE_DATA) {
                    p += n;
                    parser->entityRemain = inLen - parser->entityLen;
                    break;
                }
                if (ret < 0) {
                    outLen = 1;
                    inLen = 1;
                    sceKernelMemcpy(buf, parser->entity, 1);
                } else {
                    parser->entityRemain = 0;
                    parser->entityLen = 0;
                }
            } else {
                n = 6;
                if ((u32)(size - (p - (u8 *)data)) < n)
                    n = size - (p - (u8 *)data);
                ret = campXmlDecodeChar(buf, 6, p, n, &outLen, &inLen);
                if (ret == (s32)SCE_NP_CAMP_ERROR_XML_NEED_MORE_DATA) {
                    sceKernelMemcpy(parser->entity, p, n);
                    p += n;
                    parser->entityRemain = inLen - n;
                    parser->entityLen = n;
                    break;
                }
                if (ret < 0) {
                    outLen = 1;
                    inLen = 1;
                    sceKernelMemcpy(buf, p, 1);
                    n = 1;
                } else
                    n = inLen;
            }
            if (parser->len + outLen < sizeof(parser->value) && !(outLen == 1 && inLen == 1 && (u8)buf[0] == '<')) {
                sceKernelMemcpy(parser->value + parser->len, buf, outLen);
                p += n;
                parser->len += outLen;
            } else {
                parser->value[parser->len] = 0;
                parser->len = 0;
                p++;
                sceKernelMemset(parser->name, 0, sizeof(parser->name));
                parser->closing = 0;
                state = 1;
                parser->flags = 0;
            }
            break;

        case 4:
            c = *p;
            goto collectName;

        case 5:
            if (parser->len < sizeof(parser->name) - 1) {
                if (parser->flags != 1) {
                    c = *p;
                    if (c != ' ' && c != '\t' && c != '\r' && c != '\n' && c != '/' && c != '=' && c != '>') {
                        parser->name[parser->len] = c;
                        p++;
                        parser->len++;
                        break;
                    }
                    parser->name[parser->len] = 0;
                    parser->flags = 1;
                }
                switch (*p) {
                case '\t':
                case '\n':
                case '\r':
                case ' ':
                    p++;
                    break;
                case '/':
                    parser->closing = 1;
                    p++;
                    break;
                case '=':
                    p++;
                    state = 6;
                    parser->len = 0;
                    parser->flags = 0;
                    break;
                default:
                    goto nameAttribute;
                }
                break;
            }
        nameAttribute:
            ret = parser->callback(parser, SCE_NP_CAMP_XML_ATTRIBUTE, parser->depth, parser->index[parser->depth],
                parser->name, parser->value, parser->arg);
            if (ret < 0)
                return ret;
            state = 2;
            break;

        case 6:
            if (parser->len < sizeof(parser->value) - 1) {
                if ((parser->flags & 2) && *p != '"' && *p != '\'') {
                    parser->value[parser->len] = *p;
                    p++;
                    parser->len++;
                    break;
                }
                c = *p;
                switch (c) {
                case '\t':
                case '\n':
                case '\r':
                case ' ':
                    if (!(parser->flags & 1)) {
                        p++;
                        break;
                    }
                    /* fall through */
                case '/':
                    if (c == '/')
                        parser->closing = 1;
                    /* fall through */
                case '>':
                    goto valueAttribute;
                case '"':
                case '\'':
                    if (parser->flags & 2) {
                        p++;
                        parser->flags &= ~2;
                    } else {
                        p++;
                        parser->flags |= 3;
                    }
                    break;
                default:
                    parser->flags |= 1;
                    parser->value[parser->len] = *p;
                    p++;
                    parser->len++;
                    break;
                }
                break;
            }
        valueAttribute:
            parser->value[parser->len] = 0;
            ret = parser->callback(parser, SCE_NP_CAMP_XML_ATTRIBUTE, parser->depth, parser->index[parser->depth],
                parser->name, parser->value, parser->arg);
            if (ret < 0)
                return ret;
            state = 2;
            break;

        default:
            goto end;
        }
    }
    ret = 0;
end:
    parser->state = state;
    return ret;
}

/* Subroutine campXmlInit - Address 0x00001B14 */
s32 campXmlInit(SceNpCampXmlParser *parser, SceNpCampXmlSchema *schema, SceNpCampXmlCallback callback, void *arg)
{
    sceKernelMemset(parser, 0, sizeof(SceNpCampXmlParser));
    parser->schema = schema;
    parser->callback = callback;
    parser->arg = arg;
    return 0;
}

/* Subroutine campXmlStartElement - Address 0x00001B74 */
static s32 campXmlStartElement(SceNpCampXmlParser *parser, s32 *found)
{
    SceNpCampXmlElement *elements;
    s32 ret = 0;
    s32 i;

    if (parser->depth < parser->schema->numLevels) {
        elements = parser->schema->levels[parser->depth];
        for (i = 0; sceNetStrlen(elements[i].name) != 0; i++) {
            if (sceNetStrcasecmp(elements[i].name, parser->name) == 0)
                break;
        }
        if (sceNetStrlen(elements[i].name) != 0) {
            *found = 1;
            parser->index[parser->depth] = i;
            ret = parser->callback(parser, SCE_NP_CAMP_XML_START, parser->depth, i, NULL, NULL, parser->arg);
        } else
            *found = 0;
    } else
        *found = 0;
    return ret;
}

/* Subroutine campXmlEndElement - Address 0x00001C80 */
static s32 campXmlEndElement(SceNpCampXmlParser *parser, s32 *matched)
{
    SceNpCampXmlElement *elements;
    s32 ret = 0;
    s32 i;

    if (parser->depth == 0 || parser->schema->numLevels < parser->depth) {
        *matched = 0;
    } else {
        elements = parser->schema->levels[parser->depth - 1];
        i = parser->index[parser->depth - 1];
        if (parser->closing != 1 && sceNetStrcasecmp(elements[i].name, parser->name) != 0) {
            *matched = 0;
            ret = 0;
            goto end;
        }
        *matched = 1;
        if (elements[i].hasText == 1) {
            ret = parser->callback(parser, SCE_NP_CAMP_XML_END_TEXT, parser->depth - 1, i, parser->value, NULL,
                parser->arg);
        } else {
            ret = parser->callback(parser, SCE_NP_CAMP_XML_END, parser->depth - 1, i, NULL, NULL, parser->arg);
        }
    }
end:
    return ret;
}

/* Subroutine campXmlDecode - Address 0x00001DA4 */
static s32 campXmlDecode(char *dst, u32 dstSize, const u8 *src, s32 srcLen, u32 *outSize)
{
    const u8 *end;
    s32 write = 1;
    u32 n = 0;
    u8 c;

    if (src == NULL || srcLen == 0)
        return SCE_NP_CAMP_ERROR_XML_INVALID_ARGUMENT;
    if (dst == NULL) {
        if (outSize == NULL)
            return SCE_NP_CAMP_ERROR_XML_INVALID_ARGUMENT;
        write = 0;
    }
    end = src + srcLen;
    while (src < end) {
        n++;
        if (dstSize < n && write)
            return SCE_NP_CAMP_ERROR_XML_NEED_MORE_DATA;
        c = *src;
        if (c == '&') {
            if (src[1] == 'l' && src[2] == 't' && src[3] == ';') {
                if (write)
                    *dst++ = '<';
                src += 4;
                continue;
            } else if (src[1] == 'g' && src[2] == 't' && src[3] == ';') {
                if (write)
                    *dst++ = '>';
                src += 4;
                continue;
            } else if (src[1] == 'a' && src[2] == 'm' && src[3] == 'p' && src[4] == ';') {
                src += 5;
                if (write)
                    *dst++ = '&';
                continue;
            } else if (src[1] == 'a' && src[2] == 'p' && src[3] == 'o' && src[4] == 's' && src[5] == ';') {
                if (write)
                    *dst++ = '\'';
                src += 6;
                continue;
            } else if (src[1] == 'q' && src[2] == 'u' && src[3] == 'o' && src[4] == 't' && src[5] == ';') {
                if (write)
                    *dst++ = '"';
                src += 6;
                continue;
            }
        }
        if (write)
            *dst++ = c;
        src++;
    }
    n++;
    if (dstSize < n && write)
        return SCE_NP_CAMP_ERROR_XML_NEED_MORE_DATA;
    if (write)
        *dst = '\0';
    if (outSize != NULL)
        *outSize = n;
    return 0;
}

/* Subroutine campXmlDecodeChar - Address 0x0000203C */
static s32 campXmlDecodeChar(char *dst, u32 dstSize, const u8 *src, u32 srcLen, u32 *outLen, u32 *inLen)
{
    char tmp[16];
    s32 write = 1;
    u32 n = 0;
    u32 need = 0;
    s32 ret = 0;
    u8 c;

    if (src == NULL || srcLen == 0)
        return SCE_NP_CAMP_ERROR_XML_INVALID_ARGUMENT;
    if (dst == NULL) {
        if (outLen == NULL)
            return SCE_NP_CAMP_ERROR_XML_INVALID_ARGUMENT;
        write = 0;
    }
    c = src[0];
    if ((s8)c >= 0) {
        n = 1;
        need = 1;
        if (c == '&') {
            if (srcLen < 4) {
                ret = SCE_NP_CAMP_ERROR_XML_NEED_MORE_DATA;
                need = 4;
                goto done;
            }
            if (src[1] == 'l' && src[2] == 't' && src[3] == ';') {
                need = 4;
                goto check;
            }
            if (src[1] == 'g' && src[2] == 't' && src[3] == ';') {
                need = 4;
                goto check;
            }
            if (srcLen < 5) {
                ret = SCE_NP_CAMP_ERROR_XML_NEED_MORE_DATA;
                need = 5;
                goto done;
            }
            if (src[1] == 'a' && src[2] == 'm' && src[3] == 'p' && src[4] == ';') {
                need = 5;
                goto check;
            }
            if (srcLen < 6) {
                ret = SCE_NP_CAMP_ERROR_XML_NEED_MORE_DATA;
                need = 6;
                goto done;
            }
            if (src[1] == 'a' && src[2] == 'p' && src[3] == 'o' && src[4] == 's' && src[5] == ';') {
                need = 6;
                goto check;
            }
            if (src[1] == 'q' && src[2] == 'u' && src[3] == 'o' && src[4] == 't' && src[5] == ';') {
                need = 6;
                goto check;
            }
        }
    } else {
        if ((c & 0xE0) == 0xC0 && c >= 0xC2) {
            if (srcLen < 2) {
                ret = SCE_NP_CAMP_ERROR_XML_NEED_MORE_DATA;
                need = 2;
                goto done;
            }
            if ((src[1] & 0xC0) == 0x80) {
                n = 2;
                need = 2;
                goto check;
            }
        }
        if ((c & 0xF0) == 0xE0) {
            if (srcLen < 3) {
                ret = SCE_NP_CAMP_ERROR_XML_NEED_MORE_DATA;
                need = 3;
                goto done;
            }
            if ((src[1] & 0xC0) == 0x80 && (src[2] & 0xC0) == 0x80) {
                n = 3;
                need = 3;
                goto check;
            }
        }
        if ((c & 0xF8) == 0xF0) {
            if (srcLen < 4) {
                ret = SCE_NP_CAMP_ERROR_XML_NEED_MORE_DATA;
                need = 4;
                goto done;
            }
            /*
             * A broken 4-byte sequence leaves both lengths at 0, unlike the shorter ones, so campXmlParse() loops
             * forever on it (as in the original).
             */
            if ((src[1] & 0xC0) == 0x80 && (src[2] & 0xC0) == 0x80 && (src[3] & 0xC0) == 0x80) {
                n = 4;
                need = 4;
            }
        } else {
            n = 1;
            need = 1;
        }
    }

check:
    if (dstSize < n && write) {
        ret = SCE_NP_CAMP_ERROR_XML_NEED_MORE_DATA;
    } else {
        ret = campXmlDecode(tmp, 7, src, srcLen, NULL);
        if (ret < 0)
            return ret;
        if (write)
            sceKernelMemcpy(dst, tmp, n);
    }

done:
    if (outLen != NULL)
        *outLen = n;
    if (inLen != NULL)
        *inLen = need;
    return ret;
}
