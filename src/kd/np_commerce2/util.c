/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNpCommerce2: the "first two parts of an ID" helpers used for debug output.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/np_commerce2), checked against and corrected for the 6.60 module.
 */

#include "np_commerce2_int.h"

/* Subroutine sceNpCommerce2_4484DB5A - Address 0x000018D0 */
void sceNpCommerce2_4484DB5A(const char *src, char *dst, u32 dstSize)
{
    const char *cur = src;
    char ch;
    u32 len, maxLen;

    if (*cur != '\0' && *cur != '-') {
        cur++;
        while (*cur != '\0' && *cur != '-')
            cur++;
    }
    ch = *cur;
    if (ch != '\0') {
        cur++;
        ch = *cur;
    }
    if (ch != '\0' && ch != '-') {
        cur++;
        while (*cur != '\0' && *cur != '-')
            cur++;
    }
    len = (u32)(cur - src);
    maxLen = dstSize - 1;
    if (len > maxLen)
        len = maxLen;
    sceKernelMemcpy(dst, src, len);
    dst[len] = '\0';
}

/* Subroutine sceNpCommerce2_E3EC9E14 - Address 0x000019B8 */
void sceNpCommerce2_E3EC9E14(const char *tag, const char *const *ids, u32 count)
{
    char formatted[32];
    u32 idx;

    if (!sceNp_2E4769C3())
        return;
    if (tag == NULL || ids == NULL || count == 0)
        return;

    formatContentIdPrefixInline(ids[0], formatted, sizeof(formatted));
    if (count < 2)
        {
        sceKernelPrintf("%s: %s\n", tag, formatted);
        return;
    }

    sceKernelPrintf("%s: %s", tag, formatted);
    for (idx = 1; idx < count; idx++) {
        formatContentIdPrefixInline(ids[idx], formatted, sizeof(formatted));
        sceKernelPrintf(", %s", formatted);
    }
    sceKernelPrintf("\n");
}
