/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Code page 932 (Shift-JIS). */

#include <common_imp.h>

#include "codepage_int.h"

static s32 cp932PutChar(SceCodepageInfo *info, u8 **dst, u32 c);
static u16 cp932GetChar(SceCodepageInfo *info, const u8 **src);
static u16 cp932FromUcs(SceCodepageInfo *info, u32 c);
static u32 cp932ToUcs(SceCodepageInfo *info, u16 c);

/* Subroutine cp932Strlen - Address 0x00002904 */
s32 cp932Strlen(SceCodepageInfo *info, const u8 *src)
{
    s32 count = 0;

    while (cp932GetChar(info, &src) != 0)
        count++;
    return count;
}

/* Subroutine cp932IsValidChar - Address 0x0000294C */
s32 cp932IsValidChar(u16 c)
{
    u8 lead = c >> 8;
    u8 trail = c;

    if (lead == 0 && (trail < 0x80 || (trail >= 0xA1 && trail <= 0xDF)))
        return 1;
    if (lead >= 0x81 && lead <= 0x9F
        && ((trail >= 0x40 && trail <= 0x7E) || (trail >= 0x80 && trail <= 0xFC)))
        return 1;
    if (lead >= 0xE0 && lead <= 0xFC
        && ((trail >= 0x40 && trail <= 0x7E) || (trail >= 0x80 && trail <= 0xFC)))
        return 1;
    return 0;
}

/* Subroutine cp932ToUtf8 - Address 0x000029EC */
s32 cp932ToUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src)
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
    while ((c = cp932GetChar(info, &src)) != 0) {
        p = tmp;
        utf8Encode(&p, cp932ToUcs(info, c));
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

/* Subroutine cp932ToUtf16 - Address 0x00002ABC */
s32 cp932ToUtf16(SceCodepageInfo *info, u16 *dst, SceSize size, const u8 *src)
{
    SceSize rest;
    s32 count = 0;
    u16 c;
    u16 ucs;

    if (size < 2)
        return 0;

    rest = size - 2;
    while ((c = cp932GetChar(info, &src)) != 0) {
        ucs = cp932ToUcs(info, c);
        if (rest < 2)
            break;

        rest -= 2;
        *dst++ = ucs;
        count++;
    }
    *dst = 0;
    return count;
}

/* Subroutine cp932FromUtf8 - Address 0x00002B60 */
s32 cp932FromUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src)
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
        cp932PutChar(info, &p, c);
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

/* Subroutine cp932FromUtf16 - Address 0x00002C24 */
s32 cp932FromUtf16(SceCodepageInfo *info, u8 *dst, SceSize size, const u16 *src)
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
        cp932PutChar(info, &p, c);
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

/* Subroutine cp932PutChar - Address 0x00002CE8 */
static s32 cp932PutChar(SceCodepageInfo *info, u8 **dst, u32 c)
{
    u8 *cur = *dst;
    u16 mb;

    if (c < 0x80) {
        *cur++ = c;
    } else {
        mb = cp932FromUcs(info, c);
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

/* Subroutine cp932GetChar - Address 0x00002D68 */
static u16 cp932GetChar(SceCodepageInfo *info, const u8 **src)
{
    const u8 *cur = *src;
    u8 lead = *cur++;
    u8 trail;
    u16 c = lead;

    /* ASCII and the half-width kana 0xA1..0xDF are single bytes. */
    if (lead >= 0x80 && !(lead >= 0xA1 && lead <= 0xDF)) {
        trail = *cur++;
        if (((lead >= 0x81 && lead <= 0x9F) || (lead >= 0xE0 && lead <= 0xFC))
            && ((trail >= 0x40 && trail <= 0x7E) || (trail >= 0x80 && trail <= 0xFC)))
            c = (lead << 8) | trail;
        else
            c = info->defaultMb;
    }
    *src = cur;
    return c;
}

/* Subroutine cp932FromUcs - Address 0x00002DFC */
static u16 cp932FromUcs(SceCodepageInfo *info, u32 c)
{
    u16 lead;
    u16 trail;
    u16 code;

    if (c == info->defaultUcs || c > 0xFFFF || (c >= 0xD800 && c <= 0xDFFF))
        return info->defaultMb;
    if (c < 0x80)
        return c;

    /* No reverse table: try the half-width kana, then every two-byte code. */
    for (code = 0xA1; code < 0xE0; code++) {
        if ((u16)cp932ToUcs(info, code) == (u16)c)
            return code;
    }

    for (lead = 0x81; lead < 0xA0; lead++) {
        if (lead == 0x85 || lead == 0x86)
            continue;

        for (trail = 0x40; trail < 0x7F; trail++) {
            code = (lead << 8) | trail;
            if ((u16)cp932ToUcs(info, code) == (u16)c)
                return code;
        }
        for (trail = 0x80; trail < 0xFD; trail++) {
            code = (lead << 8) | trail;
            if ((u16)cp932ToUcs(info, code) == (u16)c)
                return code;
        }
    }

    for (lead = 0xE0; lead < 0xFD; lead++) {
        if (lead == 0xEB || lead == 0xEC || (lead >= 0xEF && lead <= 0xF9))
            continue;

        for (trail = 0x40; trail < 0x7F; trail++) {
            code = (lead << 8) | trail;
            if ((u16)cp932ToUcs(info, code) == (u16)c)
                return code;
        }
        for (trail = 0x80; trail < 0xFD; trail++) {
            code = (lead << 8) | trail;
            if ((u16)cp932ToUcs(info, code) == (u16)c)
                return code;
        }
    }

    return info->defaultMb;
}

/* Subroutine cp932ToUcs - Address 0x00003010 */
static u32 cp932ToUcs(SceCodepageInfo *info, u16 c)
{
    u32 ucs;
    u8 row;
    u8 trail;

    if (!cp932IsValidChar(c)) {
        ucs = info->defaultUcs;
    } else if (c < 0x80) {
        ucs = c;
    } else {
        trail = c;
        row = c >> 8;
        if (c >= 0xA1 && c <= 0xDF) {
            /* The half-width kana are in row 0 of the table. */
            trail -= 0xA1;
            row = 0;
        } else {
            if (row == 0x85 || row == 0x86 || row == 0xEB || row == 0xEC || (row >= 0xEF && row <= 0xF9))
                return info->defaultUcs;

            if (row >= 0x81 && row <= 0x9F)
                row -= 0x80;
            else if (row >= 0xE0 && row <= 0xFC)
                row += 0x40;

            if (trail >= 0x40 && trail <= 0x7E)
                trail -= 0x40;
            else if (trail >= 0x80 && trail <= 0xFC)
                trail -= 0x41;
        }

        ucs = info->mbTbl[row * 188 + trail];
        if (ucs == 0)
            ucs = info->defaultUcs;
    }
    return ucs;
}
