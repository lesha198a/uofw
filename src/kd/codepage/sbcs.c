/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Single byte code pages. */

#include <common_imp.h>

#include "codepage_int.h"

static u8 sbcsFromUcs(SceCodepageInfo *info, u32 c);
static u32 sbcsToUcs(SceCodepageInfo *info, u8 c);
static u8 sbcsSearchTable(u32 c, const u16 *tbl);

/* Subroutine sbcsStrlen - Address 0x000024F8 */
s32 sbcsStrlen(SceCodepageInfo *info, const u8 *src)
{
    s32 count = 0;

    (void)info;
    while (*src++ != 0)
        count++;
    return count;
}

/* Subroutine codepageToUpper - Address 0x00002520 */
u32 codepageToUpper(SceCodepageInfo *info, u32 c)
{
    if (c >= 'a' && c <= 'z')
        return c - 0x20;

    switch (info->codepage) {
    case 1:
    case 5:
    case 11:
        if (c >= 0x80 && c < 0x100 && info->upperTbl != NULL)
            return info->upperTbl[c - 0x80];
        break;
    }
    return c;
}

/* Subroutine sbcsFromUtf8 - Address 0x00002584 */
s32 sbcsFromUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src)
{
    SceSize rest;
    s32 count = 0;
    u32 c;
    u8 mb;

    if (size == 0)
        return 0;

    rest = size - 1;
    while ((c = utf8Decode(&src)) != 0) {
        mb = sbcsFromUcs(info, c);
        if (rest == 0)
            break;

        rest--;
        *dst++ = mb;
        count++;
    }
    *dst = 0;
    return count;
}

/* Subroutine sbcsFromUtf16 - Address 0x00002614 */
s32 sbcsFromUtf16(SceCodepageInfo *info, u8 *dst, SceSize size, const u16 *src)
{
    SceSize rest;
    s32 count = 0;
    u32 c;
    u8 mb;

    if (size == 0)
        return 0;

    rest = size - 1;
    while ((c = utf16Decode(&src)) != 0) {
        mb = sbcsFromUcs(info, c);
        if (rest == 0)
            break;

        rest--;
        *dst++ = mb;
        count++;
    }
    *dst = 0;
    return count;
}

/* Subroutine sbcsToUtf8 - Address 0x000026A4 */
s32 sbcsToUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src)
{
    u8 tmp[16];
    u8 *p;
    u8 *q;
    SceSize rest;
    SceSize len;
    s32 count = 0;
    u8 c;

    if (size == 0)
        return 0;

    rest = size - 1;
    while ((c = *src++) != 0) {
        p = tmp;
        utf8Encode(&p, sbcsToUcs(info, c));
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

/* Subroutine sbcsToUtf16 - Address 0x00002774 */
s32 sbcsToUtf16(SceCodepageInfo *info, u16 *dst, SceSize size, const u8 *src)
{
    u16 tmp[8];
    u16 *p;
    u16 *q;
    SceSize rest;
    s32 len;
    s32 count = 0;
    u8 c;

    if (size < 2)
        return 0;

    rest = size - 2;
    while ((c = *src++) != 0) {
        p = tmp;
        utf16Encode(&p, sbcsToUcs(info, c));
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

/* Subroutine sbcsFromUcs - Address 0x00002854 */
static u8 sbcsFromUcs(SceCodepageInfo *info, u32 c)
{
    if (c > 0xFFFF)
        return info->defaultMb;
    if (c < 0x80)
        return c;
    return sbcsSearchTable(c, info->mbTbl);
}

/* Subroutine sbcsToUcs - Address 0x00002898 */
static u32 sbcsToUcs(SceCodepageInfo *info, u8 c)
{
    u32 ucs = c;

    if ((s8)c < 0) {
        ucs = info->mbTbl[c - 0x80];
        if (ucs == 0)
            ucs = info->defaultUcs;
    }
    return ucs;
}

/* Subroutine sbcsSearchTable - Address 0x000028C8 */
static u8 sbcsSearchTable(u32 c, const u16 *tbl)
{
    s32 i;

    for (i = 0; i < 128; i++) {
        if (tbl[i] == (u16)c)
            return i + 0x80;
    }
    return 0;
}
