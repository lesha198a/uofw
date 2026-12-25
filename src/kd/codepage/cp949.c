/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Code page 949 (Unified Hangul Code). */

#include <common_imp.h>

#include "codepage_int.h"

static s32 cp949PutChar(SceCodepageInfo *info, u8 **dst, u32 c);
static u16 cp949GetChar(SceCodepageInfo *info, const u8 **src);
static u32 cp949ToUcs(SceCodepageInfo *info, u16 c);
static u16 cp949FromUcs(SceCodepageInfo *info, u32 c);

/* Subroutine cp949Strlen - Address 0x00001DE0 */
s32 cp949Strlen(SceCodepageInfo *info, const u8 *src)
{
    s32 count = 0;

    while (cp949GetChar(info, &src) != 0)
        count++;
    return count;
}

/* Subroutine cp949IsValidChar - Address 0x00001E28 */
s32 cp949IsValidChar(u16 c)
{
    u8 lead = c >> 8;
    u8 trail = c;

    if (c < 0x80)
        return 1;
    if (lead >= 0x81 && lead != 0xFF
        && ((trail >= 'A' && trail <= 'Z') || (trail >= 'a' && trail <= 'z') || (trail >= 0x81 && trail != 0xFF)))
        return 1;
    return 0;
}

/* Subroutine cp949ToUtf8 - Address 0x00001E98 */
s32 cp949ToUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src)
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
    while ((c = cp949GetChar(info, &src)) != 0) {
        p = tmp;
        utf8Encode(&p, cp949ToUcs(info, c));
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

/* Subroutine cp949ToUtf16 - Address 0x00001F68 */
s32 cp949ToUtf16(SceCodepageInfo *info, u16 *dst, SceSize size, const u8 *src)
{
    SceSize rest;
    s32 count = 0;
    u16 c;
    u16 ucs;

    if (size < 2)
        return 0;

    rest = size - 1; /* Original bug: should be size - 2, an odd size overflows dst by one byte. */
    while ((c = cp949GetChar(info, &src)) != 0) {
        ucs = cp949ToUcs(info, c);
        if (rest < 2)
            break;

        rest -= 2;
        *dst++ = ucs;
        count++;
    }
    *dst = 0;
    return count;
}

/* Subroutine cp949FromUtf8 - Address 0x0000200C */
s32 cp949FromUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src)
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
        cp949PutChar(info, &p, c);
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

/* Subroutine cp949FromUtf16 - Address 0x000020D0 */
s32 cp949FromUtf16(SceCodepageInfo *info, u8 *dst, SceSize size, const u16 *src)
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
        cp949PutChar(info, &p, c);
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

/* Subroutine cp949PutChar - Address 0x00002194 */
static s32 cp949PutChar(SceCodepageInfo *info, u8 **dst, u32 c)
{
    u8 *cur = *dst;
    u16 mb;

    if (c < 0x80) {
        *cur++ = c;
    } else {
        mb = cp949FromUcs(info, c);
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

/* Subroutine cp949GetChar - Address 0x00002214 */
static u16 cp949GetChar(SceCodepageInfo *info, const u8 **src)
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
            if (lead >= 0x81 && lead != 0xFF
                && ((trail >= 'A' && trail <= 'Z') || (trail >= 'a' && trail <= 'z')
                    || (trail >= 0x81 && trail != 0xFF)))
                c = (lead << 8) | trail;
            else
                c = info->defaultMb;
        }
    }
    *src = cur;
    return c;
}

/* Subroutine cp949ToUcs - Address 0x000022A8 */
static u32 cp949ToUcs(SceCodepageInfo *info, u16 c)
{
    u32 ucs;
    u8 lead;
    u8 row;
    u8 trail;

    if (!cp949IsValidChar(c)) {
        ucs = info->defaultUcs;
    } else if (c < 0x80) {
        ucs = c;
    } else {
        lead = c >> 8;
        trail = c;
        if (lead == 0xC9 || lead == 0xFE) {
            ucs = info->defaultUcs;
        } else {
            row = lead - 0x81;
            if (trail >= 'A' && trail <= 'Z')
                trail -= 'A';
            else if (trail >= 'a' && trail <= 'z')
                trail -= 'a' - 26;
            else if (trail >= 0x81 && trail != 0xFF)
                trail -= 0x81 - 52;

            ucs = info->mbTbl[row * 178 + trail];
            if (ucs == 0)
                ucs = info->defaultUcs;
        }
    }
    return ucs;
}

/* Subroutine cp949FromUcs - Address 0x00002398 */
static u16 cp949FromUcs(SceCodepageInfo *info, u32 c)
{
    u8 lead;
    u8 trail;
    u16 code;

    if (c > 0xFFFF || (c >= 0xD800 && c <= 0xDFFF))
        return info->defaultMb;
    if (c < 0x80)
        return c;

    /* No reverse table: try every two-byte code. */
    lead = 0x81;
    do {
        if (!(lead == 0xC9 || lead == 0xFE)) {
            trail = 'A';
            do {
                code = (lead << 8) | trail;
                if ((u16)cp949ToUcs(info, code) == (u16)c)
                    return code;
                trail++;
            } while (trail <= 'Z');

            trail = 'a';
            do {
                code = (lead << 8) | trail;
                if ((u16)cp949ToUcs(info, code) == (u16)c)
                    return code;
                trail++;
            } while (trail <= 'z');

            trail = 0x81;
            do {
                code = (lead << 8) | trail;
                if ((u16)cp949ToUcs(info, code) == (u16)c)
                    return code;
                trail++;
            } while (trail != 0xFF);
        }
        lead++;
    } while (lead != 0xFF);

    return info->defaultMb;
}
