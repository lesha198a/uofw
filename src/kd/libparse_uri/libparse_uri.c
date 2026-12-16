/* Copyright (C) 2011 - 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * uOFW/trunk/src/kd/libparse_uri/libparse_uri.c
 *
 * SceParseURI_Library (libparse_uri.prx): user-mode helpers that split a URI into its parts and build it back,
 * resolve relative URIs, clean up paths and %-escape strings. The module has no start/stop entry and only
 * imports _sceKernelCheckThreadStack, sceKernelMemset and sceKernelMemcpy; the string, character-class and
 * sprintf() helpers are linked into it statically.
 */

#include <stdarg.h>

#include <common_imp.h>

#include <usersystemlib_kernel.h>

#include <net/lib_http.h>
#include <net/lib_parse_uri.h>

SCE_MODULE_INFO("SceParseURI_Library", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 1);
SCE_SDK_VERSION(SDK_VERSION);

/* Returned when the calling thread has too little stack left. Its SCE name is unknown (0x8041xxxx are net errors). */
#define PARSE_URI_ERROR_STACK       0x80410005

/* Minimum stack space (in bytes) the exports want left before running. */
#define PARSE_URI_ESCAPE_STACK      992
#define PARSE_URI_UNESCAPE_STACK    960
#define PARSE_URI_PARSE_STACK       944
#define PARSE_URI_BUILD_STACK       880
#define PARSE_URI_MERGE_STACK       912
#define PARSE_URI_SWEEP_PATH_STACK  1024

/* Character classes of g_ctype (the classic newlib _ctype_ layout). */
#define CTYPE_UPPER     0x01
#define CTYPE_LOWER     0x02
#define CTYPE_DIGIT     0x04
#define CTYPE_SPACE     0x08
#define CTYPE_PUNCT     0x10
#define CTYPE_CNTRL     0x20
#define CTYPE_XDIGIT    0x40

/* Index with (signed char)c + 1, so that EOF (-1) maps to entry 0. Characters >= 0x80 index before the table. */
#define CTYPE(c)        ((g_ctype + 1)[(s32)(c)])

#define IS_ALNUM(c)     (CTYPE(c) & (CTYPE_UPPER | CTYPE_LOWER | CTYPE_DIGIT))

#define IS_HEX(c)       ((u32)((c) - '0') < 10 || (u32)((c) - 'A') < 6 || (u32)((c) - 'a') < 6)

/* Classes of g_uriCharClass. */
#define URI_CHAR_UNRESERVED     1 /* Letters, digits and "*-._": kept as is by sceUriEscape(). */
#define URI_CHAR_ESCAPED        3 /* Everything else: escaped as %XX. */

typedef void (*prnt_callback)(void *ctx, s32 c);

/* 0x00002778 */
static const s8 g_uriCharClass[256] = {
    /* 0x00 */
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    /* 0x10 */
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    /* 0x20 */
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 1, 3, 3, 1, 1, 3,
    /* 0x30 */
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 3, 3, 3, 3, 3, 3,
    /* 0x40 */
    3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    /* 0x50 */
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 3, 3, 3, 3, 1,
    /* 0x60 */
    3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    /* 0x70 */
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 3, 3, 3, 3, 3,
    /* 0x80 */
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
};

/* 0x00002878 */
static const char g_hexDigits[] = "0123456789ABCDEF";

/* 0x00002A80 */
static const u8 g_ctype[129] = {
    0x00,
    /* 0x00 */
    0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x08, 0x08, 0x08, 0x08, 0x08, 0x20, 0x20,
    /* 0x10 */
    0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
    /* 0x20 */
    0x18, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10,
    /* 0x30 */
    0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10,
    /* 0x40 */
    0x10, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    /* 0x50 */
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x10, 0x10, 0x10, 0x10, 0x10,
    /* 0x60 */
    0x10, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02,
    /* 0x70 */
    0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x10, 0x10, 0x10, 0x10, 0x20,
};

static s32 checkEscaped(const char *s);
static s32 parseUserinfo(const char *src, char *pool, u32 poolSize, u32 *userLen, u32 *passLen, s32 write);
static s32 parseScheme(char *pool, const char *src, u32 *len, u32 poolSize, s32 write);
static s32 parseHost(const char *src, char *pool, u32 *len, u32 poolSize, s32 write);
static void defaultPort(const char *scheme, u16 *port);
static s32 parsePath(const char *src, char *pool, u32 *len, u32 poolSize, s32 write);
static s32 parseFragment(const char *src, char *pool, u32 *len, u32 poolSize, s32 write);
static s32 parsePort(const char *src, u16 *port);
static s32 parseQuery(const char *src, char *pool, u32 *len, u32 poolSize, s32 write);
static s32 mergePath(char *base, const char *rel);
static s32 sweepPath(char *dst, const char *src, u32 size);
static s32 hexValue(char c);
static s32 uriStrcat(char *dst, const char *src);
static s32 uriStrcasecmp(const char *s1, const char *s2);
static u32 uriStrlen(const char *s);
static s32 uriStrncmp(const char *s1, const char *s2, s32 n);
static char *uriStrchr(const char *s, char c);
static char *uriStrrchr(const char *s, char c);
static char *uriStrcpy(char *dst, const char *src);
static s32 uriSprintf(char *str, const char *fmt, ...);

/* Subroutine sub_00000000 - Address 0x00000000 */
static s32 isSchemeChar(u8 c)
{
    if (IS_ALNUM(c) || c == '+' || c == '-' || c == '.')
        return 1;
    return 0;
}

/* Subroutine sceUriEscape - Address 0x00000058 */
s32 sceUriEscape(char *out, u32 *require, u32 prepare, const char *in)
{
    u32 len = 0;
    s32 write = 1;
    s32 ret = 0;
    u8 c;

    if (_sceKernelCheckThreadStack() < PARSE_URI_ESCAPE_STACK)
        return PARSE_URI_ERROR_STACK;

    if (out == NULL) {
        write = 0;
        if (require == NULL) {
            ret = SCE_HTTP_ERROR_PARSE_URI_INVALID_VALUE;
            goto end;
        }
    }

    for (; (c = *in) != '\0'; in++) {
        if (g_uriCharClass[c] == URI_CHAR_ESCAPED) {
            len += 3;
            if (prepare < len && write == 1) {
                ret = SCE_HTTP_ERROR_PARSE_URI_OUT_OF_MEMORY;
                goto end;
            }
            if (write == 1) {
                out[0] = '%';
                out[1] = g_hexDigits[(u8)*in >> 4];
                out[2] = g_hexDigits[(u8)*in & 0xF];
                out += 3;
            }
        } else {
            len++;
            if (prepare < len && write == 1) {
                ret = SCE_HTTP_ERROR_PARSE_URI_OUT_OF_MEMORY;
                goto end;
            }
            if (write == 1)
                *(out++) = c;
        }
    }

    len++;
    if (prepare < len && write == 1) {
        ret = SCE_HTTP_ERROR_PARSE_URI_OUT_OF_MEMORY;
        goto end;
    }
    if (write == 1)
        *out = '\0';
    if (require != NULL)
        *require = len;

end:
    return ret;
}

/* Subroutine sceUriUnescape - Address 0x000001DC */
s32 sceUriUnescape(char *out, u32 *require, u32 prepare, const char *in)
{
    u32 len = 0;
    s32 write = 1;
    s32 ret;

    if (_sceKernelCheckThreadStack() < PARSE_URI_UNESCAPE_STACK)
        return PARSE_URI_ERROR_STACK;

    if (in == NULL)
        return SCE_HTTP_ERROR_PARSE_URI_INVALID_VALUE;

    if (out == NULL) {
        write = 0;
        if (require == NULL)
            return SCE_HTTP_ERROR_PARSE_URI_INVALID_VALUE;
    }

    ret = checkEscaped(in);
    if (ret < 0)
        return SCE_HTTP_ERROR_PARSE_URI_INVALID_URL;

    while (*in != '\0') {
        len++;
        if (prepare < len && write == 1)
            return SCE_HTTP_ERROR_PARSE_URI_OUT_OF_MEMORY;
        if (*in == '%') {
            if (write)
                *(out++) = hexValue(in[1]) * 16 + hexValue(in[2]);
            in += 3;
        } else {
            if (write)
                *(out++) = *in;
            in++;
        }
    }

    len++;
    if (prepare < len && write == 1)
        return SCE_HTTP_ERROR_PARSE_URI_OUT_OF_MEMORY;
    if (write)
        *out = '\0';
    if (require != NULL)
        *require = len;
    /* Returns the value of checkEscaped(), not 0. */
    return ret;
}

/* Inlined in sceUriParse(): the number of slashes src starts with. */
static inline s32 countSlashes(const char *src)
{
    s32 n;

    if (src == NULL)
        return SCE_HTTP_ERROR_PARSE_URI_INVALID_URL;
    for (n = 0; src[n] == '/'; n++)
        ;
    return n;
}

/* Subroutine sceUriParse - Address 0x00000374 */
s32 sceUriParse(SceHttpUriElement *el, const char *srcUrl, char *pool, u32 *require, u32 prepare)
{
    s32 write = 1;
    s32 noPort = 0;
    u32 len = 0;
    u32 passLen = 0;
    u32 userLen = 0;
    s32 hasScheme = 0;
    s32 hasColon = 0;
    u16 port;
    s32 ret;
    u32 used;
    s32 pos;

    if (_sceKernelCheckThreadStack() < PARSE_URI_PARSE_STACK)
        return PARSE_URI_ERROR_STACK;

    if (srcUrl == NULL)
        return SCE_HTTP_ERROR_PARSE_URI_INVALID_URL;

    if (pool == NULL || el == NULL) {
        write = 0;
        if (require == NULL)
            return SCE_HTTP_ERROR_PARSE_URI_INVALID_VALUE;
    }

    if (write == 1)
        sceKernelMemset(el, 0, sizeof *el);

    /* "scheme:" */
    ret = parseScheme(pool, srcUrl, &len, prepare, write);
    if (ret < 0)
        return ret;
    if (write == 1)
        el->scheme = pool;
    if (ret != 0)
        hasScheme = 1;
    pos = ret;
    used = len;

    /* "//", or an opaque URI */
    if (countSlashes(srcUrl + pos) >= 2 && hasScheme == 1)
        pos += 2;
    else if (write == 1)
        el->opaque = 1;

    /* "username:password@" */
    ret = parseUserinfo(srcUrl + pos, pool + used, prepare - used, &userLen, &passLen, write);
    if (ret < 0)
        return ret;
    if (write == 1) {
        el->username = pool + used;
        el->password = pool + used + userLen;
    }
    pos += ret;
    used += userLen + passLen;

    /* "hostname" */
    ret = parseHost(srcUrl + pos, pool + used, &len, prepare - used, write);
    if (ret < 0)
        return ret;
    if (write == 1)
        el->hostname = pool + used;
    pos += ret;
    used += len;

    /* ":port" */
    if (srcUrl[pos] == ':') {
        pos++;
        hasColon = 1;
    }
    if (hasColon == 1) {
        ret = parsePort(srcUrl + pos, &port);
        if (ret < 0)
            return ret;
        if (ret == 0)
            noPort = 1;
        else {
            if (write == 1)
                el->port = port;
            pos += ret;
        }
    }
    if ((hasColon == 0 || noPort) && write == 1) {
        defaultPort(el->scheme, &port);
        el->port = port;
    }

    /* "/path" */
    ret = parsePath(srcUrl + pos, pool + used, &len, prepare - used, write);
    if (ret < 0)
        return ret;
    if (write == 1)
        el->path = pool + used;
    pos += ret;
    used += len;

    /* "?query" */
    ret = parseQuery(srcUrl + pos, pool + used, &len, prepare - used, write);
    if (ret < 0)
        return ret;
    if (write == 1)
        el->query = pool + used;
    used += len;

    /* "#fragment" */
    ret = parseFragment(srcUrl + pos + ret, pool + used, &len, prepare - used, write);
    if (ret < 0)
        return ret;
    if (write == 1)
        el->fragment = pool + used;

    if (require != NULL)
        *require = used + len;
    return 0;
}

/* Subroutine sceUriBuild - Address 0x000006F0 */
s32 sceUriBuild(char *out, u32 *require, u32 prepare, const SceHttpUriElement *srcElement, u32 option)
{
    u32 size = 0;
    u32 pos = 0;
    s32 isDefault = 0;
    u16 port = 0;
    char portStr[16];
    s32 hasAt = 0;
    u32 schemeLen = 0;
    u32 hostLen = 0;
    u32 portLen = 0;
    u32 pathLen = 0;
    u32 queryLen = 0;
    u32 userLen = 0;
    u32 passLen = 0;
    u32 fragLen = 0;
    s32 write = 1;

    if (_sceKernelCheckThreadStack() < PARSE_URI_BUILD_STACK)
        return PARSE_URI_ERROR_STACK;

    if (srcElement == NULL)
        return SCE_HTTP_ERROR_PARSE_URI_INVALID_URL;

    if (out == NULL) {
        if (require == NULL)
            return SCE_HTTP_ERROR_PARSE_URI_INVALID_VALUE;
        write = 0;
    }

    /* Compute the size of the URI. */
    if ((option & SCE_HTTP_URI_BUILD_WITH_SCHEME) && srcElement->scheme != NULL) {
        schemeLen = uriStrlen(srcElement->scheme);
        size = schemeLen + 1;
    }
    if (srcElement->opaque != 1)
        size += 2;
    if ((option & SCE_HTTP_URI_BUILD_WITH_USERNAME) && srcElement->username != NULL
        && *srcElement->username != '\0') {
        userLen = uriStrlen(srcElement->username);
        size += userLen + 1;
        hasAt = 1;
    }
    if ((option & SCE_HTTP_URI_BUILD_WITH_PASSWORD) && srcElement->password != NULL
        && *srcElement->password != '\0') {
        passLen = uriStrlen(srcElement->password);
        size += passLen + 1;
        if (hasAt != 1) {
            /* Counts the user name (and '@') a second time if the user name was counted already. */
            hasAt = 1;
            size += userLen + 1;
        }
    }
    if ((option & SCE_HTTP_URI_BUILD_WITH_HOSTNAME) && srcElement->hostname != NULL) {
        hostLen = uriStrlen(srcElement->hostname);
        size += hostLen;
    }
    if (option & SCE_HTTP_URI_BUILD_WITH_PORT) {
        if (srcElement->scheme != NULL) {
            defaultPort(srcElement->scheme, &port);
            if (port != 0 || uriStrcasecmp(srcElement->scheme, "mailto") == 0)
                isDefault = (port == srcElement->port);
        }
        if (!isDefault && srcElement->port != 0) {
            uriSprintf(portStr, ":%d", srcElement->port);
            portLen = uriStrlen(portStr);
            size += portLen;
        }
    }
    if ((option & SCE_HTTP_URI_BUILD_WITH_PATH) && srcElement->path != NULL) {
        pathLen = uriStrlen(srcElement->path);
        size += pathLen;
    }
    if ((option & SCE_HTTP_URI_BUILD_WITH_QUERY) && srcElement->query != NULL) {
        queryLen = uriStrlen(srcElement->query);
        size += queryLen;
    }
    if ((option & SCE_HTTP_URI_BUILD_WITH_FRAGMENT) && srcElement->fragment != NULL) {
        fragLen = uriStrlen(srcElement->fragment);
        size += fragLen;
    }
    size++;
    if (require != NULL)
        *require = size;

    if (!write)
        return 0;
    if (prepare < size)
        return SCE_HTTP_ERROR_PARSE_URI_OUT_OF_MEMORY;

    /* Write the URI. */
    if ((option & SCE_HTTP_URI_BUILD_WITH_SCHEME) && srcElement->scheme != NULL && *srcElement->scheme != '\0') {
        sceKernelMemcpy(out, srcElement->scheme, schemeLen);
        pos = schemeLen;
        sceKernelMemcpy(out + pos, ":", 1);
        pos++;
    }
    if (srcElement->opaque != 1) {
        sceKernelMemcpy(out + pos, "//", 2);
        pos += 2;
    }
    if ((option & SCE_HTTP_URI_BUILD_WITH_USERNAME) && srcElement->username != NULL
        && *srcElement->username != '\0') {
        sceKernelMemcpy(out + pos, srcElement->username, userLen);
        pos += userLen;
    }
    if ((option & SCE_HTTP_URI_BUILD_WITH_PASSWORD) && srcElement->password != NULL
        && *srcElement->password != '\0') {
        sceKernelMemcpy(out + pos, ":", 1);
        sceKernelMemcpy(out + pos + 1, srcElement->password, passLen);
        pos += 1 + passLen;
    }
    if (hasAt == 1) {
        sceKernelMemcpy(out + pos, "@", 1);
        pos++;
    }
    if ((option & SCE_HTTP_URI_BUILD_WITH_HOSTNAME) && srcElement->hostname != NULL
        && *srcElement->hostname != '\0') {
        sceKernelMemcpy(out + pos, srcElement->hostname, hostLen);
        pos += hostLen;
    }
    if ((option & SCE_HTTP_URI_BUILD_WITH_PORT) && isDefault != 1) {
        sceKernelMemcpy(out + pos, portStr, portLen);
        pos += portLen;
    }
    if ((option & SCE_HTTP_URI_BUILD_WITH_PATH) && srcElement->path != NULL) {
        sceKernelMemcpy(out + pos, srcElement->path, pathLen);
        pos += pathLen;
    }
    if ((option & SCE_HTTP_URI_BUILD_WITH_QUERY) && srcElement->query != NULL) {
        sceKernelMemcpy(out + pos, srcElement->query, queryLen);
        pos += queryLen;
    }
    if ((option & SCE_HTTP_URI_BUILD_WITH_FRAGMENT) && srcElement->fragment != NULL) {
        sceKernelMemcpy(out + pos, srcElement->fragment, fragLen);
        pos += fragLen;
    }
    out[pos] = '\0';
    return 0;
}

/* Subroutine sceUriMerge - Address 0x00000C48 */
s32 sceUriMerge(char *mergedUrl, const char *url, const char *relativeUrl, u32 *require, u32 prepare, u32 option)
{
    SceHttpUriElement el;
    u32 urlRequire;
    u32 relRequire;
    u32 size;
    u32 off;
    char *path;
    s32 ret;

    if (_sceKernelCheckThreadStack() < PARSE_URI_MERGE_STACK)
        return PARSE_URI_ERROR_STACK;

    if (option != 0)
        return SCE_HTTP_ERROR_PARSE_URI_INVALID_VALUE;

    ret = sceUriParse(NULL, url, NULL, &urlRequire, 0);
    if (ret < 0)
        return ret;
    ret = sceUriParse(NULL, relativeUrl, NULL, &relRequire, 0);
    if (ret < 0)
        return ret;

    size = urlRequire + (uriStrlen(url) + uriStrlen(relativeUrl)) * 2 + 2;
    if (require != NULL)
        *require = size;
    if (mergedUrl == NULL)
        return 0;

    /* The check is the wrong way around: it fails when the buffer is larger than needed, not smaller. */
    if (size < prepare)
        return SCE_HTTP_ERROR_PARSE_URI_OUT_OF_MEMORY;

    /* The parts go after room for the merged URI. */
    off = uriStrlen(url) + uriStrlen(relativeUrl) + 1;
    ret = sceUriParse(&el, relativeUrl, mergedUrl + off, &relRequire, prepare - off);
    if (ret < 0)
        return ret;

    if (el.opaque == 0) {
        /* The relative URI is absolute. */
        uriStrcpy(mergedUrl, relativeUrl);
        if (require != NULL)
            *require = uriStrlen(relativeUrl) + 1;
        return 0;
    }

    ret = sceUriParse(&el, url, mergedUrl + off, &urlRequire, prepare - off);
    if (ret < 0)
        return ret;

    path = mergedUrl + off + urlRequire;
    uriStrcpy(path, el.path);
    ret = mergePath(path, relativeUrl);
    if (ret < 0)
        return ret;
    uriStrlen(path);
    el.path = path;

    ret = sceUriBuild(mergedUrl, NULL, prepare - uriStrlen(url) - uriStrlen(relativeUrl) - 1, &el,
        SCE_HTTP_URI_BUILD_WITH_SCHEME | SCE_HTTP_URI_BUILD_WITH_HOSTNAME | SCE_HTTP_URI_BUILD_WITH_PORT
        | SCE_HTTP_URI_BUILD_WITH_PATH | SCE_HTTP_URI_BUILD_WITH_USERNAME | SCE_HTTP_URI_BUILD_WITH_PASSWORD);
    if (ret >= 0)
        return 0;
    return ret;
}

/* Subroutine sceUriSweepPath - Address 0x00000E60 */
s32 sceUriSweepPath(char *dst, const char *src, u32 srcSize)
{
    if (_sceKernelCheckThreadStack() < PARSE_URI_SWEEP_PATH_STACK)
        return PARSE_URI_ERROR_STACK;

    return sweepPath(dst, src, srcSize);
}

/*
 * Checks that s only holds unreserved characters, '+' and %XX sequences. Returns the length of s plus 2 for each
 * %XX, or -1. The two hex digits are checked, then checked again as ordinary characters.
 */
/* Subroutine sub_00000EC0 - Address 0x00000EC0 */
static s32 checkEscaped(const char *s)
{
    s32 n = 0;
    u8 c;

    for (; *s != '\0'; s++) {
        if (*s == '%') {
            c = s[1];
            if (c == '\0' || !IS_HEX(c))
                return -1;
            c = s[2];
            if (c == '\0')
                return -1;
            n += 3;
            if (!IS_HEX(c))
                return -1;
        } else {
            if (*s != '+' && g_uriCharClass[(s32)*s] != URI_CHAR_UNRESERVED)
                return -1;
            n++;
        }
    }
    return n;
}

/*
 * Copies the "username:password@" of src into pool as two strings. Returns the number of characters it takes in
 * src, 0 if there is none (both strings then are empty).
 */
/* Subroutine sub_00000F94 - Address 0x00000F94 */
static s32 parseUserinfo(const char *src, char *pool, u32 poolSize, u32 *userLen, u32 *passLen, s32 write)
{
    s32 i;
    s32 end = 0;
    s32 hasColon = 0;
    s32 userCopy = 0;
    s32 passCopy;
    s32 found = 0;
    s32 c;

    *userLen = 0;
    *passLen = 0;
    if (src == NULL)
        return SCE_HTTP_ERROR_PARSE_URI_INVALID_URL;

    for (i = 0; src[i] != '\0'; i++) {
        if (src[i] == '@') {
            end = i + 1;
            found = 1;
            break;
        }
        if (!hasColon && src[i] == ':') {
            userCopy = i;
            hasColon = 1;
            *userLen = i + 1;
            continue;
        }
        c = (u8)src[i];
        if (IS_ALNUM(c) || c == '-' || c == '_' || c == '.' || c == '!' || c == '~' || c == '*' || c == '\''
            || c == '(' || c == ')')
            continue;
        if (c == '%' || c == ';' || c == ':' || c == '&' || c == '=' || c == '+' || c == '$' || c == ',')
            continue;
        break;
    }

    if (!found) {
        /* No userinfo: two empty strings. */
        *userLen = 1;
        *passLen = 1;
        if (write == 1) {
            if (poolSize < *userLen + 1)
                return SCE_HTTP_ERROR_PARSE_URI_OUT_OF_MEMORY;
            pool[1] = '\0';
            pool[0] = '\0';
        }
        return 0;
    }

    if (!hasColon) {
        *userLen = end;
        *passLen = 1;
        userCopy = end - 1;
        passCopy = 0;
    } else {
        *passLen = end - userCopy - 1;
        passCopy = end - userCopy - 2;
    }
    if (write == 1) {
        if (poolSize < *userLen + *passLen)
            return SCE_HTTP_ERROR_PARSE_URI_OUT_OF_MEMORY;
        sceKernelMemcpy(pool, src, userCopy);
        pool[userCopy] = '\0';
        sceKernelMemcpy(pool + *userLen, src + *userLen, passCopy);
        pool[*userLen + passCopy] = '\0';
    }
    return end;
}

/* Copies the scheme of src into pool. Returns the number of characters it takes in src (colon included), or 0. */
/* Subroutine sub_00001248 - Address 0x00001248 */
static s32 parseScheme(char *pool, const char *src, u32 *len, u32 poolSize, s32 write)
{
    s32 i = 0;
    s32 n;

    if (src == NULL)
        return SCE_HTTP_ERROR_PARSE_URI_INVALID_URL;

    n = uriStrlen(src);
    while (isSchemeChar(src[i]) == 1 && i != n)
        i++;

    if (!(CTYPE(src[0]) & CTYPE_DIGIT) && src[i] == ':') {
        *len = i + 1;
        if (write == 1) {
            if (poolSize < (u32)(i + 1))
                return SCE_HTTP_ERROR_PARSE_URI_OUT_OF_MEMORY;
            sceKernelMemcpy(pool, src, i);
            pool[i] = '\0';
        }
        return i + 1;
    }

    if (len != NULL)
        *len = 1;
    if (write == 1) {
        if (poolSize < 2)
            return SCE_HTTP_ERROR_PARSE_URI_OUT_OF_MEMORY;
        pool[0] = '\0';
    }
    return 0;
}

/* Copies the host name at the start of src into pool. Returns its length. */
/* Subroutine sub_00001394 - Address 0x00001394 */
static s32 parseHost(const char *src, char *pool, u32 *len, u32 poolSize, s32 write)
{
    s32 n = 0;
    u8 c;

    if (src == NULL)
        return SCE_HTTP_ERROR_PARSE_URI_INVALID_URL;

    if (src[0] != '.') {
        for (;; n++) {
            c = src[n];
            if (!(IS_ALNUM(c) || c == '.' || c == '-'))
                break;
        }
    }
    if (write == 1) {
        if (poolSize < (u32)(n + 1))
            return SCE_HTTP_ERROR_PARSE_URI_OUT_OF_MEMORY;
        sceKernelMemcpy(pool, src, n);
        pool[n] = '\0';
    }
    if (len != NULL)
        *len = n + 1;
    return n;
}

/* Gives the default port of a scheme (case is ignored), 0 if it has none. */
/* Subroutine sub_00001490 - Address 0x00001490 */
static void defaultPort(const char *scheme, u16 *port)
{
    char upper[128];
    s32 len;
    s32 i;

    if (scheme == NULL || (len = uriStrlen(scheme)) >= 128) {
        *port = 0;
        return;
    }
    for (i = 0; i < len; i++)
        upper[i] = scheme[i] - (((CTYPE(scheme[i]) >> 1) & 1) << 5);
    upper[i] = '\0';

    if (uriStrncmp(upper, "HTTPS", 5) == 0)
        *port = 443;
    else if (uriStrncmp(upper, "HTTP", 4) == 0)
        *port = 80;
    else if (uriStrncmp(upper, "FTP", 3) == 0)
        *port = 21;
    else if (uriStrncmp(upper, "SVN+SSH", 7) == 0)
        *port = 22;
    else if (uriStrncmp(upper, "IMAP", 4) == 0)
        *port = 143;
    else if (uriStrncmp(upper, "GOPHER", 6) == 0)
        *port = 70;
    else if (uriStrncmp(upper, "RTSP", 4) == 0)
        *port = 554;
    else
        *port = (uriStrncmp(upper, "SSH", 3) == 0) ? 22 : 0;
}

/* Copies the path at the start of src (up to '?' or '#') into pool and sweeps it. Returns its length. */
/* Subroutine sub_0000160C - Address 0x0000160C */
static s32 parsePath(const char *src, char *pool, u32 *len, u32 poolSize, s32 write)
{
    s32 n = 0;

    if (src == NULL)
        return SCE_HTTP_ERROR_PARSE_URI_INVALID_URL;

    while (src[n] != '?' && src[n] != '#' && src[n] != '\0')
        n++;
    if (write == 1) {
        if (poolSize < (u32)(n + 1))
            return SCE_HTTP_ERROR_PARSE_URI_OUT_OF_MEMORY;
        sceKernelMemcpy(pool, src, n);
        pool[n] = '\0';
        sweepPath(pool, src, n + 1);
    }
    if (len != NULL)
        *len = n + 1;
    return n;
}

/* Copies the fragment (the rest of src) into pool. Returns its length. */
/* Subroutine sub_000016EC - Address 0x000016EC */
static s32 parseFragment(const char *src, char *pool, u32 *len, u32 poolSize, s32 write)
{
    s32 n = 0;

    if (src == NULL)
        return SCE_HTTP_ERROR_PARSE_URI_INVALID_URL;

    while (src[n] != '\0')
        n++;
    if (write == 1) {
        if (poolSize < (u32)(n + 1))
            return SCE_HTTP_ERROR_PARSE_URI_OUT_OF_MEMORY;
        sceKernelMemcpy(pool, src, n);
        pool[n] = '\0';
    }
    if (len != NULL)
        *len = n + 1;
    return n;
}

/* Reads the port at the start of src, which must end with '/' or the string. Returns the number of digits. */
/* Subroutine sub_00001790 - Address 0x00001790 */
static s32 parsePort(const char *src, u16 *port)
{
    s32 i;
    u32 val = 0;

    *port = 0;
    if (src == NULL)
        return SCE_HTTP_ERROR_PARSE_URI_INVALID_URL;

    for (i = 0; i < 6; i++) {
        if (!(CTYPE(src[i]) & CTYPE_DIGIT)) {
            if (val > 0x10000 || (src[i] != '/' && src[i] != '\0'))
                return SCE_HTTP_ERROR_PARSE_URI_INVALID_URL;
            *port = val;
            return i;
        }
        val = val * 10 + src[i] - '0';
    }
    return SCE_HTTP_ERROR_PARSE_URI_INVALID_URL;
}

/* Copies the query at the start of src (up to '#') into pool. Returns its length. */
/* Subroutine sub_00001830 - Address 0x00001830 */
static s32 parseQuery(const char *src, char *pool, u32 *len, u32 poolSize, s32 write)
{
    s32 n = 0;

    if (src == NULL)
        return SCE_HTTP_ERROR_PARSE_URI_INVALID_URL;

    while (src[n] != '#' && src[n] != '\0')
        n++;
    if (write == 1) {
        if (poolSize < (u32)(n + 1))
            return SCE_HTTP_ERROR_PARSE_URI_OUT_OF_MEMORY;
        sceKernelMemcpy(pool, src, n);
        pool[n] = '\0';
    }
    if (len != NULL)
        *len = n + 1;
    return n;
}

/* Replaces the last segment of the path base with rel, or all of it if rel starts with a slash. */
/* Subroutine sub_000018E4 - Address 0x000018E4 */
static s32 mergePath(char *base, const char *rel)
{
    char *p = uriStrrchr(base, '/');

    if (p == NULL) {
        base[0] = '/';
        base[1] = '\0';
    } else
        p[1] = '\0';
    if (*rel == '/')
        base[0] = '\0';
    uriStrcat(base, rel);
    return 0;
}

/* Copies the path src (of size bytes, NUL included) into dst, resolving its "./" and "../" segments. */
/* Subroutine sub_00001968 - Address 0x00001968 */
static s32 sweepPath(char *dst, const char *src, u32 size)
{
    u32 i;
    u32 n;
    char *cur;
    const char *p;
    char *slash;

    if (size == 0)
        return 0;

    if (src[0] != '/') {
        sceKernelMemcpy(dst, src, size - 1);
        dst[size - 1] = '\0';
        return 0;
    }

    dst[0] = '/';
    dst[1] = '\0';
    cur = dst;
    for (i = 1; i < size - 1; ) {
        p = src + i;
        if (p[0] == '.' && p[1] == '.' && p[2] == '/') {
            /* "../": drop the last segment. */
            if (cur != dst) {
                *cur = '\0';
                cur = uriStrrchr(dst, '/');
                if (cur != NULL)
                    cur[1] = '\0';
            }
            i += 3;
        } else if (p[0] == '.' && p[1] == '/') {
            /* "./" */
            i += 2;
        } else {
            slash = uriStrchr(p, '/');
            n = size - i - 1;
            if (slash != NULL) {
                n = slash - p + 1;
                if (size - i - 1 < n)
                    n = size - i - 1;
            }
            sceKernelMemcpy(cur + 1, p, n);
            cur += n;
            cur[1] = '\0';
            i += n;
        }
    }
    return 0;
}

/* Subroutine sub_00001AE8 - Address 0x00001AE8 */
static s32 hexValue(char c)
{
    u8 v = c;

    if ((u8)(v - '0') < 10)
        return v - '0';
    if ((u32)(v - 'A') < 6)
        return v - 'A' + 10;
    if ((u32)(v - 'a') < 6)
        return v - 'a' + 10;
    return -1;
}

/* Statically linked libc. */

/* Subroutine sub_00001B28 - Address 0x00001B28 */
static s32 uriTolower(s32 c)
{
    if ((g_ctype[c + 1] & CTYPE_UPPER) == 0)
        return c;
    return (char)c + 32;
}

/* Subroutine sub_00001B54 - Address 0x00001B54 */
static s32 uriLookCtypeTable(s32 c)
{
    return (s8)g_ctype[c + 1];
}

/* Subroutine sub_00001B68 - Address 0x00001B68 */
static s32 uriStrcat(char *dst, const char *src)
{
    s32 dstLen;
    s32 srcLen;
    char *d;
    char c;

    if (dst == NULL || src == NULL)
        return 0;
    dstLen = uriStrlen(dst);
    srcLen = uriStrlen(src);
    if (dst + dstLen == src + srcLen)
        return 0;
    d = dst;
    while (*(d++) != '\0')
        ;
    d--;
    do {
        c = *(src++);
        *(d++) = c;
    } while (c != '\0');
    return (s32)dst;
}

/* Subroutine sub_00001C08 - Address 0x00001C08 */
static s32 uriStrcasecmp(const char *s1, const char *s2)
{
    if (s1 != NULL && s2 != NULL) {
        for (;;) {
            if (uriTolower(*s1) != uriTolower(*s2))
                return uriTolower(*s1) - uriTolower(*s2);
            if (*(s1++) == '\0')
                return 0;
            s2++;
        }
    }
    if (s1 == s2)
        return 0;
    if (s1 != NULL)
        return 1;
    return -1;
}

/* Subroutine sub_00001CB4 - Address 0x00001CB4 */
static u32 uriStrlen(const char *s)
{
    u32 len = 0;

    if (s == NULL)
        return 0;
    while (*(s++) != '\0')
        len++;
    return len;
}

/* Subroutine sub_00001CE8 - Address 0x00001CE8 */
static s32 uriStrncmp(const char *s1, const char *s2, s32 n)
{
    if (s1 != NULL && s2 != NULL) {
        if ((--n) < 0)
            return 0;
        while (*(s1++) == *(s2++)) {
            if (*(s1 - 1) == '\0' || (--n) < 0)
                return 0;
        }
        if (n < 0)
            return 0;
        return *(s1 - 1) - *(s2 - 1);
    }
    if (s1 == s2)
        return 0;
    if (s1 != NULL)
        return 1;
    return -1;
}

/* Subroutine sub_00001D84 - Address 0x00001D84 */
static char *uriStrchr(const char *s, char c)
{
    if (s == NULL)
        return NULL;
    for (; *s != c; s++) {
        if (*s == '\0')
            return NULL;
    }
    return (char *)s;
}

/* Subroutine sub_00001DB4 - Address 0x00001DB4 */
static char *uriStrrchr(const char *s, char c)
{
    const char *cur = s;

    if (s == NULL)
        return NULL;
    while (*(cur++) != '\0')
        ;
    cur--;
    for (; *cur != c; cur--) {
        if (cur <= s)
            return NULL;
    }
    return (char *)cur;
}

/* Subroutine sub_00001DFC - Address 0x00001DFC */
static char *uriStrcpy(char *dst, const char *src)
{
    char *cur = dst;
    char c;

    if (dst == NULL || src == NULL)
        return NULL;
    do {
        c = *(src++);
        *(cur++) = c;
    } while (c != '\0');
    return dst;
}

static s32 uriPrnt(prnt_callback cb, void *ctx, const char *fmt, va_list args);
static void uriSprintfChar(char **ctx, s32 c);

/* Subroutine sub_00001E34 - Address 0x00001E34 */
static s32 uriSprintf(char *str, const char *fmt, ...)
{
    va_list ap;
    char *ctx[1];
    s32 ret;

    va_start(ap, fmt);
    ctx[0] = str;
    ret = uriPrnt((prnt_callback)uriSprintfChar, ctx, fmt, ap);
    va_end(ap);
    return ret;
}

static void *uriMemchr(const void *s, char c, s32 n);

/* Subroutine sub_00001E80 - Address 0x00001E80 */
static s32 uriPrnt(prnt_callback cb, void *ctx, const char *fmt, va_list args)
{
    const char *ciphers;
    s32 count = 0;
    char string[21];

    if (fmt == NULL)
        return 0;
    cb(ctx, 0x200);
    ciphers = "0123456789abcdef";

    for (;;) {
        if (*fmt == '\0') {
            cb(ctx, 0x201);
            return count;
        }
        if (*fmt == '%') {
            s32 flag = 0;
            s32 precision = -1;
            s32 usedPrecision = 0;
            s32 numAlign = 0;
            s32 sign = '\0';
            u32 base;
            u32 number;
            s32 stringLen;
            char *s;
            s32 len;
            s32 maxSize;
            s32 i;

            do {
                fmt++;
                switch (*fmt) {
                case ' ':
                    if (sign == '\0')
                        sign = ' ';
                    continue;

                case '\0':
                    cb(ctx, 0x201);
                    return count;

                case '#':
                    flag |= 8;
                    continue;

                case '*':
                    numAlign = va_arg(args, s32);
                    if (numAlign >= 0)
                        continue;
                    numAlign = -numAlign;
                    /* FALLTHRU */

                case '-':
                    flag |= 0x10;
                    continue;

                case '+':
                    sign = '+';
                    continue;

                case '.':
                    precision = 0;
                    if (*(++fmt) == '*')
                        precision = va_arg(args, s32);
                    else {
                        for (;;) {
                            if (*fmt < 0)
                                break;
                            if ((uriLookCtypeTable(*fmt) & CTYPE_DIGIT) == 0)
                                break;
                            precision = precision * 10 + *(fmt++) - '0';
                        }
                        fmt--;
                    }
                    precision = pspMax(precision, -1);
                    continue;

                case '0':
                    flag |= 0x20;
                    continue;

                case '1': case '2': case '3':
                case '4': case '5': case '6':
                case '7': case '8': case '9': {
                    s32 cur = 0;

                    for (;;) {
                        cur = cur * 10 + *fmt - '0';
                        if (*(++fmt) < 0)
                            break;
                        if ((uriLookCtypeTable(*fmt) & CTYPE_DIGIT) == 0)
                            break;
                    }
                    fmt--;
                    numAlign = cur;
                }
                    continue;

                case 'D':
                    flag |= 1;
                    /* FALLTHRU */

                case 'd':
                case 'i':
                    if ((flag & 1) == 0)
                        number = va_arg(args, s32);
                    else
                        number = va_arg(args, s32);
                    if ((s32)number < 0) {
                        sign = '-';
                        number = -number;
                    }
                    base = 10;
                    goto print_base;

                case 'L':
                    flag |= 2;
                    continue;

                case 'O':
                    flag |= 1;
                    /* FALLTHRU */

                case 'o':
                    base = 8;
                    goto print_base_unsigned;

                case 'U':
                    flag |= 1;
                    /* FALLTHRU */

                case 'u':
                    base = 10;
                    goto print_base_unsigned;

                case 'X':
                    ciphers = "0123456789ABCDEF";
                    /* FALLTHRU */

                case 'x':
                    if ((flag & 1) == 0)
                        number = va_arg(args, u32);
                    else
                        number = va_arg(args, u32);
                    base = 16;
                    if (((flag >> 3) & 1) && number != 0)
                        flag |= 0x40;
                    sign = '\0';
                    goto print_base;

                case 'c':
                    s = string;
                    stringLen = 1;
                    sign = '\0';
                    string[0] = (char)va_arg(args, s32);
                    goto print_string;

                case 'h':
                    flag |= 4;
                    continue;

                case 'l':
                    flag |= 1;
                    continue;

                case 'n':
                    if ((flag & 1) == 0 && (flag & 4) != 0)
                        *va_arg(args, s16 *) = count;
                    else
                        *va_arg(args, s32 *) = count;
                    break;

                case 'p':
                    base = 16;
                    number = va_arg(args, u32);
                    sign = '\0';
                    goto print_base;

                case 's':
                    s = va_arg(args, char *);
                    if (s == NULL)
                        s = "(null)";
                    if (precision < 0)
                        stringLen = uriStrlen(s);
                    else {
                        char *cur = uriMemchr(s, '\0', precision);

                        stringLen = precision;
                        if (cur != NULL) {
                            stringLen = cur - s;
                            if (precision < cur - s)
                                stringLen = precision;
                        }
                    }
                    sign = '\0';
                    goto print_string;

                default:
                    cb(ctx, *fmt);
                    count++;
                    break;
                }
                break;

print_base_unsigned:
                if ((flag & 1) == 0)
                    number = va_arg(args, u32);
                else
                    number = va_arg(args, u32);
                sign = '\0';

print_base:
                usedPrecision = precision;
                s = &string[21];
                if (precision >= 0)
                    flag &= ~0x20;
                if (number != 0 || precision != 0) {
                    char lastC;

                    do {
                        lastC = ciphers[number % base];
                        number /= base;
                        *(--s) = lastC;
                    } while (number != 0);
                    ciphers = "0123456789abcdef";
                    if (((flag >> 3) & 1) && base == 8 && lastC != '0')
                        *(--s) = '0';
                }
                stringLen = &string[21] - s;

print_string:
                len = stringLen;
                if (sign != '\0')
                    len = stringLen + 1;
                if ((flag & 0x40) != 0)
                    len += 2;
                maxSize = pspMax(len, usedPrecision);
                if ((flag & 0x30) == 0 && numAlign != 0) {
                    for (i = 0; i < numAlign - maxSize; i++)
                        cb(ctx, ' ');
                }
                if (sign != '\0')
                    cb(ctx, sign);
                if ((flag & 0x40) != 0) {
                    cb(ctx, '0');
                    cb(ctx, *fmt);
                }
                if ((flag & 0x30) == 0x20) {
                    for (i = 0; i < numAlign - maxSize; i++)
                        cb(ctx, '0');
                }
                for (i = 0; i < usedPrecision - len; i++)
                    cb(ctx, '0');
                for (i = 0; i < stringLen; i++)
                    cb(ctx, *(s++));
                if ((flag & 0x10) != 0) {
                    for (i = 0; i < numAlign - maxSize; i++)
                        cb(ctx, ' ');
                }
                count += pspMax(maxSize, numAlign);
            } while (0);
        } else {
            cb(ctx, *fmt);
            count++;
        }
        fmt++;
    }
}

/* Subroutine sub_00002590 - Address 0x00002590 */
static void uriSprintfChar(char **ctx, s32 c)
{
    if (c < 256)
        *((*ctx)++) = c;
    else
        **ctx = '\0';
}

/* Subroutine sub_000025B8 - Address 0x000025B8 */
static void *uriMemchr(const void *s, char c, s32 n)
{
    const char *cur = s;

    if (s != NULL) {
        while ((n--) > 0) {
            if (*cur == c)
                return (void *)cur;
            cur++;
        }
    }
    return NULL;
}
