/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* UTF-8 and UTF-16 helpers. */

#include <common_imp.h>

#include "codepage_int.h"

static s32 utfIsValidUcs(u32 c);

/* Subroutine utfIsValidUcs - Address 0x00000CA8 */
static s32 utfIsValidUcs(u32 c)
{
    if (c > 0x10FFFF)
        return 0;
    return 1;
}

/* Subroutine utf8Encode - Address 0x00000CBC */
void utf8Encode(u8 **dst, u32 c)
{
    u8 *end;
    u8 *cur;
    u32 limit;
    s32 num;
    u8 mask;

    if (!utfIsValidUcs(c))
        c = 0;

    end = *dst;
    if (c < 0x80) {
        *end++ = c;
    } else {
        num = 1;
        for (limit = 0x800; c >= limit; limit <<= 5)
            num++;

        mask = (1 << (7 - num)) - 1;
        end += num + 1;
        cur = end;
        while (num-- != 0) {
            *--cur = (c & 0x3F) | 0x80;
            c >>= 6;
        }
        cur[-1] = ~mask | (c & (mask >> 1));
    }
    *dst = end;
}

/* Subroutine utf16Encode - Address 0x00000D98 */
void utf16Encode(u16 **dst, u32 c)
{
    u16 *cur;

    if (!utfIsValidUcs(c))
        c = 0;

    cur = *dst;
    if (c < 0x10000) {
        *cur++ = c;
    } else {
        c -= 0x10000;
        *cur++ = (c >> 10) + 0xD800;
        *cur++ = (c & 0x3FF) + 0xDC00;
    }
    *dst = cur;
}

/* Subroutine utf8Decode - Address 0x00000E18 */
u32 utf8Decode(const u8 **src)
{
    const u8 *cur = *src;
    u8 lead = *cur++;
    u32 c = lead;
    u32 limit;

    if ((s8)lead < 0) {
        c = 0;
        if (lead >= 0xC2 && lead <= 0xF4) {
            c = lead & 0x7F;
            limit = 0x40;
            do {
                c = ((c & (limit - 1)) << 6) | (*cur++ & 0x3F);
                limit <<= 5;
            } while (c >= limit);
        }
    }
    *src = cur;
    return c;
}

/* Subroutine utf16Decode - Address 0x00000E80 */
u32 utf16Decode(const u16 **src)
{
    const u16 *cur = *src;
    u32 c = 0;
    u16 high = *cur++;
    u16 low;

    if (high >= 0xD800 && high <= 0xDBFF) {
        low = *cur++;
        if (low >= 0xDC00 && low <= 0xDFFF)
            c = (((high & 0x3FF) << 10) | (low & 0x3FF)) + 0x10000;
    } else if (!(high >= 0xDC00 && high <= 0xDFFF)) {
        c = high;
    }
    *src = cur;
    return c;
}

/* Subroutine utf8ToUtf16 - Address 0x00000EF4 */
s32 utf8ToUtf16(u16 *dst, SceSize size, const u8 *src)
{
    u16 tmp[8];
    u16 *p;
    u16 *q;
    SceSize rest;
    s32 len;
    s32 count = 0;
    u32 c;

    if (size < 2)
        return 0;

    rest = size - 2;
    while ((c = utf8Decode(&src)) != 0) {
        p = tmp;
        utf16Encode(&p, c);
        len = p - tmp;
        if (rest < (SceSize)(len * 2))
            break;

        rest -= len * 2;
        q = tmp;
        while (len-- != 0)
            *dst++ = *q++;
        count++;
    }
    *dst = 0;
    return count;
}

/* Subroutine utf16ToUtf8 - Address 0x00000FB8 */
s32 utf16ToUtf8(u8 *dst, SceSize size, const u16 *src)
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
        utf8Encode(&p, c);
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
