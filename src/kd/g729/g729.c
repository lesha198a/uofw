/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceG729 (g729.prx): kernel front end of the Media Engine G.729 codec. The encoder and decoder instances live in
 * one fixed-size pool block each (sceG729{En,De}codeInitResource()); every call checks the instance and the
 * caller's buffers, keeps the data cache coherent and forwards the work to the ME through sceMeCore_driver.
 */

#include <common_imp.h>

#include <g729.h>
#include <interruptman.h>
#include <sysmem_sysclib.h>
#include <sysmem_utils_kernel.h>
#include <threadman_kernel.h>

SCE_MODULE_INFO("sceG729", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_START | SCE_MODULE_ATTR_EXCLUSIVE_LOAD,
    1, 3);
SCE_SDK_VERSION(SDK_VERSION);

/* sceMeCore_driver (me_wrapper): run an ME command, without / with waiting for its result? */
s32 sceMeCore_driver_635397BB(s32 cmd, ...);
s32 sceMeCore_driver_FA398D71(s32 cmd, ...);

/* ME commands */
#define G729_ME_ENCODE_INIT     0x160
#define G729_ME_ENCODE          0x161
#define G729_ME_DECODE_INIT     0x162
#define G729_ME_DECODE          0x163

/* The memory pool partition (user). */
#define G729_FPL_PARTITION      2

/* The instance pool is aligned to the 64-byte cache line. */
#define G729_ALIGN              0x40

/* Buffers handed to the ME must be in main RAM (KU0, KU1, K0 or K1 segment). */
#define G729_IS_RAM_ADDR(p)     (((0x00220202 >> ((u32)(p) >> 27)) & 1) != 0)

/* Instance states */
#define G729_STATE_FREE         0
#define G729_STATE_USED         1

typedef struct {
    u8 out[0x40]; // 0: the encoded frame, written by the ME
    s32 state; // 64
    s32 mode; // 68
    u32 unk; // 72
    SceSize frameSize; // 76
    u8 unk80[0x30];
    u8 work[0x17C0]; // 128: ME work area
} G729Encoder; // 0x1840

typedef struct {
    u8 out[G729_PCM_FRAME_SIZE]; // 0: the decoded frame, written by the ME
    u8 unk160[0x20];
    s32 state; // 192
    u8 unk196[0x3C];
    u8 work[0x1300]; // 256: ME work area
} G729Decoder; // 0x1400

typedef struct {
    s32 num; // 0: number of instances
    SceUID fplId; // 4
    void *mem; // 8: the pool block
    G729Encoder *inst; // 12: the instances, aligned
} G729EncodeResource;

typedef struct {
    s32 num; // 0: number of instances
    SceUID fplId; // 4
    void *mem; // 8: the pool block
    G729Decoder *inst; // 12: the instances, aligned
} G729DecodeResource;

G729EncodeResource g_encRes; // 0x10E0
G729DecodeResource g_decRes; // 0x10F0

/* Subroutine sceG729EncodeInitResource - Address 0x00000000 */
s32 sceG729EncodeInitResource(u32 num)
{
    s32 oldK1;
    s32 ret;
    u32 i;
    G729Encoder *enc;

    if (num > G729_MAX_INSTANCES)
        return SCE_G729_ERROR_INVALID_NUM;

    oldK1 = pspShiftK1();
    if (g_encRes.mem != NULL) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_BUSY;
    }

    g_encRes.fplId = sceKernelCreateFpl("SceLibG729EncodeResource", G729_FPL_PARTITION, 0,
        num * sizeof(G729Encoder) + G729_ALIGN, 1, NULL);
    if (g_encRes.fplId <= 0) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_NO_RESOURCE;
    }
    ret = sceKernelAllocateFpl(g_encRes.fplId, &g_encRes.mem, NULL);
    if (ret < 0) {
        sceKernelDeleteFpl(g_encRes.fplId);
        g_encRes.fplId = 0;
        pspSetK1(oldK1);
        return ret;
    }

    enc = (G729Encoder *)(((u32)g_encRes.mem + G729_ALIGN - 1) & ~(G729_ALIGN - 1));
    g_encRes.inst = enc;
    for (i = 0; i < num; i++)
        enc[i].state = G729_STATE_FREE;
    g_encRes.num = num;

    pspSetK1(oldK1);
    return SCE_ERROR_OK;
}

/* Subroutine sceG729EncodeTermResource - Address 0x00000128 */
s32 sceG729EncodeTermResource(void)
{
    s32 oldK1;
    s32 ret;
    s32 i;

    oldK1 = pspShiftK1();
    if (g_encRes.mem != NULL && g_encRes.num != 0 && g_encRes.fplId > 0) {
        for (i = 0; i < g_encRes.num; i++) {
            if (g_encRes.inst[i].state == G729_STATE_USED) {
                pspSetK1(oldK1);
                return SCE_G729_ERROR_BUSY;
            }
        }
        ret = sceKernelFreeFpl(g_encRes.fplId, g_encRes.mem);
        if (ret < 0) {
            pspSetK1(oldK1);
            return ret;
        }
        g_encRes.inst = NULL;
        g_encRes.mem = NULL;
        ret = sceKernelDeleteFpl(g_encRes.fplId);
        if (ret < 0) {
            pspSetK1(oldK1);
            return ret;
        }
        g_encRes.fplId = 0;
    }
    pspSetK1(oldK1);
    return SCE_ERROR_OK;
}

/* Subroutine sceG729EncodeInit - Address 0x000001F8 */
s32 sceG729EncodeInit(s32 mode, u32 unk)
{
    s32 oldK1;
    s32 ret;
    s32 intr;
    s32 id;
    SceSize frameSize;
    G729Encoder *enc;

    if (mode == G729_ENCODE_MODE_8000)
        frameSize = 10;
    else if (mode == G729_ENCODE_MODE_6400)
        frameSize = 8;
    else if (mode == G729_ENCODE_MODE_11800)
        frameSize = 15;
    else
        return SCE_G729_ERROR_INVALID_PARAM;
    if (unk > 1)
        return SCE_G729_ERROR_INVALID_PARAM;

    oldK1 = pspShiftK1();
    if (g_encRes.mem == NULL || g_encRes.num == 0 || g_encRes.fplId <= 0) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_NOT_READY;
    }

    intr = sceKernelCpuSuspendIntr();
    for (id = 0; id < g_encRes.num; id++) {
        if (g_encRes.inst[id].state == G729_STATE_FREE) {
            g_encRes.inst[id].state = G729_STATE_USED;
            break;
        }
    }
    sceKernelCpuResumeIntr(intr);
    if (id >= g_encRes.num) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_NO_RESOURCE;
    }

    enc = &g_encRes.inst[id];
    if (enc->state != G729_STATE_USED) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_NOT_READY;
    }
    enc->frameSize = frameSize;
    enc->mode = mode;
    enc->unk = unk;
    ret = sceMeCore_driver_635397BB(G729_ME_ENCODE_INIT, enc->work, mode, unk);
    pspSetK1(oldK1);
    if (ret < 0)
        return ret;
    return id;
}

/* Subroutine sceG729EncodeReset - Address 0x00000384 */
s32 sceG729EncodeReset(s32 id)
{
    s32 oldK1;
    s32 ret;
    G729Encoder *enc;

    oldK1 = pspShiftK1();
    if (id < 0 || id >= g_encRes.num) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_INVALID_PARAM;
    }
    if (g_encRes.mem == NULL || g_encRes.num == 0 || g_encRes.fplId <= 0
        || (enc = &g_encRes.inst[id])->state != G729_STATE_USED) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_NOT_READY;
    }
    ret = sceMeCore_driver_635397BB(G729_ME_ENCODE_INIT, enc->work, enc->mode, enc->unk);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceG729EncodeExit - Address 0x00000434 */
s32 sceG729EncodeExit(s32 id)
{
    s32 oldK1;
    s32 intr;

    oldK1 = pspShiftK1();
    if (id < 0 || id >= g_encRes.num) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_INVALID_PARAM;
    }
    if (g_encRes.mem == NULL || g_encRes.num == 0 || g_encRes.fplId <= 0) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_NOT_READY;
    }
    intr = sceKernelCpuSuspendIntr();
    g_encRes.inst[id].state = G729_STATE_FREE;
    sceKernelCpuResumeIntr(intr);
    pspSetK1(oldK1);
    return SCE_ERROR_OK;
}

/* Subroutine sceG729EncodeCore - Address 0x000004EC */
s32 sceG729EncodeCore(s32 id, const void *in, void *out)
{
    s32 oldK1;
    s32 ret;
    G729Encoder *enc;

    if (in == NULL || out == NULL || ((u32)in & 1) != 0)
        return SCE_G729_ERROR_INVALID_PARAM;
    if (!G729_IS_RAM_ADDR(in) || !G729_IS_RAM_ADDR(out))
        return SCE_G729_ERROR_INVALID_PARAM;

    oldK1 = pspShiftK1();
    if (id < 0 || id >= g_encRes.num) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_INVALID_PARAM;
    }
    if (g_encRes.mem == NULL || g_encRes.num == 0 || g_encRes.fplId <= 0
        || (enc = &g_encRes.inst[id])->state != G729_STATE_USED) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_NOT_READY;
    }
    if (!pspK1StaBufOk(in, G729_PCM_FRAME_SIZE) || !pspK1DynBufOk(out, enc->frameSize)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    sceKernelDcacheWritebackInvalidateRange(in, G729_PCM_FRAME_SIZE);
    ret = sceKernelDcacheInvalidateRange(enc, (enc->frameSize + G729_ALIGN - 1) & ~(G729_ALIGN - 1));
    if (ret >= 0) {
        ret = sceMeCore_driver_FA398D71(G729_ME_ENCODE, enc->work, in, UUNCACHED(enc));
        memcpy(out, enc->out, enc->frameSize);
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceG729DecodeInitResource - Address 0x000006B0 */
s32 sceG729DecodeInitResource(u32 num)
{
    s32 oldK1;
    s32 ret;
    u32 i;
    G729Decoder *dec;

    if (num > G729_MAX_INSTANCES)
        return SCE_G729_ERROR_INVALID_NUM;

    oldK1 = pspShiftK1();
    if (g_decRes.mem != NULL) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_BUSY;
    }

    g_decRes.fplId = sceKernelCreateFpl("SceLibG729DecodeResource", G729_FPL_PARTITION, 0,
        num * sizeof(G729Decoder) + G729_ALIGN, 1, NULL);
    if (g_decRes.fplId <= 0) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_NO_RESOURCE;
    }
    ret = sceKernelAllocateFpl(g_decRes.fplId, &g_decRes.mem, NULL);
    if (ret < 0) {
        sceKernelDeleteFpl(g_decRes.fplId);
        g_decRes.fplId = 0;
        pspSetK1(oldK1);
        return ret;
    }

    dec = (G729Decoder *)(((u32)g_decRes.mem + G729_ALIGN - 1) & ~(G729_ALIGN - 1));
    g_decRes.inst = dec;
    for (i = 0; i < num; i++)
        dec[i].state = G729_STATE_FREE;
    g_decRes.num = num;

    pspSetK1(oldK1);
    return SCE_ERROR_OK;
}

/* Subroutine sceG729DecodeTermResource - Address 0x000007D8 */
s32 sceG729DecodeTermResource(void)
{
    s32 oldK1;
    s32 ret;
    s32 i;

    oldK1 = pspShiftK1();
    if (g_decRes.mem != NULL && g_decRes.num != 0 && g_decRes.fplId > 0) {
        for (i = 0; i < g_decRes.num; i++) {
            if (g_decRes.inst[i].state == G729_STATE_USED) {
                pspSetK1(oldK1);
                return SCE_G729_ERROR_BUSY;
            }
        }
        ret = sceKernelFreeFpl(g_decRes.fplId, g_decRes.mem);
        if (ret < 0) {
            pspSetK1(oldK1);
            return ret;
        }
        g_decRes.inst = NULL;
        g_decRes.mem = NULL;
        ret = sceKernelDeleteFpl(g_decRes.fplId);
        if (ret < 0) {
            pspSetK1(oldK1);
            return ret;
        }
        g_decRes.fplId = 0;
    }
    pspSetK1(oldK1);
    return SCE_ERROR_OK;
}

/* Subroutine sceG729DecodeInit - Address 0x000008A8 */
s32 sceG729DecodeInit(void)
{
    s32 oldK1;
    s32 ret;
    s32 intr;
    s32 id;
    G729Decoder *dec;

    oldK1 = pspShiftK1();
    if (g_decRes.mem == NULL || g_decRes.num == 0 || g_decRes.fplId <= 0) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_NOT_READY;
    }

    intr = sceKernelCpuSuspendIntr();
    for (id = 0; id < g_decRes.num; id++) {
        if (g_decRes.inst[id].state == G729_STATE_FREE) {
            g_decRes.inst[id].state = G729_STATE_USED;
            break;
        }
    }
    sceKernelCpuResumeIntr(intr);
    if (id >= g_decRes.num) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_NO_RESOURCE;
    }

    dec = &g_decRes.inst[id];
    if (dec->state != G729_STATE_USED) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_NOT_READY;
    }
    ret = sceMeCore_driver_635397BB(G729_ME_DECODE_INIT, dec->work);
    pspSetK1(oldK1);
    if (ret < 0)
        return ret;
    return id;
}

/* Subroutine sceG729DecodeReset - Address 0x000009B4 */
s32 sceG729DecodeReset(s32 id)
{
    s32 oldK1;
    s32 ret;
    G729Decoder *dec;

    oldK1 = pspShiftK1();
    if (id < 0 || id >= g_decRes.num) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_INVALID_PARAM;
    }
    if (g_decRes.mem == NULL || g_decRes.num == 0 || g_decRes.fplId <= 0
        || (dec = &g_decRes.inst[id])->state != G729_STATE_USED) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_NOT_READY;
    }
    ret = sceMeCore_driver_635397BB(G729_ME_DECODE_INIT, dec->work);
    pspSetK1(oldK1);
    if (ret < 0)
        return ret;
    /* Unlike sceG729EncodeReset(), returns the id. */
    return id;
}

/* Subroutine sceG729DecodeExit - Address 0x00000A6C */
s32 sceG729DecodeExit(s32 id)
{
    s32 oldK1;
    s32 intr;

    oldK1 = pspShiftK1();
    if (id < 0 || id >= g_decRes.num) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_INVALID_PARAM;
    }
    if (g_decRes.mem == NULL || g_decRes.num == 0 || g_decRes.fplId <= 0) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_NOT_READY;
    }
    intr = sceKernelCpuSuspendIntr();
    g_decRes.inst[id].state = G729_STATE_FREE;
    sceKernelCpuResumeIntr(intr);
    pspSetK1(oldK1);
    return SCE_ERROR_OK;
}

/* Subroutine sceG729DecodeCore - Address 0x00000B24 */
s32 sceG729DecodeCore(s32 id, u32 bits, u32 unk, const void *in, void *out)
{
    s32 oldK1;
    s32 ret;
    SceSize inSize;
    G729Decoder *dec;

    if (in == NULL || out == NULL || ((u32)out & 1) != 0)
        return SCE_G729_ERROR_INVALID_PARAM;
    if (!G729_IS_RAM_ADDR(in) || !G729_IS_RAM_ADDR(out))
        return SCE_G729_ERROR_INVALID_PARAM;
    if (bits != 0 && bits != 15 && bits != 16 && bits != 64 && bits != 80 && bits != 118)
        return SCE_G729_ERROR_INVALID_PARAM;
    if (unk > 1)
        return SCE_G729_ERROR_INVALID_PARAM;

    oldK1 = pspShiftK1();
    if (id < 0 || id >= g_decRes.num) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_INVALID_PARAM;
    }
    if (g_decRes.mem == NULL || g_decRes.num == 0 || g_decRes.fplId <= 0
        || (dec = &g_decRes.inst[id])->state != G729_STATE_USED) {
        pspSetK1(oldK1);
        return SCE_G729_ERROR_NOT_READY;
    }
    inSize = (bits + 7) >> 3;
    if (!pspK1StaBufOk(in, inSize) || !pspK1StaBufOk(out, G729_PCM_FRAME_SIZE)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    sceKernelDcacheWritebackInvalidateRange(in, inSize);
    ret = sceKernelDcacheInvalidateRange(dec, sizeof(dec->out) + sizeof(dec->unk160));
    if (ret >= 0) {
        ret = sceMeCore_driver_FA398D71(G729_ME_DECODE, dec->work, bits, unk, in, UUNCACHED(dec));
        memcpy(out, dec->out, G729_PCM_FRAME_SIZE);
    }
    pspSetK1(oldK1);
    return ret;
}
