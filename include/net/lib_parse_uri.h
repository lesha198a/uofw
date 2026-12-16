/* Copyright (C) 2011 - 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/net/lib_parse_uri.h
 *
 * SceParseURI_Library (libparse_uri.prx): parsing, building, merging and %-escaping of URIs.
 */

#ifndef LIB_PARSE_URI_H
#define LIB_PARSE_URI_H

#include <common/types.h>

/** The parts of a URI, "scheme://username:password@hostname:port/path?query#fragment". */
typedef struct {
    /** 1 if the URI has no "//" after its scheme (e.g. "mailto:x@y"), otherwise 0. */
    s32 opaque;
    /** The scheme, without the colon. */
    char *scheme;
    /** The user name of the userinfo. */
    char *username;
    /** The password of the userinfo, without the colon. */
    char *password;
    /** The host name. */
    char *hostname;
    /** The path, with its leading slash. */
    char *path;
    /** The query, with its leading '?'. */
    char *query;
    /** The fragment, with its leading '#'. */
    char *fragment;
    /** The port; the default port of the scheme if the URI has none. */
    u16 port;
    u8 reserved[10];
} SceHttpUriElement; /* Size of SceHttpUriElement: 44 */

/* The parts sceUriBuild() puts in the URI. */
#define SCE_HTTP_URI_BUILD_WITH_SCHEME      0x01
#define SCE_HTTP_URI_BUILD_WITH_HOSTNAME    0x02
#define SCE_HTTP_URI_BUILD_WITH_PORT        0x04
#define SCE_HTTP_URI_BUILD_WITH_PATH        0x08
#define SCE_HTTP_URI_BUILD_WITH_USERNAME    0x10
#define SCE_HTTP_URI_BUILD_WITH_PASSWORD    0x20
#define SCE_HTTP_URI_BUILD_WITH_QUERY       0x40
#define SCE_HTTP_URI_BUILD_WITH_FRAGMENT    0x80
#define SCE_HTTP_URI_BUILD_WITH_ALL         0xFFFF

/**
 * Escapes a string: every character other than letters, digits and "*-._" becomes %XX (upper case hex digits).
 *
 * @param out The buffer receiving the escaped string, or NULL to only get its size.
 * @param require Receives the size of the escaped string including its NUL. Can be NULL if out is not.
 * @param prepare The size of out.
 * @param in The string to escape.
 *
 * @return 0 on success, otherwise < 0.
 */
s32 sceUriEscape(char *out, u32 *require, u32 prepare, const char *in);

/**
 * Unescapes a string, turning every %XX into its character. The string may only contain letters, digits, "*-._+"
 * and %XX sequences.
 *
 * @param out The buffer receiving the unescaped string, or NULL to only get its size.
 * @param require Receives the size of the unescaped string including its NUL. Can be NULL if out is not.
 * @param prepare The size of out.
 * @param in The string to unescape.
 *
 * @return >= 0 on success (the length of in plus 2 for every %XX), otherwise < 0.
 */
s32 sceUriUnescape(char *out, u32 *require, u32 prepare, const char *in);

/**
 * Splits a URI into its parts. The parts are copied, NUL-terminated, into pool; the path is cleaned up with
 * sceUriSweepPath(). A URI without a port gets the default port of its scheme (HTTP, HTTPS, FTP, SSH, ...).
 *
 * @param el Receives the parts of the URI, or NULL to only get the size of pool.
 * @param srcUrl The URI.
 * @param pool The buffer receiving the parts, or NULL to only get its size.
 * @param require Receives the size pool needs. Can be NULL if el and pool are not.
 * @param prepare The size of pool.
 *
 * @return 0 on success, otherwise < 0.
 */
s32 sceUriParse(SceHttpUriElement *el, const char *srcUrl, char *pool, u32 *require, u32 prepare);

/**
 * Builds a URI from its parts. The port is left out if it is 0 or the default port of the scheme.
 *
 * @param out The buffer receiving the URI, or NULL to only get its size.
 * @param require Receives the size of the URI including its NUL. Can be NULL.
 * @param prepare The size of out.
 * @param srcElement The parts of the URI.
 * @param option The parts to put in the URI, an OR of SCE_HTTP_URI_BUILD_WITH_*.
 *
 * @return 0 on success, otherwise < 0.
 */
s32 sceUriBuild(char *out, u32 *require, u32 prepare, const SceHttpUriElement *srcElement, u32 option);

/**
 * Resolves a URI relative to a base URI.
 *
 * @param mergedUrl The buffer receiving the merged URI, or NULL to only get its size.
 * @param url The base URI.
 * @param relativeUrl The relative URI.
 * @param require Receives the size mergedUrl needs. Can be NULL.
 * @param prepare The size of mergedUrl.
 * @param option Must be 0.
 *
 * @return 0 on success, otherwise < 0.
 */
s32 sceUriMerge(char *mergedUrl, const char *url, const char *relativeUrl, u32 *require, u32 prepare, u32 option);

/**
 * Removes the "./" and "../" segments of an absolute path.
 *
 * @param dst The buffer receiving the path. It must hold at least srcSize bytes.
 * @param src The path.
 * @param srcSize The size of src including its NUL.
 *
 * @return 0.
 */
s32 sceUriSweepPath(char *dst, const char *src, u32 srcSize);

#endif /* LIB_PARSE_URI_H */
