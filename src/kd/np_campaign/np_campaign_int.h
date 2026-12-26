/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Internal definitions of the sceNpCamp module. */

#include <common_imp.h>

#define SCE_NP_CAMP_ERROR_XML_INVALID_ARGUMENT  0x80550601
#define SCE_NP_CAMP_ERROR_XML_NEED_MORE_DATA    0x80550602
#define SCE_NP_CAMP_ERROR_NOT_INITIALIZED       0x80551101
#define SCE_NP_CAMP_ERROR_ALREADY_INITIALIZED   0x80551102
#define SCE_NP_CAMP_ERROR_INVALID_ARGUMENT      0x80551103
#define SCE_NP_CAMP_ERROR_HTTP_STATUS           0x80551104
#define SCE_NP_CAMP_ERROR_INVALID_RESPONSE      0x80551105
#define SCE_NP_CAMP_ERROR_80551106              0x80551106
#define SCE_NP_CAMP_ERROR_SERVER_RESULT         0x80551200 /* ORed with the server's result byte */

/* Request types (index into g_campActions and g_campRequestFormat). */
enum {
    SCE_NP_CAMP_REGISTER_CONSOLE = 1,
    SCE_NP_CAMP_GET_SKU_ID_LIST = 2,
    SCE_NP_CAMP_CONSUME_UMD = 3,
    SCE_NP_CAMP_GET_OWN_VOUCHER = 4,
    SCE_NP_CAMP_CHECK_CONSOLE = 5
};

typedef struct {
    void *data; // 0x0: UMD data pointer (consume_umd) or SKU ID string (get_own_voucher)
} SceNpCampSku;

typedef struct {
    SceNpCampSku *sku; // 0x0
} SceNpCampParam;

typedef struct {
    u8 result;  // 0x0: the server's "result" attribute
    s32 error;  // 0x4
    void *data; // 0x8: SceNpCampSkuIdList, SceNpCampVoucher or a 4-byte value, depending on the type
} SceNpCampResult;

typedef struct {
    s32 registered;    // 0x000
    s32 slots;         // 0x004
    char skuId[10][57]; // 0x008
    s32 number;        // 0x244
} SceNpCampSkuIdList; // size 0x248

typedef struct {
    char code[3][5]; // 0x0
} SceNpCampVoucher; // size 0xF

typedef struct {
    s32 sendTicket; // 0x0
    s32 sendEnv;    // 0x4
    s32 sendM1;     // 0x8
    s32 unkC;       // 0xC: fail with 0x80551106 if sceVshBridge_D5795664() returns 2
} SceNpCampRequestFormat; // size 0x10

typedef struct {
    const char *name; // 0x0: "" terminates a level
    s32 hasText;      // 0x4: the element's text content is collected
} SceNpCampXmlElement; // size 0x8

typedef struct {
    SceNpCampXmlElement **levels; // 0x0: one element table per depth
    u32 numLevels;                // 0x4
} SceNpCampXmlSchema; // size 0x8

enum {
    SCE_NP_CAMP_XML_START = 1,
    SCE_NP_CAMP_XML_END = 2,
    SCE_NP_CAMP_XML_END_TEXT = 3, /* name = the element's text */
    SCE_NP_CAMP_XML_ATTRIBUTE = 4
};

struct SceNpCampXmlParser;

typedef s32 (*SceNpCampXmlCallback)(struct SceNpCampXmlParser *parser, s32 event, s32 depth, s32 index,
    char *name, char *value, void *arg);

typedef struct SceNpCampXmlParser {
    SceNpCampXmlSchema *schema;   // 0x000
    char name[0xFF];              // 0x004: element/attribute name
    char value[0x1FF];            // 0x103: element text/attribute value
    char entity[6];               // 0x302: partial character/entity across two buffers
    u32 entityLen;                // 0x308
    u32 entityRemain;             // 0x30C
    u32 depth;                    // 0x310
    s32 index[6];                 // 0x314: element index per depth
    s32 state;                    // 0x32C
    s32 flags;                    // 0x330: 1 = name ended/value started, 2 = inside quotes
    u32 len;                      // 0x334: length of name or value
    s32 closing;                  // 0x338: a '/' was seen in the tag
    SceNpCampXmlCallback callback; // 0x33C
    void *arg;                    // 0x340
} SceNpCampXmlParser; // size 0x344

typedef struct {
    SceNpCampXmlParser parser; // 0x000
    s32 type;                  // 0x344
    SceNpCampResult *result;   // 0x348
    u32 flags; // 0x34C: 1 = result, 2 = registered, 4 = slots, 8 = number, 0x10 = voucher, 0x20 = complete
} SceNpCampResponse; // size 0x350

/* Imports without a header. */
s32 sceNpCore_52440ABF(char *env); /* writes a short string (16-byte buffer) */
s32 sceNp_9B87B19B(void **ticket); /* returns the ticket size */
s32 sceNp_E24DA399(void);
void sceVshBridge_AAB9A9EF(void *arg0, s32 arg1, s32 arg2, s32 arg3, s32 arg4, s32 arg5, s32 arg6);
s32 sceVshBridge_D5795664(void *buf);

s32 sceHttpCreateTemplate(const char *userAgent, s32 httpVer, s32 autoProxyConf);
s32 sceHttpDeleteTemplate(s32 templateId);
s32 sceHttpCreateConnection(s32 templateId, const char *host, const char *scheme, u16 port, s32 keepAlive);
s32 sceHttpDeleteConnection(s32 connectionId);
s32 sceHttpCreateRequest(s32 connectionId, s32 method, const char *path, u64 contentLength);
s32 sceHttpDeleteRequest(s32 requestId);
s32 sceHttpSendRequest(s32 requestId, const void *data, u32 size);
s32 sceHttpAbortRequest(s32 requestId);
s32 sceHttpReadData(s32 requestId, void *data, u32 size);
s32 sceHttpGetStatusCode(s32 requestId, s32 *statusCode);
s32 sceHttpSetConnectTimeOut(s32 id, u32 usec);
s32 sceHttpSetRecvTimeOut(s32 id, u32 usec);
s32 sceHttpSetSendTimeOut(s32 id, u32 usec);
s32 sceHttpsEnableOptionPrivate(s32 id, u32 flags);
s32 sceHttpsDisableOptionPrivate(s32 id, u32 flags);

s32 sceNetAtoi(const char *s);
u32 sceNetStrtoul(const char *s, char **end, s32 base);
s32 sceNetStrcmp(const char *s1, const char *s2);
s32 sceNetStrcasecmp(const char *s1, const char *s2);
s32 sceNetSprintf(char *buf, const char *format, ...);
s32 sceNetVsprintf(char *buf, const char *format, __builtin_va_list args);

/* np_campaign.c */
s32 campBase64Encode(char *dst, const u8 *src, s32 len);

/* http.c */
s32 campHttpInit(void);
s32 campHttpCreateRequest(s32 type, u64 contentLength);
s32 campHttpTerm(void);
void campHttpDeleteRequest(void);
s32 campHttpSend(const void *data, u32 size);
s32 campHttpCheckStatus(void);
s32 campHttpRead(void *data, u32 size);
s32 campHttpAbort(void);

/* request.c */
s32 campDoRequest(s32 type, SceNpCampParam *param, SceNpCampResult *result);
s32 campInit(void);
s32 campTerm(void);

/* response.c */
s32 campResponseInit(s32 type, SceNpCampResult *result);
s32 campResponseFeed(char *data, s32 size);
s32 campResponseCheck(void);

/* xml.c */
s32 campXmlInit(SceNpCampXmlParser *parser, SceNpCampXmlSchema *schema, SceNpCampXmlCallback callback, void *arg);
s32 campXmlParse(SceNpCampXmlParser *parser, char *data, s32 size);
