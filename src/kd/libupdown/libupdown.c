/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * The system software update download library: fetches the update list of the server region, picks the line
 * matching this PSP and downloads the update image from one of its URLs.
 */

#include <common_imp.h>
#include <libupdown.h>
#include <net/lib_http.h>
#include <net/lib_parse_http.h>
#include <net/pspnet.h>
#include <threadman_kernel.h>
#include <usersystemlib_kernel.h>

#include "libupdown_int.h"

SCE_MODULE_INFO("SceUpdateDL_Library", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 1);
SCE_SDK_VERSION(SDK_VERSION);

u8 g_dest = 1; // 0x3490
u32 g_version = 2; // 0x3494
u32 g_systemVersion = 0x01000300; // 0x3498
vs32 g_apctlHandlerId = -1; // 0x349C
s32 g_ignoreCompat; // 0x34A0
s32 g_templateId; // 0x34A4
s8 g_region; // 0x34A8
s32 g_aborted; // 0x34AC
s32 g_listConnectionId; // 0x34B0
s32 g_listRequestId; // 0x34B4
vs32 g_connectionId; // 0x34B8
vs32 g_requestId; // 0x34BC
s32 g_apctlError; // 0x34C0
s32 g_apctlErrorDetail; // 0x34C4
UpdateDlUrl *g_urls; // 0x34C8
UpdateDlUrl *g_curUrl; // 0x34CC
char *g_customListUrl; // 0x34D0
char *g_listUrl; // 0x34D4
char g_listUrlBuf[96]; // 0x34D8
UpdateDlRandom g_random; // 0x3538
u32 g_order[10]; // 0x3EFC
s32 g_initialized; // 0x3F24
s32 g_connected; // 0x3F28
UpdateDlMemory g_memory; // 0x3F2C
s32 g_allocCount; // 0x3F3C

static u32 updateDlRandom(UpdateDlRandom *rnd);
static s32 updateDlParseList(char *buf, SceSize size, UpdateDlUrl **urls, s32 *error);
static void updateDlFreeKeyValues(UpdateDlKeyValue *kv);
static void updateDlFreeUrls(UpdateDlUrl *url);
static u32 updateDlStrtoul(const char *str, u32 base);
static s32 updateDlParseLine(const char *line, SceSize len, UpdateDlUrl **urls, s32 *compatible);
static s32 updateDlCheckDest(const char *line, SceSize len, u8 dest);
static SceSize updateDlSkipComments(const char *buf, SceSize size);
static SceSize updateDlSkipLine(const char *buf, SceSize size);
static s32 updateDlSetDest(u8 dest);
static s32 updateDlGetDest(u8 *dest);
static s32 updateDlSetVersion(u32 version);
static s32 updateDlSetIgnoreCompat(s32 ignore);
static s32 updateDlSetSystemVersion(const char *version);
static s32 updateDlSplitLine(const char *line, SceSize len, UpdateDlKeyValue **out);
static s32 updateDlReadFields(UpdateDlKeyValue *kv, UpdateDlList *list, s32 *compatible);
static s32 updateDlBuildUrlList(UpdateDlUrl **urls, UpdateDlList *list);
static s32 updateDlParseSystemVersion(const char *str, u32 *version);
static s32 updateDlParseVersionRange(const char *str, u32 *max, u32 *min);
static s32 updateDlParseSystemVersionRange(const char *str, u32 *max, u32 *min);
static void updateDlAddApctlHandler(void);
static s32 updateDlSetListUrl(const char *url);
static void updateDlCleanupHttp(void);
static s32 updateDlDownloadList(s32 *error);
static s32 updateDlConnectCdn(u32 *size, s32 *error);
static s32 updateDlReadImage(void *data, SceSize size, s32 *error);
static s32 updateDlAbortRequest(void);
static s32 updateDlCheckApctlInfo13(void);
static void updateDlDelApctlHandler(void);
static s32 updateDlSetRegion(u8 region, s32 arg1);
static void updateDlBuildListUrl(void);
static s32 updateDlRequestList(u64 *size, s32 *error);
static s32 updateDlGetSizeByRange(u64 *size);
static void updateDlApctlHandler(s32 oldState, s32 newState, s32 event, s32 error, void *arg);
static s32 updateDlParseContentRange(s32 requestId, u64 *size);
static u32 *updateDlShuffle(u32 count);
static void updateDlInitState(u32 seed);
static void *updateDlAlloc(SceSize size);
static void updateDlFree(void *ptr);
static u32 updateDlGetSeed(void);
static s32 updateDlRandomInit(UpdateDlRandom *rnd, u32 seed);

/* Subroutine updateDlRandom - Address 0x00000000 */
static u32 updateDlRandom(UpdateDlRandom *rnd)
{
    u32 index = rnd->index;
    u32 *cur = &rnd->state[index];
    u32 y = *cur;
    u32 next;
    u32 ret;
    u32 mix;
    u32 *other;

    if (index < 623) {
        next = cur[1];
        rnd->index = index + 1;
    } else {
        next = rnd->state[0];
        rnd->index = 0;
    }

    ret = y ^ (y >> 11);
    ret ^= (ret << 7) & 0x9D2C5680;
    ret ^= (ret << 15) & 0xEFC60000;

    mix = ((y & 0x80000000) | (next & 0x7FFFFFFF)) >> 1;
    other = cur - 227;
    if (index < 227)
        other = cur + 397;
    if (next & 1)
        mix ^= 0x9908B0DF;
    *cur = mix ^ *other;

    return ret ^ (ret >> 18);
}

/* Subroutine updateDlParseList - Address 0x000000C0 */
static s32 updateDlParseList(char *buf, SceSize size, UpdateDlUrl **urls, s32 *error)
{
    s32 compatible = 0;
    s32 parsed = 0;
    s32 done = 0;
    s32 ret = 0;
    SceSize off = 0;

    *urls = NULL;

    while (off < size && done != 1) {
        off += updateDlSkipComments(buf + off, size - off);
        ret = updateDlCheckDest(buf + off, size - off, g_dest);
        if (ret == 1) {
            ret = updateDlParseLine(buf + off, size - off, urls, &compatible);
            parsed = 1;
            if (ret == 0)
                done = 1;
            else if (ret == (s32)SCE_UPDATEDL_ERROR_NO_UPDATE)
                return ret;

            if (compatible == 1 && !g_ignoreCompat)
                return SCE_UPDATEDL_ERROR_NO_UPDATE;
        }
        off += updateDlSkipLine(buf + off, size - off);
    }

    if (parsed != 1) {
        *error = 0x20000006; /* error detail: no line for this destination */
        ret = SCE_UPDATEDL_ERROR_HTTP;
    } else if (done != parsed) {
        *error = 0x20000005; /* error detail: no line could be parsed */
        ret = SCE_UPDATEDL_ERROR_HTTP;
    }

    return ret;
}

/* Subroutine updateDlFreeKeyValues - Address 0x00000268 */
static void updateDlFreeKeyValues(UpdateDlKeyValue *kv)
{
    while (kv != NULL) {
        UpdateDlKeyValue *next;

        if (kv->key != NULL) {
            updateDlFree(kv->key);
            kv->key = NULL;
        }
        if (kv->value != NULL) {
            updateDlFree(kv->value);
            kv->value = NULL;
        }
        next = kv->next;
        kv->next = NULL;
        updateDlFree(kv);
        kv = next;
    }
}

/* Subroutine updateDlFreeUrls - Address 0x000002E8 */
static void updateDlFreeUrls(UpdateDlUrl *url)
{
    while (url != NULL) {
        UpdateDlUrl *next;

        if (url->url != NULL) {
            updateDlFree(url->url);
            url->url = NULL;
        }
        next = url->next;
        url->next = NULL;
        updateDlFree(url);
        url = next;
    }
}

/* Subroutine updateDlStrtoul - Address 0x0000034C */
static u32 updateDlStrtoul(const char *str, u32 base)
{
    u32 value = 0;

    if (str != NULL) {
        char c = *str;

        if (base - 2 > 34)
            base = 10;

        if (c == '0') {
            c = *++str;
            if (c == 'X' || c == 'x') {
                c = *++str;
                base = 16;
            }
        }

        for (;;) {
            u32 digit;

            if (sceNetLook_ctype_table(c) & 4)
                digit = c - '0';
            else if (sceNetLook_ctype_table(c) & 3)
                digit = sceNetTolower(c) - 'a' + 10;
            else
                digit = 9999999;
            str++;
            if (digit >= base)
                break;
            value = value * base + digit;
            c = *str;
        }
    }

    return value;
}

/* Subroutine updateDlParseLine - Address 0x00000458 */
static s32 updateDlParseLine(const char *line, SceSize len, UpdateDlUrl **urls, s32 *compatible)
{
    UpdateDlList list;
    UpdateDlKeyValue *kv = NULL;
    s32 ret;

    sceKernelMemset(&list, 0, sizeof(list));

    ret = updateDlSplitLine(line, len, &kv);
    if (ret >= 0) {
        ret = updateDlReadFields(kv, &list, compatible);
        if (ret >= 0)
            ret = updateDlBuildUrlList(urls, &list);
        updateDlFreeKeyValues(kv);
    }

    return ret;
}

/* Subroutine updateDlCheckDest - Address 0x00000500 */
static s32 updateDlCheckDest(const char *line, SceSize len, u8 dest)
{
    char head[sceNetStrlen("Dest=XX;") + 1];
    char expected[sceNetStrlen("Dest=XX;") + 1];
    char hex[sceNetStrlen("XX") + 1];
    s32 ret = 0;

    if (len >= sceNetStrlen("Dest=XX;") && line[0] != '#') {
        u32 digit = dest >> 4;

        hex[0] = (digit < 10) ? digit + '0' : digit + 'a' - 10;
        digit = dest & 0xF;
        hex[1] = (digit < 10) ? digit + '0' : digit + 'a' - 10;
        hex[2] = '\0';

        sceNetStrcpy(expected, "Dest=");
        sceNetStrcat(expected, hex);
        sceNetStrcat(expected, ";");

        sceKernelMemcpy(head, line, sceNetStrlen("Dest=XX;"));
        head[sceNetStrlen("Dest=XX;")] = '\0';

        ret = 1;
        if (sceNetStrcasecmp(head, expected) != 0)
            ret = 0;
    }

    return ret;
}

/* Subroutine updateDlSkipComments - Address 0x00000698 */
static SceSize updateDlSkipComments(const char *buf, SceSize size)
{
    SceSize off = 0;

    while (off < size && buf[off] == '#')
        off += updateDlSkipLine(buf + off, size - off);

    return off;
}

/* Subroutine updateDlSkipLine - Address 0x00000710 */
static SceSize updateDlSkipLine(const char *buf, SceSize size)
{
    SceSize off = 0;

    /* The original reads buf[off] before testing off against size. */
    while (buf[off] != '\n' && off < size)
        off++;

    if (off != size)
        off++;

    return off;
}

/* Subroutine updateDlSetDest - Address 0x00000768 */
static s32 updateDlSetDest(u8 dest)
{
    g_dest = dest;
    return 0;
}

/* Subroutine updateDlGetDest - Address 0x0000077C */
static s32 updateDlGetDest(u8 *dest)
{
    *dest = g_dest;
    return 0;
}

/* Subroutine updateDlSetVersion - Address 0x00000790 */
static s32 updateDlSetVersion(u32 version)
{
    g_version = version;
    return 0;
}

/* Subroutine updateDlSetIgnoreCompat - Address 0x000007A0 */
static s32 updateDlSetIgnoreCompat(s32 ignore)
{
    g_ignoreCompat = ignore;
    return 0;
}

/* Subroutine updateDlSetSystemVersion - Address 0x000007B0 */
static s32 updateDlSetSystemVersion(const char *version)
{
    updateDlParseSystemVersion(version, &g_systemVersion);
    return 0;
}

/* Subroutine updateDlSplitLine - Address 0x000007D4 */
static s32 updateDlSplitLine(const char *line, SceSize len, UpdateDlKeyValue **out)
{
    UpdateDlKeyValue *head = NULL;
    UpdateDlKeyValue *prev = NULL;
    SceSize off = 0;
    s32 first = 1;
    s32 ret;

    while (off < len && line[off] != '\r' && line[off] != '\n') {
        UpdateDlKeyValue *kv;
        SceSize keyLen = 0;
        SceSize valueLen = 0;

        kv = updateDlAlloc(sizeof(*kv));
        if (kv == NULL) {
            ret = SCE_UPDATEDL_ERROR_NO_MEMORY;
            goto error;
        }
        sceKernelMemset(kv, 0, sizeof(*kv));
        if (first == 1) {
            head = kv;
            first = 0;
        } else {
            prev->next = kv;
        }

        while (line[off + keyLen] != '=') {
            if (line[off + keyLen] == '\n') {
                ret = -1;
                goto error;
            }
            keyLen++;
        }
        kv->key = updateDlAlloc(keyLen + 1);
        if (kv->key == NULL) {
            ret = SCE_UPDATEDL_ERROR_NO_MEMORY;
            goto error;
        }
        sceKernelMemcpy(kv->key, line + off, keyLen);
        kv->key[keyLen] = '\0';
        off += keyLen + 1;

        while (line[off + valueLen] != ';' && line[off + valueLen] != '\n')
            valueLen++;
        kv->value = updateDlAlloc(valueLen + 1);
        if (kv->value == NULL) {
            ret = SCE_UPDATEDL_ERROR_NO_MEMORY;
            goto error;
        }
        sceKernelMemcpy(kv->value, line + off, valueLen);
        kv->value[valueLen] = '\0';
        off += valueLen;
        if (line[off] == ';')
            off++;

        prev = kv;
    }

    *out = head;
    return 0;

error:
    if (head != NULL)
        updateDlFreeKeyValues(head);
    return ret;
}

/* Subroutine updateDlReadFields - Address 0x00000A14 */
static s32 updateDlReadFields(UpdateDlKeyValue *kv, UpdateDlList *list, s32 *compatible)
{
    u32 max = 0;
    u32 min = 0;
    s32 seenDest = 0;
    s32 seenImageVersion = 0;
    s32 seenCdn = 0;
    s32 seenRetry = 0;
    s32 seenTimeout = 0;
    s32 seenCdnTimeout = 0;
    s32 seenSystemCompat = 0;
    s32 seenCompat = 0;
    s32 retry = 0;
    u32 timeout = 0;
    u32 imageVersion = 0;
    u32 cdnTimeout = 0;
    s32 numUris = 0;
    s32 ret = 0;

    while (kv != NULL) {
        if (sceNetStrcasecmp(kv->key, "Dest") == 0) {
            if (seenDest == 1)
                return -1;
            seenDest = 1;
        } else if (sceNetStrcasecmp(kv->key, "ImageVersion") == 0) {
            if (seenImageVersion == 1)
                return -1;
            imageVersion = updateDlStrtoul(kv->value, 16);
            seenImageVersion = 1;
        } else if (sceNetStrcasecmp(kv->key, "URI") == 0) {
            if (numUris >= 10)
                return -1;
            list->uris[numUris++] = kv->value;
        } else if (sceNetStrcasecmp(kv->key, "CDN") == 0) {
            if (seenCdn == 1)
                return -1;
            seenCdn = 1;
            list->cdn = kv->value;
        } else if (sceNetStrcasecmp(kv->key, "Retry") == 0) {
            if (seenRetry == 1)
                return -1;
            seenRetry = 1;
            retry = updateDlStrtoul(kv->value, 10);
        } else if (sceNetStrcasecmp(kv->key, "Timeout") == 0) {
            if (seenTimeout == 1)
                return -1;
            seenTimeout = 1;
            timeout = updateDlStrtoul(kv->value, 10);
        } else if (sceNetStrcasecmp(kv->key, "CDN_Timeout") == 0) {
            if (seenCdnTimeout == 1)
                return -1;
            seenCdnTimeout = 1;
            cdnTimeout = updateDlStrtoul(kv->value, 10);
        } else if (sceNetStrcasecmp(kv->key, "CompatibleVersion") == 0) {
            if (seenSystemCompat || seenCompat)
                return -1;
            ret = updateDlParseVersionRange(kv->value, &max, &min);
            seenCompat = 1;
            if (ret < 0)
                return ret;
        } else if (sceNetStrcasecmp(kv->key, "CompatibleSystemSoftwareVersion") == 0) {
            if (seenSystemCompat || seenCompat)
                return -1;
            ret = updateDlParseSystemVersionRange(kv->value, &max, &min);
            seenSystemCompat = 1;
            if (ret < 0)
                return ret;
        } else {
            return -1;
        }
        kv = kv->next;
    }

    if (seenCompat == 1) {
        if (max >= g_version && g_version >= min)
            *compatible = seenCompat;
    }
    if (seenSystemCompat == 1) {
        if (max >= g_systemVersion && g_systemVersion >= min)
            *compatible = seenSystemCompat;
    }

    if (!seenDest || !seenImageVersion)
        return -1;
    if (numUris < retry)
        return -1;
    if (numUris == 0 && !seenCdn)
        return -1;

    list->numUris = numUris;
    list->retry = retry;
    list->timeout = timeout;
    list->cdnTimeout = cdnTimeout;
    list->imageVersion = imageVersion;
    if (imageVersion <= g_version)
        ret = SCE_UPDATEDL_ERROR_NO_UPDATE;

    return ret;
}

/* Subroutine updateDlBuildUrlList - Address 0x00000DC8 */
static s32 updateDlBuildUrlList(UpdateDlUrl **urls, UpdateDlList *list)
{
    UpdateDlUrl *head = NULL;
    UpdateDlUrl *prev = NULL;
    UpdateDlUrl *url = NULL;
    s32 first = 1;
    s32 ret = SCE_UPDATEDL_ERROR_NOT_FOUND;
    u32 *order;
    u32 i;

    order = updateDlShuffle(list->numUris);
    if (order == NULL)
        return ret;

    for (i = 0; i < list->retry; i++) {
        char *uri;

        url = updateDlAlloc(sizeof(*url));
        if (url == NULL) {
            ret = SCE_UPDATEDL_ERROR_NO_MEMORY;
            goto error;
        }
        sceKernelMemset(url, 0, sizeof(*url));
        if (first == 1) {
            head = url;
            first = 0;
        } else {
            prev->next = url;
        }
        prev = url;

        uri = list->uris[order[i]];
        url->url = updateDlAlloc(sceNetStrlen(uri) + 1);
        if (url->url == NULL) {
            ret = SCE_UPDATEDL_ERROR_NO_MEMORY;
            goto error;
        }
        sceNetStrcpy(url->url, uri);
        url->timeout = list->timeout;
    }

    if (list->cdn != NULL) {
        url = updateDlAlloc(sizeof(*url));
        if (url == NULL) {
            ret = SCE_UPDATEDL_ERROR_NO_MEMORY;
            goto error;
        }
        sceKernelMemset(url, 0, sizeof(*url));
        if (first == 1)
            head = url;
        else
            prev->next = url;

        url->url = updateDlAlloc(sceNetStrlen(list->cdn) + 1);
        if (url->url == NULL) {
            ret = SCE_UPDATEDL_ERROR_NO_MEMORY;
            goto error;
        }
        sceNetStrcpy(url->url, list->cdn);
        url->timeout = list->cdnTimeout;
    }

    /* url is NULL here if there is neither a retry nor a CDN; the original writes through it as well. */
    url->next = NULL;
    *urls = head;
    return 0;

error:
    if (head != NULL)
        updateDlFreeUrls(head);
    return ret;
}

/* Subroutine updateDlParseSystemVersion - Address 0x00000FB4 */
static s32 updateDlParseSystemVersion(const char *str, u32 *version)
{
    s32 ret;
    char buf[16];
    char *dot;
    SceSize majorLen;
    SceSize minorLen;
    u32 major;
    u32 minor;
    u32 i;

    if (str == NULL || version == NULL) {
        ret = -1;
        goto end;
    }

    dot = sceNetStrchr(str, '.');
    if (dot == NULL) {
        majorLen = sceNetStrlen(str);
        minorLen = 0;
    } else {
        minorLen = sceNetStrlen(dot) - 1;
        majorLen = dot - str;
    }
    if (majorLen > 2)
        majorLen = 2;
    if (minorLen > 2)
        minorLen = 2;

    sceKernelMemcpy(buf, str, majorLen);
    buf[majorLen] = '\0';
    major = updateDlStrtoul(buf, 10);

    minor = 0;
    if (dot != NULL) {
        sceKernelMemcpy(buf, dot + 1, minorLen);
        buf[minorLen] = '\0';
        for (i = 0; i < 2; i++) {
            if (i < minorLen)
                minor = minor + buf[i] - '0';
            minor <<= 8;
        }
    }

    if (major >= 100 || minor > 0x90900) {
        ret = -1;
        goto end;
    }

    *version = (major << 24) + minor;
    ret = 0;
    return ret;

end:
    return ret;
}

/* Subroutine updateDlParseVersionRange - Address 0x000010FC */
static s32 updateDlParseVersionRange(const char *str, u32 *max, u32 *min)
{
    s32 ret;
    char buf[16];
    char *sep;
    SceSize minLen;
    SceSize maxLen;

    if (str == NULL || max == NULL || min == NULL) {
        ret = -1;
        goto end;
    }
    if (sceNetStrlen(str) >= 18) {
        ret = -1;
        goto end;
    }
    sep = sceNetStrchr(str, '-');
    if (sep == NULL) {
        ret = -1;
        goto end;
    }
    minLen = sep - str;
    maxLen = sceNetStrlen(sep) - 1;
    if (minLen >= 9) {
    failed:
        ret = -1;
        goto end;
    }
    if (maxLen >= 9)
        goto failed;

    if (minLen != 0) {
        sceKernelMemcpy(buf, str, minLen);
        buf[minLen] = '\0';
        *min = updateDlStrtoul(buf, 16);
    } else {
        *min = 0;
    }
    if (maxLen != 0) {
        sceKernelMemcpy(buf, sep + 1, maxLen);
        buf[maxLen] = '\0';
        *max = updateDlStrtoul(buf, 16);
    } else {
        *max = 0xFFFFFFFF;
    }
    ret = 0;
    return ret;

end:
    return ret;
}

/* Subroutine updateDlParseSystemVersionRange - Address 0x00001228 */
static s32 updateDlParseSystemVersionRange(const char *str, u32 *max, u32 *min)
{
    char buf[16];
    char *sep;
    SceSize minLen;
    SceSize maxLen;
    s32 ret;

    if (str == NULL || max == NULL || min == NULL) {
        ret = -1;
        goto end;
    }
    if (sceNetStrlen(str) >= 16) {
        ret = -1;
        goto end;
    }
    sep = sceNetStrchr(str, '-');
    if (sep == NULL) {
        ret = -1;
        goto end;
    }
    minLen = sep - str;
    maxLen = sceNetStrlen(sep) - 1;
    if (minLen >= 8) {
        ret = -1;
        goto end;
    }
    if (maxLen >= 8) {
        ret = -1;
        goto end;
    }

    if (minLen != 0) {
        sceKernelMemcpy(buf, str, minLen);
        buf[minLen] = '\0';
        ret = updateDlParseSystemVersion(buf, min);
        if (ret < 0)
            goto end;
    } else {
        *min = 0;
    }
    if (maxLen != 0) {
        sceKernelMemcpy(buf, sep + 1, maxLen);
        buf[maxLen] = '\0';
        ret = updateDlParseSystemVersion(buf, max);
        if (ret < 0)
            goto end;
    } else {
        *max = 0xFFFFFFFF;
    }
    ret = 0;
    return ret;

end:
    return ret;
}

/* Subroutine updateDlAddApctlHandler - Address 0x0000136C */
static void updateDlAddApctlHandler(void)
{
    s32 ret;

    if (g_apctlHandlerId >= 0) {
        sceNetApctlDelHandler(g_apctlHandlerId);
        g_apctlHandlerId = -1;
    }
    ret = sceNetApctlAddHandler(updateDlApctlHandler, NULL);
    if (ret >= 0)
        g_apctlHandlerId = ret;
}

/* Subroutine updateDlSetListUrl - Address 0x000013C0 */
static s32 updateDlSetListUrl(const char *url)
{
    if (g_customListUrl != NULL) {
        updateDlFree(g_customListUrl);
        g_customListUrl = NULL;
    }
    g_customListUrl = updateDlAlloc(sceNetStrlen(url) + 1);
    if (g_customListUrl == NULL)
        return SCE_UPDATEDL_ERROR_NO_MEMORY;
    sceNetStrcpy(g_customListUrl, url);

    return 0;
}

/* Subroutine updateDlCleanupHttp - Address 0x00001444 */
static void updateDlCleanupHttp(void)
{
    if (g_requestId != 0) {
        sceHttpAbortRequest(g_requestId);
        sceHttpDeleteRequest(g_requestId);
        g_requestId = 0;
    }
    if (g_connectionId != 0) {
        sceHttpDeleteConnection(g_connectionId);
        g_connectionId = 0;
    }
    if (g_listRequestId != 0) {
        sceHttpAbortRequest(g_listRequestId);
        sceHttpDeleteRequest(g_listRequestId);
        g_listRequestId = 0;
    }
    if (g_listConnectionId != 0) {
        sceHttpDeleteConnection(g_listConnectionId);
        g_listConnectionId = 0;
    }
    if (g_templateId != 0) {
        sceHttpDeleteTemplate(g_templateId);
        g_templateId = 0;
    }
    g_aborted = 0;
    if (g_urls != NULL) {
        updateDlFreeUrls(g_urls);
        g_urls = NULL;
    }
    if (g_customListUrl != NULL) {
        updateDlFree(g_customListUrl);
        g_customListUrl = NULL;
    }
}

/* Subroutine updateDlDownloadList - Address 0x00001574 */
static s32 updateDlDownloadList(s32 *error)
{
    u64 size = 0;
    u32 total = 0;
    s32 done = 0;
    s32 ret;

    g_aborted = 0;

    if (g_templateId == 0) {
        ret = sceHttpCreateTemplate("PSPUpdate-agent/1.0.0 libhttp/1.0.0", 1, 1);
        if (ret < 0) {
            *error = ret;
            ret = SCE_UPDATEDL_ERROR_HTTP;
            goto end;
        }
        g_templateId = ret;
    }
    sceHttpSetResolveTimeOut(g_templateId, 3000000);
    sceHttpSetRecvTimeOut(g_templateId, 60000000);
    sceHttpSetSendTimeOut(g_templateId, 60000000);

    updateDlBuildListUrl();
    ret = SCE_UPDATEDL_ERROR_NO_URL;
    if (g_listUrl == NULL)
        goto end;

    if (g_listConnectionId == 0) {
        ret = sceHttpCreateConnectionWithURL(g_templateId, g_listUrl, 0);
        if (ret == (s32)SCE_HTTP_ERROR_OUT_OF_MEMORY) {
            ret = SCE_UPDATEDL_ERROR_NO_MEMORY;
            goto end;
        }
        if (ret < 0) {
            *error = ret;
            ret = SCE_UPDATEDL_ERROR_HTTP;
            goto end;
        }
        g_listConnectionId = ret;
    }
    if (g_listRequestId != 0) {
        sceHttpAbortRequest(g_listRequestId);
        sceHttpDeleteRequest(g_listRequestId);
        g_listRequestId = 0;
    }

    ret = updateDlRequestList(&size, error);
    if (ret >= 0) {
        if (size >= 0x10000) {
            *error = 0x20000003; /* error detail: list too large */
            ret = SCE_UPDATEDL_ERROR_HTTP;
        } else {
            u32 len = size;
            char *buf;

            ret = SCE_UPDATEDL_ERROR_NO_MEMORY;
            buf = updateDlAlloc(len);
            if (buf != NULL) {
                sceKernelMemset(buf, 0, len);
                do {
                    ret = sceHttpReadData(g_listRequestId, buf + total, len - total);
                    if (ret == 0) {
                        done = 1;
                    } else if (ret < 0) {
                        *error = ret;
                        ret = SCE_UPDATEDL_ERROR_HTTP;
                        goto freeBuf;
                    }
                    total += ret;
                } while (done != 1);

                if (total != len)
                    *error = 0x20000004; /* error detail: short read of the list */

                sceHttpDeleteRequest(g_listRequestId);
                g_listRequestId = 0;
                sceHttpDeleteConnection(g_listConnectionId);
                g_listConnectionId = 0;
                ret = updateDlParseList(buf, len, &g_urls, error);
            }
freeBuf:
            if (buf != NULL)
                updateDlFree(buf);
        }
    }

end:
    if (g_aborted == 1)
        ret = SCE_UPDATEDL_ERROR_ABORTED;
    if (g_apctlError < 0) {
        ret = g_apctlError;
        *error = g_apctlErrorDetail;
        g_apctlError = 0;
        g_apctlErrorDetail = 0;
    }

    return ret;
}

/* Subroutine updateDlConnectCdn - Address 0x00001850 */
static s32 updateDlConnectCdn(u32 *size, s32 *error)
{
    UpdateDlUrl *url;
    u64 length;
    s32 status = 0;
    s32 ret = 0;

    *error = 0;
    url = g_urls;

    if (g_aborted == 1) {
        ret = SCE_UPDATEDL_ERROR_ABORTED;
        goto end;
    }

    if (g_requestId != 0) {
        sceHttpDeleteRequest(g_requestId);
        g_requestId = 0;
    }
    if (g_connectionId != 0) {
        sceHttpDeleteConnection(g_connectionId);
        g_connectionId = 0;
    }

    while (url != NULL) {
        ret = sceHttpCreateConnectionWithURL(g_templateId, url->url, 0);
        if (ret < 0) {
            url = url->next;
            continue;
        }
        g_connectionId = ret;

        ret = sceHttpSetConnectTimeOut(g_connectionId, url->timeout * 1000000);
        if (ret < 0) {
            sceHttpDeleteConnection(g_connectionId);
            url = url->next;
            g_connectionId = 0;
            continue;
        }

        ret = sceHttpCreateRequestWithURL(g_connectionId, 2, url->url, 0);
        if (ret < 0) {
            sceHttpDeleteConnection(g_connectionId);
            url = url->next;
            g_connectionId = 0;
            continue;
        }
        g_requestId = ret;

        sceHttpDeleteHeader(g_requestId, "Accept-Encoding");
        sceHttpDeleteHeader(g_requestId, "Accept");

        ret = sceHttpSendRequest(g_requestId, NULL, 0);
        if (ret < 0) {
            sceHttpDeleteRequest(g_requestId);
            sceHttpDeleteConnection(g_connectionId);
            url = url->next;
            g_requestId = 0;
            g_connectionId = 0;
            continue;
        }

        ret = sceHttpGetStatusCode(g_requestId, &status);
        if (ret < 0 || status != 200) {
            sceHttpDeleteRequest(g_requestId);
            sceHttpDeleteConnection(g_connectionId);
            url = url->next;
            g_requestId = 0;
            g_connectionId = 0;
            continue;
        }

        ret = sceHttpGetContentLength(g_requestId, &length);
        if (ret < 0 || (length >> 32) != 0) {
            sceHttpDeleteRequest(g_requestId);
            sceHttpDeleteConnection(g_connectionId);
            g_requestId = 0;
            g_connectionId = 0;
            ret = updateDlGetSizeByRange(&length);
            /* The original retries the same URL here. */
            if (ret < 0)
                continue;
        }

        g_curUrl = url;
        *size = length;
        sceHttpDeleteRequest(g_requestId);
        g_requestId = 0;
        break;
    }

    if (url == NULL) {
        *error = ret;
        if (ret == (s32)SCE_HTTP_ERROR_NETWORK && g_requestId != 0) {
            if (sceHttpGetNetworkErrno(g_requestId, error) == 0)
                *error |= 0x10000000;
        }
        ret = SCE_UPDATEDL_ERROR_HTTP;
    }

end:
    if (g_aborted == 1)
        ret = SCE_UPDATEDL_ERROR_ABORTED;
    if (g_apctlError < 0) {
        ret = g_apctlError;
        *error = g_apctlErrorDetail;
        g_apctlError = 0;
        g_apctlErrorDetail = 0;
    }

    return ret;
}

/* Subroutine updateDlReadImage - Address 0x00001B84 */
static s32 updateDlReadImage(void *data, SceSize size, s32 *error)
{
    s32 status = 0;
    s32 ret;

    *error = 0;

    ret = SCE_UPDATEDL_ERROR_ABORTED;
    if (g_aborted == 1)
        goto cleanup;

    ret = SCE_UPDATEDL_ERROR_NOT_CONNECTED;
    if (g_connectionId == 0)
        goto cleanup;

    if (g_requestId == 0) {
        ret = sceHttpCreateRequestWithURL(g_connectionId, 0, g_curUrl->url, 0);
        if (ret == (s32)SCE_HTTP_ERROR_OUT_OF_MEMORY)
            goto noMemory;
        if (ret < 0)
            goto httpError;
        g_requestId = ret;

        sceHttpDeleteHeader(g_requestId, "Accept-Encoding");
        sceHttpDeleteHeader(g_requestId, "Accept");

        ret = sceHttpSendRequest(g_requestId, NULL, 0);
        if (ret == (s32)SCE_HTTP_ERROR_NETWORK)
            goto networkError;
        if (ret == (s32)SCE_HTTP_ERROR_OUT_OF_MEMORY)
            goto noMemory;
        if (ret < 0)
            goto httpError;

        if (sceHttpGetStatusCode(g_requestId, &status) < 0 || status != 200) {
            *error = 0x20000001; /* error detail: bad HTTP status */
            ret = SCE_UPDATEDL_ERROR_HTTP;
            goto cleanup;
        }
    }

    ret = sceHttpReadData(g_requestId, data, size);
    if (ret == 0) {
        sceHttpDeleteRequest(g_requestId);
        sceHttpDeleteConnection(g_connectionId);
        g_requestId = 0;
        g_connectionId = 0;
        return ret;
    }
    if (ret == (s32)SCE_HTTP_ERROR_NETWORK)
        goto networkError;
    if (ret == (s32)SCE_HTTP_ERROR_OUT_OF_MEMORY)
        goto noMemory;
    if (ret >= 0)
        return ret;

httpError:
    *error = ret;
    ret = SCE_UPDATEDL_ERROR_HTTP;
    goto cleanup;

noMemory:
    ret = SCE_UPDATEDL_ERROR_NO_MEMORY;
    goto cleanup;

networkError:
    ret = sceHttpGetNetworkErrno(g_requestId, error);
    if (ret < 0)
        *error = ret;
    else
        *error |= 0x10000000;
    ret = SCE_UPDATEDL_ERROR_HTTP;

cleanup:
    if (g_requestId != 0) {
        sceHttpDeleteRequest(g_requestId);
        g_requestId = 0;
    }
    if (g_connectionId != 0) {
        sceHttpDeleteConnection(g_connectionId);
        g_connectionId = 0;
    }
    if (g_aborted == 1)
        ret = SCE_UPDATEDL_ERROR_ABORTED;
    if (g_apctlError < 0) {
        ret = g_apctlError;
        *error = g_apctlErrorDetail;
        g_apctlError = 0;
        g_apctlErrorDetail = 0;
    }

    return ret;
}

/* Subroutine updateDlAbortRequest - Address 0x00001E20 */
static s32 updateDlAbortRequest(void)
{
    if (g_listRequestId == 0 && g_requestId == 0)
        return SCE_UPDATEDL_ERROR_NO_REQUEST;

    if (g_aborted != 1) {
        if (g_listRequestId != 0) {
            sceHttpAbortRequest(g_listRequestId);
            sceHttpDeleteRequest(g_listRequestId);
            g_listRequestId = 0;
        }
        if (g_requestId != 0) {
            sceHttpAbortRequest(g_requestId);
            sceHttpDeleteRequest(g_requestId);
            g_requestId = 0;
        }
        g_aborted = 1;
    }

    return 0;
}

/* Subroutine updateDlCheckApctlInfo13 - Address 0x00001EF0 */
static s32 updateDlCheckApctlInfo13(void)
{
    s32 info[32];

    if (sceNetApctlGetInfo(13, info) < 0 || info[0] != 1)
        return 0;
    return 1;
}

/* Subroutine updateDlDelApctlHandler - Address 0x00001F30 */
static void updateDlDelApctlHandler(void)
{
    if (g_apctlHandlerId >= 0)
        sceNetApctlDelHandler(g_apctlHandlerId);
    g_apctlHandlerId = -1;
    g_apctlError = 0;
    g_apctlErrorDetail = 0;
}

/* Subroutine updateDlSetRegion - Address 0x00001F7C */
static s32 updateDlSetRegion(u8 region, s32 arg1)
{
    s32 ret = SCE_UPDATEDL_ERROR_INVALID_ARGUMENT;

    if (arg1 != 1)
        ret = 0;
    g_region = region;

    return ret;
}

/* Subroutine updateDlBuildListUrl - Address 0x00001F98 */
static void updateDlBuildListUrl(void)
{
    const char *host;
    const char *path;
    u8 dest;

    if (g_customListUrl != NULL) {
        g_listUrl = g_customListUrl;
        return;
    }

    switch (g_region) {
    case 0:
    default:
        host = "fj01";
        path = "/jp/";
        break;
    case 1:
        host = "fu01";
        path = "/us/";
        break;
    case 2:
        host = "fe01";
        path = "/eu/";
        break;
    case 3:
        host = "fo01a";
        path = "/oa/";
        break;
    case 4:
        host = "fo01b";
        path = "/ob/";
        break;
    case 5:
        host = "fo01c";
        path = "/oc/";
        break;
    case 6:
        host = "fo01d";
        path = "/od/";
        break;
    case 7:
        host = "fo01e";
        path = "/oe/";
        break;
    case 8:
        host = "fo01f";
        path = "/of/";
        break;
    case 9:
        host = "fo01g";
        path = "/og/";
        break;
    case 10:
        host = "fo01h";
        path = "/oh/";
        break;
    case 11:
        host = "fo01i";
        path = "/oi/";
        break;
    case 12:
        host = "fo01j";
        path = "/oj/";
        break;
    case 13:
        host = "fo01k";
        path = "/ok/";
        break;
    case 14:
        host = "fo01l";
        path = "/ol/";
        break;
    case 15:
        host = "fo01m";
        path = "/om/";
        break;
    }

    updateDlGetDest(&dest);
    sceNetStrcpy(g_listUrlBuf, "http://");
    sceNetStrcat(g_listUrlBuf, host);
    sceNetStrcat(g_listUrlBuf, ".psp.update.playstation.org");
    sceNetStrcat(g_listUrlBuf, (dest & 0x40) ? "/update/psp/list2" : "/update");
    sceNetStrcat(g_listUrlBuf, path);
    sceNetStrcat(g_listUrlBuf, "psp-updatelist.txt");
    g_listUrl = g_listUrlBuf;
}

/* Subroutine updateDlRequestList - Address 0x000021DC */
static s32 updateDlRequestList(u64 *size, s32 *error)
{
    s32 status = 0;
    s32 ret;

    ret = sceHttpCreateRequestWithURL(g_listConnectionId, 0, g_listUrl, 0);
    if (ret == (s32)SCE_HTTP_ERROR_OUT_OF_MEMORY) {
        ret = SCE_UPDATEDL_ERROR_NO_MEMORY;
        goto cleanup;
    }
    if (ret < 0) {
        *error = ret;
        ret = SCE_UPDATEDL_ERROR_HTTP;
        goto cleanup;
    }
    g_listRequestId = ret;

    sceHttpDeleteHeader(g_listRequestId, "Accept-Encoding");
    sceHttpDeleteHeader(g_listRequestId, "Accept");
    sceHttpSetConnectTimeOut(g_listConnectionId, 30000000);

    ret = sceHttpSendRequest(g_listRequestId, NULL, 0);
    /* The second test is implied by the first one, the original makes both. */
    if (((ret >> 16) & 0xFFF) == 0x41 && ((ret >> 20) & 0xFF) == 4) {
        *error = ret;
        ret = SCE_UPDATEDL_ERROR_NET;
        goto cleanup;
    }
    if (ret == (s32)SCE_HTTP_ERROR_OUT_OF_MEMORY) {
        ret = SCE_UPDATEDL_ERROR_NO_MEMORY;
        goto cleanup;
    }
    if (ret == (s32)SCE_HTTP_ERROR_ABORTED) {
        ret = SCE_UPDATEDL_ERROR_ABORTED;
        goto cleanup;
    }
    if (ret < 0) {
        *error = ret;
        ret = SCE_UPDATEDL_ERROR_HTTP;
        goto cleanup;
    }

    ret = sceHttpGetStatusCode(g_listRequestId, &status);
    if (ret < 0) {
        *error = ret;
        ret = SCE_UPDATEDL_ERROR_HTTP;
        goto cleanup;
    }
    if (status != 200) {
        ret = SCE_UPDATEDL_ERROR_NOT_FOUND;
        if (status != 404)
            ret = SCE_UPDATEDL_ERROR_HTTP;
        *error = 0x20000001; /* error detail: bad HTTP status */
        goto cleanup;
    }

    ret = sceHttpGetContentLength(g_listRequestId, size);
    if (ret < 0) {
        *error = 0x20000002; /* error detail: no content length */
        ret = SCE_UPDATEDL_ERROR_HTTP;
        goto cleanup;
    }

    /* The request stays open, the caller reads the list from it. */
    return ret;

cleanup:
    if (g_listRequestId != 0) {
        sceHttpDeleteRequest(g_listRequestId);
        g_listRequestId = 0;
    }

    return ret;
}

/* Subroutine updateDlGetSizeByRange - Address 0x000023C8 */
static s32 updateDlGetSizeByRange(u64 *size)
{
    s32 status;
    s32 ret;

    ret = sceHttpCreateConnectionWithURL(g_templateId, g_urls->url, 0);
    if (ret < 0)
        goto fail;
    g_connectionId = ret;
    ret = sceHttpSetConnectTimeOut(g_connectionId, g_urls->timeout * 1000000);
    if (ret < 0)
        goto deleteConnection;
    ret = sceHttpCreateRequestWithURL(g_connectionId, 2, g_urls->url, 0);
    if (ret < 0)
        goto deleteConnection;
    g_requestId = ret;
    sceHttpDeleteHeader(g_requestId, "Accept-Encoding");
    sceHttpDeleteHeader(g_requestId, "Accept");
    sceHttpAddExtraHeader(g_requestId, "Range", "bytes=0-1", 0);
    ret = sceHttpSendRequest(g_requestId, NULL, 0);
    if (ret < 0)
        goto deleteRequest;
    ret = sceHttpGetStatusCode(g_requestId, &status);
    if (ret < 0)
        goto deleteRequest;
    if (status == 206) {
        ret = updateDlParseContentRange(g_requestId, size);
        if (ret >= 0 && ((u32 *)size)[1] == 0)
            return 0;
    }

deleteRequest:
    sceHttpDeleteRequest(g_requestId);
    sceHttpDeleteConnection(g_connectionId);
    g_requestId = 0;
clearConnection:
    g_connectionId = 0;
fail:
    return -1;

deleteConnection:
    sceHttpDeleteConnection(g_connectionId);
    goto clearConnection;
}

/* Subroutine updateDlApctlHandler - Address 0x00002538 */
static void updateDlApctlHandler(s32 oldState, s32 newState, s32 event, s32 error, void *arg)
{
    (void)newState;
    (void)arg;

    if (oldState == 4 && event == 6) {
        if (error == (s32)SCE_NET_APCTL_ERROR_UNK07) {
            g_apctlError = SCE_UPDATEDL_ERROR_UNK0E;
        } else if (error == (s32)SCE_NET_APCTL_ERROR_UNK06) {
            g_apctlError = SCE_UPDATEDL_ERROR_UNK0F;
        } else {
            g_apctlError = SCE_UPDATEDL_ERROR_HTTP;
            g_apctlErrorDetail = error;
        }
        updateDlAbortRequest();
    }
}

/* Subroutine updateDlParseContentRange - Address 0x000025C4 */
static s32 updateDlParseContentRange(s32 requestId, u64 *size)
{
    char buf[64];
    char *header;
    u32 headerSize;
    const char *value;
    u32 valueLen;
    char *p;
    u64 total;
    s32 ret;

    ret = sceHttpGetAllHeader(requestId, &header, &headerSize);
    if (ret < 0)
        return ret;

    sceParseHttpResponseHeader(header, headerSize, "Content-Range", &value, &valueLen);
    if (valueLen + 1 >= 65)
        return -1;
    sceKernelMemcpy(buf, value, valueLen);
    buf[valueLen] = '\0';

    p = sceNetStrchr(buf, '/');
    if (p == NULL)
        return -1;
    p++;
    if (*p == '*')
        return -1;
    sceNetStrlen(p); /* result unused */

    total = 0;
    if (p != NULL) {
        while (*p != '\0') {
            total = total * 10 + (*p - '0');
            p++;
        }
    }

    *size = total;
    if (*size == 0)
        return -1;

    return 0;
}

/* Subroutine updateDlShuffle - Address 0x00002718 */
static u32 *updateDlShuffle(u32 count)
{
    u32 *order;
    u32 i;

    if (count >= 11)
        return NULL;

    order = g_order;
    for (i = 0; i < count; i++)
        order[i] = i;

    for (i = 1; i < count; i++) {
        u32 step;
        u32 j;
        u32 last;
        u32 other;

        /* The original ignores the returned value and takes the state word at the new index. */
        updateDlRandom(&g_random);
        step = 0xFFFFFFFF / (count - i + 1) + 1;
        j = g_random.state[g_random.index] / step;

        last = order[count - i];
        other = order[j];
        order[j] = last;
        order[count - i] = other;
    }

    return order;
}

/* Subroutine updateDlInitState - Address 0x00002834 */
static void updateDlInitState(u32 seed)
{
    updateDlRandomInit(&g_random, seed);
    sceKernelMemset(g_order, 0, sizeof(g_order));
}

/* Subroutine updateDlAlloc - Address 0x0000286C */
static void *updateDlAlloc(SceSize size)
{
    void *ptr = NULL;

    if (g_initialized == 1) {
        if (g_memory.isUserAlloc == 1)
            ptr = g_memory.allocFunc(size);
        else if (sceKernelTryAllocateVpl(g_memory.vplId, size, &ptr) < 0)
            ptr = NULL;
    }
    g_allocCount++;

    return ptr;
}

/* Subroutine updateDlFree - Address 0x000028F0 */
static void updateDlFree(void *ptr)
{
    if (g_initialized == 1) {
        if (g_memory.isUserAlloc == 1)
            g_memory.freeFunc(ptr);
        else
            sceKernelFreeVpl(g_memory.vplId, ptr);
        g_allocCount--;
    }
}

/* Subroutine sceUpdateDownloadInitEx - Address 0x00002958 */
s32 sceUpdateDownloadInitEx(void *(*allocFunc)(SceSize), void (*freeFunc)(void *))
{
    s32 ret = SCE_UPDATEDL_ERROR_ALREADY_INITIALIZED;

    if (g_initialized == 1)
        goto out;
    ret = SCE_UPDATEDL_ERROR_INVALID_ARGUMENT;
    if (allocFunc == NULL || freeFunc == NULL)
        goto out;

    g_memory.freeFunc = freeFunc;
    g_memory.isUserAlloc = 1;
    g_memory.allocFunc = allocFunc;
    updateDlInitState(updateDlGetSeed());
    updateDlAddApctlHandler();
    g_initialized = 1;
    return 0;

out:
    return ret;
}

/* Subroutine sceUpdateDownloadInit - Address 0x000029E4 */
s32 sceUpdateDownloadInit(void)
{
    s32 ret;

    if (g_initialized == 1) {
        ret = SCE_UPDATEDL_ERROR_ALREADY_INITIALIZED;
        goto end;
    }

    ret = sceKernelCreateVpl("libupdown pool", 2, 0, 100000, NULL);
    if (ret == (s32)SCE_ERROR_KERNEL_NO_MEMORY) {
        ret = SCE_UPDATEDL_ERROR_NO_MEMORY;
        goto end;
    }
    if (ret < 0)
        goto end;

    g_memory.vplId = ret;
    updateDlInitState(updateDlGetSeed());
    updateDlAddApctlHandler();
    updateDlSetIgnoreCompat(0);
    g_initialized = 1;
    ret = 0;
    return ret;

end:
    return ret;
}

/* Subroutine sceUpdateDownloadEnd - Address 0x00002A98 */
s32 sceUpdateDownloadEnd(void)
{
    s32 ret = 0;

    if (g_initialized != 1) {
        ret = SCE_UPDATEDL_ERROR_NOT_INITIALIZED;
        goto out;
    }

    updateDlCleanupHttp();
    if (g_memory.isUserAlloc == 1) {
        g_memory.isUserAlloc = 0;
    } else {
        sceKernelDeleteVpl(g_memory.vplId);
        g_memory.vplId = 0;
    }
    updateDlDelApctlHandler();
    g_initialized = 0;

out:
    return ret;
}

/* Subroutine sceUpdateDownloadConnectServer - Address 0x00002B24 */
s32 sceUpdateDownloadConnectServer(u32 *size, s32 *error)
{
    s32 ret = SCE_UPDATEDL_ERROR_NOT_INITIALIZED;

    if (g_initialized == 1) {
        ret = SCE_UPDATEDL_ERROR_INVALID_ARGUMENT;
        if (error != NULL) {
            ret = updateDlDownloadList(error);
            if (ret >= 0) {
                if (size != NULL)
                    ret = updateDlConnectCdn(size, error);
                if (ret >= 0) {
                    g_connected = 1;
                    return 0;
                }
            }
        }
    }

    if (ret == (s32)SCE_UPDATEDL_ERROR_HTTP || ret == (s32)SCE_UPDATEDL_ERROR_NOT_FOUND) {
        if (updateDlCheckApctlInfo13() == 1)
            ret = SCE_UPDATEDL_ERROR_UNK06;
    }

    return ret;
}

/* Subroutine sceUpdateDownloadReadData - Address 0x00002C00 */
s32 sceUpdateDownloadReadData(void *data, SceSize size, s32 *error)
{
    s32 ret = SCE_UPDATEDL_ERROR_NOT_INITIALIZED;

    if (g_initialized == 1)
        ret = updateDlReadImage(data, size, error);

    if (ret == (s32)SCE_UPDATEDL_ERROR_HTTP || ret == (s32)SCE_UPDATEDL_ERROR_NOT_FOUND) {
        if (updateDlCheckApctlInfo13() == 1)
            ret = SCE_UPDATEDL_ERROR_UNK06;
    }
    if (g_connected == 1 && ret == (s32)SCE_UPDATEDL_ERROR_UNK0F)
        ret = SCE_UPDATEDL_ERROR_UNK0E;
    g_connected = 0;

    return ret;
}

/* Subroutine updateDlGetSeed - Address 0x00002CB0 */
static u32 updateDlGetSeed(void)
{
    return sceKernelGetSystemTimeLow();
}

/* Subroutine sceUpdateDownloadSetDestCode - Address 0x00002CCC */
s32 sceUpdateDownloadSetDestCode(u8 dest)
{
    updateDlSetDest(dest);
    return 0;
}

/* Subroutine sceUpdateDownloadSetServerRegion - Address 0x00002CEC */
s32 sceUpdateDownloadSetServerRegion(u8 region, s32 arg1)
{
    return updateDlSetRegion(region, arg1);
}

/* Subroutine sceUpdateDownloadSetUrl - Address 0x00002D08 */
s32 sceUpdateDownloadSetUrl(const char *url)
{
    return updateDlSetListUrl(url);
}

/* Subroutine sceUpdateDownloadSetVersion - Address 0x00002D24 */
s32 sceUpdateDownloadSetVersion(u32 version)
{
    updateDlSetVersion(version);
    return 0;
}

/* Subroutine sceUpdateDownloadSetUpdateMode - Address 0x00002D44 */
s32 sceUpdateDownloadSetUpdateMode(s32 ignore)
{
    updateDlSetIgnoreCompat(ignore);
    return 0;
}

/* Subroutine sceUpdateDownloadSetSystemSoftwareVersion - Address 0x00002D64 */
s32 sceUpdateDownloadSetSystemSoftwareVersion(const char *version)
{
    updateDlSetSystemVersion(version);
    return 0;
}

/* Subroutine sceUpdateDownloadAbort - Address 0x00002D84 */
s32 sceUpdateDownloadAbort(void)
{
    s32 ret = SCE_UPDATEDL_ERROR_NOT_INITIALIZED;

    if (g_initialized == 1)
        ret = updateDlAbortRequest();

    return ret;
}

/* Subroutine updateDlRandomInit - Address 0x00002DC4 */
static s32 updateDlRandomInit(UpdateDlRandom *rnd, u32 seed)
{
    u32 *state;
    s32 i;

    rnd->state[0] = seed;
    state = &rnd->state[1];
    for (i = 1; i < 624; i++) {
        *state = 0x6C078965 * (state[-1] ^ (state[-1] >> 30)) + i;
        state++;
    }
    rnd->index = 0;

    for (i = 0; i < 624; i++)
        updateDlRandom(rnd);

    return 0;
}
