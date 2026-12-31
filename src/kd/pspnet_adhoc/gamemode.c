/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * The GameMode buffers of pspnet_adhoc.prx.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet_adhoc), checked against and corrected for the 6.60 module.
 */

#include "pspnet_adhoc_int.h"

/* The ID the master buffer is sent with. */
#define GAMEMODE_MASTER_SEND_ID             0x10

static s32 g_masterId = -1;
static struct {
    GameModeBuffer *head;
    GameModeBuffer **tail;
} g_bufList;

static s32 gameModeCreateBuffer(const u8 *addr, void *data, SceSize size);
static s32 gameModeDeleteBuffer(s32 id);
static s32 gameModeUpdateBuffer(s32 id, SceNetAdhocGameModeOptData *opt, s32 internal);

static inline GameModeBuffer *gameModeFindBuffer(s32 id)
{
    GameModeBuffer *buf;

    for (buf = g_bufList.head; buf != NULL; buf = buf->next) {
        if (buf->id == id)
            break;
    }
    return buf;
}

static inline void gameModeFreeBuffer(GameModeBuffer *buf)
{
    if (buf->next != NULL)
        buf->next->prev = buf->prev;
    else
        g_bufList.tail = buf->prev;
    *buf->prev = buf->next;
    sceNetFreeInternal(buf->buf);
    sceNetFreeInternal(buf);
}

/* Deletes the buffer with the given ID. */
static inline s32 gameModeRemoveBuffer(s32 id)
{
    GameModeBuffer *buf = gameModeFindBuffer(id);

    if (buf == NULL)
        return SCE_NET_ADHOC_ERROR_NOT_CREATED;

    gameModeFreeBuffer(buf);
    return 0;
}

/* Subroutine sceNetAdhocGameModeCreateMaster - Address 0x00006BC0 */
s32 sceNetAdhocGameModeCreateMaster(void *data, SceSize size)
{
    u8 addr[6];
    s32 intr;
    s32 ret;

    if (_sceKernelCheckThreadStack() < 2000)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (data == NULL)
        return SCE_NET_ADHOC_ERROR_INVALID_ARG;
    if (size - 1 >= SCE_NET_ADHOC_GAMEMODE_BUF_MAX)
        return SCE_NET_ADHOC_ERROR_INVALID_DATALEN;

    intr = _sce_pspnet_spllock();
    if (intr < 0)
        return intr;

    ret = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    if (g_initialized == 0)
        goto end;
    ret = SCE_NET_ADHOC_ERROR_NOT_IN_GAMEMODE;
    if (sceWlanDevIsGameMode() == 0)
        goto end;
    ret = sceNetGetLocalEtherAddr(addr);
    if (ret < 0)
        goto end;
    ret = gameModeCreateBuffer(addr, data, size);
    if (ret < 0)
        goto end;
    g_masterId = ret;
    ret = 0;
end:
    _sce_pspnet_splunlock(intr);
    return ret;
}

/* Subroutine sceNetAdhocGameModeCreateReplica - Address 0x00006CB0 */
s32 sceNetAdhocGameModeCreateReplica(const u8 *addr, void *data, SceSize size)
{
    s32 intr;
    s32 ret;

    if (_sceKernelCheckThreadStack() < 2016)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    if (addr == NULL || data == NULL)
        return SCE_NET_ADHOC_ERROR_INVALID_ARG;
    if (size - 1 >= SCE_NET_ADHOC_GAMEMODE_BUF_MAX)
        return SCE_NET_ADHOC_ERROR_INVALID_DATALEN;

    intr = _sce_pspnet_spllock();
    if (intr < 0)
        return intr;

    ret = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    if (g_initialized == 0)
        goto end;
    ret = SCE_NET_ADHOC_ERROR_NOT_IN_GAMEMODE;
    if (sceWlanDevIsGameMode() == 0)
        goto end;
    ret = gameModeCreateBuffer(addr, data, size);
end:
    _sce_pspnet_splunlock(intr);
    return ret;
}

/* Subroutine sceNetAdhocGameModeUpdateMaster - Address 0x00006D98 */
s32 sceNetAdhocGameModeUpdateMaster(void)
{
    s32 intr;
    s32 ret;
    GameModeBuffer *buf;

    if (_sceKernelCheckThreadStack() < 2032)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;

    intr = _sce_pspnet_spllock();
    if (intr < 0)
        return intr;

    ret = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    if (g_initialized == 0)
        goto end;
    ret = SCE_NET_ADHOC_ERROR_NOT_IN_GAMEMODE;
    if (sceWlanDevIsGameMode() == 0)
        goto end;
    ret = SCE_NET_ADHOC_ERROR_NOT_CREATED;
    if (g_masterId < 0)
        goto end;
    buf = gameModeFindBuffer(g_masterId);
    if (buf == NULL) {
        ret = SCE_NET_ADHOC_ERROR_NOT_CREATED;
        goto end;
    }
    sceKernelMemcpy(buf->buf, buf->data, buf->size);
    ret = _sce_pspnet_adhoc_gmcrypt_encrypt(buf->buf, buf->bufSize);
    if (ret < 0)
        goto end;
    ret = sceWlanGPSend(GAMEMODE_MASTER_SEND_ID, buf->buf, buf->bufSize);
end:
    _sce_pspnet_splunlock(intr);
    return ret;
}

/* Subroutine sceNetAdhocGameModeDeleteMaster - Address 0x00006EAC */
s32 sceNetAdhocGameModeDeleteMaster(void)
{
    s32 intr;
    s32 ret;

    if (_sceKernelCheckThreadStack() < 2032)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;

    intr = _sce_pspnet_spllock();
    if (intr < 0)
        return intr;

    ret = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    if (g_initialized != 0) {
        ret = SCE_NET_ADHOC_ERROR_NOT_CREATED;
        if (g_masterId >= 0)
            ret = gameModeRemoveBuffer(g_masterId);
    }

    _sce_pspnet_splunlock(intr);
    return ret;
}

/* Subroutine gameModeInit - Address 0x00006FAC */
s32 gameModeInit(void)
{
    g_bufList.head = NULL;
    g_bufList.tail = &g_bufList.head;
    return 0;
}

/* Subroutine gameModeTerm - Address 0x00006FC4 */
void gameModeTerm(void)
{
    GameModeBuffer *buf;

    while ((buf = g_bufList.head) != NULL) {
        if (buf->next != NULL)
            buf->next->prev = buf->prev;
        else
            g_bufList.tail = buf->prev;
        *buf->prev = buf->next;
        sceNetFreeInternal(buf);
    }
}

/* Subroutine sceNetAdhocGameModeUpdateReplica - Address 0x00007028 */
s32 sceNetAdhocGameModeUpdateReplica(s32 id, SceNetAdhocGameModeOptData *opt)
{
    if (_sceKernelCheckThreadStack() < 2032)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    return gameModeUpdateBuffer(id, opt, 0);
}

/* Subroutine sceNetAdhocGameModeUpdateReplicaInternal - Address 0x00007084 */
s32 sceNetAdhocGameModeUpdateReplicaInternal(s32 id, SceNetAdhocGameModeOptData *opt)
{
    return gameModeUpdateBuffer(id, opt, 1);
}

/* Subroutine sceNetAdhocGameModeDeleteReplica - Address 0x000070A0 */
s32 sceNetAdhocGameModeDeleteReplica(s32 id)
{
    s32 intr;
    s32 ret;

    if (_sceKernelCheckThreadStack() < 2032)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;

    intr = _sce_pspnet_spllock();
    if (intr < 0)
        return intr;

    if (g_initialized == 0)
        ret = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    else
        ret = gameModeDeleteBuffer(id);

    _sce_pspnet_splunlock(intr);
    return ret;
}

/* Subroutine gameModeCreateBuffer - Address 0x0000712C */
static s32 gameModeCreateBuffer(const u8 *addr, void *data, SceSize size)
{
    s32 id;
    GameModeBuffer *buf;

    id = sceWlanGPPrevEstablishActive(addr);
    if (id < 0)
        return id;

    if (gameModeFindBuffer(id) != NULL)
        return SCE_NET_ADHOC_ERROR_ALREADY_CREATED;

    buf = sceNetMallocInternal(sizeof(GameModeBuffer));
    if (buf == NULL)
        return SCE_NET_ERROR_NO_MEMORY;

    buf->id = id;
    sceKernelMemcpy(buf->addr, addr, 6);
    buf->data = data;
    buf->size = size;
    buf->bufSize = (size + 15) & ~15;
    buf->buf = sceNetMallocInternal(buf->bufSize);
    if (buf->buf == NULL) {
        sceNetFreeInternal(buf);
        return SCE_NET_ERROR_NO_MEMORY;
    }

    buf->next = NULL;
    buf->prev = g_bufList.tail;
    *g_bufList.tail = buf;
    g_bufList.tail = &buf->next;
    return id;
}

/* Subroutine gameModeDeleteBuffer - Address 0x00007248 */
static s32 gameModeDeleteBuffer(s32 id)
{
    GameModeBuffer *buf = gameModeFindBuffer(id);

    if (buf == NULL)
        return SCE_NET_ADHOC_ERROR_NOT_CREATED;

    gameModeFreeBuffer(buf);
    return 0;
}

/* Subroutine gameModeUpdateBuffer - Address 0x000072DC */
static s32 gameModeUpdateBuffer(s32 id, SceNetAdhocGameModeOptData *opt, s32 internal)
{
    s32 intr;
    s32 ret;
    GameModeBuffer *buf;
    SceNetAdhocGameModeOptData info;

    intr = _sce_pspnet_spllock();
    if (intr < 0)
        return intr;

    ret = SCE_NET_ADHOC_ERROR_NOT_INITIALIZED;
    if (g_initialized == 0)
        goto end;
    ret = SCE_NET_ADHOC_ERROR_NOT_IN_GAMEMODE;
    if (sceWlanDevIsGameMode() == 0)
        goto end;
    buf = gameModeFindBuffer(id);
    if (buf == NULL) {
        ret = SCE_NET_ADHOC_ERROR_NOT_CREATED;
        goto end;
    }
    info.size = sizeof(info);
    info.flag = 0;
    info.timeStamp = 0;
    ret = sceWlanGPRecv(id, buf->buf, buf->bufSize, &info);
    if (ret < 0)
        goto end;
    if (info.flag & 1) {
        ret = _sce_pspnet_adhoc_gmcrypt_decrypt(buf->buf, buf->bufSize);
        if (ret < 0)
            goto end;
        sceKernelMemcpy(buf->data, buf->buf, buf->size);
    }
    if (opt == NULL)
        goto end;
    if (opt->size >= sizeof(*opt))
        opt->timeStamp = info.timeStamp;
    if (opt->size >= 8) {
        opt->flag = info.flag;
        if (!internal)
            opt->flag = info.flag & 0xFFFF;
    }
end:
    _sce_pspnet_splunlock(intr);
    return ret;
}
