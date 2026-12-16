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
#define CTYPE(c)        (g_ctype[(s32)(c) + 1])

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
static u32 parseHttpStrlen(const char *s);
static s32 parseHttpStrncmp(const char *s1, const char *s2, s32 n);

/* Subroutine sceParseHttpStatusLine - Address 0x00000000 */
s32 sceParseHttpStatusLine(const char *statusLine, u32 lineLen, s32 *httpVersionMajor, s32 *httpVersionMinor,
    s32 *statusCode, const char **reasonPhrase, u32 *phraseLen)
{
    s32 ret;
    const char *cur;

    if (_sceKernelCheckThreadStack() < PARSE_HTTP_STATUS_LINE_STACK)
        return PARSE_HTTP_ERROR_STACK;

    if (statusLine == NULL)
        return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;

    if (httpVersionMajor == NULL || httpVersionMinor == NULL || statusCode == NULL || reasonPhrase == NULL
        || phraseLen == NULL)
        return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_VALUE;

    /* "HTTP/<major>.<minor> " */
    ret = parseHttpVersion(statusLine, lineLen, httpVersionMajor, httpVersionMinor);
    lineLen -= ret;
    if (ret < 0)
        return ret;
    cur = statusLine + ret;

    /* "<3 digits>" */
    ret = parseHttpStatusCode(cur, lineLen, statusCode);
    if (ret < 0)
        return ret;
    cur += ret;

    /* The rest of the line, up to (and without) "\r\n" or "\n". */
    ret = parseHttpReasonPhrase(cur, lineLen - ret, reasonPhrase, phraseLen);
    if (ret < 0)
        return ret;

    /* Size of the whole status line, including its line ending. */
    return cur + ret - statusLine;
}

/* Subroutine sceParseHttpResponseHeader - Address 0x00000118 */
s32 sceParseHttpResponseHeader(const char *header, u32 headerLen, const char *fieldName, const char **fieldValue,
    u32 *valueLen)
{
    u32 i;
    u32 start;
    u32 next;
    const char *cur;
    SceBool lineStart;
    SceBool crlf;

    lineStart = SCE_TRUE;
    crlf = SCE_FALSE;

    if (_sceKernelCheckThreadStack() < PARSE_HTTP_RESPONSE_HEADER_STACK)
        return PARSE_HTTP_ERROR_STACK;

    if (header == NULL)
        return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;

    if (fieldName == NULL || fieldValue == NULL)
        return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_VALUE;

    if (valueLen == NULL)
        return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_VALUE;

    /* Look for a line starting with "<fieldName>:" (case insensitive), skipping continuation lines. */
    for (i = 0; i < headerLen; i++) {
        cur = &header[i];
        if (lineStart) {
            lineStart = SCE_FALSE;
            if (!IS_SPACE(*cur) && parseHttpStrlen(fieldName) < headerLen - i
                && parseHttpStrncasecmp(fieldName, cur, parseHttpStrlen(fieldName)) == 0
                && header[i + parseHttpStrlen(fieldName)] == ':')
                break;
        }
        if (*cur == '\n')
            lineStart = SCE_TRUE;
    }
    if (i >= headerLen)
        return SCE_HTTP_ERROR_PARSE_HTTP_NOT_FOUND;

    i += parseHttpStrlen(fieldName);
    if (headerLen < i || header[i] != ':')
        return SCE_HTTP_ERROR_PARSE_HTTP_NOT_FOUND;
    i++;

    /* Skip the white space after the colon. */
    while (i < headerLen && IS_SPACE(header[i]))
        i++;

    /*
     * The value ends at the first line ending that is not followed by a continuation line (one starting with a
     * space or tab), or at the end of the buffer. Once a "\r\n" was seen (the check skips index 1, not index 0),
     * the last line ending is taken to be "\r\n" as well.
     */
    start = i;
    while (i < headerLen) {
        next = i + 1;
        if (header[i] == '\n') {
            if (i != 1 && header[i - 1] == '\r')
                crlf = SCE_TRUE;
            if (next < headerLen && header[i + 1] != ' ' && header[i + 1] != '\t') {
                i -= (crlf == SCE_TRUE);
                headerLen = i;
                break;
            }
        }
        i = next;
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
/* Subroutine sub_000003A0 - Address 0x000003A0 */
static s32 parseHttpVersion(const char *line, u32 len, s32 *major, s32 *minor)
{
    s32 i;

    *major = 0;
    *minor = 0;

    if (len < 9)
        return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;

    if (parseHttpStrncmp(line, "HTTP/", 5) != 0)
        return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;

    i = 5;
    if (!IS_DIGIT(line[i]))
        return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;
    do
        *major = *major * 10 + line[i++] - '0';
    while (IS_DIGIT(line[i]));

    if (line[i++] != '.')
        return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;

    if (!IS_DIGIT(line[i]))
        return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;
    do
        *minor = *minor * 10 + line[i++] - '0';
    while (IS_DIGIT(line[i]));

    if (line[i] != ' ')
        return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;

    return i + 1;
}

/* Parses the three-digit status code (what follows it is not checked) and returns its length, 3. */
/* Subroutine sub_00000510 - Address 0x00000510 */
static s32 parseHttpStatusCode(const char *line, u32 len, s32 *code)
{
    if (len < 4)
        return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;

    if (!IS_DIGIT(line[0]) || !IS_DIGIT(line[1]) || !IS_DIGIT(line[2]))
        return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;

    *code = (line[0] - '0') * 100 + (line[1] - '0') * 10 + (line[2] - '0');
    return 3;
}

/*
 * Returns the text up to the first "\n" (without "\r\n" or "\n") and the length up to after the "\n".
 * Reads up to line[len], one byte past len.
 */
/* Subroutine sub_0000061C - Address 0x0000061C */
static s32 parseHttpReasonPhrase(const char *line, u32 len, const char **phrase, u32 *phraseLen)
{
    u32 i;
    SceBool cr;

    cr = SCE_FALSE;
    for (i = 0; i <= len; i++) {
        if (line[i] == '\n') {
            if (i != 0)
                cr = (line[i - 1] == '\r');
            if (cr)
                *phraseLen = i - 1;
            else
                *phraseLen = i;
            *phrase = line;
            return i + 1;
        }
    }
    return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;
}

/* strncasecmp() with ASCII case folding (lower case to upper case) through g_ctype. */
/* Subroutine sub_000005A0 - Address 0x000005A0 */
static s32 parseHttpStrncasecmp(const char *s1, const char *s2, u32 n)
{
    u32 i;
    s32 c1;
    s32 c2;
    s32 diff;

    diff = 0;
    for (i = 0; i < n; i++) {
        c1 = *s1++;
        c2 = *s2++;
        diff = (c1 - ((CTYPE(c1) & CTYPE_LOWER) ? 32 : 0)) - (c2 - ((CTYPE(c2) & CTYPE_LOWER) ? 32 : 0));
        if (diff != 0)
            return diff;
        if (c1 == '\0')
            return 0;
    }
    return diff;
}

/* Subroutine sub_00000698 - Address 0x00000698 */
static u32 parseHttpStrlen(const char *s)
{
    u32 len;

    if (s == NULL)
        return 0;

    len = 0;
    while (*s++ != '\0')
        len++;
    return len;
}

/* Subroutine sub_000006CC - Address 0x000006CC */
static s32 parseHttpStrncmp(const char *s1, const char *s2, s32 n)
{
    char c;

    if (s1 == NULL || s2 == NULL) {
        if (s1 == s2)
            return 0;
        return (s1 != NULL) ? 1 : -1;
    }

    while (--n >= 0) {
        c = *s1;
        if (c != *s2++)
            return c - s2[-1];
        s1++;
        if (c == '\0')
            return 0;
    }
    return 0;
}
