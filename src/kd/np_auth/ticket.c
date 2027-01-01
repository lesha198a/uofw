/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Parsing of the tickets (format versions 2.1 and 3.0). */

#include <common_imp.h>
#include <net/pspnet.h>
#include <usersystemlib_kernel.h>

#include "np_auth_int.h"

/* A ticket being read. */
typedef struct {
    const u8 *data; // 0
    u8 major; // 4
    u8 minor; // 5
    u8 unk6[2]; // 6
    SceSize size; // 8
    u32 offset; // 0xC
} NpTicket;

/* The header of a value or of a section, big endian in the ticket. */
typedef struct {
    u16 type; // 0
    u16 len; // 2
} NpTicketHeader;

/* A section being read. */
typedef struct {
    NpTicketHeader header; // 0
    const u8 *data; // 4
    u32 offset; // 8
} NpTicketSection;

/* The first byte of a packed version 3.0 entitlement, decoded. */
typedef struct {
    u8 type : 2; // 0, bits 0-1 (bits 6-7 of the packed byte)
    u8 hasExpire : 1; // 0, bit 2 (bit 5 of the packed byte)
    u8 unk : 5; // 0, bits 3-7, cleared
    u8 nameLen; // 1
} NpTicketEntitlementFlags;

typedef struct {
    s32 id; // 0
    NpTicketHeader header; // 4
} NpTicketFieldV30;

/* A handler of a ticket version; the table ends with a major version of 0. */
typedef struct {
    u16 major; // 0
    u16 minor; // 2
    void *func; // 4, one of the three types below, according to the table
} NpTicketHandler;

typedef s32 (*NpTicketParamFunc)(NpTicket *ticket, s32 paramId, SceNpTicketParam *param);
typedef s32 (*NpTicketEntitlementFunc)(NpTicket *ticket, const char *entitlementId, SceNpEntitlement *entitlement);
typedef s32 (*NpTicketEntitlementIdsFunc)(NpTicket *ticket, SceNpEntitlementId *ids, u32 maxNum);

static s32 npTicketGetParamV21(NpTicket *ticket, s32 paramId, SceNpTicketParam *param);
static s32 npTicketGetParamV30(NpTicket *ticket, s32 paramId, SceNpTicketParam *param);
static s32 npTicketGetEntitlementIdsV21(NpTicket *ticket, SceNpEntitlementId *ids, u32 maxNum);
static s32 npTicketGetEntitlementIdsV30(NpTicket *ticket, SceNpEntitlementId *ids, u32 maxNum);
static s32 npTicketGetEntitlementV21(NpTicket *ticket, const char *entitlementId, SceNpEntitlement *entitlement);
static s32 npTicketGetEntitlementV30(NpTicket *ticket, const char *entitlementId, SceNpEntitlement *entitlement);
static s32 npTicketFindEntitlement(const void *data, SceSize size, const char *entitlementId,
                                   SceNpEntitlement *entitlement);
static s32 npTicketFindSection(NpTicket *ticket, u16 type, u32 skip);
static s32 npTicketReadValue(NpTicket *ticket, SceNpTicketParam *param);
static s32 npTicketReadEntitlementName(NpTicketSection *section, const char *prefix, SceSize prefixLen,
                                       NpTicketEntitlementFlags *flags, char *name);
static s32 npTicketReadEntitlementInfo(NpTicketSection *section, NpTicketEntitlementFlags *flags,
                                       SceNpEntitlement *entitlement);

/* .rodata */
static const NpTicketHeader g_fieldsV21[11] = { // 0x00003800
    { 8, 20 }, { 1, 4 }, { 7, 8 }, { 7, 8 }, { 2, 8 }, { 4, 32 }, { 8, 4 }, { 4, 4 }, { 8, 24 }, { 1, 4 }, { 7, 8 }
};
static const NpTicketFieldV30 g_fieldsV30[12] = { // 0x0000382C
    { 0, { 8, 20 } }, { 1, { 1, 4 } }, { 2, { 7, 8 } }, { 3, { 7, 8 } }, { 4, { 2, 8 } }, { 5, { 4, 32 } },
    { 6, { 8, 4 } }, { 7, { 4, 4 } }, { 8, { 8, 24 } }, { 11, { 0x3011, 4 } }, { 9, { 1, 4 } }, { 10, { 7, 8 } }
};

/* .data */
static NpTicketHandler g_paramHandlers[3] = { // 0x000038B0
    { 2, 1, npTicketGetParamV21 }, { 3, 0, npTicketGetParamV30 }, { 0, 0, NULL }
};
static NpTicketHandler g_entitlementHandlers[3] = { // 0x000038C8
    { 2, 1, npTicketGetEntitlementV21 }, { 3, 0, npTicketGetEntitlementV30 }, { 0, 0, NULL }
};
static NpTicketHandler g_entitlementIdHandlers[3] = { // 0x000038E0
    { 2, 1, npTicketGetEntitlementIdsV21 }, { 3, 0, npTicketGetEntitlementIdsV30 }, { 0, 0, NULL }
};

/* .bss */
static NpTicketHandler *g_paramHandler; // 0x00003918
static NpTicketHandler *g_entitlementHandler; // 0x0000391C
static NpTicketHandler *g_entitlementIdHandler; // 0x00003920

/* Start reading a ticket: the version is in its first four bytes. */
static inline void npTicketInit(NpTicket *ticket, const void *data, SceSize size)
{
    ticket->data = data;
    ticket->size = size;
    ticket->offset = 4;
    sceKernelMemcpy(&ticket->major, data, 4);
    ticket->major >>= 4;
}

/* Subroutine sceNpAuth_5A3CB57A - Address 0x00001EB4 */
s32 sceNpAuth_5A3CB57A(const void *ticket, SceSize ticketSize, s32 paramId, SceNpTicketParam *param)
{
    NpTicket info;

    sceKernelMemset(param, 0, sizeof(SceNpTicketParam));
    if (ticket == NULL || param == NULL)
        return SCE_NP_AUTH_ERROR_TICKET_INVALID_ARGUMENT;
    if (ticketSize - 4 > 0xFFFC)
        return SCE_NP_AUTH_ERROR_TICKET_INVALID_SIZE;
    if ((u32)paramId >= 12)
        return SCE_NP_AUTH_ERROR_TICKET_INVALID_ARGUMENT;

    npTicketInit(&info, ticket, ticketSize);
    for (g_paramHandler = g_paramHandlers; g_paramHandler->major != 0; g_paramHandler++) {
        if (g_paramHandler->major == info.major && g_paramHandler->minor == info.minor)
            break;
    }
    if (g_paramHandler->major == 0)
        return SCE_NP_AUTH_ERROR_UNKNOWN_TICKET_VERSION;
    return ((NpTicketParamFunc)g_paramHandler->func)(&info, paramId, param);
}

/* Subroutine sceNpAuth_75FB0AE3 - Address 0x00002000 */
s32 sceNpAuth_75FB0AE3(const void *ticket, SceSize ticketSize, SceNpEntitlementId *ids, u32 maxNum)
{
    NpTicket info;

    if (ticket == NULL)
        return SCE_NP_AUTH_ERROR_TICKET_INVALID_ARGUMENT;
    if (ticketSize - 4 > 0xFFFC)
        return SCE_NP_AUTH_ERROR_TICKET_INVALID_SIZE;

    npTicketInit(&info, ticket, ticketSize);
    for (g_entitlementIdHandler = g_entitlementIdHandlers; g_entitlementIdHandler->major != 0;
         g_entitlementIdHandler++) {
        if (g_entitlementIdHandler->major == info.major && g_entitlementIdHandler->minor == info.minor)
            break;
    }
    if (g_entitlementIdHandler->major == 0)
        return SCE_NP_AUTH_ERROR_UNKNOWN_TICKET_VERSION;
    return ((NpTicketEntitlementIdsFunc)g_entitlementIdHandler->func)(&info, ids, maxNum);
}

/* Subroutine sceNpAuth_6900F084 - Address 0x00002114 */
s32 sceNpAuth_6900F084(const void *ticket, SceSize ticketSize, const char *entitlementId,
                       SceNpEntitlement *entitlement)
{
    SceNpEntitlement result;
    s32 ret;

    ret = npTicketFindEntitlement(ticket, ticketSize, entitlementId, &result);
    if (entitlement != NULL)
        sceKernelMemcpy(entitlement, &result, sizeof(SceNpEntitlement));
    return ret;
}

/* Subroutine npTicketGetParamV21 - Address 0x00002164 */
static s32 npTicketGetParamV21(NpTicket *ticket, s32 paramId, SceNpTicketParam *param)
{
    s32 ret;
    s32 i;

    if (paramId >= 11)
        return SCE_NP_AUTH_ERROR_INVALID_PARAM_ID;
    ret = npTicketFindSection(ticket, 0x3000, 1);
    if (ret != 0)
        return ret;
    for (i = 0; i <= paramId; i++) {
        if (npTicketReadValue(ticket, param) != g_fieldsV21[i].type)
            return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
    }
    return 0;
}

/* Subroutine npTicketGetParamV30 - Address 0x00002220 */
static s32 npTicketGetParamV30(NpTicket *ticket, s32 paramId, SceNpTicketParam *param)
{
    s32 ret;
    s32 i;

    if (paramId >= 12)
        return SCE_NP_AUTH_ERROR_INVALID_PARAM_ID;
    ret = npTicketFindSection(ticket, 0x3000, 1);
    if (ret != 0)
        return ret;
    for (i = 0; i < 12; i++) {
        if (npTicketReadValue(ticket, param) != g_fieldsV30[i].header.type)
            return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
        if (g_fieldsV30[i].id == paramId)
            break;
    }
    return 0;
}

/* Subroutine npTicketGetEntitlementIdsV21 - Address 0x000022DC */
static s32 npTicketGetEntitlementIdsV21(NpTicket *ticket, SceNpEntitlementId *ids, u32 maxNum)
{
    s32 ret;
    SceNpTicketParam value;
    u32 count;

    count = 0;
    while (npTicketFindSection(ticket, 0x3001, 1) == 0) {
        if (npTicketReadValue(ticket, &value) != 8) {
            ret = SCE_NP_AUTH_ERROR_BROKEN_TICKET;
            goto end;
        }
        if (ids != NULL && count < maxNum)
            sceKernelMemcpy(&ids[count], &value, sizeof(SceNpEntitlementId));
        count++;
    }
    ret = count;
    return ret;

end:
    return ret;
}

/* Read the header of the section at the current offset of the ticket. */
static inline s32 npTicketReadSection(NpTicket *ticket, NpTicketSection *section)
{
    u32 offset = ticket->offset;

    if (offset + 4 >= ticket->size)
        return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
    sceKernelMemcpy(&section->header, ticket->data + offset, 4);
    section->header.type = pspWsbh(section->header.type);
    section->header.len = pspWsbh(section->header.len);
    if (offset + section->header.len + 4 > ticket->size)
        return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
    section->offset = 0;
    section->data = ticket->data + offset + 4;
    return 0;
}

/* Read and decode the first byte of a version 3.0 entitlement. */
static inline s32 npTicketReadFlags(NpTicketSection *section, NpTicketEntitlementFlags *flags)
{
    u8 packed;

    if (section->offset + 1 > section->header.len)
        return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
    sceKernelMemcpy(&packed, section->data + section->offset, 1);
    section->offset++;
    flags->type = packed >> 6;
    flags->hasExpire = (packed & 0x3F) >> 5;
    flags->unk = 0;
    flags->nameLen = packed & 0x1F;
    if (flags->nameLen == 0)
        flags->nameLen = 32;
    return 0;
}

/* Skip the dates and counts which follow the name of a version 3.0 entitlement. */
static inline s32 npTicketSkipEntitlement(NpTicketSection *section, NpTicketEntitlementFlags *flags)
{
    u32 size = (flags->hasExpire ? 16 : 8) + (flags->type == 1 ? 8 : 0);

    if (section->offset + size > section->header.len)
        return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
    section->offset += size;
    return 0;
}

/* Subroutine npTicketGetEntitlementIdsV30 - Address 0x000023A4 */
static s32 npTicketGetEntitlementIdsV30(NpTicket *ticket, SceNpEntitlementId *ids, u32 maxNum)
{
    NpTicketSection section;
    NpTicketEntitlementFlags flags;
    SceNpTicketParam serviceId;
    SceSize serviceIdLen;
    u32 count;
    s32 ret;

    ticket->offset = 4;
    ret = npTicketGetParamV30(ticket, 8, &serviceId);
    if (ret < 0)
        return ret;
    serviceIdLen = sceNetStrlen((char *)serviceId.u8Data);
    ticket->offset = 4;
    if (npTicketFindSection(ticket, 0x3010, 0) != 0)
        return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
    ret = npTicketReadSection(ticket, &section);
    if (ret < 0)
        return ret;

    count = 0;
    while (section.offset < section.header.len) {
        ret = npTicketReadFlags(&section, &flags);
        if (ret < 0)
            return ret;
        ret = npTicketReadEntitlementName(&section, (char *)serviceId.u8Data, serviceIdLen, &flags,
                                          (ids != NULL && count < maxNum) ? ids[count].id : NULL);
        if (ret < 0)
            return ret;
        ret = npTicketSkipEntitlement(&section, &flags);
        if (ret < 0)
            return ret;
        count++;
    }
    return count;
}

/* Subroutine npTicketGetEntitlementV21 - Address 0x000025FC */
static s32 npTicketGetEntitlementV21(NpTicket *ticket, const char *entitlementId, SceNpEntitlement *entitlement)
{
    SceNpTicketParam value;

    while (npTicketFindSection(ticket, 0x3001, 1) == 0) {
        if (npTicketReadValue(ticket, &value) != 8)
            return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
        if (sceNetMemcmp(entitlementId, &value, sceNetStrlen(entitlementId) + 1) == 0) {
            sceKernelMemset(entitlement, 0, sizeof(SceNpEntitlement));
            sceKernelMemcpy(entitlement->id, &value, sizeof(entitlement->id));
            if (npTicketReadValue(ticket, &value) != 7)
                return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
            sceKernelMemcpy(&entitlement->createdDate, &value, 8);
            if (npTicketReadValue(ticket, &value) != 7)
                return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
            sceKernelMemcpy(&entitlement->expireDate, &value, 8);
            if (npTicketReadValue(ticket, &value) != 1)
                return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
            sceKernelMemcpy(&entitlement->type, &value, 4);
            if (entitlement->type != 1)
                return 0;
            if (npTicketReadValue(ticket, &value) != 1)
                return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
            sceKernelMemcpy(&entitlement->remainingCount, &value, 4);
            if (npTicketReadValue(ticket, &value) != 1)
                return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
            sceKernelMemcpy(&entitlement->consumedCount, &value, 4);
            return 0;
        }
    }
    return SCE_NP_AUTH_ERROR_NOT_FOUND;
}

/* Subroutine npTicketGetEntitlementV30 - Address 0x00002790 */
static s32 npTicketGetEntitlementV30(NpTicket *ticket, const char *entitlementId, SceNpEntitlement *entitlement)
{
    NpTicketSection section;
    NpTicketEntitlementFlags flags;
    SceNpTicketParam serviceId;
    char name[SCE_NP_AUTH_ENTITLEMENT_ID_SIZE];
    SceSize serviceIdLen;
    SceSize idSize;
    s32 ret;

    idSize = sceNetStrlen(entitlementId) + 1;
    if (idSize > SCE_NP_AUTH_ENTITLEMENT_ID_SIZE)
        return SCE_NP_AUTH_ERROR_PARSE_INVALID_ARGUMENT;
    ticket->offset = 4;
    ret = npTicketGetParamV30(ticket, 8, &serviceId);
    if (ret < 0)
        return ret;
    serviceIdLen = sceNetStrlen((char *)serviceId.u8Data);
    ticket->offset = 4;
    if (npTicketFindSection(ticket, 0x3010, 0) != 0)
        return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
    if (npTicketFindSection(ticket, 0x3010, 0) != 0)
        return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
    ret = npTicketReadSection(ticket, &section);
    if (ret < 0)
        return ret;

    while (section.offset < section.header.len) {
        ret = npTicketReadFlags(&section, &flags);
        if (ret < 0)
            return ret;
        ret = npTicketReadEntitlementName(&section, (char *)serviceId.u8Data, serviceIdLen, &flags, name);
        if (ret < 0)
            return ret;
        if (sceNetMemcmp(entitlementId, name, idSize) == 0) {
            sceKernelMemset(entitlement, 0, sizeof(SceNpEntitlement));
            ret = npTicketReadEntitlementInfo(&section, &flags, entitlement);
            if (ret < 0)
                return ret;
            sceKernelMemcpy(entitlement->id, entitlementId, idSize);
            return 0;
        }
        ret = npTicketSkipEntitlement(&section, &flags);
        if (ret < 0)
            return ret;
    }
    return SCE_NP_AUTH_ERROR_NOT_FOUND;
}

/* Subroutine npTicketFindEntitlement - Address 0x00002A68 */
static s32 npTicketFindEntitlement(const void *data, SceSize size, const char *entitlementId,
                                   SceNpEntitlement *entitlement)
{
    NpTicket info;

    if (data == NULL)
        return SCE_NP_AUTH_ERROR_PARSE_INVALID_ARGUMENT;
    if (entitlementId == NULL || entitlement == NULL)
        return SCE_NP_AUTH_ERROR_PARSE_INVALID_ARGUMENT;
    if (size - 4 > 0xFFFC)
        return SCE_NP_AUTH_ERROR_TICKET_INVALID_SIZE;

    npTicketInit(&info, data, size);
    for (g_entitlementHandler = g_entitlementHandlers; g_entitlementHandler->major != 0; g_entitlementHandler++) {
        if (g_entitlementHandler->major == info.major && g_entitlementHandler->minor == info.minor)
            break;
    }
    if (g_entitlementHandler->major == 0)
        return SCE_NP_AUTH_ERROR_UNKNOWN_TICKET_VERSION;
    return ((NpTicketEntitlementFunc)g_entitlementHandler->func)(&info, entitlementId, entitlement);
}

/* Subroutine npTicketFindSection - Address 0x00002B94 */
static s32 npTicketFindSection(NpTicket *ticket, u16 type, u32 skip)
{
    NpTicketHeader header;
    u32 offset;

    offset = ticket->offset;
    while (offset + 4 < ticket->size) {
        sceKernelMemcpy(&header, ticket->data + offset, 4);
        header.type = pspWsbh(header.type);
        header.len = pspWsbh(header.len);
        if (header.type == type && !(skip & 1)) {
            ticket->offset = offset;
            return 0;
        }
        offset += 4;
        /* Step over the contents, except for those of the sections holding values. */
        if (((header.type & 0xF000) == 0 && header.type != 0) || (header.type & 0xF010) == 0x3010) {
            offset += header.len;
            if (offset > ticket->size)
                return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
        }
        if (header.type == type) {
            ticket->offset = offset;
            return 0;
        }
    }
    return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
}

/* Read the bytes of a value as a big endian 64-bit integer. */
static inline u64 npTicketSwap64(u64 value)
{
    u64 result = 0;
    u32 i;

    for (i = 0; i < 8; i++)
        result = (result << 8) | ((u8 *)&value)[i];
    return result;
}

/* Subroutine npTicketReadValue - Address 0x00002CB4 */
static s32 npTicketReadValue(NpTicket *ticket, SceNpTicketParam *param)
{
    NpTicketHeader header;
    u32 offset;

    offset = ticket->offset;
    if (offset + 4 >= ticket->size)
        return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
    sceKernelMemcpy(&header, ticket->data + offset, 4);
    header.type = pspWsbh(header.type);
    header.len = pspWsbh(header.len);
    if (offset + header.len + 4 > ticket->size)
        return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
    offset += 4;
    if (header.type == 0 || (header.type & 0xF010) == 0x3000)
        return SCE_NP_AUTH_ERROR_BROKEN_TICKET;

    sceKernelMemset(param, 0, sizeof(SceNpTicketParam));
    switch (header.type) {
    case 2:
    case 7: {
        u64 value;

        sceKernelMemcpy(&value, ticket->data + offset, 8);
        param->u64Data = npTicketSwap64(value);
        break;
    }
    case 1: {
        u32 value;

        sceKernelMemcpy(&value, ticket->data + offset, 4);
        param->u32Data = pspWsbw(value);
        break;
    }
    case 0x3011: {
        u32 value;

        sceKernelMemcpy(&value, ticket->data + offset, 4);
        value = pspWsbw(value);
        param->u8Data[3] = value;
        *(u16 *)&param->u8Data[0] = value >> 16;
        param->u8Data[2] = value >> 8;
        break;
    }
    case 4:
    case 8:
        if (header.len < sizeof(param->u8Data)) {
            sceKernelMemcpy(param, ticket->data + offset, header.len);
            param->u8Data[header.len] = '\0';
        } else {
            sceKernelMemcpy(param, ticket->data + offset, sizeof(param->u8Data) - 1);
            param->u8Data[sizeof(param->u8Data) - 1] = '\0';
        }
        break;
    }
    ticket->offset = offset + header.len;
    return header.type;
}

/* Subroutine npTicketReadEntitlementName - Address 0x00002F1C */
static s32 npTicketReadEntitlementName(NpTicketSection *section, const char *prefix, SceSize prefixLen,
                                       NpTicketEntitlementFlags *flags, char *name)
{
    char packedName[SCE_NP_AUTH_ENTITLEMENT_ID_SIZE];
    u32 len;

    len = flags->nameLen;
    if (section->offset + len > section->header.len)
        return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
    sceKernelMemcpy(packedName, section->data + section->offset, len);
    section->offset += len;

    if (name != NULL) {
        /* Short names are relative to the service ID. */
        if (flags->nameLen <= 8) {
            if (prefixLen + flags->nameLen + 2 > SCE_NP_AUTH_ENTITLEMENT_ID_SIZE)
                return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
            sceKernelMemcpy(name, prefix, prefixLen);
            name[prefixLen] = '-';
            sceKernelMemcpy(name + prefixLen + 1, packedName, flags->nameLen);
            name[prefixLen + flags->nameLen + 1] = '\0';
        } else {
            sceKernelMemset(name, 0, SCE_NP_AUTH_ENTITLEMENT_ID_SIZE);
            sceKernelMemcpy(name, packedName, flags->nameLen);
        }
    }
    return 0;
}

/* Subroutine npTicketReadEntitlementInfo - Address 0x00003050 */
static s32 npTicketReadEntitlementInfo(NpTicketSection *section, NpTicketEntitlementFlags *flags,
                                       SceNpEntitlement *entitlement)
{
    u64 date;
    u32 count;

    entitlement->type = flags->type;
    if (section->offset + 8 > section->header.len)
        return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
    sceKernelMemcpy(&date, section->data + section->offset, 8);
    section->offset += 8;
    entitlement->createdDate = npTicketSwap64(date);

    if (flags->hasExpire) {
        if (section->offset + 8 > section->header.len)
            return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
        sceKernelMemcpy(&date, section->data + section->offset, 8);
        section->offset += 8;
        entitlement->expireDate = npTicketSwap64(date);
    } else {
        entitlement->expireDate = 0;
    }

    if (flags->type == 1) {
        if (section->offset + 4 > section->header.len)
            return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
        sceKernelMemcpy(&count, section->data + section->offset, 4);
        section->offset += 4;
        entitlement->remainingCount = pspWsbw(count);
        if (section->offset + 4 > section->header.len)
            return SCE_NP_AUTH_ERROR_BROKEN_TICKET;
        sceKernelMemcpy(&count, section->data + section->offset, 4);
        section->offset += 4;
        entitlement->consumedCount = pspWsbw(count);
    } else {
        entitlement->consumedCount = 0;
        entitlement->remainingCount = 0;
    }
    return 0;
}
