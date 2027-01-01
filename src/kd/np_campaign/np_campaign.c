/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* User library for the PlayStation "go campaign" server: module exports and base64 encoding. */

#include "np_campaign_int.h"

SCE_MODULE_INFO("sceNpCamp", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 3);
SCE_SDK_VERSION(SDK_VERSION);

/* 0x2D00 */
static s32 g_campInitialized;

/* Subroutine campBase64Encode - Address 0x00000000 */
s32 campBase64Encode(char *dst, const u8 *src, s32 len)
{
    const char *table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    s32 outLen = 0;

    if (len != 0) {
        do {
            u32 b0 = src[0];
            u32 b1 = src[1];
            u32 b2 = src[2];
            u32 val;
            char c0, c1, c2, c3;

            if ((u32)len < 2)
                b1 = 0;
            if ((u32)len < 3)
                b2 = 0;
            val = (b0 << 16) | b2 | (b1 << 8);
            c0 = table[val >> 18];
            c1 = table[(val >> 12) & 0x3F];
            c2 = table[(val >> 6) & 0x3F];
            c3 = table[val & 0x3F];
            if ((u32)len < 2)
                c2 = '=';
            if ((u32)len < 3)
                c3 = '=';
            dst[0] = c0;
            dst[1] = c1;
            dst[2] = c2;
            dst[3] = c3;
            src += 3;
            len -= 3;
            outLen += 4;
            dst += 4;
        } while (len > 0);
    }
    *dst = '\0';
    return outLen;
}

/* Subroutine sceNpCamp_18B9D112 - Address 0x000000D0 */
s32 sceNpCamp_18B9D112(s32 type, SceNpCampParam *param, SceNpCampResult *result)
{
    if (g_campInitialized == 0)
        return SCE_NP_CAMP_ERROR_NOT_INITIALIZED;
    if (type < SCE_NP_CAMP_REGISTER_CONSOLE || type > SCE_NP_CAMP_CHECK_CONSOLE || result == NULL)
        return SCE_NP_CAMP_ERROR_INVALID_ARGUMENT;

    switch (type) {
    case SCE_NP_CAMP_CONSUME_UMD:
    case SCE_NP_CAMP_GET_OWN_VOUCHER:
        if (param == NULL || param->sku == NULL || param->sku->data == NULL || result->data == NULL)
            return SCE_NP_CAMP_ERROR_INVALID_ARGUMENT;
        break;
    case SCE_NP_CAMP_GET_SKU_ID_LIST:
    case SCE_NP_CAMP_CHECK_CONSOLE:
        if (result->data == NULL)
            return SCE_NP_CAMP_ERROR_INVALID_ARGUMENT;
        break;
    }
    return campDoRequest(type, param, result);
}

/* Subroutine sceNpCamp_486E4110 - Address 0x0000019C */
s32 sceNpCamp_486E4110(void)
{
    s32 ret;

    if (g_campInitialized != 0) {
        ret = SCE_NP_CAMP_ERROR_ALREADY_INITIALIZED;
        goto end;
    }
    ret = campInit();
    if (ret < 0)
        goto end;
    g_campInitialized = 1;
    ret = 0;
    return ret;

end:
    return ret;
}

/* Subroutine sceNpCamp_A2D126CC - Address 0x000001F4 */
s32 sceNpCamp_A2D126CC(void)
{
    if (g_campInitialized != 0) {
        campTerm();
        g_campInitialized = 0;
    }
    return 0;
}

/* Subroutine sceNpCamp_72EC7057 - Address 0x00000230 */
s32 sceNpCamp_72EC7057(void)
{
    if (g_campInitialized == 0)
        return SCE_NP_CAMP_ERROR_NOT_INITIALIZED;
    return campHttpAbort();
}
