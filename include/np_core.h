/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* sceNpCore: the strings and checks of the PlayStation Network authentication protocol. */

#ifndef NP_CORE_H
#define NP_CORE_H

#include "common_header.h"

/* Error codes. The names are descriptive, taken from the conditions which return them. */
#define SCE_NP_CORE_ERROR_INVALID_ARGUMENT      0x80550003
#define SCE_NP_CORE_ERROR_INVALID_STATUS        0x80550201 /* reason code of the server out of range */
#define SCE_NP_CORE_ERROR_BUFFER_TOO_SMALL      0x80550202
#define SCE_NP_CORE_ERROR_INVALID_INDEX         0x80550203
#define SCE_NP_CORE_ERROR_HEADER_MISMATCH       0x8055030E
#define SCE_NP_CORE_ERROR_SERVER_STATUS         0x80550400 /* ORed with the reason code of the server */

/* Forget the NP environment. */
s32 sceNpCore_57E15796(void);
/* Get the NP environment string (9 bytes). */
s32 sceNpCore_52440ABF(char *env);
/* Get the value of the "first" request parameter. */
s32 sceNpCore_243690EE(char *buf, SceSize size);
/* Get the name ("&xxx=") of a request parameter; param points to { u32 unk0; u32 id; u32 unk8; }. */
s32 sceNpCore_8AFAB4A0(const void *param, char *buf, SceSize size);
/* Get a request header, returns 1 for the last one. */
s32 sceNpCore_5145344F(u32 index, char *name, SceSize nameSize, char *value, SceSize valueSize);
/* Get the platform version header; the value is 3 bytes, not NUL-terminated. */
s32 sceNpCore_9218ACF6(char *name, SceSize nameSize, char *value, SceSize valueSize);
/* Get the URL of the authentication server. */
s32 sceNpCore_B13D27CA(char *buf, SceSize size);
/* Get the HTTP user agent. */
s32 sceNpCore_0366DAB6(char *buf, SceSize size);
/* Get the console ID as a hexadecimal string. */
s32 sceNpCore_E7AED5A3(char *buf, SceSize size);
/* Get the name of a response header, returns 1 for the last one. */
s32 sceNpCore_04096629(u32 index, char *buf, SceSize size);
/* Check the value of a response header. */
s32 sceNpCore_515B65E8(u32 index, const char *value, SceSize len);

#endif /* NP_CORE_H */
