/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* User-mode interface of sceNpAuth: authentication tickets of the PlayStation Network. */

#ifndef NP_AUTH_USER_H
#define NP_AUTH_USER_H

#include "common_header.h"

/* Error codes. The names are descriptive, taken from the conditions which return them. */
#define SCE_NP_AUTH_ERROR_PARSE_INVALID_ARGUMENT    0x80550003
#define SCE_NP_AUTH_ERROR_STACK_OVERFLOW            0x80550004 /* less stack left than the function needs */
#define SCE_NP_AUTH_ERROR_MEMSTAT_INVALID_ARGUMENT  0x80550101
#define SCE_NP_AUTH_ERROR_ALREADY_INITIALIZED       0x80550301
#define SCE_NP_AUTH_ERROR_NOT_INITIALIZED           0x80550302
#define SCE_NP_AUTH_ERROR_INVALID_ARGUMENT          0x80550303
#define SCE_NP_AUTH_ERROR_NO_MEMORY                 0x80550304
#define SCE_NP_AUTH_ERROR_NOT_FOUND                 0x80550305
#define SCE_NP_AUTH_ERROR_BUSY                      0x80550306
#define SCE_NP_AUTH_ERROR_ABORTED                   0x80550307
#define SCE_NP_AUTH_ERROR_INVALID_SERVICE_ID        0x80550308
#define SCE_NP_AUTH_ERROR_INVALID_CREDENTIAL        0x80550309
#define SCE_NP_AUTH_ERROR_INVALID_ENTITLEMENT_ID    0x8055030A
#define SCE_NP_AUTH_ERROR_INVALID_DATA_SIZE         0x8055030B /* cookie or response size */
#define SCE_NP_AUTH_ERROR_UNSUPPORTED_VERSION       0x8055030C
#define SCE_NP_AUTH_ERROR_STACK_SIZE_TOO_SMALL      0x8055030D
#define SCE_NP_AUTH_ERROR_INVALID_PARAM_ID          0x8055030F
#define SCE_NP_AUTH_ERROR_UNKNOWN_TICKET_VERSION    0x80550310
#define SCE_NP_AUTH_ERROR_TOO_MANY_REQUESTS         0x80550381
#define SCE_NP_AUTH_ERROR_PARAM_ALREADY_SET         0x80550382
#define SCE_NP_AUTH_ERROR_BUFFER_TOO_SMALL          0x80550384
#define SCE_NP_AUTH_ERROR_CERT_DETAIL_04            0x80550385 /* SSL error detail bit 0x04 */
#define SCE_NP_AUTH_ERROR_CERT_DETAIL_20            0x80550386 /* SSL error detail bit 0x20 */
#define SCE_NP_AUTH_ERROR_CERT_DETAIL_02            0x80550387 /* SSL error detail bit 0x02 */
#define SCE_NP_AUTH_ERROR_CERT_DETAIL_01            0x80550388 /* SSL error detail bit 0x01 */
#define SCE_NP_AUTH_ERROR_CERT_OTHER                0x80550389
#define SCE_NP_AUTH_ERROR_TICKET_INVALID_ARGUMENT   0x80550503
#define SCE_NP_AUTH_ERROR_TICKET_INVALID_SIZE       0x80550505
#define SCE_NP_AUTH_ERROR_BROKEN_TICKET             0x80550603

#define SCE_NP_AUTH_SERVICE_ID_MAX_LEN              24
#define SCE_NP_AUTH_ENTITLEMENT_ID_SIZE             32
#define SCE_NP_AUTH_COOKIE_MAX_SIZE                 0x400

typedef struct {
    u16 major; // 0
    u16 minor; // 2
} SceNpTicketVersion;

/* Called by the worker thread before the request is sent. */
typedef void (*SceNpAuthConnectCallback)(s32 id, s32 connectionId, void *arg);
/* Called by the worker thread with the result of the request. A return value of 1 destroys the request. */
typedef s32 (*SceNpAuthRequestCallback)(s32 id, s32 result, void *arg);

typedef struct {
    SceSize size; // 0, must be 0x24
    SceNpTicketVersion version; // 4
    const char *serviceId; // 8
    const void *cookie; // 0xC
    SceSize cookieSize; // 0x10
    const char *entitlementId; // 0x14
    u32 consumedCount; // 0x18
    SceNpAuthRequestCallback callback; // 0x1C
    void *arg; // 0x20
} SceNpAuthRequestParam;

typedef struct {
    u32 npMemSize; // 0
    u32 npMaxMemSize; // 4
    u32 npFreeMemSize; // 8
} SceNpAuthMemoryStat;

/* One value of a ticket. */
typedef union {
    u32 u32Data;
    u64 u64Data;
    u8 u8Data[0x100];
} SceNpTicketParam;

typedef struct {
    char id[SCE_NP_AUTH_ENTITLEMENT_ID_SIZE];
} SceNpEntitlementId;

typedef struct {
    char id[SCE_NP_AUTH_ENTITLEMENT_ID_SIZE]; // 0
    u64 createdDate; // 0x20
    u64 expireDate; // 0x28
    u32 type; // 0x30
    s32 remainingCount; // 0x34
    u32 consumedCount; // 0x38
    u32 pad; // 0x3C
} SceNpEntitlement;

/* Initialize the library. */
s32 sceNpAuth_A1DE86F8(SceSize poolSize, SceSize stackSize, s32 threadPriority);
/* Terminate the library. */
void sceNpAuth_4EC1F667(void);
/* Get the memory pool statistics. */
s32 sceNpAuth_F4531ADC(SceNpAuthMemoryStat *stat);
/* Create a ticket request and start it, returns the request ID. */
s32 sceNpAuth_CD86A656(SceNpAuthRequestParam *param);
/* Create a request. */
s32 sceNpAuth_CE85B3B8(s32 *id, SceNpTicketVersion *version, const char *serviceId, s32 unk);
/* Set the login ID and the password of a request. */
s32 sceNpAuth_B714FBDD(s32 id, const char *loginId, const char *password);
/* Start a request. */
s32 sceNpAuth_DAD65284(s32 id, SceNpAuthConnectCallback connectCb, SceNpAuthRequestCallback requestCb, void *arg);
/* Get the state of a request. */
s32 sceNpAuth_61BB18B3(s32 id);
/* Abort a request. */
s32 sceNpAuth_D99455DD(s32 id);
/* Destroy a request. */
s32 sceNpAuth_72BB0467(s32 id);
/* Read the ticket of a request, returns the number of bytes read. */
s32 sceNpAuth_3F1C1F70(s32 id, void *buf, SceSize size);
/* Get one parameter of a ticket. */
s32 sceNpAuth_5A3CB57A(const void *ticket, SceSize ticketSize, s32 paramId, SceNpTicketParam *param);
/* Get the IDs of the entitlements of a ticket, returns their number. */
s32 sceNpAuth_75FB0AE3(const void *ticket, SceSize ticketSize, SceNpEntitlementId *ids, u32 maxNum);
/* Get one entitlement of a ticket by its ID. */
s32 sceNpAuth_6900F084(const void *ticket, SceSize ticketSize, const char *entitlementId,
                       SceNpEntitlement *entitlement);

#endif /* NP_AUTH_USER_H */
