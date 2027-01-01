/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Code page 936 (GBK). */

#include <common_imp.h>

#include "codepage_int.h"

static s32 cp936PutChar(SceCodepageInfo *info, u8 **dst, u32 c);
static u16 cp936GetChar(SceCodepageInfo *info, const u8 **src);
static u16 cp936FromUcs(SceCodepageInfo *info, u32 c);
static u32 cp936ToUcs(SceCodepageInfo *info, u16 c);

/* Subroutine cp936Strlen - Address 0x0000106C */
s32 cp936Strlen(SceCodepageInfo *info, const u8 *src)
{
    s32 count = 0;

    while (cp936GetChar(info, &src) != 0)
        count++;
    return count;
}

/* Subroutine cp936IsValidChar - Address 0x000010B4 */
s32 cp936IsValidChar(u16 c)
{
    u8 lead = c >> 8;
    u8 trail = c;

    if (c <= 0x80)
        return 1;
    if (lead >= 0x81 && lead != 0xFF
        && ((trail >= 0x40 && trail <= 0x7E) || (trail >= 0x80 && trail != 0xFF)))
        return 1;
    return 0;
}

/* Subroutine cp936ToUtf8 - Address 0x00001114 */
s32 cp936ToUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src)
{
    u8 tmp[16];
    u8 *p;
    u8 *q;
    SceSize rest;
    SceSize len;
    s32 count = 0;
    u16 c;

    if (size == 0)
        return 0;

    rest = size - 1;
    while ((c = cp936GetChar(info, &src)) != 0) {
        p = tmp;
        utf8Encode(&p, cp936ToUcs(info, c));
        len = p - tmp;
        if (rest < len)
            break;

        rest -= len;
        q = tmp;
        while (len-- != 0)
            *dst++ = *q++;
        count++;
    }
    *dst = 0;
    return count;
}

/* Subroutine cp936ToUtf16 - Address 0x000011E4 */
s32 cp936ToUtf16(SceCodepageInfo *info, u16 *dst, SceSize size, const u8 *src)
{
    SceSize rest;
    s32 count = 0;
    u16 c;
    u32 ucs;

    if (size < 2)
        return 0;

    rest = size - 1; /* Original bug: should be size - 2, an odd size overflows dst by one byte. */
    while ((c = cp936GetChar(info, &src)) != 0) {
        ucs = cp936ToUcs(info, c);
        if (rest < 2)
            break;

        rest -= 2;
        *dst++ = ucs;
        count++;
    }
    *dst = 0;
    return count;
}

/* Subroutine cp936FromUtf8 - Address 0x00001288 */
s32 cp936FromUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src)
{
    u8 tmp[16];
    u8 *p;
    u8 *q;
    SceSize rest;
    SceSize len;
    s32 count = 0;
    u32 c;

    if (size == 0)
        return 0;

    rest = size - 1;
    while ((c = utf8Decode(&src)) != 0) {
        p = tmp;
        cp936PutChar(info, &p, c);
        len = p - tmp;
        if (rest < len)
            break;

        rest -= len;
        q = tmp;
        while (len-- != 0)
            *dst++ = *q++;
        count++;
    }
    *dst = 0;
    return count;
}

/* Subroutine cp936FromUtf16 - Address 0x0000134C */
s32 cp936FromUtf16(SceCodepageInfo *info, u8 *dst, SceSize size, const u16 *src)
{
    u8 tmp[16];
    u8 *p;
    u8 *q;
    SceSize rest;
    SceSize len;
    s32 count = 0;
    u32 c;

    if (size == 0)
        return 0;

    rest = size - 1;
    while ((c = utf16Decode(&src)) != 0) {
        p = tmp;
        cp936PutChar(info, &p, c);
        len = p - tmp;
        if (rest < len)
            break;

        rest -= len;
        q = tmp;
        while (len-- != 0)
            *dst++ = *q++;
        count++;
    }
    *dst = 0;
    return count;
}

/* Subroutine cp936PutChar - Address 0x00001410 */
static s32 cp936PutChar(SceCodepageInfo *info, u8 **dst, u32 c)
{
    u8 *cur = *dst;
    u16 mb;

    if (c < 0x80) {
        *cur++ = c;
    } else if (c == 0x20AC) {
        *cur++ = 0x80;
    } else {
        mb = cp936FromUcs(info, c);
        if (mb < 0x100) {
            *cur++ = mb;
        } else {
            *cur++ = mb >> 8;
            *cur++ = mb;
        }
    }
    *dst = cur;
    return 0;
}

/* Subroutine cp936GetChar - Address 0x000014A4 */
static u16 cp936GetChar(SceCodepageInfo *info, const u8 **src)
{
    const u8 *cur = *src;
    u8 lead = *cur++;
    u8 trail;
    u16 c = lead;

    if (lead >= 0x81) {
        trail = *cur++;
        if (lead != 0xFF && ((trail >= 0x40 && trail <= 0x7E) || (trail >= 0x80 && trail != 0xFF)))
            c = (lead << 8) | trail;
        else
            c = info->defaultMb;
    }
    *src = cur;
    return c;
}

/* Subroutine cp936FromUcs - Address 0x0000150C */
static u16 cp936FromUcs(SceCodepageInfo *info, u32 c)
{
    u8 lead;
    u8 trail;
    u16 code;

    if (c == info->defaultUcs)
        return info->defaultMb;
    if (c > 0xFFFFF || (c >= 0xD800 && c <= 0xDFFF))
        return info->defaultMb;
    if (c < 0x80)
        return c;
    if (c == 0x20AC)
        return 0x80;

    /* No reverse table: try every two-byte code. */
    lead = 0x81;
    do {
        trail = 0x40;
        do {
            code = (lead << 8) | trail;
            if ((u16)cp936ToUcs(info, code) == (u16)c)
                return code;
            trail++;
        } while (trail < 0x7F);

        trail = 0x80;
        do {
            code = (lead << 8) | trail;
            if ((u16)cp936ToUcs(info, code) == (u16)c)
                return code;
            trail++;
        } while (trail != 0xFF);
        lead++;
    } while (lead != 0xFF);

    return info->defaultMb;
}

/* Subroutine cp936ToUcs - Address 0x00001634 */
static u32 cp936ToUcs(SceCodepageInfo *info, u16 c)
{
    u32 ucs;
    u8 row;
    u8 trail;

    if (!cp936IsValidChar(c)) {
        ucs = info->defaultUcs;
    } else if (c < 0x80) {
        ucs = c;
    } else if (c == 0x80) {
        ucs = 0x20AC;
    } else {
        trail = c;
        row = (c >> 8) - 0x81;
        if (trail >= 0x40 && trail <= 0x7E)
            trail -= 0x40;
        else if (trail >= 0x80 && trail != 0xFF)
            trail -= 0x41;

        ucs = info->mbTbl[row * 190 + trail];
        if (ucs == 0)
            ucs = info->defaultUcs;
    }
    return ucs;
}
