/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Parsing the campaign server's XML response. */

#include <sysmem_kernel.h>
#include <net/pspnet.h>

#include "np_campaign_int.h"

static s32 campResponseXmlCallback(SceNpCampXmlParser *parser, s32 event, s32 depth, s32 index, char *name,
    char *value, void *arg);

/* 0x29F8 */
static SceNpCampXmlElement g_xmlLevel0[] = {
    { "campaign", 0 },
    { "", 1 }
};

/* 0x2A08 */
static SceNpCampXmlElement g_xmlLevel1[] = {
    { "registered", 1 },
    { "slots", 1 },
    { "list", 0 },
    { "voucher", 0 },
    { "", 1 }
};

/* 0x2A30 */
static SceNpCampXmlElement g_xmlLevel2[] = {
    { "skuid", 1 },
    { "", 1 }
};

/* 0x2A40 */
static SceNpCampXmlElement *g_xmlLevels[] = { g_xmlLevel0, g_xmlLevel1, g_xmlLevel2 };

/* 0x2A4C */
static SceNpCampXmlSchema g_xmlSchema = { g_xmlLevels, 3 };

/* 0x2D50 */
static SceNpCampResponse g_campResponse;

/* Subroutine campResponseInit - Address 0x00000E30 */
s32 campResponseInit(s32 type, SceNpCampResult *result)
{
    s32 ret;

    sceKernelMemset(&g_campResponse, 0, sizeof(g_campResponse));
    ret = campXmlInit(&g_campResponse.parser, &g_xmlSchema, campResponseXmlCallback, NULL);
    if (ret < 0)
        return ret;

    result->error = 0;
    result->result = 0;
    switch (type) {
    case SCE_NP_CAMP_GET_SKU_ID_LIST:
        sceKernelMemset(result->data, 0, sizeof(SceNpCampSkuIdList));
        break;
    case SCE_NP_CAMP_CONSUME_UMD:
    case SCE_NP_CAMP_GET_OWN_VOUCHER:
        sceKernelMemset(result->data, 0, sizeof(SceNpCampVoucher));
        break;
    case SCE_NP_CAMP_CHECK_CONSOLE:
        sceKernelMemset(result->data, 0, 4);
        break;
    }
    g_campResponse.result = result;
    g_campResponse.type = type;
    return ret;
}

/* Subroutine campResponseFeed - Address 0x00000F2C */
s32 campResponseFeed(char *data, s32 size)
{
    return campXmlParse(&g_campResponse.parser, data, size);
}

/* Subroutine campResponseCheck - Address 0x00000F58 */
s32 campResponseCheck(void)
{
    return (g_campResponse.flags & 0x20) ? 0 : SCE_NP_CAMP_ERROR_INVALID_RESPONSE;
}

/* Subroutine campResponseXmlCallback - Address 0x00000F74 */
static s32 campResponseXmlCallback(SceNpCampXmlParser *parser, s32 event, s32 depth, s32 index, char *name,
    char *value, void *arg)
{
    SceNpCampSkuIdList *list = g_campResponse.result->data;
    s32 i;

    (void)parser;
    (void)arg;

    /* <campaign result="xx"> */
    if (event == SCE_NP_CAMP_XML_ATTRIBUTE && depth == 0 && index == 0 && sceNetStrcmp("result", name) == 0) {
        s32 code;

        if (value == NULL)
            return SCE_NP_CAMP_ERROR_INVALID_RESPONSE;
        if (sceNetStrlen(value) != 2)
            return SCE_NP_CAMP_ERROR_INVALID_RESPONSE;
        code = sceNetStrtoul(value, NULL, 16);
        if ((u32)code > 0xFF)
            return SCE_NP_CAMP_ERROR_INVALID_RESPONSE;
        g_campResponse.result->result = code;
        g_campResponse.flags |= 1;
        /* Never true after the range check, but the original tests it. */
        if (code < 0)
            return code;
    }

    if (g_campResponse.result->result != 0)
        g_campResponse.result->error = SCE_NP_CAMP_ERROR_SERVER_RESULT | g_campResponse.result->result;

    if (event == SCE_NP_CAMP_XML_END_TEXT && depth == 1 && index == 0
        && g_campResponse.type == SCE_NP_CAMP_GET_SKU_ID_LIST) {
        list->registered = sceNetStrcmp("true", name) == 0;
        g_campResponse.flags |= 2;
    }

    if (event == SCE_NP_CAMP_XML_END_TEXT && depth == 1 && index == 1
        && g_campResponse.type == SCE_NP_CAMP_GET_SKU_ID_LIST) {
        list->slots = sceNetAtoi(name);
        g_campResponse.flags |= 4;
    }

    /* <list number="n"> */
    if (event == SCE_NP_CAMP_XML_ATTRIBUTE && depth == 1 && index == 2 && sceNetStrcmp("number", name) == 0
        && g_campResponse.type == SCE_NP_CAMP_GET_SKU_ID_LIST) {
        if (value == NULL)
            return SCE_NP_CAMP_ERROR_INVALID_RESPONSE;
        list->number = sceNetAtoi(value);
        g_campResponse.flags |= 8;
    }

    /* <skuid>: stored in the first free slot. */
    if (event == SCE_NP_CAMP_XML_END_TEXT && depth == 2 && index == 0
        && g_campResponse.type == SCE_NP_CAMP_GET_SKU_ID_LIST) {
        for (i = 0; i < 10; i++) {
            if (list->skuId[i][0] == '\0') {
                sceNetStrncpy(list->skuId[i], name, sizeof(list->skuId[i]));
                list->skuId[i][56] = '\0';
                break;
            }
        }
    }

    /* <voucher a="..." b="..." c="..."> */
    if (event == SCE_NP_CAMP_XML_ATTRIBUTE && depth == 1 && index == 3
        && (g_campResponse.type == SCE_NP_CAMP_CONSUME_UMD || g_campResponse.type == SCE_NP_CAMP_GET_OWN_VOUCHER)) {
        SceNpCampVoucher *voucher = g_campResponse.result->data;

        if (sceNetStrlen(name) != 1)
            return SCE_NP_CAMP_ERROR_INVALID_RESPONSE;
        if (value == NULL)
            return SCE_NP_CAMP_ERROR_INVALID_RESPONSE;
        i = name[0] - 'a';
        if (i >= 3)
            return SCE_NP_CAMP_ERROR_INVALID_RESPONSE;
        sceNetStrncpy(voucher->code[i], value, sizeof(voucher->code[i]));
        /*
         * Bug in the original: the terminator is placed as if this was a SKU ID of the list (data + i * 57 + 12).
         * For "a" that is code[2][2], for "b" and "c" it is past the end of the voucher; the code itself may stay
         * unterminated.
         */
        list->skuId[i][4] = '\0';
        g_campResponse.flags |= 0x10;
    }

    /* </campaign>: check that everything expected was received. */
    if (event == SCE_NP_CAMP_XML_END && depth == 0 && index == 0) {
        switch (g_campResponse.type) {
        case SCE_NP_CAMP_GET_SKU_ID_LIST:
            if (!(g_campResponse.flags & 1)
                || (g_campResponse.result->result == 0 && (g_campResponse.flags & 0xE) != 0xE))
                return SCE_NP_CAMP_ERROR_INVALID_RESPONSE;
            break;
        case SCE_NP_CAMP_CONSUME_UMD:
        case SCE_NP_CAMP_GET_OWN_VOUCHER:
            if (!(g_campResponse.flags & 1)
                || (g_campResponse.result->result == 0 && !(g_campResponse.flags & 0x10)))
                return SCE_NP_CAMP_ERROR_INVALID_RESPONSE;
            break;
        }
        g_campResponse.flags |= 0x20;
    }
    return 0;
}
