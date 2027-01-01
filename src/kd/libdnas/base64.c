/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Base64 decoder for the PEM certificates. */

#include "libdnas_int.h"

/* Value of each base64 character, -1 for the others. '=' is 0. */
static const s8 g_dnasBase64Table[256] = { // 0x3B60
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 62, -1, -1, -1, 63,
    52, 53, 54, 55, 56, 57, 58, 59, 60, 61, -1, -1, -1,  0, -1, -1,
    -1,  0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14,
    15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, -1, -1, -1, -1, -1,
    -1, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40,
    41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1
};

/* Subroutine dnasBase64Decode - Address 0x00003410 */
s32 dnasBase64Decode(u8 *out, const u8 *in, SceSize len)
{
    s32 outLen = 0;
    u32 val;

    if (len != 0) {
        do {
            if (in[2] == '=')
                outLen--;
            if (in[3] == '=')
                outLen--;
            if (g_dnasBase64Table[in[0]] < 0 || g_dnasBase64Table[in[1]] < 0 || g_dnasBase64Table[in[2]] < 0
                || g_dnasBase64Table[in[3]] < 0)
                return -1;
            val = g_dnasBase64Table[in[0]] << 18 | g_dnasBase64Table[in[1]] << 12 | g_dnasBase64Table[in[2]] << 6
                  | g_dnasBase64Table[in[3]];
            out[0] = val >> 16;
            out[1] = val >> 8;
            out[2] = val;
            in += 4;
            len -= 4;
            outLen += 3;
            out += 3;
        } while ((s32)len > 0);
    }
    *out = 0;
    return outLen;
}
