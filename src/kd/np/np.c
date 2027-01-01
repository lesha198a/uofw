/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNp: keeps the data of the signed-in PlayStation Network account (IDs, ticket, profile) for the other modules, and
 * has utilities for NP IDs, Jabber IDs, communication IDs and XML, with its own small C library.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2, sys661/kernel/src/np),
 * checked against and corrected for the 6.60 module.
 */

#include <common_imp.h>
#include <np.h>
#include <np_core.h>
#include <registry.h>
#include <rtc.h>
#include <threadman_kernel.h>
#include <usersystemlib_kernel.h>
#include <stdarg.h>

SCE_MODULE_INFO("sceNp", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 3);
SCE_SDK_VERSION(SDK_VERSION);

#define NP_STACK_SIZE_MIN 0x7F0

static s32 npResidentTerm(void);
static s32 npToUpper(s32 c);
static s32 npToLower(s32 c);
static s32 npGetCtype(s32 c);
static void *npMemcpy(void *dst, const void *src, s32 len);
static void *npMemset(void *dst, s32 c, s32 len);
static void *npMemchr(const void *s, s32 c, s32 len);
static s32 npStrlen(const char *s);
static s32 npStrncmp(const char *lhs, const char *rhs, s32 n);
static s32 npStrcmp(const char *lhs, const char *rhs);
static s32 npXmlMatchOpenTag(SceNpXmlParser *ctx, s32 *matched);
static s32 npXmlMatchCloseTag(SceNpXmlParser *ctx, s32 *matched);
static s32 npReadRegU32(const char *cat, const char *key, u32 *outVal);
static void npSprintfPutc(char **ctx, s32 ch);
static s32 npFormatCore(void (*putChar)(char **, s32), char **ctx, const char *fmt, va_list ap);
static s32 npParseEmailUser(char *dst, u32 dstSize, const char *src, u32 srcLen, u32 *outLen, u32 *outUsed, s32 doCopy);
static s32 npParseEmailDomain(char *dst, u32 dstSize, const char *src, u32 srcLen, u32 *outLen, u32 *outUsed, s32 doCopy);
static s32 npParseNpDomain(const char *domain, const char **outService, const char **outRegion);
static s32 npParseCString(char *dst, u32 dstSize, const char *src, u32 srcLen, u32 *outLen, u32 *outUsed, s32 doCopy);

static char g_ctype[132] = {
    0x00, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
    0x20, 0x20, 0x08, 0x08, 0x08, 0x08, 0x08, 0x20,
    0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
    0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
    0x20, 0x18, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10,
    0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10,
    0x10, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04,
    0x04, 0x04, 0x04, 0x10, 0x10, 0x10, 0x10, 0x10,
    0x10, 0x10, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x10, 0x10, 0x10, 0x10,
    0x10, 0x10, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42,
    0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02,
    0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02,
    0x02, 0x02, 0x02, 0x02, 0x10, 0x10, 0x10, 0x10,
    0x20, 0x00, 0x00, 0x00
}; // 0x000050F0

static const u8 g_xmlCharTable[256] = { // 0x00004FE0
    5, 5, 5, 5, 5, 5, 5, 5, 5, 0, 0, 5, 5, 0, 5, 5,
    6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 6,
    6, 6, 6, 6, 6, 0, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
    6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
};

static u32 g_ticketSize; // 0x00005180
static u64 g_loginTick; // 0x00005188
static s32 g_residentInit; // 0x00005190
static u8 g_ticket[0x400]; // 0x00005194
static u8 g_profile[0x130]; // 0x00005594, begins with the NP ID, the languages are at 0xDC
static u8 g_country[4]; // 0x000056C4, the age is at 3
static u8 g_ageInfo[4]; // 0x000056C8
static u64 g_userTick; // 0x000056D0
static u8 g_language[4]; // 0x000056D8
static u8 g_loginId[0x44]; // 0x000056DC
static u8 g_password[0x28]; // 0x00005720
static u64 g_ticketTick; // 0x00005748
static s32 g_status; // 0x00005750
static SceUID g_mutex; // 0x00005754
static u32 g_rngState[521]; // 0x00005758
static u32 g_rngIndex; // 0x00005F7C
static s32 g_isInit; // 0x00005F80
static u32 g_npDebug; // 0x00005F84
static u32 g_navOnly; // 0x00005F88

/* Subroutine npResidentInit - Address 0x00000000 */
static s32 npResidentInit(void)
{
    s32 ret;

    if (g_residentInit > 0)
        return SCE_NP_ERROR_ALREADY_INITIALIZED;

    g_ticketSize = 0;
    g_mutex = 0;
    npMemset(g_ticket, 0, 0x400);
    npMemset(g_profile, 0, 0x130);
    npMemset(g_country, 0, 4);
    npMemset(g_ageInfo, 0, 4);
    npMemset(g_language, 0, 3);
    npMemset(&g_ticketTick, 0, 8);
    g_status = 0;
    g_userTick = 0;

    ret = sceKernelCreateMutex("SceNpResident", 0, 0, NULL);
    if (ret >= 0) {
        g_residentInit = 1;
        g_mutex = ret;
        return ret;
    }
    if (g_mutex > 0) {
        sceKernelDeleteMutex(g_mutex);
        g_mutex = 0;
    }
    return ret;
}

/* Subroutine sceNp_A0BE3C4B - Address 0x0000013C */
s32 sceNp_A0BE3C4B(char *country, s32 *age)
{
    s32 ret;

    if (_sceKernelCheckThreadStack() < 0x7F0)
        return SCE_NP_ERROR_STACK_OVERFLOW;
    if (g_residentInit <= 0)
        return SCE_NP_ERROR_NOT_INITIALIZED;
    if ((country == NULL) | (age == NULL))
        return SCE_NP_ERROR_INVALID_ARGUMENT;

    ret = sceKernelLockMutex(g_mutex, 1, NULL);
    if (ret < 0)
        return ret;

    if (sceNp_E24DA399() == 0 && (s8)g_profile[0] == 0) {
        sceKernelUnlockMutex(g_mutex, 1);
        return SCE_NP_ERROR_ID_NOT_AVAILABLE;
    }

    country[0] = g_country[0];
    country[2] = 0;
    country[1] = g_country[1];
    *age = g_country[3];
    sceKernelUnlockMutex(g_mutex, 1);
    return 0;
}

/* Subroutine sceNp_02CA8CAA - Address 0x00000234 */
s32 sceNp_02CA8CAA(const void *ticket, u32 len, const u64 *tick)
{
    s32 ret;

    if (g_residentInit <= 0)
        return SCE_NP_ERROR_NOT_INITIALIZED;

    ret = sceKernelLockMutex(g_mutex, 1, NULL);
    if (ret < 0)
        return ret;

    if (len > 0x400) {
        ret = SCE_NP_ERROR_INVALID_ARGUMENT;
    } else if (len == 0) {
        g_ticketSize = 0;
        npMemset(g_ticket, 0, 0x400);
    } else {
        g_ticketSize = len;
        if (ticket)
            npMemcpy(g_ticket, ticket, len);
        if (tick)
            npMemcpy(&g_ticketTick, tick, 8);
    }

    sceKernelUnlockMutex(g_mutex, 1);
    return ret;
}

/* Subroutine sceNp_9B87B19B - Address 0x00000330 */
s32 sceNp_9B87B19B(void **ticket)
{
    s32 ret;
    u64 ticketTick, now;

    if (!ticket)
        return SCE_NP_ERROR_INVALID_ARGUMENT;
    if (g_residentInit <= 0)
        return SCE_NP_ERROR_NOT_INITIALIZED;

    ret = sceKernelLockMutex(g_mutex, 1, NULL);
    if (ret < 0)
        return ret;

    /* With np_debug set, the ticket is only given out if it is recent. */
    if (sceNp_2E4769C3() != 0) {
        if (g_residentInit <= 0) {
            ret = SCE_NP_ERROR_NOT_INITIALIZED;
            goto unlock;
        }
        if (sceNp_E24DA399() == 0 && (s8)g_profile[0] == 0) {
            ret = SCE_NP_ERROR_ID_NOT_AVAILABLE;
            goto unlock;
        }
        npMemcpy(&ticketTick, &g_ticketTick, 8);
        ret = sceRtcGetCurrentTick(&now);
        if (ret < 0)
            goto unlock;
        if (now - ticketTick > 299999999ULL) {
            ret = SCE_NP_ERROR_TICKET_EXPIRED;
            goto unlock;
        }
    }
    *ticket = g_ticket;
    ret = g_ticketSize;

unlock:
    sceKernelUnlockMutex(g_mutex, 1);
    return ret;
}

/* Subroutine npResidentTerm - Address 0x00000480 */
static s32 npResidentTerm(void)
{
    npMemset(g_ticket, 0, 0x400);
    npMemset(g_profile, 0, 0x130);
    npMemset(&g_ticketTick, 0, 8);
    g_ticketSize = 0;
    if (g_mutex > 0) {
        sceKernelDeleteMutex(g_mutex);
        g_mutex = 0;
    }
    g_residentInit = 0;
    return 0;
}

/* Subroutine sceNp_633B5F71 - Address 0x00000508 */
s32 sceNp_633B5F71(void *npId)
{
    s32 ret;

    if (_sceKernelCheckThreadStack() < 0x7F0)
        return SCE_NP_ERROR_STACK_OVERFLOW;
    if (g_residentInit <= 0)
        return SCE_NP_ERROR_NOT_INITIALIZED;
    if (!npId)
        return SCE_NP_ERROR_INVALID_ARGUMENT;

    ret = sceKernelLockMutex(g_mutex, 1, NULL);
    if (ret < 0)
        return ret;

    if (sceNp_E24DA399() == 0 && (s8)g_profile[0] == 0) {
        sceKernelUnlockMutex(g_mutex, 1);
        return SCE_NP_ERROR_ID_NOT_AVAILABLE;
    }

    npMemcpy(npId, g_profile, 0x24);
    sceKernelUnlockMutex(g_mutex, 1);
    return 0;
}

/* Subroutine sceNp_4B5C71C8 - Address 0x000005D4 */
s32 sceNp_4B5C71C8(void *onlineId)
{
    s32 ret;

    if (_sceKernelCheckThreadStack() < 0x7F0)
        return SCE_NP_ERROR_STACK_OVERFLOW;
    if (g_residentInit <= 0)
        return SCE_NP_ERROR_NOT_INITIALIZED;
    if (!onlineId)
        return SCE_NP_ERROR_INVALID_ARGUMENT;

    ret = sceKernelLockMutex(g_mutex, 1, NULL);
    if (ret < 0)
        return ret;

    if ((s8)g_profile[0] == 0) {
        if (sceNp_E24DA399() == 0 && (s8)g_profile[0] == 0) {
            sceKernelUnlockMutex(g_mutex, 1);
            return SCE_NP_ERROR_ID_NOT_AVAILABLE;
        }
    }

    npMemcpy(onlineId, g_profile, 0x14);
    sceKernelUnlockMutex(g_mutex, 1);
    return 0;
}

/* Subroutine sceNp_7E0864DF - Address 0x000006B8 */
s32 sceNp_7E0864DF(void *profile)
{
    s32 ret;

    if (_sceKernelCheckThreadStack() < 0x7F0)
        return SCE_NP_ERROR_STACK_OVERFLOW;
    if (g_residentInit <= 0)
        return SCE_NP_ERROR_NOT_INITIALIZED;
    if (!profile)
        return SCE_NP_ERROR_INVALID_ARGUMENT;

    ret = sceKernelLockMutex(g_mutex, 1, NULL);
    if (ret < 0)
        return ret;

    if (sceNp_E24DA399() == 0 && (s8)g_profile[0] == 0) {
        sceKernelUnlockMutex(g_mutex, 1);
        return SCE_NP_ERROR_ID_NOT_AVAILABLE;
    }

    npMemcpy(profile, g_profile, 0xd8);
    sceKernelUnlockMutex(g_mutex, 1);
    return 0;
}

/* Subroutine sceNp_CDCC21D3 - Address 0x00000784 */
s32 sceNp_CDCC21D3(void *languages)
{
    s32 ret;

    if (_sceKernelCheckThreadStack() < 0x7F0)
        return SCE_NP_ERROR_STACK_OVERFLOW;
    if (g_residentInit <= 0)
        return SCE_NP_ERROR_NOT_INITIALIZED;
    if (!languages)
        return SCE_NP_ERROR_INVALID_ARGUMENT;

    ret = sceKernelLockMutex(g_mutex, 1, NULL);
    if (ret < 0)
        return ret;

    if (sceNp_E24DA399() == 0 && (s8)g_profile[0] == 0) {
        sceKernelUnlockMutex(g_mutex, 1);
        return SCE_NP_ERROR_ID_NOT_AVAILABLE;
    }

    npMemcpy(languages, &g_profile[0xdc], 0x10);
    sceKernelUnlockMutex(g_mutex, 1);
    return 0;
}

/* Subroutine sceNp_BB069A87 - Address 0x00000854 */
s32 sceNp_BB069A87(s32 *contentRating, s32 *parental)
{
    s32 ret;

    if (_sceKernelCheckThreadStack() < 0x7F0)
        return SCE_NP_ERROR_STACK_OVERFLOW;
    if (g_residentInit <= 0)
        return SCE_NP_ERROR_NOT_INITIALIZED;

    ret = sceKernelLockMutex(g_mutex, 1, NULL);
    if (ret < 0)
        return ret;

    if (sceNp_E24DA399() == 0 && (s8)g_profile[0] == 0) {
        sceKernelUnlockMutex(g_mutex, 1);
        return SCE_NP_ERROR_ID_NOT_AVAILABLE;
    }

    if (contentRating)
        *contentRating = (g_ageInfo[2] >> 6) & 1;
    if (parental)
        *parental = g_ageInfo[0] >> 1;

    sceKernelUnlockMutex(g_mutex, 1);
    return 0;
}

/* Subroutine sceNp_1D60AE4B - Address 0x00000938 */
s32 sceNp_1D60AE4B(s32 *chatRestriction)
{
    s32 ret;

    if (_sceKernelCheckThreadStack() < 0x7F0)
        return SCE_NP_ERROR_STACK_OVERFLOW;
    if (g_residentInit <= 0)
        return SCE_NP_ERROR_NOT_INITIALIZED;
    if (!chatRestriction)
        return SCE_NP_ERROR_INVALID_ARGUMENT;

    ret = sceKernelLockMutex(g_mutex, 1, NULL);
    if (ret < 0)
        return ret;

    if (sceNp_E24DA399() == 0 && (s8)g_profile[0] == 0) {
        sceKernelUnlockMutex(g_mutex, 1);
        return SCE_NP_ERROR_ID_NOT_AVAILABLE;
    }

    *chatRestriction = g_ageInfo[2] >> 7;
    sceKernelUnlockMutex(g_mutex, 1);
    return 0;
}

/* Subroutine sceNp_67BCF9E3 - Address 0x00000A04 */
s32 sceNp_67BCF9E3(void *ticket, u32 *outLen)
{
    s32 ret;

    if (g_residentInit <= 0)
        return SCE_NP_ERROR_NOT_INITIALIZED;

    ret = sceKernelLockMutex(g_mutex, 1, NULL);
    if (ret < 0)
        return ret;

    if (ticket)
        npMemcpy(ticket, g_ticket, g_ticketSize);
    if (outLen)
        *outLen = g_ticketSize;

    sceKernelUnlockMutex(g_mutex, 1);
    return ret;
}

/* Subroutine sceNp_C48F2847 - Address 0x00000AAC */
s32 sceNp_C48F2847(const void *profile, const void *country, const void *ageInfo, const void *lang, u64 tick)
{
    s32 ret;

    if (g_residentInit <= 0)
        return SCE_NP_ERROR_NOT_INITIALIZED;

    ret = sceKernelLockMutex(g_mutex, 1, NULL);
    if (ret < 0)
        return ret;

    if (profile)
        npMemcpy(g_profile, profile, 0x130);
    if (country)
        npMemcpy(g_country, country, 4);
    if (ageInfo)
        npMemcpy(g_ageInfo, ageInfo, 4);
    if (lang)
        npMemcpy(g_language, lang, 2);
    if (tick != 0)
        g_userTick = tick;

    sceKernelUnlockMutex(g_mutex, 1);
    return ret;
}

/* Subroutine sceNp_F2B95034 - Address 0x00000BE0 */
s32 sceNp_F2B95034(void *profile, void *country, void *ageInfo, void *lang, u64 *tick)
{
    s32 ret;

    if (g_residentInit <= 0)
        return SCE_NP_ERROR_NOT_INITIALIZED;

    ret = sceKernelLockMutex(g_mutex, 1, NULL);
    if (ret < 0)
        return ret;

    if (profile)
        npMemcpy(profile, g_profile, 0x130);
    if (country)
        npMemcpy(country, g_country, 4);
    if (ageInfo)
        npMemcpy(ageInfo, g_ageInfo, 4);
    if (lang)
        npMemcpy(lang, g_language, 3);
    if (g_userTick != 0)
        *tick = g_userTick;

    sceKernelUnlockMutex(g_mutex, 1);
    return ret;
}

/* Subroutine sceNp_66B86876 - Address 0x00000D14 */
s32 sceNp_66B86876(const char *loginId, const char *password, u64 tick)
{
    s32 ret;

    if (g_residentInit <= 0)
        return SCE_NP_ERROR_NOT_INITIALIZED;

    ret = sceKernelLockMutex(g_mutex, 1, NULL);
    if (ret < 0)
        return ret;

    if (sceNp_E24DA399() == 0 && (s8)g_profile[0] == 0) {
        sceKernelUnlockMutex(g_mutex, 1);
        return SCE_NP_ERROR_ID_NOT_AVAILABLE;
    }

    if (loginId)
        npMemcpy(g_loginId, loginId, 0x44);
    if (password)
        npMemcpy(g_password, password, 0x24);
    g_loginTick = tick;

    sceKernelUnlockMutex(g_mutex, 1);
    return 0;
}

/* Subroutine sceNp_B819A0C8 - Address 0x00000E14 */
s32 sceNp_B819A0C8(char *loginId, char *password, u64 *tick)
{
    s32 ret;

    if (g_residentInit <= 0)
        return SCE_NP_ERROR_NOT_INITIALIZED;

    ret = sceKernelLockMutex(g_mutex, 1, NULL);
    if (ret < 0)
        return ret;

    if (sceNp_E24DA399() == 0 && (s8)g_profile[0] == 0) {
        sceKernelUnlockMutex(g_mutex, 1);
        return SCE_NP_ERROR_ID_NOT_AVAILABLE;
    }

    if (loginId)
        npMemcpy(loginId, g_loginId, 0x44);
    if (password)
        npMemcpy(password, g_password, 0x24);
    if (tick)
        *tick = g_loginTick;

    sceKernelUnlockMutex(g_mutex, 1);
    return 0;
}

/* Subroutine sceNp_CF83CC3B - Address 0x00000F18 */
s32 sceNp_CF83CC3B(s32 status)
{
    s32 ret;

    if (g_residentInit <= 0)
        return SCE_NP_ERROR_NOT_INITIALIZED;

    ret = sceKernelLockMutex(g_mutex, 1, NULL);
    if (ret < 0)
        return ret;

    g_status = status;
    sceKernelUnlockMutex(g_mutex, 1);
    return 0;
}

/* Subroutine sceNp_60A4791A - Address 0x00000F8C */
s32 sceNp_60A4791A(s32 *status)
{
    s32 ret;

    if (g_residentInit <= 0)
        return SCE_NP_ERROR_NOT_INITIALIZED;

    ret = sceKernelLockMutex(g_mutex, 1, NULL);
    if (ret < 0)
        return ret;

    *status = g_status;
    sceKernelUnlockMutex(g_mutex, 1);
    return 0;
}

/* Subroutine sceNp_6CBB0614 - Address 0x00001004 */
s32 sceNp_6CBB0614(u64 *time)
{
    *time = sceKernelGetSystemTimeWide();
    return 0;
}

/* Subroutine npRngSeed - Address 0x00001034 */
static void npRngSeed(u32 seed)
{
    u32 acc = 0;
    s32 i, j;

    for (i = 0; i < 17; i++) {
        for (j = 31; j >= 0; j--) {
            seed = seed * 0x5d588b65U + 1;
            acc = (acc >> 1) | (seed & 0x80000000U);
        }
        g_rngState[i] = acc;
    }

    g_rngState[16] = (g_rngState[16] << 23) ^ (g_rngState[0] >> 9) ^ g_rngState[15];
    for (i = 0; i < 504; i++) {
        g_rngState[17 + i] = (g_rngState[i] << 23) ^ (g_rngState[i + 1] >> 9) ^ g_rngState[16 + i];
    }

    for (j = 0; j < 3; j++) {
        for (i = 0; i < 32; i++)
            g_rngState[i] ^= g_rngState[i + 489];
        for (i = 0; i < 489; i++)
            g_rngState[32 + i] ^= g_rngState[i];
    }

    g_rngIndex = 520;
}

/* Subroutine npToUpper - Address 0x000011F0 */
static s32 npToUpper(s32 c)
{
    s8 ch = (s8)c;
    if (g_ctype[ch + 1] & 2)
        ch = (s8)(ch - 0x20);
    return ch;
}

/* Subroutine npToLower - Address 0x0000121C */
static s32 npToLower(s32 c)
{
    s8 ch = (s8)c;
    if (g_ctype[ch + 1] & 1)
        ch = (s8)(ch + 0x20);
    return ch;
}

/* Subroutine npGetCtype - Address 0x00001248 */
static s32 npGetCtype(s32 c)
{
    return (s8)g_ctype[c + 1];
}

/* Subroutine npMemcmp - Address 0x0000125C */
static s32 npMemcmp(const void *lhs, const void *rhs, s32 n)
{
    const u8 *left = (const u8 *)lhs;
    const u8 *right = (const u8 *)rhs;
    if (n <= 0)
        return 0;
    while (n > 0) {
        u8 chL = *left++;
        u8 chR = *right++;
        n--;
        if (chL != chR)
            return (chL < chR) ? -1 : 1;
    }
    return 0;
}

/* Subroutine npMemcpy - Address 0x000012A4 */
static void *npMemcpy(void *dst, const void *src, s32 len)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    if (!d)
        return NULL;
    while (len > 0) {
        *d++ = *s++;
        len--;
    }
    return dst;
}

/* Subroutine npMemset - Address 0x000012D8 */
static void *npMemset(void *dst, s32 c, s32 len)
{
    u8 *d = (u8 *)dst;
    u8 v = (u8)c;
    if (!d)
        return NULL;
    while (len > 0) {
        *d++ = v;
        len--;
    }
    return dst;
}

/* Subroutine npMemchr - Address 0x00001304 */
static void *npMemchr(const void *s, s32 c, s32 len)
{
    void *ret;
    const u8 *p = (const u8 *)s;
    u8 v = (u8)c;
    if (!p) {
    failed:
        ret = NULL;
        goto end;
    }
    if (len <= 0)
        goto failed;
    while (len > 0) {
        u8 cur = *p;
        len--;
        if (cur == v) {
            ret = (void *)p;
            goto end;
        }
        p++;
    }
    ret = NULL;
end:
    return ret;
}

/* Subroutine npStrtol - Address 0x0000133C */
static s32 npStrtol(const char *str, char **endptr, s32 base)
{
    const char *p = str;
    s32 res = 0;
    s32 c;

    if (!p)
        return 0;

    while (npGetCtype(*p) & 8)
        p++;

    c = *p;
    if ((u32)(base - 2) >= 35)
        base = 0;

    if (c == '0') {
        p++;
        c = (u8)*p;
        if (c == 'X' || c == 'x') {
            if (base == 0 || base == 16) {
                p++;
                c = (u8)*p;
                base = 16;
            }
        } else if (c == 'B' || c == 'b') {
            if (base == 0 || base == 2) {
                p++;
                c = (u8)*p;
                base = 2;
            }
        } else if (base == 0 || base == 8) {
            base = 8;
        }
    } else if (npToUpper(c) == 'O') {
        p++;
        c = (u8)*p;
        base = 8;
    } else {
        c = (u8)*p;
    }

    if (base == 0)
        base = 10;

    for (;;) {
        s32 ch = (s8)c;
        s32 digit;
        p++;
        if (npGetCtype(ch) & 4) {
            digit = ch - '0';
        } else if (npGetCtype(ch) & 3) {
            digit = npToLower(ch) - 'W';
        } else {
            digit = 0x98967f;
        }
        if ((u32)digit >= (u32)base)
            break;
        res = res * base + digit;
        c = (u8)*p;
    }

    if (endptr)
        *endptr = (char *)(p - 1);
    return res;
}

/* Subroutine npSprintf - Address 0x00001510 */
static s32 npSprintf(char *buf, const char *fmt, ...)
{
    va_list ap;
    char *ctx = buf;
    va_start(ap, fmt);
    s32 ret = npFormatCore(npSprintfPutc, &ctx, fmt, ap);
    va_end(ap);
    return ret;
}

/* Subroutine npFormatCore - Address 0x0000155C */
static s32 npFormatCore(void (*putChar)(char **, s32), char **ctx, const char *fmt, va_list ap)
{
    static const char hexLower[] = "0123456789abcdef";
    static const char hexUpper[] = "0123456789ABCDEF";
    char numBuf[24];
    s32 i;
    const char *digits;
    s32 total = 0;

    if (!fmt)
        return 0;

    putChar(ctx, 0x200);
    digits = hexLower;

    while (*fmt) {
        if (*fmt != '%') {
            putChar(ctx, *fmt);
            total++;
            fmt++;
            continue;
        }

        u32 flags = 0;
        s32 width = 0;
        s32 prec = -1;
        s32 numPrec = 0; /* the precision, for numbers only */
        char sign = 0;
        s32 len = 0;
        const char *strPtr = NULL;

        for (;;) {
            fmt++;
            u8 c = (u8)*fmt;
            if (c == '\0')
                goto end;
            if (c == ' ') {
                if (!sign)
                    sign = ' ';
                continue;
            }
            if (c == '#') {
                flags |= 8;
                continue;
            }
            if (c == '*') {
                width = va_arg(ap, s32);
                if (width < 0) {
                    width = -width;
                    flags |= 0x10;
                }
                continue;
            }
            if (c == '+') {
                sign = '+';
                continue;
            }
            if (c == '-') {
                flags |= 0x10;
                continue;
            }
            if (c == '0') {
                flags |= 0x20;
                continue;
            }
            if (c >= '1' && c <= '9') {
                width = 0;
                while ((s8)*fmt >= 0 && (npGetCtype((s8)*fmt) & 4)) {
                    width = width * 10 + (*fmt - '0');
                    fmt++;
                }
                fmt--;
                continue;
            }
            if (c == '.') {
                fmt++;
                if (*fmt == '*') {
                    prec = va_arg(ap, s32);
                } else {
                    prec = 0;
                    while ((s8)*fmt >= 0 && (npGetCtype((s8)*fmt) & 4)) {
                        prec = prec * 10 + (*fmt - '0');
                        fmt++;
                    }
                    fmt--;
                }
                if (prec < -1)
                    prec = -1;
                continue;
            }
            if (c == 'h') {
                flags |= 4;
                continue;
            }
            if (c == 'l') {
                flags |= 1;
                continue;
            }
            if (c == 'L') {
                flags |= 2;
                continue;
            }

            u32 base = 10;
            u32 val = 0;
            s32 isNum = 0;
            if (c == 'D' || c == 'O' || c == 'U')
                flags |= 1;
            if (c == 'D' || c == 'd' || c == 'i') {
                s32 sval = va_arg(ap, s32);
                if (sval < 0) {
                    sign = '-';
                    val = (u32)(-sval);
                } else {
                    val = (u32)sval;
                }
                isNum = 1;
            } else if (c == 'O' || c == 'o') {
                base = 8;
                val = va_arg(ap, u32);
                sign = 0;
                isNum = 1;
            } else if (c == 'U' || c == 'u') {
                base = 10;
                val = va_arg(ap, u32);
                sign = 0;
                isNum = 1;
            } else if (c == 'X') {
                digits = hexUpper;
                base = 16;
                val = va_arg(ap, u32);
                if ((flags & 8) && val != 0)
                    flags |= 0x40;
                sign = 0;
                isNum = 1;
            } else if (c == 'x') {
                base = 16;
                val = va_arg(ap, u32);
                if ((flags & 8) && val != 0)
                    flags |= 0x40;
                sign = 0;
                isNum = 1;
            } else if (c == 'p') {
                base = 16;
                val = va_arg(ap, u32);
                sign = 0;
                isNum = 1;
            } else if (c == 'c') {
                numBuf[0] = (char)va_arg(ap, s32);
                strPtr = numBuf;
                len = 1;
                sign = 0;
            } else if (c == 's') {
                strPtr = va_arg(ap, const char *);
                if (!strPtr)
                    strPtr = "(null)";
                if (prec >= 0) {
                    const char *end = (const char *)npMemchr(strPtr, 0, prec);
                    if (end && (end - strPtr) < prec)
                        len = (s32)(end - strPtr);
                    else
                        len = prec;
                } else {
                    len = npStrlen(strPtr);
                }
                sign = 0;
            } else if (c == 'n') {
                void *np = va_arg(ap, void *);
                if (!(flags & 1) && (flags & 4))
                    *(u16 *)np = (u16)total;
                else
                    *(u32 *)np = (u32)total;
                fmt++;
                break;
            } else {
                putChar(ctx, (s8)c);
                total++;
                fmt++;
                break;
            }

            if (isNum) {
                numPrec = prec;
                if (prec >= 0)
                    flags &= ~0x20U;
                char *p = &numBuf[21];
                if (val != 0 || prec != 0) {
                    do {
                        *--p = digits[val % base];
                        val /= base;
                    } while (val != 0);
                    if ((flags & 8) && base == 8 && *p != '0')
                        *--p = '0';
                    digits = hexLower;
                }
                len = (s32)(&numBuf[21] - p);
                strPtr = p;
            }

            s32 fullLen = len;
            if (sign)
                fullLen++;
            if (flags & 0x40)
                fullLen += 2;
            s32 padLen = (fullLen > numPrec) ? fullLen : numPrec;
            if (!(flags & 0x30) && width > padLen) {
                s32 sp = width - padLen;
                while (sp-- > 0)
                    putChar(ctx, ' ');
            }
            if (sign)
                putChar(ctx, sign);
            if (flags & 0x40) {
                putChar(ctx, '0');
                putChar(ctx, *fmt);
            }
            if ((flags & 0x30) == 0x20 && width > padLen) {
                s32 zp = width - padLen;
                while (zp-- > 0)
                    putChar(ctx, '0');
            }
            if (fullLen < numPrec) {
                s32 zp = numPrec - fullLen;
                while (zp-- > 0)
                    putChar(ctx, '0');
            }
            for (i = 0; i < len; i++)
                putChar(ctx, strPtr[i]);
            if ((flags & 0x10) && width > padLen) {
                s32 sp = width - padLen;
                while (sp-- > 0)
                    putChar(ctx, ' ');
            }
            total += (padLen > width) ? padLen : width;
            fmt++;
            break;
        }
    }

end:
    putChar(ctx, 0x201);
    return total;
}

/* Subroutine npSprintfPutc - Address 0x00001C6C */
static void npSprintfPutc(char **ctx, s32 ch)
{
    if (ch < 0x100) {
        *(*ctx)++ = (char)ch;
    } else {
        **ctx = 0;
    }
}

/* Subroutine npStrlen - Address 0x00001C94 */
static s32 npStrlen(const char *s)
{
    s32 len = 0;
    if (!s)
        return 0;
    while (*s++)
        len++;
    return len;
}

/* Subroutine npStrncmp - Address 0x00001CC8 */
static s32 npStrncmp(const char *lhs, const char *rhs, s32 n)
{
    if (!lhs || !rhs) {
        if (lhs == rhs)
            return 0;
        return lhs ? 1 : -1;
    }
    while (--n >= 0) {
        s8 chL = (s8)*lhs;
        s8 chR = (s8)*rhs++;
        if (chL != chR)
            return chL - chR;
        if (chL == 0)
            return 0;
        lhs++;
    }
    return 0;
}

/* Subroutine npStrcmp - Address 0x00001D64 */
static s32 npStrcmp(const char *lhs, const char *rhs)
{
    if (!lhs || !rhs) {
        if (lhs == rhs)
            return 0;
        return lhs ? 1 : -1;
    }
    for (;;) {
        s32 chL = npToLower((s8)*lhs);
        s32 chR = npToLower((s8)*rhs++);
        if (chL != chR)
            return npToLower((s8)*lhs) - npToLower((s8)rhs[-1]);
        if (*lhs == 0)
            return 0;
        lhs++;
    }
}

/* Subroutine sceNp_4B09907A - Address 0x00001E10 */
char *sceNp_4B09907A(char *dst, const char *src, s32 n)
{
    char *d = dst;
    if (!dst || !src)
        return NULL;
    while (*d)
        d++;
    while ((*d++ = *src++) != 0) {
        if (--n < 0) {
            d[-1] = 0;
            break;
        }
    }
    return dst;
}

/* Subroutine sceNp_1916432C - Address 0x00001E78 */
s32 sceNp_1916432C(SceNpXmlParser *ctx, const char *data, s32 len)
{
    const char *p = data;
    s32 pos = 0;
    s32 ret = 0;
    u32 state = ctx->state;

    while (pos < len) {
        switch (state) {
        case 0:
            if (*p == '<') {
                ctx->selfClose = 0;
                ctx->attrFlags = 0;
                ctx->bufPos = 0;
                npMemset(ctx->name, 0, 0xff);
                npMemset(ctx->value, 0, 0x1ff);
                state = 1;
            }
            p++;
            pos = (s32)(p - data);
            break;

        case 1:
        case 4: {
            u8 c = (u8)*p;
            if (state == 1 && c == '/' && ctx->bufPos == 0) {
                p++;
                pos = (s32)(p - data);
                state = 4;
                break;
            }
            if (ctx->bufPos < 0xfe && c != ' ' && c != '\t' && c != '\r' && c != '\n' && c != '/' && c != '<' && c != '>') {
                ctx->name[ctx->bufPos++] = (char)c;
                p++;
                pos = (s32)(p - data);
                break;
            }
            if (c == '/' || c == ' ' || c == '\t') {
                if (c == '/')
                    ctx->selfClose = 1;
            }
            ctx->name[ctx->bufPos] = 0;
            if (state == 1) {
                s32 matched = 0;
                ret = npXmlMatchOpenTag(ctx, &matched);
                if (ret < 0)
                    return ret;
                state = matched ? 2 : 0;
            } else if (state == 4) {
                s32 matched = 0;
                ret = npXmlMatchCloseTag(ctx, &matched);
                if (ret < 0)
                    return ret;
                if (matched == 1)
                    ctx->level--;
                state = 0;
                p++;
                pos = (s32)(p - data);
            } else {
                p++;
                pos = (s32)(p - data);
            }
            break;
        }

        case 2: {
            u8 c = (u8)*p;
            if (c == '\t' || c == '\n' || c == '\r' || c == ' ' || c == '/') {
                p++;
                pos = (s32)(p - data);
            } else if (c == '>') {
                u32 oldLevel = ctx->level;
                ctx->level = oldLevel + 1;
                if (ctx->selfClose == 1) {
                    state = 4;
                    ctx->attrFlags = 0;
                    break;
                }
                const SceNpXmlTag *tags = ctx->schema->levels[oldLevel];
                if (tags[ctx->tagIndex[oldLevel]].type == 1) {
                    ctx->bufPos = 0;
                    npMemset(ctx->value, 0, 0x1ff);
                    ctx->entityRem = 0;
                    ctx->entityLen = 0;
                    npMemset(ctx->entityBuf, 0, 6);
                    state = 3;
                } else {
                    state = 0;
                }
                p++;
                pos = (s32)(p - data);
            } else {
                ctx->bufPos = 0;
                ctx->attrFlags = 0;
                npMemset(ctx->name, 0, 0xff);
                npMemset(ctx->value, 0, 0x1ff);
                state = 5;
            }
            break;
        }

        case 3: {
            char decBuf[16];
            u32 written = 0, readBytes = 0;
            u32 step;
            if (ctx->entityRem != 0) {
                u32 rem = len - pos;
                step = (rem < ctx->entityRem) ? rem : ctx->entityRem;
                npMemcpy(&ctx->entityBuf[ctx->entityLen], p, step);
                ctx->entityLen += step;
                ctx->entityRem -= step;
                if (ctx->entityRem != 0) {
                    p += step;
                    pos = (s32)(p - data);
                    break;
                }
                ret = sceNp_4556A257(decBuf, 6, ctx->entityBuf, ctx->entityLen, &written, &readBytes);
                if (ret == (s32)SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL) {
                    p += step;
                    pos = (s32)(p - data);
                    ctx->entityRem = readBytes - ctx->entityLen;
                    break;
                }
                if (ret < 0) {
                    written = 1;
                    readBytes = 1;
                    npMemcpy(decBuf, ctx->entityBuf, 1);
                } else {
                    ctx->entityRem = 0;
                    ctx->entityLen = 0;
                }
            } else {
                u32 rem = len - pos;
                u32 chunk = (rem < 6) ? rem : 6;
                ret = sceNp_4556A257(decBuf, 6, p, chunk, &written, &readBytes);
                if (ret == (s32)SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL) {
                    npMemcpy(ctx->entityBuf, p, chunk);
                    p += chunk;
                    pos = (s32)(p - data);
                    ctx->entityRem = readBytes - chunk;
                    ctx->entityLen = chunk;
                    break;
                }
                if (ret < 0) {
                    written = 1;
                    readBytes = 1;
                    npMemcpy(decBuf, p, 1);
                    step = 1;
                } else {
                    step = readBytes;
                }
            }
            if (ctx->bufPos + written < 0x1ff && !(written == 1 && readBytes == 1 && (u8)decBuf[0] == '<')) {
                npMemcpy(&ctx->value[ctx->bufPos], decBuf, written);
                p += step;
                pos = (s32)(p - data);
                ctx->bufPos += written;
            } else {
                ctx->value[ctx->bufPos] = 0;
                ctx->bufPos = 0;
                npMemset(ctx->name, 0, 0xff);
                p++;
                pos = (s32)(p - data);
                ctx->selfClose = 0;
                state = 1;
                ctx->attrFlags = 0;
            }
            break;
        }

        case 5: {
            if (ctx->bufPos < 0xfe) {
                if (ctx->attrFlags != 1) {
                    u8 c = (u8)*p;
                    if (c != ' ' && c != '\t' && c != '\r' && c != '\n' && c != '/' && c != '=' && c != '>') {
                        ctx->name[ctx->bufPos++] = (char)c;
                        p++;
                        pos = (s32)(p - data);
                        break;
                    }
                    ctx->name[ctx->bufPos] = 0;
                    ctx->attrFlags = 1;
                }
                u8 c = (u8)*p;
                if (c == '\t' || c == '\n' || c == '\r' || c == ' ') {
                    p++;
                    pos = (s32)(p - data);
                    break;
                } else if (c == '/') {
                    ctx->selfClose = 1;
                    p++;
                    pos = (s32)(p - data);
                    break;
                } else if (c == '=') {
                    p++;
                    pos = (s32)(p - data);
                    state = 6;
                    ctx->bufPos = 0;
                    ctx->attrFlags = 0;
                    break;
                }
            }
            ret = ctx->cb(ctx, 4, ctx->level, ctx->tagIndex[ctx->level], ctx->name, ctx->value, ctx->userData);
            if (ret < 0)
                return ret;
            state = 2;
            break;
        }

        case 6: {
            u8 c = (u8)*p;
            s32 finishAttr = 1;
            if (ctx->bufPos < 0x1fe) {
                if (ctx->attrFlags & 2) {
                    if (c != '"' && c != '\'') {
                        ctx->value[ctx->bufPos++] = (char)c;
                        p++;
                        pos = (s32)(p - data);
                        finishAttr = 0;
                    }
                }
                if (finishAttr) {
                    if (c == '\t' || c == '\n' || c == '\r' || c == ' ') {
                        if (!(ctx->attrFlags & 1)) {
                            p++;
                            pos = (s32)(p - data);
                            finishAttr = 0;
                        }
                    } else if (c == '/') {
                        ctx->selfClose = 1;
                    } else if (c == '>') {
                        /* ends the attribute */
                    } else if (c == '"' || c == '\'') {
                        p++;
                        pos = (s32)(p - data);
                        if (ctx->attrFlags & 2)
                            ctx->attrFlags &= ~2U;
                        else
                            ctx->attrFlags |= 3U;
                        finishAttr = 0;
                    } else {
                        ctx->attrFlags |= 1U;
                        ctx->value[ctx->bufPos++] = (char)c;
                        p++;
                        pos = (s32)(p - data);
                        finishAttr = 0;
                    }
                }
            }
            if (finishAttr) {
                ctx->value[ctx->bufPos] = 0;
                ret = ctx->cb(ctx, 4, ctx->level, ctx->tagIndex[ctx->level], ctx->name, ctx->value, ctx->userData);
                if (ret < 0)
                    return ret;
                state = 2;
            }
            break;
        }

        default:
            ctx->state = state;
            return ret;
        }
    }
    ctx->state = state;
    return 0;
}

/* Subroutine sceNp_6999EDC4 - Address 0x000025C4 */
s32 sceNp_6999EDC4(SceNpXmlParser *ctx, const SceNpXmlSchema *schema, SceNpXmlCallback cb, void *userData)
{
    npMemset(ctx, 0, 0x344);
    ctx->schema = schema;
    ctx->cb = cb;
    ctx->userData = userData;
    return 0;
}

/* Subroutine npXmlMatchOpenTag - Address 0x00002624 */
static s32 npXmlMatchOpenTag(SceNpXmlParser *ctx, s32 *matched)
{
    const SceNpXmlSchema *schema = ctx->schema;
    u32 lvl = ctx->level;

    if (lvl < schema->numLevels) {
        const SceNpXmlTag *tags = schema->levels[lvl];
        u32 idx = 0;
        while (npStrlen(tags[idx].name) != 0) {
            if (npStrcmp(tags[idx].name, ctx->name) == 0)
                break;
            idx++;
        }
        if (npStrlen(tags[idx].name) != 0) {
            *matched = 1;
            ctx->tagIndex[ctx->level] = idx;
            return ctx->cb(ctx, 1, ctx->level, idx, NULL, NULL, ctx->userData);
        }
    }
    *matched = 0;
    return 0;
}

/* Subroutine npXmlMatchCloseTag - Address 0x00002730 */
static s32 npXmlMatchCloseTag(SceNpXmlParser *ctx, s32 *matched)
{
    u32 lvl = ctx->level;
    if (lvl == 0) {
        *matched = 0;
        return 0;
    }
    const SceNpXmlSchema *schema = ctx->schema;
    if (lvl > schema->numLevels) {
        *matched = 0;
        return 0;
    }
    const SceNpXmlTag *tags = schema->levels[lvl - 1];
    u32 idx = ctx->tagIndex[lvl - 1];
    if (ctx->selfClose != 1) {
        if (npStrcmp(tags[idx].name, ctx->name) != 0) {
            *matched = 0;
            return 0;
        }
    }
    *matched = 1;
    if (tags[idx].type == 1) {
        return ctx->cb(ctx, 3, ctx->level - 1, idx, ctx->value, NULL, ctx->userData);
    } else {
        return ctx->cb(ctx, 2, ctx->level - 1, idx, NULL, NULL, ctx->userData);
    }
}

/* Subroutine sceNp_5FA879D8 - Address 0x00002854 */
s32 sceNp_5FA879D8(SceNpJid *jid, const char *str, char *buf, u32 bufSize, u32 *outReqSize)
{
    u32 len = 0, used = 0;
    s32 doCopy = 1;

    if (!str)
        return SCE_NP_UTIL_ERROR_INVALID_ARGUMENT;

    if (jid && buf) {
        npMemset(jid, 0, 0x10);
    } else {
        doCopy = 0;
        if (!outReqSize)
            return SCE_NP_UTIL_ERROR_INVALID_ARGUMENT;
    }

    u32 strLen = npStrlen(str);
    u32 pos = 0;
    while (pos < strLen && (str[pos] == '\t' || str[pos] == ' '))
        pos++;

    if (str[pos] == 0)
        return SCE_NP_UTIL_ERROR_INVALID_JID;

    s32 ret = npParseEmailUser(buf, bufSize, str + pos, strLen - pos, &len, &used, doCopy);
    if (ret < 0) {
        if (doCopy)
            npMemset(jid, 0, 0x10);
        return ret;
    }
    if (doCopy)
        jid->node = buf;

    pos += len;
    if (pos < strLen && str[pos] == '@')
        pos++;

    u32 totalUsed = used;
    ret = npParseEmailDomain(buf + totalUsed, bufSize - totalUsed, str + pos, strLen - pos, &len, &used, doCopy);
    if (ret < 0) {
        if (doCopy)
            npMemset(jid, 0, 0x10);
        return ret;
    }
    if (doCopy)
        jid->domain = buf + totalUsed;

    totalUsed += used;
    u32 resPos = pos + len;
    if (resPos < strLen)
        resPos++;
    ret = npParseCString(buf + totalUsed, bufSize - totalUsed, str + resPos, strLen - resPos, &len, &used, doCopy);
    if (ret < 0) {
        if (doCopy)
            npMemset(jid, 0, 0x10);
        return ret;
    }
    if (doCopy)
        jid->resource = buf + totalUsed;

    if (outReqSize)
        *outReqSize = totalUsed + used;
    return 0;
}

/* Subroutine sceNp_0B8BEE48 - Address 0x00002AB8 */
s32 sceNp_0B8BEE48(const SceNpJid *jid, char *buf, u32 bufSize, u32 *outLen)
{
    u32 nodeLen = 0, domainLen = 0, resLen = 0;

    if (!jid || !jid->domain || jid->domain[0] == 0)
        return SCE_NP_UTIL_ERROR_INVALID_JID;

    if (jid->node && jid->node[0] != 0)
        nodeLen = npStrlen(jid->node);
    domainLen = npStrlen(jid->domain);
    if (jid->resource)
        resLen = npStrlen(jid->resource);

    u32 total = (nodeLen ? (nodeLen + 1) : 0) + domainLen + (resLen ? (resLen + 1) : 0) + 1;
    if (outLen)
        *outLen = total;

    if (buf) {
        if (bufSize < total)
            return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
        u32 pos = 0;
        if (nodeLen) {
            npMemcpy(buf, jid->node, nodeLen);
            buf[nodeLen] = '@';
            pos = nodeLen + 1;
        }
        npMemcpy(buf + pos, jid->domain, domainLen);
        pos += domainLen;
        if (resLen) {
            buf[pos++] = '/';
            npMemcpy(buf + pos, jid->resource, resLen);
            pos += resLen;
        }
        buf[pos] = 0;
        if (outLen)
            *outLen = pos + 1;
    }
    return 0;
}

/* Subroutine npParseEmailUser - Address 0x00002C68 */
static s32 npParseEmailUser(char *dst, u32 dstSize, const char *src, u32 srcLen, u32 *outLen, u32 *outUsed, s32 doCopy)
{
    u32 i = 0;
    while (i < srcLen) {
        s8 c = (s8)src[i];
        s32 ct = npGetCtype(c);
        if ((ct & 7) || c == '+' || c == '-' || c == '.' || c == '_') {
            i++;
        } else {
            break;
        }
    }

    if (i != 0 && src[i] == '@') {
        u32 used = i + 1;
        if (doCopy) {
            if (dstSize < used)
                return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
            npMemcpy(dst, src, i);
            dst[i] = 0;
        }
        if (outUsed)
            *outUsed = used;
        if (outLen)
            *outLen = i;
        return 0;
    }

    if (outUsed)
        *outUsed = 1;
    if (doCopy) {
        if (dstSize == 0)
            return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
        dst[0] = 0;
    }
    if (outLen)
        *outLen = 0;
    return 0;
}

/* Subroutine npParseEmailDomain - Address 0x00002DD4 */
static s32 npParseEmailDomain(char *dst, u32 dstSize, const char *src, u32 srcLen, u32 *outLen, u32 *outUsed, s32 doCopy)
{
    u32 i = 0;
    while (i < srcLen) {
        s8 c = (s8)src[i];
        s32 ct = npGetCtype(c);
        if ((ct & 7) || c == '.' || c == '_' || c == '-') {
            i++;
        } else {
            break;
        }
    }

    while (i != 0 && src[i - 1] == '.')
        i--;

    if (i == 0) {
        if (outUsed)
            *outUsed = 1;
        if (doCopy) {
            if (dstSize == 0)
                return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
            dst[0] = 0;
        }
        if (outLen)
            *outLen = 0;
        return 0;
    }

    u32 used = i + 1;
    if (doCopy) {
        if (dstSize < used)
            return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
        npMemcpy(dst, src, i);
        dst[i] = 0;
    }
    if (outUsed)
        *outUsed = used;
    if (outLen)
        *outLen = i;
    return 0;
}

/* Subroutine npParseNpDomain - Address 0x00002F40 */
static s32 npParseNpDomain(const char *domain, const char **out_service, const char **out_region)
{
    if (!(npGetCtype((u8)domain[0]) & 7))
        return SCE_NP_UTIL_ERROR_INVALID_JID;
    if (!(npGetCtype((u8)domain[1]) & 7))
        return SCE_NP_UTIL_ERROR_INVALID_JID;
    if (domain[2] != '.')
        return SCE_NP_UTIL_ERROR_INVALID_JID;
    const char *region = domain + 3;
    if (!(npGetCtype((u8)region[0]) & 7))
        return SCE_NP_UTIL_ERROR_INVALID_JID;
    if (!(npGetCtype((u8)region[1]) & 7))
        return SCE_NP_UTIL_ERROR_INVALID_JID;
    if (region[2] != '.')
        return SCE_NP_UTIL_ERROR_INVALID_JID;

    const char *p = domain + 6;
    if (*p != '.') {
        while (*p != '.') {
            if (*p == 0)
                return SCE_NP_UTIL_ERROR_INVALID_JID;
            p++;
        }
    }
    if (npStrncmp(p + 1, "playstation.net", 16) != 0)
        return SCE_NP_UTIL_ERROR_INVALID_JID;

    *out_service = domain;
    *out_region = region;
    return 0;
}

/* Subroutine npParseCString - Address 0x00003078 */
static s32 npParseCString(char *dst, u32 dstSize, const char *src, u32 srcLen, u32 *outLen, u32 *outUsed, s32 doCopy)
{
    u32 i = 0;
    if (src && srcLen > 0 && src[0] != 0) {
        i = 1;
        while (i < srcLen && src[i] != 0)
            i++;
    }
    if (i == 0) {
        if (outUsed)
            *outUsed = 1;
        if (doCopy) {
            if (dstSize == 0)
                return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
            dst[0] = 0;
        }
        if (outLen)
            *outLen = 0;
        return 0;
    }

    u32 used = i + 1;
    if (doCopy) {
        if (dstSize < used)
            return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
        npMemcpy(dst, src, i);
        dst[i] = 0;
    }
    if (outUsed)
        *outUsed = used;
    if (outLen)
        *outLen = i;
    return 0;
}

/* Subroutine sceNp_C0B3616C - Address 0x00003184 */
s32 sceNp_C0B3616C(u8 *npid, const SceNpJid *jid)
{
    const char *service, *region;
    u32 resLen = 0;

    if ((jid == NULL) | (npid == NULL))
        return SCE_NP_UTIL_ERROR_INVALID_ARGUMENT;
    if (!jid->node || !jid->domain)
        return SCE_NP_UTIL_ERROR_INVALID_JID;

    u32 nodeLen = npStrlen(jid->node);
    if ((u32)(nodeLen - 1) >= 16)
        return SCE_NP_UTIL_ERROR_INVALID_JID;

    s32 ret = npParseNpDomain(jid->domain, &service, &region);
    if (ret < 0)
        return ret;

    if (jid->resource) {
        resLen = npStrlen(jid->resource);
        if (resLen >= 5)
            return SCE_NP_UTIL_ERROR_INVALID_JID;
    }

    npMemset(npid, 0, 0x24);
    npMemcpy(npid, jid->node, nodeLen);
    npid[0x14] = (u8)service[0];
    npid[0x15] = (u8)service[1];
    npid[0x16] = (u8)region[0];
    npid[0x17] = (u8)region[1];
    if (resLen != 0)
        npMemcpy(npid + 0x18, jid->resource, resLen);
    npid[0x1c] = 1;
    return 0;
}

/* Subroutine sceNp_B2BFADB2 - Address 0x000032D0 */
s32 sceNp_B2BFADB2(SceNpJid *jid, const u8 *npid, char *buf, u32 bufSize, u32 *outReqSize)
{
    char env[16];
    s32 doCopy = 1;

    if (!npid)
        return SCE_NP_UTIL_ERROR_INVALID_ARGUMENT;
    if (npid[0x1c] != 1)
        return SCE_NP_UTIL_ERROR_INVALID_NPID;

    if (jid && buf) {
        npMemset(jid, 0, 0x10);
    } else {
        doCopy = 0;
        if (!outReqSize)
            return SCE_NP_UTIL_ERROR_INVALID_ARGUMENT;
    }

    u32 idLen = npStrlen((const char *)npid);
    if (idLen == 0)
        return SCE_NP_UTIL_ERROR_INVALID_NPID;
    if (!(npGetCtype(npid[0x14]) & 7) || !(npGetCtype(npid[0x15]) & 7) ||
        !(npGetCtype(npid[0x16]) & 7) || !(npGetCtype(npid[0x17]) & 7))
        return SCE_NP_UTIL_ERROR_INVALID_NPID;

    s32 ret = sceNpCore_52440ABF(env);
    if (ret < 0)
        return ret;

    u32 resLen = 0;
    while (resLen < 4 && npid[0x18 + resLen] != 0)
        resLen++;

    u32 envLen = npStrlen(env);
    u32 reqSize = idLen + envLen + resLen + 0x19;
    if (outReqSize)
        *outReqSize = reqSize;

    if (!doCopy)
        return 0;
    if (bufSize < reqSize)
        return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;

    jid->node = buf;
    npMemcpy(buf, npid, idLen);
    buf[idLen] = 0;
    jid->domain = buf + idLen + 1;
    buf[idLen + 1] = npid[0x14];
    buf[idLen + 2] = npid[0x15];
    buf[idLen + 3] = '.';
    buf[idLen + 4] = npid[0x16];
    buf[idLen + 5] = npid[0x17];
    buf[idLen + 6] = '.';
    npMemcpy(buf + idLen + 7, env, envLen);
    buf[idLen + 7 + envLen] = '.';
    npMemcpy(buf + idLen + 8 + envLen, "playstation.net", 15);
    buf[idLen + 23 + envLen] = 0;

    char *resPtr = buf + idLen + 24 + envLen;
    jid->resource = resPtr;
    if (resLen != 0) {
        npMemcpy(resPtr, npid + 0x18, resLen);
        resPtr += resLen;
    }
    *resPtr = 0;
    if (outReqSize)
        *outReqSize = idLen + 10; /* sic */
    return 0;
}

/* Subroutine sceNp_E41288E7 - Address 0x00003568 */
s32 sceNp_E41288E7(char *dst, u32 dstSize, const char *src, u32 srcSize, u32 *outWritten)
{
    s32 doWrite = 1;
    u32 count = 0;

    if (!src || !srcSize)
        return SCE_NP_UTIL_ERROR_INVALID_ARGUMENT;
    if (!dst) {
        if (!outWritten)
            return SCE_NP_UTIL_ERROR_INVALID_ARGUMENT;
        doWrite = 0;
    }

    const u8 *p = (const u8 *)src;
    const u8 *end = p + srcSize;
    while (p < end) {
        u8 c = *p;
        if ((s8)c >= 0) {
            if (g_xmlCharTable[c] != 0)
                return SCE_NP_UTIL_ERROR_INVALID_CHARACTER;
            if (c == '<') {
                count += 4;
                if (doWrite && dstSize < count)
                    return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
                if (doWrite) {
                    dst[0] = '&'; dst[1] = 'l'; dst[2] = 't'; dst[3] = ';';
                    dst += 4;
                }
                p++;
            } else if (c == '>') {
                count += 4;
                if (doWrite && dstSize < count)
                    return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
                if (doWrite) {
                    dst[0] = '&'; dst[1] = 'g'; dst[2] = 't'; dst[3] = ';';
                    dst += 4;
                }
                p++;
            } else if (c == '&') {
                count += 5;
                if (doWrite && dstSize < count)
                    return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
                if (doWrite) {
                    dst[0] = '&'; dst[1] = 'a'; dst[2] = 'm'; dst[3] = 'p'; dst[4] = ';';
                    dst += 5;
                }
                p++;
            } else if (c == '\'') {
                count += 6;
                if (doWrite && dstSize < count)
                    return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
                if (doWrite) {
                    dst[0] = '&'; dst[1] = 'a'; dst[2] = 'p'; dst[3] = 'o'; dst[4] = 's'; dst[5] = ';';
                    dst += 6;
                }
                p++;
            } else if (c == '"') {
                count += 6;
                if (doWrite && dstSize < count)
                    return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
                if (doWrite) {
                    dst[0] = '&'; dst[1] = 'q'; dst[2] = 'u'; dst[3] = 'o'; dst[4] = 't'; dst[5] = ';';
                    dst += 6;
                }
                p++;
            } else {
                count++;
                if (doWrite && dstSize < count)
                    return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
                if (doWrite)
                    *dst++ = (char)c;
                p++;
            }
        } else {
            if ((c & 0xe0) == 0xc0 && c >= 0xc2 && (p[1] & 0xc0) == 0x80) {
                count += 2;
                if (doWrite && dstSize < count)
                    return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
                if (doWrite) {
                    *dst++ = (char)p[0];
                    *dst++ = (char)p[1];
                }
                p += 2;
            } else if ((c & 0xf0) == 0xe0 && (p[1] & 0xc0) == 0x80 && (p[2] & 0xc0) == 0x80) {
                count += 3;
                if (doWrite && dstSize < count)
                    return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
                if (doWrite) {
                    *dst++ = (char)p[0];
                    *dst++ = (char)p[1];
                    *dst++ = (char)p[2];
                }
                p += 3;
            } else if ((c & 0xf8) == 0xf0 && (p[1] & 0xc0) == 0x80 && (p[2] & 0xc0) == 0x80 && (p[3] & 0xc0) == 0x80) {
                count += 4;
                if (doWrite && dstSize < count)
                    return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
                if (doWrite) {
                    *dst++ = (char)p[0];
                    *dst++ = (char)p[1];
                    *dst++ = (char)p[2];
                    *dst++ = (char)p[3];
                }
                p += 4;
            } else {
                return SCE_NP_UTIL_ERROR_INVALID_CHARACTER;
            }
        }
    }

    count++;
    if (doWrite && dstSize < count)
        return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
    if (doWrite)
        *dst = 0;
    if (outWritten)
        *outWritten = count;
    return 0;
}

/* Subroutine sceNp_C250A650 - Address 0x00003978 */
s32 sceNp_C250A650(char *dst, u32 dstSize, const char *src, u32 srcSize, u32 *outWritten)
{
    s32 doWrite = 1;
    u32 count = 0;

    if (!src || !srcSize)
        return SCE_NP_UTIL_ERROR_INVALID_ARGUMENT;
    if (!dst) {
        if (!outWritten)
            return SCE_NP_UTIL_ERROR_INVALID_ARGUMENT;
        doWrite = 0;
    }

    const u8 *p = (const u8 *)src;
    const u8 *end = p + srcSize;
    while (p < end) {
        count++;
        if (doWrite && dstSize < count)
            return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
        u8 c = *p;
        if (c == '&') {
            if (p[1] == 'l' && p[2] == 't' && p[3] == ';') {
                if (doWrite)
                    *dst++ = '<';
                p += 4;
                continue;
            }
            if (p[1] == 'g' && p[2] == 't' && p[3] == ';') {
                if (doWrite)
                    *dst++ = '>';
                p += 4;
                continue;
            }
            if (p[1] == 'a' && p[2] == 'm' && p[3] == 'p' && p[4] == ';') {
                if (doWrite)
                    *dst++ = '&';
                p += 5;
                continue;
            }
            if (p[1] == 'a' && p[2] == 'p' && p[3] == 'o' && p[4] == 's' && p[5] == ';') {
                if (doWrite)
                    *dst++ = '\'';
                p += 6;
                continue;
            }
            if (p[1] == 'q' && p[2] == 'u' && p[3] == 'o' && p[4] == 't' && p[5] == ';') {
                if (doWrite)
                    *dst++ = '"';
                p += 6;
                continue;
            }
        }
        if (doWrite)
            *dst++ = (char)c;
        p++;
    }

    count++;
    if (doWrite && dstSize < count)
        return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
    if (doWrite)
        *dst = 0;
    if (outWritten)
        *outWritten = count;
    return 0;
}

/* Subroutine sceNp_4556A257 - Address 0x00003C10 */
s32 sceNp_4556A257(char *dst, u32 dstSize, const char *src, u32 srcSize, u32 *outWritten, u32 *outRead)
{
    char tmp[16];
    s32 doWrite = 1;
    u32 written = 0, readLen = 0;
    s32 tooShort = 0;

    if (!src || !srcSize)
        return SCE_NP_UTIL_ERROR_INVALID_ARGUMENT;
    if (!dst) {
        doWrite = 0;
        if (!outWritten)
            return SCE_NP_UTIL_ERROR_INVALID_ARGUMENT;
    }

    u8 c = (u8)src[0];
    if ((s8)c >= 0) {
        written = 1;
        readLen = 1;
        if (c == '&') {
            if (srcSize < 4) {
                readLen = 4;
                tooShort = 1;
            } else if ((u8)src[1] == 'l' && (u8)src[2] == 't' && (u8)src[3] == ';') {
                readLen = 4;
            } else if ((u8)src[1] == 'g' && (u8)src[2] == 't' && (u8)src[3] == ';') {
                readLen = 4;
            } else if (srcSize < 5) {
                readLen = 5;
                tooShort = 1;
            } else if ((u8)src[1] == 'a' && (u8)src[2] == 'm' && (u8)src[3] == 'p' && (u8)src[4] == ';') {
                readLen = 5;
            } else if (srcSize < 6) {
                readLen = 6;
                tooShort = 1;
            } else if ((u8)src[1] == 'a' && (u8)src[2] == 'p' && (u8)src[3] == 'o' && (u8)src[4] == 's' && (u8)src[5] == ';') {
                readLen = 6;
            } else if ((u8)src[1] == 'q' && (u8)src[2] == 'u' && (u8)src[3] == 'o' && (u8)src[4] == 't' && (u8)src[5] == ';') {
                readLen = 6;
            }
        }
    } else {
        s32 matched = 0;
        if ((c & 0xe0) == 0xc0 && c >= 0xc2) {
            if (srcSize < 2) {
                readLen = 2;
                tooShort = 1;
                matched = 1;
            } else if ((src[1] & 0xc0) == 0x80) {
                written = 2;
                readLen = 2;
                matched = 1;
            }
        }
        if (!matched && (c & 0xf0) == 0xe0) {
            if (srcSize < 3) {
                readLen = 3;
                tooShort = 1;
                matched = 1;
            } else if ((src[1] & 0xc0) == 0x80 && (src[2] & 0xc0) == 0x80) {
                written = 3;
                readLen = 3;
                matched = 1;
            }
        }
        if (!matched && (c & 0xf8) == 0xf0) {
            matched = 1;
            if (srcSize < 4) {
                readLen = 4;
                tooShort = 1;
            } else if ((src[1] & 0xc0) == 0x80 && (src[2] & 0xc0) == 0x80 && (src[3] & 0xc0) == 0x80) {
                written = 4;
                readLen = 4;
            }
        }
        if (!matched) {
            written = 1;
            readLen = 1;
        }
    }

    if (tooShort || (doWrite && dstSize < written)) {
        if (outWritten)
            *outWritten = written;
        if (outRead)
            *outRead = readLen;
        return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
    }
    s32 ret = sceNp_C250A650(tmp, 7, src, srcSize, NULL);
    if (ret < 0)
        return ret;
    if (doWrite)
        npMemcpy(dst, tmp, written);
    if (outWritten)
        *outWritten = written;
    if (outRead)
        *outRead = readLen;
    return ret;
}

/* Writes value in the given base, without a terminator, if it has at most maxDigits digits. */
static inline void npPutNumber(char *dst, u32 value, u32 maxDigits, u32 base)
{
    u32 digits = 0;
    u32 tmp = value;

    do {
        digits++;
        tmp /= base;
    } while (tmp != 0);
    if (dst != NULL && digits <= maxDigits) {
        while (digits != 0) {
            digits--;
            dst[digits] = '0' + value % base;
            value /= base;
        }
    }
}

/* Subroutine sceNp_E90DFBC4 - Address 0x00003FD4 */
s32 sceNp_E90DFBC4(const u8 *commId, char *str, u32 strSize)
{
    if (!commId || !str)
        return SCE_NP_UTIL_ERROR_INVALID_ARGUMENT;
    if (strSize != 13)
        return SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL;
    if (commId[10] >= 100)
        return SCE_NP_UTIL_ERROR_INVALID_COMMUNICATION_ID;

    npMemcpy(str, commId, 9);
    str[9] = '_';
    if (commId[10] < 10) {
        str[10] = '0';
        npPutNumber(str + 11, commId[10], 1, 10);
    } else {
        npPutNumber(str + 10, commId[10], 2, 10);
    }
    str[12] = 0;
    return 0;
}

/* Subroutine sceNp_64F72B22 - Address 0x000041AC */
s32 sceNp_64F72B22(u8 *commId, const char *str)
{
    if (!str)
        return SCE_NP_UTIL_ERROR_INVALID_ARGUMENT;
    if ((u32)npStrlen(str) >= 13)
        return SCE_NP_UTIL_ERROR_INVALID_COMMUNICATION_ID;
    if (str[9] != '_')
        return SCE_NP_UTIL_ERROR_INVALID_COMMUNICATION_ID;

    npMemset(commId, 0, 12);
    npMemcpy(commId, str, 9);
    commId[10] = (u8)npStrtol(str + 10, NULL, 10);
    return 0;
}

/* Subroutine sceNp_2D8E93D2 - Address 0x00004254 */
s32 sceNp_2D8E93D2(const u8 *idA, const u8 *idB, s32 *order)
{
    if ((idA == NULL) | (idB == NULL))
        return SCE_NP_UTIL_ERROR_INVALID_ARGUMENT;
    if (idA[0x1c] != 1 || idB[0x1c] != 1)
        return SCE_NP_UTIL_ERROR_INVALID_NPID;

    s32 cmp = npStrncmp((const char *)idA, (const char *)idB, 16);
    if (cmp < 0) {
        *order = -1;
        return 0;
    }
    if (cmp > 0) {
        *order = 1;
        return 0;
    }

    cmp = npMemcmp(idA + 0x14, idB + 0x14, 4);
    if (cmp < 0) {
        *order = -1;
        return 0;
    }
    if (cmp > 0) {
        *order = 1;
        return 0;
    }

    if (idA[0x18] == 0) {
        if (idB[0x18] == 0) {
            *order = 0;
            return 0;
        }
        cmp = npMemcmp("ps3", idB + 0x18, 4);
    } else if (idB[0x18] == 0) {
        cmp = npMemcmp(idA + 0x18, "ps3", 4);
    } else {
        cmp = npMemcmp(idA + 0x18, idB + 0x18, 4);
    }
    if (cmp < 0) {
        *order = -1;
    } else if (cmp > 0) {
        *order = 1;
    } else {
        *order = 0;
    }
    return 0;
}

/* Subroutine sceNp_9A264EF2 - Address 0x0000437C */
s32 sceNp_9A264EF2(const u8 *idA, const u8 *idB)
{
    if ((idA == NULL) | (idB == NULL))
        return SCE_NP_UTIL_ERROR_INVALID_ARGUMENT;
    if (idA[0x1c] != 1 || idB[0x1c] != 1)
        return SCE_NP_UTIL_ERROR_INVALID_NPID;

    if (npStrncmp((const char *)idA, (const char *)idB, 16) != 0)
        return SCE_NP_UTIL_ERROR_NPID_MISMATCH;
    if (npMemcmp(idA + 0x14, idB + 0x14, 4) != 0)
        return SCE_NP_UTIL_ERROR_NPID_MISMATCH;
    if (npMemcmp(idA + 0x18, idB + 0x18, 4) == 0)
        return 0;

    if (idA[0x18] == 0) {
        if (npMemcmp("ps3", idB + 0x18, 4) == 0)
            return 0;
    }
    if (idB[0x18] == 0) {
        if (npMemcmp(idA + 0x18, "ps3", 4) == 0)
            return 0;
    }
    return SCE_NP_UTIL_ERROR_NPID_MISMATCH;
}

/* Subroutine sceNp_857B47D3 - Address 0x000044A0 */
s32 sceNp_857B47D3(void)
{
    if (_sceKernelCheckThreadStack() < 0x7F0)
        return SCE_NP_ERROR_STACK_OVERFLOW;

    s32 ret = sceNpCore_57E15796();
    if (ret < 0)
        return ret;

    npRngSeed(sceKernelGetSystemTimeLow());

    if (npReadRegU32("/TOOL/CONFIG", "np_debug", &g_npDebug) < 0)
        g_npDebug = 0;
    if (npReadRegU32("/CONFIG/NP", "nav_only", &g_navOnly) < 0)
        g_navOnly = 0;

    ret = npResidentInit();
    if (ret < 0) {
        npResidentTerm();
        return ret;
    }
    g_isInit = 1;
    return 0;
}

/* Subroutine sceNp_37E1E274 - Address 0x00004580 */
s32 sceNp_37E1E274(void)
{
    s32 ret = _sceKernelCheckThreadStack();
    if (ret >= 0x7f0 && g_isInit != 0) {
        ret = npResidentTerm();
        g_isInit = 0;
    }
    return ret;
}

/* Subroutine sceNp_B4063F7A - Address 0x000045CC */
s32 sceNp_B4063F7A(char *version)
{
    if (!version)
        return SCE_NP_ERROR_INVALID_ARGUMENT;
    npMemset(version, 0, 8);
    npSprintf(version, "%02d.%02d", 6, 60);
    return 0;
}

/* Subroutine sceNp_2E4769C3 - Address 0x00004624 */
s32 sceNp_2E4769C3(void)
{
    return g_npDebug;
}

/* Subroutine sceNp_E24DA399 - Address 0x00004630 */
s32 sceNp_E24DA399(void)
{
    return g_navOnly;
}

/* Subroutine npReadRegU32 - Address 0x0000463C */
static s32 npReadRegU32(const char *cat, const char *key, u32 *outVal)
{
    struct RegParam regParam;
    u32 h, hd, hk;
    u32 type;
    SceSize size;

    npMemset(&regParam, 0, sizeof(regParam));
    regParam.regtype = 1;
    regParam.unk2 = 1;
    regParam.unk3 = 1;

    s32 ret = sceRegOpenRegistry(&regParam, 2, &h);
    if (ret != 0)
        return ret;

    ret = sceRegOpenCategory(h, cat, 2, &hd);
    if (ret != 0) {
        sceRegCloseRegistry(h);
        return ret;
    }

    ret = sceRegGetKeyInfo(hd, key, &hk, &type, &size);
    if (ret != 0) {
        sceRegCloseCategory(hd);
        sceRegCloseRegistry(h);
        return ret;
    }
    if (type != 2) {
        sceRegCloseCategory(hd);
        sceRegCloseRegistry(h);
        return SCE_NP_ERROR_REGISTRY_TYPE;
    }
    if (size != 4) {
        sceRegCloseCategory(hd);
        sceRegCloseRegistry(h);
        return SCE_NP_ERROR_REGISTRY_SIZE;
    }

    ret = sceRegGetKeyValue(hd, hk, outVal, 4);
    if (ret != 0) {
        sceRegCloseCategory(hd);
        sceRegCloseRegistry(h);
        return ret;
    }
    sceRegCloseCategory(hd);
    sceRegCloseRegistry(h);
    return 0;
}
