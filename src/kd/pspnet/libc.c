/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * The functions of the C library used by the network libraries.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet), checked against and corrected for the 6.60 module.
 */

/* The formatter behind sceNetSprintf() and sceNetVsprintf() follows vfprintf() of BSD: */

/*
 * Copyright (c) 1990, 1993
 *	The Regents of the University of California.  All rights reserved.
 *
 * This code is derived from software contributed to Berkeley by
 * Chris Torek.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. All advertising materials mentioning features or use of this software
 *    must display the following acknowledgement:
 *	This product includes software developed by the University of
 *	California, Berkeley and its contributors.
 * 4. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

#include "pspnet_int.h"

static s32 net_vformat(void (*put)(void *ctx, s32 ch), void *ctx, const char *fmt, va_list ap);
static void sprintf_putc(void *ctx, s32 ch);

/* The ctype table of newlib, shifted by one for EOF: 1 upper, 2 lower, 4 digit, 8 space. */
static const u8 g_ctype_table[129] = {
    0x00,
    /* 0x00..0x0F */ 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x08, 0x08, 0x08, 0x08, 0x08, 0x20, 0x20,
    /* 0x10..0x1F */ 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
    /* 0x20..0x2F */ 0x18, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10,
    /* 0x30..0x3F */ 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10,
    /* 0x40..0x4F */ 0x10, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    /* 0x50..0x5F */ 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x10, 0x10, 0x10, 0x10, 0x10,
    /* 0x60..0x6F */ 0x10, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02,
    /* 0x70..0x7F */ 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x10, 0x10, 0x10, 0x10, 0x20
};

/* Subroutine sceNetToupper - Address 0x00008E20 */
s32 sceNetToupper(s32 ch)
{
    s8 sc = (s8)ch;
    if ((g_ctype_table[sc + 1] & 2) != 0)
        return (s8)(sc - 32);
    return sc;
}

/* Subroutine sceNetTolower - Address 0x00008E4C */
s32 sceNetTolower(s32 ch)
{
    s8 sc = (s8)ch;
    if ((g_ctype_table[sc + 1] & 1) != 0)
        return (s8)(sc + 32);
    return sc;
}

/* Subroutine sceNetLook_ctype_table - Address 0x00008E78 */
s32 sceNetLook_ctype_table(s32 ch)
{
    return (s8)g_ctype_table[ch + 1];
}

/* Subroutine sceNetMemcmp - Address 0x00008E8C */
s32 sceNetMemcmp(const void *lhs, const void *rhs, SceSize n)
{
    s32 len = n;
    const u8 *lp = (const u8 *)lhs;
    const u8 *rp = (const u8 *)rhs;
    if (len <= 0)
        return 0;
    while (len > 0) {
        u32 lb = *lp++;
        u32 rb = *rp++;
        len--;
        if (lb != rb)
            return (lb < rb) ? -1 : 1;
    }
    return 0;
}

/* Subroutine sceNetMemmove - Address 0x00008ED4 */
void *sceNetMemmove(void *dst, const void *src, SceSize n)
{
    s32 len = n;
    char *dp = (char *)dst;
    const char *sp = (const char *)src;
    s32 diff;

    if (dp == NULL)
        return NULL;
    if (dp == sp)
        return dp;
    diff = pspMax((s32)(dp - sp), (s32)(sp - dp));
    if (diff >= len)
        return sceKernelMemcpy(dp, sp, len);
    if (dp < sp) {
        s32 rem = len;
        char *out = dp;
        const char *in = sp;
        while (rem > 0) {
            *out++ = *in++;
            rem--;
        }
    } else {
        s32 idx = len - 1;
        while (idx >= 0) {
            dp[idx] = sp[idx];
            idx--;
        }
    }
    return dp;
}

/* Subroutine sceNetMemchr - Address 0x00008F90 */
void *sceNetMemchr(const void *buf, s32 ch, SceSize n)
{
    s32 len = n;
    const u8 *cursor = (const u8 *)buf;
    u8 target = (u8)ch;
    if (cursor == NULL || len <= 0)
        return NULL;
    while (len > 0) {
        if (*cursor == target)
            return (void *)cursor;
        cursor++;
        len--;
    }
    return NULL;
}

/* Subroutine sceNetBcmp - Address 0x00008FCC */
s32 sceNetBcmp(const void *lhs, const void *rhs, SceSize len)
{
    return sceNetMemcmp(lhs, rhs, len);
}

/* Subroutine sceNetBcopy - Address 0x00008FE8 */
void sceNetBcopy(const void *src, void *dst, SceSize len)
{
    sceNetMemmove(dst, src, len);
}

/* Subroutine sceNetBzero - Address 0x0000900C */
void sceNetBzero(void *dst, SceSize len)
{
    sceKernelMemset(dst, 0, len);
}

/* Subroutine sprintf_putc - Address 0x000097BC */
static void sprintf_putc(void *ctx, s32 ch)
{
    char **pp = (char **)ctx;
    if (ch < 256) {
        *(*pp)++ = (char)ch;
    } else {
        **pp = '\0';
    }
}

/* Subroutine sceNetSprintf - Address 0x0000902C */
s32 sceNetSprintf(char *buf, const char *fmt, ...)
{
    va_list ap;
    char *out = buf;
    va_start(ap, fmt);
    s32 ret = net_vformat(sprintf_putc, &out, fmt, ap);
    va_end(ap);
    return ret;
}

/* Subroutine net_vformat - Address 0x00009078 */
static s32 net_vformat(void (*put)(void *, s32), void *ctx, const char *fmt, va_list ap)
{
    static const char hex_lower[] = "0123456789abcdef";
    static const char hex_upper[] = "0123456789ABCDEF";
    const char *digits = hex_lower;
    s32 total = 0;
    const char *cursor = fmt;
    char numbuf[21];

    if (fmt == NULL)
        return 0;

    put(ctx, 512);

    while (*cursor != '\0') {
        if (*cursor != '%') {
            put(ctx, *cursor);
            total++;
            cursor++;
            continue;
        }

        u32 flags = 0;
        s32 prec = -1;
        s32 dprec = 0;
        s32 width = 0;
        s32 sign = 0;
        s32 size = 0;
        const char *out_str = NULL;
        s32 emit_field = 0;
        s32 eof_hit = 0;

        cursor++;
        while (!emit_field && !eof_hit) {
            char ch = *cursor;
            if (ch == '\0') {
                eof_hit = 1;
                break;
            }

            switch (ch) {
            case ' ':
                if (!sign)
                    sign = ' ';
                cursor++;
                break;
            case '#':
                flags |= 0x08;
                cursor++;
                break;
            case '*':
                width = va_arg(ap, s32);
                if (width < 0) {
                    width = -width;
                    flags |= 0x10;
                }
                cursor++;
                break;
            case '+':
                sign = '+';
                cursor++;
                break;
            case '-':
                flags |= 0x10;
                cursor++;
                break;
            case '.': {
                s32 val = 0;
                cursor++;
                if (*cursor == '*') {
                    val = va_arg(ap, s32);
                } else {
                    while (*cursor >= 0 && (sceNetLook_ctype_table(*cursor) & 4) != 0) {
                        val = val * 10 + (*cursor - '0');
                        cursor++;
                    }
                    cursor--;
                }
                prec = (val < 0) ? -1 : val;
                cursor++;
                break;
            }
            case '0':
                flags |= 0x20;
                cursor++;
                break;
            case '1': case '2': case '3': case '4': case '5':
            case '6': case '7': case '8': case '9': {
                s32 val = 0;
                for (;;) {
                    val = val * 10 + (*cursor - '0');
                    cursor++;
                    if (*cursor < 0 || (sceNetLook_ctype_table(*cursor) & 4) == 0) {
                        cursor--;
                        break;
                    }
                }
                width = val;
                cursor++;
                break;
            }
            case 'h':
                flags |= 0x04;
                cursor++;
                break;
            case 'l':
                flags |= 0x01;
                cursor++;
                break;
            case 'L':
                flags |= 0x02;
                cursor++;
                break;
            case 'c':
                numbuf[0] = (char)va_arg(ap, s32);
                out_str = numbuf;
                size = 1;
                sign = 0;
                emit_field = 1;
                break;
            case 'D':
                flags |= 0x01;
                /* fallthrough */
            case 'd':
            case 'i': {
                s32 val = va_arg(ap, s32);
                u32 uval;
                if (val < 0) {
                    sign = '-';
                    uval = (u32)(-val);
                } else {
                    uval = (u32)val;
                }
                dprec = prec;
                if (prec >= 0)
                    flags &= ~0x20u;
                char *ep = numbuf + sizeof(numbuf);
                if (uval != 0 || prec != 0) {
                    do {
                        *--ep = digits[uval % 10];
                        uval /= 10;
                    } while (uval != 0);
                    digits = hex_lower;
                }
                out_str = ep;
                size = (s32)((numbuf + sizeof(numbuf)) - ep);
                emit_field = 1;
                break;
            }
            case 'n':
                if (flags & 0x01) {
                    *va_arg(ap, s32 *) = total;
                } else if (flags & 0x04) {
                    *va_arg(ap, s16 *) = (s16)total;
                } else {
                    *va_arg(ap, s32 *) = total;
                }
                emit_field = -1;
                break;
            case 'O':
                flags |= 0x01;
                /* fallthrough */
            case 'o': {
                u32 uval = va_arg(ap, u32);
                sign = 0;
                dprec = prec;
                if (prec >= 0)
                    flags &= ~0x20u;
                char *ep = numbuf + sizeof(numbuf);
                if (uval != 0 || prec != 0) {
                    do {
                        *--ep = digits[uval % 8];
                        uval /= 8;
                    } while (uval != 0);
                    digits = hex_lower;
                    if ((flags & 0x08) && *ep != '0')
                        *--ep = '0';
                }
                out_str = ep;
                size = (s32)((numbuf + sizeof(numbuf)) - ep);
                emit_field = 1;
                break;
            }
            case 'p': {
                u32 uval = va_arg(ap, u32);
                sign = 0;
                dprec = prec;
                if (prec >= 0)
                    flags &= ~0x20u;
                char *ep = numbuf + sizeof(numbuf);
                if (uval != 0 || prec != 0) {
                    do {
                        *--ep = digits[uval % 16];
                        uval /= 16;
                    } while (uval != 0);
                    digits = hex_lower;
                }
                out_str = ep;
                size = (s32)((numbuf + sizeof(numbuf)) - ep);
                emit_field = 1;
                break;
            }
            case 's': {
                const char *sp = va_arg(ap, const char *);
                if (sp == NULL)
                    sp = "(null)";
                out_str = sp;
                if (prec < 0) {
                    size = sceNetStrlen(out_str);
                } else {
                    const char *nul = (const char *)sceNetMemchr(out_str, 0, prec);
                    if (nul != NULL) {
                        s32 len = (s32)(nul - out_str);
                        size = (len < prec) ? len : prec;
                    } else {
                        size = prec;
                    }
                }
                sign = 0;
                emit_field = 1;
                break;
            }
            case 'U':
                flags |= 0x01;
                /* fallthrough */
            case 'u': {
                u32 uval = va_arg(ap, u32);
                sign = 0;
                dprec = prec;
                if (prec >= 0)
                    flags &= ~0x20u;
                char *ep = numbuf + sizeof(numbuf);
                if (uval != 0 || prec != 0) {
                    do {
                        *--ep = digits[uval % 10];
                        uval /= 10;
                    } while (uval != 0);
                    digits = hex_lower;
                }
                out_str = ep;
                size = (s32)((numbuf + sizeof(numbuf)) - ep);
                emit_field = 1;
                break;
            }
            case 'X':
                digits = hex_upper;
                /* fallthrough */
            case 'x': {
                u32 uval = va_arg(ap, u32);
                if ((flags & 0x08) && uval != 0)
                    flags |= 0x40;
                sign = 0;
                dprec = prec;
                if (prec >= 0)
                    flags &= ~0x20u;
                char *ep = numbuf + sizeof(numbuf);
                if (uval != 0 || prec != 0) {
                    do {
                        *--ep = digits[uval % 16];
                        uval /= 16;
                    } while (uval != 0);
                    digits = hex_lower;
                }
                out_str = ep;
                size = (s32)((numbuf + sizeof(numbuf)) - ep);
                emit_field = 1;
                break;
            }
            default:
                put(ctx, ch);
                total++;
                emit_field = -1;
                break;
            }
        }

        if (eof_hit)
            break;

        if (emit_field > 0) {
            s32 realsz = size;
            if (sign)
                realsz++;
            if (flags & 0x40)
                realsz += 2;
            s32 fld = (realsz > dprec) ? realsz : dprec;

            if ((flags & 0x30) == 0 && width != 0 && fld < width) {
                s32 pad = width - fld;
                while (pad-- > 0)
                    put(ctx, ' ');
            }
            if (sign)
                put(ctx, sign);
            if (flags & 0x40) {
                put(ctx, '0');
                put(ctx, *cursor);
            }
            if ((flags & 0x30) == 0x20 && fld < width) {
                s32 pad = width - fld;
                while (pad-- > 0)
                    put(ctx, '0');
            }
            if (realsz < dprec) {
                s32 pad = dprec - realsz;
                while (pad-- > 0)
                    put(ctx, '0');
            }
            {
                s32 idx;
                for (idx = 0; idx < size; idx++)
                    put(ctx, out_str[idx]);
            }
            if ((flags & 0x10) && fld < width) {
                s32 pad = width - fld;
                while (pad-- > 0)
                    put(ctx, ' ');
            }
            total += (fld > width) ? fld : width;
        }
        cursor++;
    }

    put(ctx, 513);
    return total;
}

/* Subroutine sceNetVsprintf - Address 0x00009788 */
s32 sceNetVsprintf(char *buf, const char *fmt, va_list ap)
{
    char *out = buf;
    return net_vformat(sprintf_putc, &out, fmt, ap);
}

/* Subroutine sceNetStrtoull - Address 0x000097E4 */
u64 sceNetStrtoull(const char *str, char **endptr, s32 base)
{
    u64 val = 0;
    const char *cursor = str;
    s32 radix = base;

    if (cursor == NULL)
        return 0;

    while ((sceNetLook_ctype_table(*cursor) & 8) != 0)
        cursor++;

    if ((u32)(radix - 2) >= 35)
        radix = 0;

    if (*cursor == '0') {
        cursor++;
        if ((*cursor == 'X' || *cursor == 'x') && (radix == 0 || radix == 16)) {
            radix = 16;
            cursor++;
        } else if ((*cursor == 'B' || *cursor == 'b') && (radix == 0 || radix == 2)) {
            radix = 2;
            cursor++;
        } else if (radix == 0 || radix == 8) {
            radix = 8;
        } else if (radix == 0) {
            radix = 10;
        }
    } else if (sceNetToupper(*cursor) == 'O') {
        radix = 8;
        cursor++;
    } else if (radix == 0) {
        radix = 10;
    }

    for (;;) {
        s32 ch = *cursor++;
        u32 digit;
        if ((sceNetLook_ctype_table(ch) & 4) != 0) {
            digit = (u32)(ch - '0');
        } else if ((sceNetLook_ctype_table(ch) & 3) != 0) {
            digit = (u32)(sceNetTolower(ch) - 'a' + 10);
        } else {
            digit = 9999999;
        }
        if (digit >= (u32)radix)
            break;
        val = val * (u32)radix + digit;
    }

    if (endptr != NULL)
        *endptr = (char *)(cursor - 1);
    return val;
}

/* Subroutine net_strtoll - Address 0x00009A00 */
static s64 net_strtoll(const char *str, char **endptr, s32 base)
{
    s64 val = 0;
    s32 sign = 1;
    const char *cursor = str;
    s32 radix = base;

    if (cursor == NULL)
        return 0;

    while ((sceNetLook_ctype_table(*cursor) & 8) != 0)
        cursor++;

    while (*cursor == '-') {
        sign = -sign;
        cursor++;
    }

    if ((u32)(radix - 2) >= 35)
        radix = 0;
    if (radix == 0)
        radix = 10;

    if (*cursor == '0') {
        cursor++;
        if (*cursor == 'X' || *cursor == 'x') {
            radix = 16;
            cursor++;
        } else if (*cursor == 'B' || *cursor == 'b') {
            radix = 2;
            cursor++;
        }
    } else if (sceNetToupper(*cursor) == 'O') {
        radix = 8;
        cursor++;
    }

    for (;;) {
        s32 ch = *cursor++;
        u32 digit;
        if ((sceNetLook_ctype_table(ch) & 4) != 0) {
            digit = (u32)(ch - '0');
        } else if ((sceNetLook_ctype_table(ch) & 3) != 0) {
            digit = (u32)(sceNetTolower(ch) - 'a' + 10);
        } else {
            digit = 9999999;
        }
        if (digit >= (u32)radix)
            break;
        val = val * radix + digit;
    }

    if (endptr != NULL)
        *endptr = (char *)(cursor - 1);
    return val * sign;
}

/* Subroutine sceNetStrtoul - Address 0x00009C38 */
u32 sceNetStrtoul(const char *str, char **endptr, s32 base)
{
    return sceNetStrtoull(str, endptr, base);
}

/* Subroutine sceNetAtoi - Address 0x00009C54 */
s32 sceNetAtoi(const char *str)
{
    return net_strtoll(str, NULL, 10);
}

/* Subroutine sceNetStrcmp - Address 0x00009C74 */
s32 sceNetStrcmp(const char *lhs, const char *rhs)
{
    if (lhs == NULL || rhs == NULL) {
        if (lhs == rhs)
            return 0;
        return (lhs != NULL) ? 1 : -1;
    }
    while (*lhs == *rhs) {
        if (*lhs == '\0')
            return 0;
        lhs++;
        rhs++;
    }
    return *lhs - *rhs;
}

/* Subroutine sceNetStrcpy - Address 0x00009CF4 */
char *sceNetStrcpy(char *dst, const char *src)
{
    char *out = dst;
    if (dst == NULL || src == NULL)
        return NULL;
    while ((*out++ = *src++) != '\0')
        ;
    return dst;
}

/* Subroutine sceNetStrlen - Address 0x00009D2C */
SceSize sceNetStrlen(const char *str)
{
    s32 len = 0;
    if (str == NULL)
        return 0;
    while (*str++ != '\0')
        len++;
    return len;
}

/* Subroutine sceNetStrncmp - Address 0x00009D60 */
s32 sceNetStrncmp(const char *lhs, const char *rhs, SceSize n)
{
    s32 len = n;
    if (lhs == NULL || rhs == NULL) {
        if (lhs == rhs)
            return 0;
        return (lhs != NULL) ? 1 : -1;
    }
    while (len-- > 0) {
        if (*lhs != *rhs)
            return *lhs - *rhs;
        if (*lhs == '\0')
            return 0;
        lhs++;
        rhs++;
    }
    return 0;
}

/* Subroutine sceNetStrncpy - Address 0x00009DFC */
char *sceNetStrncpy(char *dst, const char *src, SceSize n)
{
    s32 len = n;
    char *out = dst;
    s32 idx = 0;

    if (dst == NULL || src == NULL)
        return NULL;
    if (len <= 0)
        return dst;

    for (;;) {
        char ch = *src++;
        *out++ = ch;
        if (ch == '\0')
            break;
        if (++idx >= len)
            return dst;
    }
    for (idx = idx + 1; idx < len; idx++)
        *out++ = '\0';
    return dst;
}

/* Subroutine sceNetStrchr - Address 0x00009E78 */
char *sceNetStrchr(const char *str, s32 ch)
{
    char target = (char)ch;
    if (str == NULL)
        return NULL;
    for (;;) {
        if (*str == target)
            return (char *)str;
        if (*str == '\0')
            return NULL;
        str++;
    }
}

/* Subroutine sceNetStrcasecmp - Address 0x00009EA8 */
s32 sceNetStrcasecmp(const char *lhs, const char *rhs)
{
    if (lhs == NULL || rhs == NULL) {
        if (lhs == rhs)
            return 0;
        return (lhs != NULL) ? 1 : -1;
    }
    for (;;) {
        if (sceNetTolower(*lhs) != sceNetTolower(*rhs))
            return sceNetTolower(*lhs) - sceNetTolower(*rhs);
        if (*lhs == '\0')
            return 0;
        lhs++;
        rhs++;
    }
}

/* Subroutine sceNetStrncasecmp - Address 0x00009F54 */
s32 sceNetStrncasecmp(const char *lhs, const char *rhs, SceSize n)
{
    s32 len = n;
    if (lhs == NULL || rhs == NULL) {
        if (lhs == rhs)
            return 0;
        return (lhs != NULL) ? 1 : -1;
    }
    while (len-- > 0) {
        if (sceNetTolower(*lhs) != sceNetTolower(*rhs))
            return sceNetTolower(*lhs) - sceNetTolower(*rhs);
        if (*lhs == '\0')
            return 0;
        lhs++;
        rhs++;
    }
    return 0;
}

/* Subroutine sceNetStrcat - Address 0x0000A01C */
char *sceNetStrcat(char *dst, const char *src)
{
    if (dst == NULL || src == NULL)
        return NULL;
    const char *dst_end = dst;
    while (*dst_end != '\0')
        dst_end++;
    const char *src_end = src;
    while (*src_end != '\0')
        src_end++;
    if (dst_end == src_end)
        return NULL;
    char *out = dst;
    while (*out != '\0')
        out++;
    while ((*out++ = *src++) != '\0')
        ;
    return dst;
}

/* Subroutine sceNetStrrchr - Address 0x0000A0CC */
char *sceNetStrrchr(const char *str, s32 ch)
{
    char target = (char)ch;
    const char *cursor;
    if (str == NULL)
        return NULL;
    cursor = str;
    while (*cursor != '\0')
        cursor++;
    for (;;) {
        if (*cursor == target)
            return (char *)cursor;
        if (cursor <= str)
            return NULL;
        cursor--;
    }
}

/* Subroutine sceNetMemcpy - Address 0x0000A114 */
void *sceNetMemcpy(void *dst, const void *src, SceSize len)
{
    return sceKernelMemcpy(dst, src, len);
}

/* Subroutine sceNetMemset - Address 0x0000A130 */
void *sceNetMemset(void *dst, s32 ch, SceSize len)
{
    return sceKernelMemset(dst, ch, len);
}
