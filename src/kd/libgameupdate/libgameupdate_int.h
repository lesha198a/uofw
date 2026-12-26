/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * Private types of sceGameUpdate_Library.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/libgameupdate), checked against and corrected for the 6.60 module.
 */

#ifndef LIBGAMEUPDATE_INT_H
#define LIBGAMEUPDATE_INT_H

#include <common_imp.h>
#include <libgameupdate.h>
#include <usersystemlib_kernel.h>

/* sceNet_lib */
u32 sceNetStrtoul(const char *s, char **end, s32 base);
u64 sceNetStrtoull(const char *s, char **end, s32 base);
s32 sceNetStrcasecmp(const char *s1, const char *s2);
s32 sceNetStrncasecmp(const char *s1, const char *s2, SceSize n);
#define NET_CTYPE_DIGIT 0x4 /* flag of sceNetLook_ctype_table() */

/* sceNetApctl */
s32 sceNetApctlGetInfo(s32 code, void *info);

/* SysMemUserForUser: gets the name of the server environment */
s32 SysMemUserForUser_945E45DA(char *env);

/* sceHttpStorage_bridge: copies the title ID (1), the application version (2) or the VSH version (3) */
s32 sceHttpStorage_bridge_EFE06A20(s32 type, char *buf, SceSize size);

/* Errors of the XML parser. */
#define SCE_XML_ERROR_INVALID_ARGUMENT  0x80550601
#define SCE_XML_ERROR_BUFFER_TOO_SHORT  0x80550602

/* Events passed to the XML parser callback */
#define XML_EVENT_START_TAG 1
#define XML_EVENT_END_TAG   2
#define XML_EVENT_TEXT      3
#define XML_EVENT_ATTRIBUTE 4

/* One known tag of a nesting level */
typedef struct {
    const char *name; // 0x0
    u32 hasText; // 0x4
} XmlTag;

typedef struct {
    const XmlTag *const *levels; // 0x0, each level ends with an entry with an empty name
    u32 maxDepth; // 0x4
} XmlSchema;

struct XmlParser;
typedef s32 (*XmlCallback)(struct XmlParser *parser, s32 event, u32 depth, u32 tag, const char *name,
    const char *value, void *arg);

typedef struct XmlParser {
    const XmlSchema *schema; // 0x0
    char name[255]; // 0x4, tag or attribute name
    char value[511]; // 0x103, text or attribute value
    char utf8[6]; // 0x302, an incomplete character
    u32 utf8Have; // 0x308
    u32 utf8Need; // 0x30C
    u32 depth; // 0x310
    u32 tags[6]; // 0x314
    u32 state; // 0x32C
    u32 flags; // 0x330
    u32 pos; // 0x334
    u32 emptyTag; // 0x338
    XmlCallback callback; // 0x33C
    void *arg; // 0x340
} XmlParser; // size: 0x344

/* One patch of the list of the server */
typedef struct PackageNode {
    struct PackageNode *next; // 0x0
    u16 verMajor; // 0x4
    u16 verMinor; // 0x6
    u64 size; // 0x8
    u8 sha1sum[20]; // 0x10
    char url[256]; // 0x24
    char title[128]; // 0x124
    u16 sysVerMajor; // 0x1A4
    u16 sysVerMinor; // 0x1A6
} PackageNode; // size: 0x1A8

typedef struct {
    XmlParser parser; // 0x0
    u32 state; // 0x344, the element the parser is in
    u32 found; // 0x348, the attributes and elements seen
    PackageNode package; // 0x350
} GameUpdateXml; // size: 0x4F8

/* GameUpdateContext.state */
#define GAMEUPDATE_STATE_NONE       0
#define GAMEUPDATE_STATE_READY      1
#define GAMEUPDATE_STATE_RUNNING    2
#define GAMEUPDATE_STATE_ABORTING   3
#define GAMEUPDATE_STATE_DONE       4

typedef struct {
    s32 state; // 0x0
    SceLwMutex mutex; // 0x4
    void *(*allocFunc)(SceSize size); // 0x24
    void (*freeFunc)(void *ptr); // 0x28
    char titleId[16]; // 0x2C
    u16 appVerMajor; // 0x3C
    u16 appVerMinor; // 0x3E
    u16 sysVerMajor; // 0x40
    u16 sysVerMinor; // 0x42
    s32 maintenance; // 0x44
    char tag[24]; // 0x48
    u16 newVerMajor; // 0x60
    u16 newVerMinor; // 0x62
    u16 reqSysVerMajor; // 0x64
    u16 reqSysVerMinor; // 0x66
    PackageNode *packages; // 0x68
} GameUpdateContext; // size: 0x6C

typedef struct {
    s32 templateId; // 0x0
    s32 connectionId; // 0x4
    s32 requestId; // 0x8
    s32 statusCode; // 0xC
    u64 contentLength; // 0x10
    u8 buf[0x800]; // 0x18
} GameUpdateHttp; // size: 0x818

#endif /* LIBGAMEUPDATE_INT_H */
