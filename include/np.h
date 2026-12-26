/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* sceNp: the state of the signed-in PlayStation Network account and utilities for NP IDs, tickets and XML. */

#ifndef NP_H
#define NP_H

#include "common_header.h"

/* Error codes. The names are descriptive, taken from the conditions which return them. */
#define SCE_NP_ERROR_ALREADY_INITIALIZED                0x80550001
#define SCE_NP_ERROR_NOT_INITIALIZED                    0x80550002
#define SCE_NP_ERROR_INVALID_ARGUMENT                   0x80550003
#define SCE_NP_ERROR_STACK_OVERFLOW                     0x80550004 /* less stack left than the function needs */
#define SCE_NP_ERROR_ID_NOT_AVAILABLE                   0x80550006
#define SCE_NP_ERROR_TICKET_EXPIRED                     0x80550007
#define SCE_NP_ERROR_REGISTRY_TYPE                      0x80550081
#define SCE_NP_ERROR_REGISTRY_SIZE                      0x80550082
#define SCE_NP_UTIL_ERROR_INVALID_ARGUMENT              0x80550601
#define SCE_NP_UTIL_ERROR_BUFFER_TOO_SMALL              0x80550602
#define SCE_NP_UTIL_ERROR_INVALID_JID                   0x80550604
#define SCE_NP_UTIL_ERROR_INVALID_NPID                  0x80550605
#define SCE_NP_UTIL_ERROR_INVALID_COMMUNICATION_ID      0x80550607
#define SCE_NP_UTIL_ERROR_INVALID_CHARACTER             0x80550608
#define SCE_NP_UTIL_ERROR_NPID_MISMATCH                 0x80550609

/* A Jabber ID: node@domain/resource. */
typedef struct {
    char *node; // 0
    char *domain; // 4
    char *resource; // 8
    u32 unk12; // 0xC
} SceNpJid;

/* The tags of one level of an XML document, ended by a tag with an empty name. */
typedef struct {
    const char *name; // 0
    u32 type; // 4, 1 if the tag has a text value
} SceNpXmlTag;

typedef struct {
    const SceNpXmlTag *const *levels; // 0
    u32 numLevels; // 4
} SceNpXmlSchema;

/* event: 1 element start, 2 element end, 3 element end with text, 4 attribute. */
typedef s32 (*SceNpXmlCallback)(void *parser, s32 event, u32 level, u32 tag, const char *name, const char *value,
                                void *userData);

typedef struct {
    const SceNpXmlSchema *schema; // 0
    char name[0xFF]; // 4
    char value[0x1FF]; // 0x103
    char entityBuf[6]; // 0x302
    u32 entityLen; // 0x308
    u32 entityRem; // 0x30C
    u32 level; // 0x310
    u32 tagIndex[6]; // 0x314
    u32 state; // 0x32C
    u32 attrFlags; // 0x330
    u32 bufPos; // 0x334
    u32 selfClose; // 0x338
    SceNpXmlCallback cb; // 0x33C
    void *userData; // 0x340
} SceNpXmlParser; // size 0x344

/* Initialize the library. */
s32 sceNp_857B47D3(void);
/* Terminate the library. */
s32 sceNp_37E1E274(void);
/* Get the country code (3 bytes) and the age of the account. */
s32 sceNp_A0BE3C4B(char *country, s32 *age);
/* Store the ticket and the tick it was received. */
s32 sceNp_02CA8CAA(const void *ticket, u32 size, const u64 *tick);
/* Get the stored ticket, returns its size. */
s32 sceNp_9B87B19B(void **ticket);
/* Get the NP ID (0x24 bytes). */
s32 sceNp_633B5F71(void *npId);
/* Get the online ID (0x14 bytes). */
s32 sceNp_4B5C71C8(void *onlineId);
/* Get the user profile (0xD8 bytes). */
s32 sceNp_7E0864DF(void *profile);
/* Get the languages of the account (0x10 bytes). */
s32 sceNp_CDCC21D3(void *languages);
/* Get the content rating flag and the parental control level. */
s32 sceNp_BB069A87(s32 *contentRating, s32 *parental);
/* Get the chat restriction flag. */
s32 sceNp_1D60AE4B(s32 *chatRestriction);
/* Copy the stored ticket, get its size. */
s32 sceNp_67BCF9E3(void *ticket, u32 *size);
/* Set the account data; NULL arguments and a zero tick are left unchanged. */
s32 sceNp_C48F2847(const void *profile, const void *country, const void *ageInfo, const void *language, u64 tick);
/* Get the account data. */
s32 sceNp_F2B95034(void *profile, void *country, void *ageInfo, void *language, u64 *tick);
/* Store the login ID (0x44 bytes) and the password (0x24 bytes) of the account. */
s32 sceNp_66B86876(const char *loginId, const char *password, u64 tick);
/* Get them. */
s32 sceNp_B819A0C8(char *loginId, char *password, u64 *tick);
/* Set and get a status value. */
s32 sceNp_CF83CC3B(s32 status);
s32 sceNp_60A4791A(s32 *status);
/* Get the system time. */
s32 sceNp_6CBB0614(u64 *time);
/* Get the NP library version string "06.60" (8 bytes). */
s32 sceNp_B4063F7A(char *version);
/* The np_debug registry setting. */
s32 sceNp_2E4769C3(void);
/* The nav_only registry setting. */
s32 sceNp_E24DA399(void);

/* Append src (at most size characters) to dst. */
char *sceNp_4B09907A(char *dst, const char *src, s32 size);
/* Initialize an XML parser. */
s32 sceNp_6999EDC4(SceNpXmlParser *parser, const SceNpXmlSchema *schema, SceNpXmlCallback cb, void *userData);
/* Parse XML data. */
s32 sceNp_1916432C(SceNpXmlParser *parser, const char *data, s32 size);
/* Escape a string for XML. */
s32 sceNp_E41288E7(char *dst, u32 dstSize, const char *src, u32 srcSize, u32 *written);
/* Replace the XML entities of a string. */
s32 sceNp_C250A650(char *dst, u32 dstSize, const char *src, u32 srcSize, u32 *written);
/* Decode one XML character or entity. */
s32 sceNp_4556A257(char *dst, u32 dstSize, const char *src, u32 srcSize, u32 *written, u32 *read);
/* Split a Jabber ID string into buf. */
s32 sceNp_5FA879D8(SceNpJid *jid, const char *str, char *buf, u32 bufSize, u32 *reqSize);
/* Format a Jabber ID as a string. */
s32 sceNp_0B8BEE48(const SceNpJid *jid, char *buf, u32 bufSize, u32 *size);
/* Convert a Jabber ID to an NP ID. */
s32 sceNp_C0B3616C(u8 *npId, const SceNpJid *jid);
/* Convert an NP ID to a Jabber ID. */
s32 sceNp_B2BFADB2(SceNpJid *jid, const u8 *npId, char *buf, u32 bufSize, u32 *reqSize);
/* Format a communication ID as "XXXXXXXXX_NN". */
s32 sceNp_E90DFBC4(const u8 *commId, char *str, u32 size);
/* Parse a communication ID string. */
s32 sceNp_64F72B22(u8 *commId, const char *str);
/* Compare the order of two NP IDs. */
s32 sceNp_2D8E93D2(const u8 *idA, const u8 *idB, s32 *order);
/* Check that two NP IDs are equal. */
s32 sceNp_9A264EF2(const u8 *idA, const u8 *idB);

#endif /* NP_H */
