/* Copyright (C) 2011 - 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/net/lib_parse_http.h
 *
 * SceParseHTTPheader_Library (libparse_http.prx): parsing of HTTP response status lines and header fields.
 */

#ifndef LIB_PARSE_HTTP_H
#define LIB_PARSE_HTTP_H

#include <common/types.h>

/**
 * Parses the status line of an HTTP response, "HTTP/<major>.<minor> <code><reason phrase>\r\n".
 * The status code must be exactly three digits; the reason phrase is everything after them (a separating space
 * included) up to the line ending.
 *
 * @param statusLine The status line.
 * @param lineLen The size of the buffer holding statusLine.
 * @param httpVersionMajor Receives the major HTTP version.
 * @param httpVersionMinor Receives the minor HTTP version.
 * @param statusCode Receives the status code.
 * @param reasonPhrase Receives a pointer to the reason phrase, inside statusLine.
 * @param phraseLen Receives the length of the reason phrase, without the line ending.
 *
 * @return The size of the status line including its line ending on success, otherwise < 0.
 */
s32 sceParseHttpStatusLine(const char *statusLine, u32 lineLen, s32 *httpVersionMajor, s32 *httpVersionMinor,
    s32 *statusCode, const char **reasonPhrase, u32 *phraseLen);

/**
 * Finds a header field of an HTTP response. The name is compared without regard to case, continuation lines
 * (starting with a space or a tab) belong to the value.
 *
 * @param header The header fields.
 * @param headerLen The size of header.
 * @param fieldName The name of the field to find, NUL-terminated, without the colon.
 * @param fieldValue Receives a pointer to the value (after the colon and any white space), inside header.
 * @param valueLen Receives the length of the value, without its line ending.
 *
 * @return The offset of the end of the value in header on success, otherwise < 0
 *         (SCE_HTTP_ERROR_PARSE_HTTP_NOT_FOUND if there is no such field).
 */
s32 sceParseHttpResponseHeader(const char *header, u32 headerLen, const char *fieldName, const char **fieldValue,
    u32 *valueLen);

#endif /* LIB_PARSE_HTTP_H */
