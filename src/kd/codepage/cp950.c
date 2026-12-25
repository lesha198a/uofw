/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Code page 950 (Big5). */

#include <common_imp.h>

#include "codepage_int.h"

static s32 cp950PutChar(SceCodepageInfo *info, u8 **dst, u32 c);
static u16 cp950GetChar(SceCodepageInfo *info, const u8 **src);
static u16 cp950FromUcs(SceCodepageInfo *info, u32 c);
static u32 cp950ToUcs(SceCodepageInfo *info, u16 c);

/* Subroutine cp950Strlen - Address 0x00001700 */
s32 cp950Strlen(SceCodepageInfo *info, const u8 *src)
{
    s32 count = 0;

    while (cp950GetChar(info, &src) != 0)
        count++;
    return count;
}

/* Subroutine cp950IsValidChar - Address 0x00001748 */
s32 cp950IsValidChar(u16 c)
{
    u8 lead = c >> 8;
    u8 trail = c;

    if (c < 0x80)
        return 1;
    if (lead >= 0xA1 && lead != 0xFF
        && ((trail >= 0x40 && trail <= 0x7E) || (trail >= 0xA1 && trail != 0xFF)))
        return 1;
    return 0;
}

/* Subroutine cp950ToUtf8 - Address 0x000017AC */
s32 cp950ToUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src)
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
    while ((c = cp950GetChar(info, &src)) != 0) {
        p = tmp;
        utf8Encode(&p, cp950ToUcs(info, c));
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

/* Subroutine cp950ToUtf16 - Address 0x0000187C */
s32 cp950ToUtf16(SceCodepageInfo *info, u16 *dst, SceSize size, const u8 *src)
{
    SceSize rest;
    s32 count = 0;
    u16 c;
    u16 ucs;

    if (size < 2)
        return 0;

    rest = size - 1; /* Original bug: should be size - 2, an odd size overflows dst by one byte. */
    while ((c = cp950GetChar(info, &src)) != 0) {
        ucs = cp950ToUcs(info, c);
        if (rest < 2)
            break;

        rest -= 2;
        *dst++ = ucs;
        count++;
    }
    *dst = 0;
    return count;
}

/* Subroutine cp950FromUtf8 - Address 0x00001920 */
s32 cp950FromUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src)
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
        cp950PutChar(info, &p, c);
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

/* Subroutine cp950FromUtf16 - Address 0x000019E4 */
s32 cp950FromUtf16(SceCodepageInfo *info, u8 *dst, SceSize size, const u16 *src)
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
        cp950PutChar(info, &p, c);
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

/* Subroutine cp950PutChar - Address 0x00001AA8 */
static s32 cp950PutChar(SceCodepageInfo *info, u8 **dst, u32 c)
{
    u8 *cur = *dst;
    u16 mb;

    if (c < 0x80) {
        *cur++ = c;
    } else {
        mb = cp950FromUcs(info, c);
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

/* Subroutine cp950GetChar - Address 0x00001B28 */
static u16 cp950GetChar(SceCodepageInfo *info, const u8 **src)
{
    const u8 *cur = *src;
    u8 lead = *cur++;
    u8 trail;
    u16 c = lead;

    if ((s8)lead < 0) {
        if (lead == 0x80) {
            c = info->defaultMb;
        } else {
            trail = *cur++;
            if (lead >= 0xA1 && lead != 0xFF
                && ((trail >= 0x40 && trail <= 0x7E) || (trail >= 0xA1 && trail != 0xFF)))
                c = (lead << 8) | trail;
            else
                c = info->defaultMb;
        }
    }
    *src = cur;
    return c;
}

/* Subroutine cp950FromUcs - Address 0x00001BB0 */
static u16 cp950FromUcs(SceCodepageInfo *info, u32 c)
{
    u8 lead;
    u8 trail;
    u16 code;

    if (c > 0xFFFF || (c >= 0xD800 && c <= 0xDFFF))
        return info->defaultMb;
    if (c < 0x80)
        return c;

    /* No reverse table: try every two-byte code. */
    lead = 0xA1;
    do {
        if (!(lead == 0xC7 || lead == 0xC8) && !(lead >= 0xFA && lead != 0xFF)) {
            trail = 0x40;
            do {
                code = (lead << 8) | trail;
                if ((u16)cp950ToUcs(info, code) == (u16)c)
                    return code;
                trail++;
            } while (trail < 0x7F);

            trail = 0xA1;
            do {
                code = (lead << 8) | trail;
                if ((u16)cp950ToUcs(info, code) == (u16)c)
                    return code;
                trail++;
            } while (trail != 0xFF);
        }
        lead++;
    } while (lead != 0xFF);

    return info->defaultMb;
}

/* Subroutine cp950ToUcs - Address 0x00001CF0 */
static u32 cp950ToUcs(SceCodepageInfo *info, u16 c)
{
    u32 ucs;
    u8 lead;
    u8 row;
    u8 trail;

    if (!cp950IsValidChar(c)) {
        ucs = info->defaultUcs;
    } else if (c < 0x80) {
        ucs = c;
    } else {
        lead = c >> 8;
        trail = c;
        if (lead == 0xC7 || lead == 0xC8 || (lead >= 0xFA && lead != 0xFF)) {
            ucs = info->defaultUcs;
        } else {
            row = lead - 0xA1;
            if (trail >= 0x40 && trail <= 0x7E)
                trail -= 0x40;
            else if (trail >= 0xA1 && trail != 0xFF)
                trail -= 0x62;

            ucs = info->mbTbl[row * 157 + trail];
            if (ucs == 0)
                ucs = info->defaultUcs;
        }
    }
    return ucs;
}
