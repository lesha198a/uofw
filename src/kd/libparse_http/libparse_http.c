/* Copyright (C) 2011 - 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * uOFW/trunk/src/kd/libparse_http/libparse_http.c
 *
 * SceParseHTTPheader_Library (libparse_http.prx): user-mode helpers that parse the status line and the header
 * fields of an HTTP response. The module has no start/stop entry and only calls _sceKernelCheckThreadStack;
 * the string and character-class helpers are linked into it statically.
 */

#include <common_imp.h>

#include <usersystemlib_kernel.h>

#include <net/lib_http.h>
#include <net/lib_parse_http.h>

#include "libc.h"

SCE_MODULE_INFO("SceParseHTTPheader_Library", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 1);
SCE_SDK_VERSION(SDK_VERSION);

/* Returned when the calling thread has too little stack left. Its SCE name is unknown (0x8041xxxx are net errors). */
#define PARSE_HTTP_ERROR_STACK            0x80410005

/* Minimum stack space (in bytes) the exports want left before running. */
#define PARSE_HTTP_STATUS_LINE_STACK      992
#define PARSE_HTTP_RESPONSE_HEADER_STACK  960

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

#define IS_DIGIT(c)     (CTYPE(c) & CTYPE_DIGIT)
#define IS_SPACE(c)     (CTYPE(c) & CTYPE_SPACE)

/* 0x00000840 */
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

static s32 parseHttpVersion(const char *line, u32 len, s32 *major, s32 *minor);
static s32 parseHttpStatusCode(const char *line, u32 len, s32 *code);
static s32 parseHttpReasonPhrase(const char *line, u32 len, const char **phrase, u32 *phraseLen);
static s32 parseHttpStrncasecmp(const char *s1, const char *s2, u32 n);

/* Subroutine sceParseHttpStatusLine - Address 0x00000000 */
s32 sceParseHttpStatusLine(const char *statusLine, u32 lineLen, s32 *httpVersionMajor, s32 *httpVersionMinor,
    s32 *statusCode, const char **reasonPhrase, u32 *phraseLen)
{
    s32 ret;
    const char *cur = statusLine;

    if (_sceKernelCheckThreadStack() < PARSE_HTTP_STATUS_LINE_STACK)
        return PARSE_HTTP_ERROR_STACK;

    if (statusLine == NULL)
        return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;

    if (httpVersionMajor == NULL || httpVersionMinor == NULL || statusCode == NULL || reasonPhrase == NULL
        || phraseLen == NULL)
        return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_VALUE;

    /* "HTTP/<major>.<minor> " */
    ret = parseHttpVersion(cur, lineLen, httpVersionMajor, httpVersionMinor);
    if (ret < 0)
        return ret;
    cur += ret;
    lineLen -= ret;

    /* "<3 digits>" */
    ret = parseHttpStatusCode(cur, lineLen, statusCode);
    if (ret < 0)
        return ret;
    cur += ret;
    lineLen -= ret;

    /* The rest of the line, up to (and without) "\r\n" or "\n". */
    ret = parseHttpReasonPhrase(cur, lineLen, reasonPhrase, phraseLen);
    if (ret < 0)
        return ret;
    cur += ret;

    /* Size of the whole status line, including its line ending. */
    return cur - statusLine;
}

/* Subroutine sceParseHttpResponseHeader - Address 0x00000118 */
s32 sceParseHttpResponseHeader(const char *header, u32 headerLen, const char *fieldName, const char **fieldValue,
    u32 *valueLen)
{
    u32 i;
    u32 start;
    SceBool lineStart = SCE_TRUE;
    SceBool crlf = SCE_FALSE;
    SceBool found = SCE_FALSE;

    if (_sceKernelCheckThreadStack() < PARSE_HTTP_RESPONSE_HEADER_STACK)
        return PARSE_HTTP_ERROR_STACK;

    if (header == NULL)
        return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;

    if (fieldName == NULL || fieldValue == NULL || valueLen == NULL)
        return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_VALUE;

    /* Look for a line starting with "<fieldName>:" (case insensitive), skipping continuation lines. */
    for (i = 0; i < headerLen; i++) {
        if (lineStart) {
            lineStart = SCE_FALSE;
            if (!IS_SPACE(header[i]) && parseHttpStrlen(fieldName) < headerLen - i
                && parseHttpStrncasecmp(fieldName, &header[i], parseHttpStrlen(fieldName)) == 0
                && header[i + parseHttpStrlen(fieldName)] == ':') {
                found = SCE_TRUE;
                i += parseHttpStrlen(fieldName);
                break;
            }
        }
        if (header[i] == '\n')
            lineStart = SCE_TRUE;
    }
    if (!found)
        return SCE_HTTP_ERROR_PARSE_HTTP_NOT_FOUND;
    if (headerLen < i || header[i] != ':')
        return SCE_HTTP_ERROR_PARSE_HTTP_NOT_FOUND;
    i++;

    /* Skip the white space after the colon. */
    for (; i < headerLen; i++) {
        if (!IS_SPACE(header[i]))
            break;
    }

    /*
     * The value ends at the first line ending that is not followed by a continuation line (one starting with a
     * space or tab), or at the end of the buffer. Once a "\r\n" was seen (the check skips index 1, not index 0),
     * the last line ending is taken to be "\r\n" as well.
     */
    start = i;
    for (; i < headerLen; i++) {
        if (header[i] == '\n') {
            if (i != 1 && header[i - 1] == '\r')
                crlf = SCE_TRUE;
            if (i + 1 < headerLen && header[i + 1] != ' ' && header[i + 1] != '\t') {
                headerLen = i - (crlf == SCE_TRUE);
                i = headerLen;
                break;
            }
        }
    }

    *fieldValue = header + start;
    *valueLen = headerLen - start;

    /* Offset of the end of the value (its line ending) in the header. */
    return i;
}

/*
 * Parses "HTTP/<major>.<minor> " (at least one digit each) and returns its length, space included.
 * Stops on the first non-digit, without checking it against len.
 */
/* Subroutine parseHttpVersion - Address 0x000003A0 */
static s32 parseHttpVersion(const char *line, u32 len, s32 *major, s32 *minor)
{
    s32 i;
    s32 ret;

    *major = 0;
    *minor = 0;

    if (len < 9) {
        ret = SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;
        goto end;
    }
    ret = parseHttpStrncmp(line, "HTTP/", 5);
    if (ret != 0) {
        ret = SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;
        goto end;
    }

    i = 5;
    if (!IS_DIGIT(line[i])) {
        ret = SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;
        goto end;
    }
    while (IS_DIGIT(line[i])) {
        *major = *major * 10 + line[i] - '0';
        i++;
    }

    if (line[i] != '.') {
        ret = SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;
        goto end;
    }
    i++;

    if (!IS_DIGIT(line[i])) {
        ret = SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;
        goto end;
    }
    while (IS_DIGIT(line[i])) {
        *minor = *minor * 10 + line[i] - '0';
        i++;
    }

    if (line[i] != ' ') {
        ret = SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;
        goto end;
    }
    i++;
    ret = i;
end:
    return ret;
}

/* Parses the three-digit status code (what follows it is not checked) and returns its length, 3. */
/* Subroutine parseHttpStatusCode - Address 0x00000510 */
static s32 parseHttpStatusCode(const char *line, u32 len, s32 *code)
{
    s32 ret;

    if (len < 4) {
        ret = SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;
        goto end;
    }
    if (!IS_DIGIT(line[0]) || !IS_DIGIT(line[1]) || !IS_DIGIT(line[2])) {
        ret = SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;
        goto end;
    }

    *code = (line[0] - '0') * 100 + (line[1] - '0') * 10 + (line[2] - '0');
    ret = 3;
end:
    return ret;
}

/*
 * Returns the text up to the first "\n" (without "\r\n" or "\n") and the length up to after the "\n".
 * Reads up to line[len], one byte past len.
 */
/* Subroutine parseHttpReasonPhrase - Address 0x0000061C */
static s32 parseHttpReasonPhrase(const char *line, u32 len, const char **phrase, u32 *phraseLen)
{
    u32 i;
    SceBool cr;
    SceBool found;

    i = 0;
    cr = SCE_FALSE;
    found = SCE_FALSE;
    for (; i <= len; i++) {
        if (line[i] == '\n') {
            if (i != 0 && line[i - 1] == '\r')
                cr = SCE_TRUE;
            found = SCE_TRUE;
            break;
        }
    }
    if (!found)
        return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;
    if (cr)
        *phraseLen = i - 1;
    else
        *phraseLen = i;
    *phrase = line;
    return i + 1;
}

/* strncasecmp() with ASCII case folding (lower case to upper case) through g_ctype. */
/* Subroutine parseHttpStrncasecmp - Address 0x000005A0 */
static s32 parseHttpStrncasecmp(const char *s1, const char *s2, u32 n)
{
    u32 i;
    s32 c1;
    s32 c2;
    s32 diff;

    diff = 0;
    for (i = 0; i < n; i++) {
        c1 = *s1 - ((CTYPE(*s1) & CTYPE_LOWER) ? 32 : 0);
        c2 = *s2 - ((CTYPE(*s2) & CTYPE_LOWER) ? 32 : 0);
        diff = c1 - c2;
        if (diff != 0)
            return diff;
        if (*s1 == '\0')
            return 0;
        s1++;
        s2++;
    }
    return diff;
}
