/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sc_sascore.prx (sceSAScore): the kernel side of the Software Audio Synthesizer. It keeps the voice and
 * effect parameters in a user buffer and lets the Media Engine mix them. Also exports the P3DA bridge.
 */

#include <common_imp.h>
#include <sound/lib_sas.h>
#include <sysmem_kernel.h>
#include <sysmem_utils_kernel.h>
#include <threadman_kernel.h>

#include "sascore_int.h"

SCE_MODULE_INFO("sceSAScore", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 10);
SCE_SDK_VERSION(SDK_VERSION);

/* New envelope state on key on / key off, indexed by the current state + 2. */
static const s8 g_keyOnState[8] = { -2, -2, 0, 1, 2, 5, 5, 5 }; /* 0x2E34 */
static const s8 g_keyOffState[8] = { 4, -1, 3, 3, 3, 3, 4, -1 }; /* 0x2E3C */
/* Priority (high byte) and state (low byte) of an envelope state, indexed by the state + 2. */
static const s16 g_envStatePrio[8] = { 0x07FE, 0x05FF, 0x0000, 0x0101, 0x0202, 0x0303, 0x0404, 0x0605 }; /* 0x2E44 */

u8 *g_meMem; /* 0x2E60 */
SceUID g_semaId; /* 0x2E64 */

/* Size of the part of SasCore handed to the Media Engine: meVoice to the end. */
#define SAS_ME_PARAMS_SIZE  (sizeof(SasCore) - 0x714)

/*
 * Snapshot the voices and effect settings for the Media Engine and mark the core busy. Returns the effect
 * word, or a negative error.
 */
static inline s32 sasCoreLatch(SasCore *core)
{
    s32 ret;
    s32 i;

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        if (core->busy != 0) {
            sceKernelSignalSema(g_semaId, 1);
            return SCE_SAS_ERROR_BUSY;
        }
        core->busy = 1;
        __builtin_memcpy(core->meVoice, core->voice, sizeof(core->voice));
        for (i = 0; i < SAS_VOICE_COUNT; i++) {
            if (core->voice[i].envState == 5 || core->voice[i].envState == -2)
                core->voice[i].envState = 0;
        }
        ret = core->fx.word;
        core->fx.byte[1] = 0;
        core->meFxSwitch = core->fxSwitch;
        core->meFxVolL = core->fxVolL;
        core->meFxVolR = core->fxVolR;
        sceKernelSignalSema(g_semaId, 1);
    }
    return ret;
}

/* OR together the voice data pointers (for the K1 check), flushing the ATRAC3 contexts. */
static inline u32 sasCoreVoiceAddrBits(SasCore *core, u32 bits)
{
    s32 i;

    for (i = 0; i < SAS_VOICE_COUNT; i++) {
        SasVoice *voice = &core->voice[i];

        if (voice->envState != -1) {
            if (voice->state == SAS_VOICE_VAG)
                bits |= voice->addr | voice->u.end;
            if (voice->state == SAS_VOICE_PCM)
                bits |= voice->addr;
            if (voice->state == SAS_VOICE_ATRAC3) {
                bits |= voice->addr;
                sceKernelDcacheWritebackInvalidateRange((void *)(voice->addr + 0x80), 0x48);
            }
        }
    }
    return bits;
}

/* Merge the Media Engine's results back into the voices and release the core. */
static inline void sasCoreUpdate(SasCore *core)
{
    s32 i;

    sceKernelWaitSema(g_semaId, 1, NULL);
    for (i = 0; i < SAS_VOICE_COUNT; i++) {
        SasVoice *voice = &core->voice[i];
        u8 state = voice->state;

        if (state & SAS_VOICE_PAUSED) {
            voice->state = state | SAS_VOICE_PAUSE_MASK;
        } else {
            if (state & SAS_VOICE_PAUSE_REQ)
                voice->state = state - SAS_VOICE_PAUSED;
            if (voice->envState != core->meVoice[i].envState) {
                voice->envState = pspMax((g_envStatePrio + 2)[voice->envState],
                                         (g_envStatePrio + 2)[core->meVoice[i].envState]);
            }
            voice->envHeight = core->meVoice[i].envHeight;
        }
    }
    core->busy = 0;
    core->endFlag = core->meEndFlag;
    sceKernelSignalSema(g_semaId, 1);
}

/* Subroutine __sceSasCore - Address 0x00000000 */
s32 __sceSasCore(SasCore *core, void *out)
{
    s32 oldK1;
    s32 fx;
    s32 ret;
    u32 bits;

    if ((((u32)core | (u32)out) & 0x3F) != 0 || !SAS_IS_RAM_ADDR(core) || !SAS_IS_RAM_ADDR(out))
        return SCE_SAS_ERROR_ADDRESS;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    fx = sasCoreLatch(core);
    if (fx < 0) {
        pspSetK1(oldK1);
        return fx;
    }

    bits = (u32)out | ((u32)out + core->grain * (core->outputMode * 0x80 + 0x80));
    bits = sasCoreVoiceAddrBits(core, bits);
    /* The original leaves the core busy when this check fails. */
    if (!pspK1PtrOk((void *)bits)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    sceKernelDcacheWritebackInvalidateRange(core->meVoice, SAS_ME_PARAMS_SIZE);
    sceKernelDcacheInvalidateRange(out, core->grain * (core->outputMode * 0x80 + 0x80));
    ret = sceMeCore_driver_FA398D71(SAS_ME_CMD_CORE, core, UUNCACHED(out), fx);
    sasCoreUpdate(core);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasCoreWithMix - Address 0x00000368 */
s32 __sceSasCoreWithMix(SasCore *core, void *inout, u32 volL, u32 volR)
{
    s32 oldK1;
    s32 fx;
    s32 ret;
    u32 bits;

    if ((((u32)core | (u32)inout) & 0x3F) != 0 || !SAS_IS_RAM_ADDR(core) || !SAS_IS_RAM_ADDR(inout))
        return SCE_SAS_ERROR_ADDRESS;

    if (sceKernelGetCompiledSdkVersion() >= 0x03010000) {
        if (volL > 0x1000 || volR > 0x1000)
            return SCE_SAS_ERROR_FX_VOLUME_VAL;
    } else {
        if ((volL | volR) > 0x1000)
            return SCE_SAS_ERROR_VOLUME_VAL;
    }

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    bits = (u32)inout | ((u32)inout + core->grain * (core->outputMode * 0x80 + 0x80));
    bits = sasCoreVoiceAddrBits(core, bits);
    if (!pspK1PtrOk((void *)bits)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (core->outputMode != 0) {
        pspSetK1(oldK1);
        return SCE_ERROR_NOT_SUPPORTED;
    }

    fx = sasCoreLatch(core);
    if (fx < 0) {
        pspSetK1(oldK1);
        return fx;
    }

    sceKernelDcacheWritebackInvalidateRange(core->meVoice, SAS_ME_PARAMS_SIZE);
    sceKernelDcacheWritebackInvalidateRange(inout, core->grain * (core->outputMode * 0x80 + 0x80));
    ret = sceMeCore_driver_FA398D71(SAS_ME_CMD_CORE_WITH_MIX, core, inout, fx, volL, volR);
    sasCoreUpdate(core);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasGetEndFlag- Address 0x00000758 */
s32 __sceSasGetEndFlag(SasCore *core)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = core->endFlag;
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasSetKeyOn - Address 0x00000780 */
s32 __sceSasSetKeyOn(SasCore *core, u32 voiceId)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (voiceId >= SAS_VOICE_COUNT) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_VOICE_INDEX;
    }

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        SasVoice *voice = &core->voice[voiceId];
        s8 oldState;
        s8 newState;

        if ((voice->state & SAS_VOICE_PAUSE_MASK) != 0) {
            sceKernelSignalSema(g_semaId, 1);
            pspSetK1(oldK1);
            return SCE_SAS_ERROR_INVALID_STATE;
        }
        oldState = voice->envState;
        newState = (g_keyOnState + 2)[oldState];
        voice->envState = newState;
        if (newState == oldState)
            ret = SCE_SAS_ERROR_INVALID_STATE;
        sceKernelSignalSema(g_semaId, 1);
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasSetKeyOff - Address 0x000008A0 */
s32 __sceSasSetKeyOff(SasCore *core, u32 voiceId)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (voiceId >= SAS_VOICE_COUNT) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_VOICE_INDEX;
    }

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        SasVoice *voice = &core->voice[voiceId];
        s8 oldState;
        s8 newState;

        if ((voice->state & SAS_VOICE_PAUSE_MASK) != 0) {
            sceKernelSignalSema(g_semaId, 1);
            pspSetK1(oldK1);
            return SCE_SAS_ERROR_INVALID_STATE;
        }
        oldState = voice->envState;
        newState = (g_keyOffState + 2)[oldState];
        voice->envState = newState;
        if (newState == oldState)
            ret = SCE_SAS_ERROR_INVALID_STATE;
        sceKernelSignalSema(g_semaId, 1);
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasSetVolume - Address 0x000009C0 */
s32 __sceSasSetVolume(SasCore *core, u32 voiceId, s32 volL, s32 volR, s32 fxVolL, s32 fxVolR)
{
    s32 oldK1;
    s32 ret;
    s32 max;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    /* The largest magnitude of the four volumes. */
    max = pspMin(pspMin(pspMin(volR, volL), fxVolL), fxVolR);
    max = pspMax(max, -max);
    max = pspMax(pspMax(pspMax(pspMax(max, volL), volR), fxVolL), fxVolR);

    if (voiceId >= SAS_VOICE_COUNT) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_VOICE_INDEX;
    }
    if (max > 0x1000) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_VOLUME_VAL;
    }

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        SasVoice *voice = &core->voice[voiceId];

        *(u32 *)&voice->vol[2] = (fxVolL & 0xFFFF) | (fxVolR << 16);
        *(u32 *)&voice->vol[0] = (volL & 0xFFFF) | (volR << 16);
        sceKernelSignalSema(g_semaId, 1);
        ret = 0;
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasSetPitch - Address 0x00000AD8 */
s32 __sceSasSetPitch(SasCore *core, u32 voiceId, u32 pitch)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (voiceId >= SAS_VOICE_COUNT) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_VOICE_INDEX;
    }
    if (pitch > 0x4000) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_PITCH_VAL;
    }

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        SasVoice *voice = &core->voice[voiceId];

        /* Older SDKs: PCM voices can't be played faster than their sample rate. */
        if (sceKernelGetCompiledSdkVersion() < 0x06030000 && (s32)pitch > 0x1000
            && (voice->state & 0xF) == SAS_VOICE_PCM)
            pitch = 0x1000;
        voice->pitch = pitch;
        sceKernelSignalSema(g_semaId, 1);
        ret = 0;
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasSetVoice- Address 0x00000BEC */
s32 __sceSasSetVoice(SasCore *core, u32 voiceId, void *vag, u32 size, u32 loop)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (size == 0 || (size & 0xF) != 0) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_ADPCM_SIZE;
    }
    if (voiceId >= SAS_VOICE_COUNT) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_VOICE_INDEX;
    }
    if (loop >= 2) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_LOOP_MODE;
    }

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        SasVoice *voice = &core->voice[voiceId];
        s32 state = voice->state;
        s32 paused = state & SAS_VOICE_PAUSE_MASK;
        s32 type = state - paused;

        if (type != SAS_VOICE_VAG && state != paused) {
            if (type == SAS_VOICE_ATRAC3) {
                sceKernelSignalSema(g_semaId, 1);
                pspSetK1(oldK1);
                return SCE_SAS_ERROR_CHANGE_AT3_VOICE;
            }
            voice->envState = -1;
        }
        voice->state = paused + SAS_VOICE_VAG;
        voice->addr = (u32)vag;
        voice->u.end = (u32)vag + size;
        voice->loop = loop;
        sceKernelSignalSema(g_semaId, 1);
        ret = 0;
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasSetVoicePCM - Address 0x00000D48 */
s32 __sceSasSetVoicePCM(SasCore *core, u32 voiceId, void *pcm, u32 samples, s32 loopPos)
{
    s32 oldK1;
    s32 ret;
    s32 loop;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (samples - 1 > 0xFFFF) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_PCM_SIZE;
    }
    if (voiceId >= SAS_VOICE_COUNT) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_VOICE_INDEX;
    }
    if (loopPos < 0) {
        loop = 0;
        loopPos = 0;
    } else {
        loop = 1;
        if ((u32)loopPos >= samples) {
            pspSetK1(oldK1);
            return SCE_SAS_ERROR_LOOP_MODE;
        }
    }

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        SasVoice *voice = &core->voice[voiceId];
        s32 state = voice->state;
        s32 paused = state & SAS_VOICE_PAUSE_MASK;
        s32 type = state - paused;

        if (type != SAS_VOICE_PCM && state != paused) {
            if (type == SAS_VOICE_ATRAC3) {
                sceKernelSignalSema(g_semaId, 1);
                pspSetK1(oldK1);
                return SCE_SAS_ERROR_CHANGE_AT3_VOICE;
            }
            voice->envState = -1;
        }
        voice->state = paused + SAS_VOICE_PCM;
        voice->addr = (u32)pcm;
        voice->u.pcm.last = samples - 1;
        voice->u.pcm.loopPos = loopPos;
        voice->loop = loop;
        sceKernelSignalSema(g_semaId, 1);
        ret = 0;
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasSetVoiceATRAC3 - Address 0x00000EC0 */
s32 __sceSasSetVoiceATRAC3(SasCore *core, u32 voiceId, void *atrac3Context)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (voiceId >= SAS_VOICE_COUNT) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_VOICE_INDEX;
    }

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        SasVoice *voice = &core->voice[voiceId];
        s32 state = voice->state;
        s32 paused = state & SAS_VOICE_PAUSE_MASK;

        if (paused == state - SAS_VOICE_ATRAC3) {
            sceKernelSignalSema(g_semaId, 1);
            ret = SCE_SAS_ERROR_CHANGE_AT3_VOICE;
        } else {
            voice->addr = (u32)atrac3Context;
            voice->envState = -1;
            voice->state = paused + SAS_VOICE_ATRAC3;
            sceKernelSignalSema(g_semaId, 1);
            ret = 0;
        }
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasConcatenateATRAC3 - Address 0x00000FC8 */
s32 __sceSasConcatenateATRAC3(SasCore *core, u32 voiceId, void *data, u32 size)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (voiceId >= SAS_VOICE_COUNT) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_VOICE_INDEX;
    }

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        SasVoice *voice = &core->voice[voiceId];

        if (core->busy != 0) {
            sceKernelSignalSema(g_semaId, 1);
            ret = SCE_SAS_ERROR_BUSY;
        } else if ((voice->state & ~SAS_VOICE_PAUSE_MASK) != SAS_VOICE_ATRAC3) {
            sceKernelSignalSema(g_semaId, 1);
            ret = SCE_SAS_ERROR_NOT_AT3_VOICE;
        } else {
            u8 *context = (u8 *)voice->addr;

            /* 0xBC: address of the next data block (-1 when free), 0xC4: its size. */
            if (*(s32 *)(context + 0xBC) != -1) {
                sceKernelSignalSema(g_semaId, 1);
                ret = SCE_SAS_ERROR_NO_CONCATENATE_SPACE;
            } else {
                *(void **)(context + 0xBC) = data;
                *(u32 *)(context + 0xC4) = size;
                sceKernelDcacheWritebackRange(data, size);
                sceKernelSignalSema(g_semaId, 1);
                ret = 0;
            }
        }
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasUnsetATRAC3 - Address 0x00001118 */
s32 __sceSasUnsetATRAC3(SasCore *core, u32 voiceId)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (voiceId >= SAS_VOICE_COUNT) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_VOICE_INDEX;
    }

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        SasVoice *voice = &core->voice[voiceId];

        if (core->busy != 0) {
            sceKernelSignalSema(g_semaId, 1);
            ret = SCE_SAS_ERROR_BUSY;
        } else if ((voice->state & ~SAS_VOICE_PAUSE_MASK) != SAS_VOICE_ATRAC3) {
            sceKernelSignalSema(g_semaId, 1);
            ret = SCE_SAS_ERROR_NOT_AT3_VOICE;
        } else {
            voice->state = 0;
            sceKernelSignalSema(g_semaId, 1);
            ret = 0;
        }
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasSetNoise- Address 0x00001220 */
s32 __sceSasSetNoise(SasCore *core, u32 voiceId, u32 clock)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (voiceId >= SAS_VOICE_COUNT) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_VOICE_INDEX;
    }
    if (clock >= 0x40) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_NOISE_CLOCK;
    }

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        SasVoice *voice = &core->voice[voiceId];
        s32 step;

        step = 0x4000 >> (clock >> 2);
        voice->state = (voice->state & SAS_VOICE_PAUSE_MASK) + SAS_VOICE_NOISE;
        voice->addr = 0xFFFFFFFF;
        voice->u.end = step;
        if (step == 0)
            voice->u.end = 1;
        else
            voice->addr = ((0xFFFFEEAA >> ((clock & 3) * 4)) & 0xFF) * 0x01010101;
        sceKernelSignalSema(g_semaId, 1);
        ret = 0;
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasSetTrianglarWave - Address 0x0000134C */
s32 __sceSasSetTrianglarWave(SasCore *core, u32 voiceId, u32 ratio)
{
    s32 oldK1;
    s32 ret;
    u32 value;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (voiceId >= SAS_VOICE_COUNT) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_VOICE_INDEX;
    }
    if (ratio > 100) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_WAVE_VAL;
    }
    value = ratio * 44100 / 100;
    if (value == 0)
        value = 1;

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        SasVoice *voice = &core->voice[voiceId];

        voice->addr = value;
        voice->state = (voice->state & SAS_VOICE_PAUSE_MASK) + SAS_VOICE_TRIANGULAR;
        sceKernelSignalSema(g_semaId, 1);
        ret = 0;
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasSetSteepWave - Address 0x00001460 */
s32 __sceSasSetSteepWave(SasCore *core, u32 voiceId, u32 ratio)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (voiceId >= SAS_VOICE_COUNT) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_VOICE_INDEX;
    }
    if (ratio > 100) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_WAVE_VAL;
    }

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        SasVoice *voice = &core->voice[voiceId];

        voice->state = (voice->state & SAS_VOICE_PAUSE_MASK) + SAS_VOICE_STEEP;
        voice->addr = ratio * 44100 / 100;
        sceKernelSignalSema(g_semaId, 1);
        ret = 0;
    }
    pspSetK1(oldK1);
    return ret;
}

/* The bodies of the ADSR exports, also inlined into __sceSasSetSimpleADSR. */
static inline s32 sasSetADSR(SasCore *core, u32 voiceId, u32 flags, u32 attack, u32 decay, u32 sustain,
                             u32 release)
{
    s32 ret;

    if (voiceId >= SAS_VOICE_COUNT)
        return SCE_SAS_ERROR_VOICE_INDEX;

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        SasVoice *voice = &core->voice[voiceId];
        u32 max;

        if (!(flags & 1))
            attack = voice->attackRate;
        if (!(flags & 2))
            decay = voice->decayRate;
        if (!(flags & 4))
            sustain = voice->sustainRate;
        if (!(flags & 8))
            release = voice->releaseRate;

        /* A negative rate is an error. */
        max = (attack < decay) ? decay : attack;
        if (max < sustain)
            max = sustain;
        if (max < release)
            max = release;
        if ((s32)max < 0) {
            sceKernelSignalSema(g_semaId, 1);
            return SCE_SAS_ERROR_ADSR_VAL;
        }
        voice->attackRate = attack;
        voice->decayRate = decay;
        voice->sustainRate = sustain;
        voice->releaseRate = release;
        sceKernelSignalSema(g_semaId, 1);
        ret = 0;
    }
    return ret;
}

static inline s32 sasSetADSRmode(SasCore *core, u32 voiceId, u32 flags, s32 attack, s32 decay, s32 sustain,
                                 s32 release)
{
    s32 ret;

    if (voiceId >= SAS_VOICE_COUNT)
        return SCE_SAS_ERROR_VOICE_INDEX;

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        SasVoice *voice = &core->voice[voiceId];
        u32 modes = *(u32 *)&voice->attackMode; /* attack, decay, sustain and release modes */

        /* Each mask has a bit set for every mode valid in that phase. */
        if (flags & 1) {
            if (attack >= 32 || !((0x15 >> attack) & 1)) {
                sceKernelSignalSema(g_semaId, 1);
                return SCE_SAS_ERROR_ADSR_MODE;
            }
            modes = (modes & 0xFFFFFF00) | (attack & 0xFF);
        }
        if (flags & 2) {
            if (decay >= 32 || !((0x2A >> decay) & 1)) {
                sceKernelSignalSema(g_semaId, 1);
                return SCE_SAS_ERROR_ADSR_MODE;
            }
            modes = (modes & 0xFFFF00FF) | ((decay & 0xFF) << 8);
        }
        if (flags & 4) {
            if (sustain >= 32 || !((0x3F >> sustain) & 1)) {
                sceKernelSignalSema(g_semaId, 1);
                return SCE_SAS_ERROR_ADSR_MODE;
            }
            modes = (modes & 0xFF00FFFF) | ((sustain & 0xFF) << 16);
        }
        if (flags & 8) {
            if (release >= 32 || !((0x2A >> release) & 1)) {
                sceKernelSignalSema(g_semaId, 1);
                return SCE_SAS_ERROR_ADSR_MODE;
            }
            modes = (modes & 0x00FFFFFF) | (release << 24);
        }
        *(u32 *)&voice->attackMode = modes;
        sceKernelSignalSema(g_semaId, 1);
        ret = 0;
    }
    return ret;
}

static inline s32 sasSetSL(SasCore *core, u32 voiceId, u32 level)
{
    s32 ret;

    if (voiceId >= SAS_VOICE_COUNT)
        return SCE_SAS_ERROR_VOICE_INDEX;
    if (level > 0x40000000)
        return SCE_SAS_ERROR_ADSR_VAL;

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        core->voice[voiceId].sustainLevel = level;
        sceKernelSignalSema(g_semaId, 1);
        ret = 0;
    }
    return ret;
}

/* Subroutine __sceSasSetADSR - Address 0x00001574 */
s32 __sceSasSetADSR(SasCore *core, u32 voiceId, u32 flags, u32 attack, u32 decay, u32 sustain, u32 release)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = sasSetADSR(core, voiceId, flags, attack, decay, sustain, release);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasSetADSRmode - Address 0x000016DC */
s32 __sceSasSetADSRmode(SasCore *core, u32 voiceId, u32 flags, s32 attack, s32 decay, s32 sustain, s32 release)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = sasSetADSRmode(core, voiceId, flags, attack, decay, sustain, release);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasSetSL - Address 0x00001898 */
s32 __sceSasSetSL(SasCore *core, u32 voiceId, u32 level)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = sasSetSL(core, voiceId, level);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasGetEnvelopeHeight- Address 0x0000197C */
s32 __sceSasGetEnvelopeHeight(SasCore *core, u32 voiceId)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = SCE_SAS_ERROR_VOICE_INDEX;
    if (voiceId < SAS_VOICE_COUNT)
        ret = core->voice[voiceId].envHeight;
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasGetAllEnvelopeHeights - Address 0x000019C8 */
s32 __sceSasGetAllEnvelopeHeights(SasCore *core, s32 *heights)
{
    s32 oldK1;
    s32 i;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore)) || !pspK1StaBufOk(heights, SAS_VOICE_COUNT * sizeof(s32))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    /* The index is always valid: the error arm is dead code, but the original has it. */
    for (i = 0; i < SAS_VOICE_COUNT; i++)
        heights[i] = (u32)i < SAS_VOICE_COUNT ? (s32)core->voice[i].envHeight : (s32)SCE_SAS_ERROR_VOICE_INDEX;
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine __sceSasSetSimpleADSR- Address 0x00001A44 */
s32 __sceSasSetSimpleADSR(SasCore *core, u32 voiceId, u32 adsr1, u32 adsr2)
{
    s32 oldK1;
    s32 attackMode;
    s32 sustainMode;
    s32 releaseMode;
    u32 attack;
    u32 decay;
    u32 sustain;
    u32 release;
    u32 rate;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (voiceId >= SAS_VOICE_COUNT) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_VOICE_INDEX;
    }

    /* adsr1 and adsr2 are the two halves of a PlayStation SPU ADSR setting. */
    attackMode = (adsr1 & 0x8000) ? 2 : 0;
    switch ((adsr2 & 0xFFFF) >> 13) {
    case 0:
        sustainMode = 0;
        break;
    case 2:
        sustainMode = 1;
        break;
    case 4:
        sustainMode = 2;
        break;
    case 6:
        sustainMode = 3;
        break;
    default:
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_ADSR_MODE;
    }
    releaseMode = (adsr2 & 0x20) ? 3 : 1;

    sasSetADSRmode(core, voiceId, 0xF, attackMode, 3, sustainMode, releaseMode);
    sasSetSL(core, voiceId, ((adsr1 & 0xF) + 1) << 26);

    rate = ((s32)adsr1 >> 8) & 0x7F;
    if (rate == 0x7F) {
        attack = 0;
    } else {
        attack = (u32)((7 - (rate & 3)) << 26) >> (rate >> 2);
        if (attack == 0)
            attack = 1;
    }

    decay = 0x80000000 >> ((adsr1 >> 4) & 0xF);

    rate = ((s32)adsr2 >> 6) & 0x7F;
    if (rate == 0x7F) {
        sustain = 0;
    } else {
        if (sustainMode == 3)
            sustain = (7 - (rate & 3)) << 24;
        else
            sustain = (7 - (rate & 3)) << 26;
        sustain >>= rate >> 2;
        if (sustain == 0)
            sustain = 1;
    }

    rate = adsr2 & 0x1F;
    if (rate == 0x1F) {
        release = 0;
    } else {
        if (releaseMode == 1)
            release = 0x40000000 >> ((rate + 2) & 0x1F); /* Rate 30 wraps to a shift by 0, as in the original. */
        else
            release = 0x80000000 >> rate;
        if (release == 0)
            release = 1;
    }

    if ((s32)release < 0)
        release = 0x7FFFFFFF;
    if ((s32)attack < 0)
        attack = 0x7FFFFFFF;
    if ((s32)decay < 0)
        decay = 0x7FFFFFFF;
    if ((s32)sustain < 0)
        sustain = 0x7FFFFFFF;

    sasSetADSR(core, voiceId, 0xF, attack, decay, sustain, release);
    pspSetK1(oldK1);
    return 0;
}

/* The bodies of the reverb exports, also inlined into __sceSasInit. */
static inline s32 sasRevVON(SasCore *core, s32 dry, s32 wet)
{
    s32 ret;
    u8 fxSwitch;

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    fxSwitch = (dry != 0) + ((wet != 0) << 1);
    if (ret >= 0) {
        core->fxSwitch = fxSwitch;
        core->fx.byte[1] |= SAS_FX_VOL_SET;
        sceKernelSignalSema(g_semaId, 1);
    }
    return ret;
}

static inline s32 sasRevEVOL(SasCore *core, u32 volL, u32 volR)
{
    s32 ret;

    if (sceKernelGetCompiledSdkVersion() >= 0x03010000) {
        if (volL > 0x1000 || volR > 0x1000)
            return SCE_SAS_ERROR_FX_VOLUME_VAL;
    } else {
        if ((volL | volR) > 0x1000)
            return SCE_SAS_ERROR_FX_VOLUME_VAL;
    }

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        core->fxVolL = volL;
        core->fxVolR = volR;
        core->fx.byte[1] |= SAS_FX_VOL_SET;
        sceKernelSignalSema(g_semaId, 1);
    }
    return ret;
}

static inline s32 sasRevType(SasCore *core, s32 type)
{
    s32 ret;

    if ((u32)(type + 1) >= 10)
        return SCE_SAS_ERROR_FX_TYPE;

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        core->fx.word = ((core->fx.word & 0xFFFFFF00) + (type & 0xFF)) | (SAS_FX_TYPE_SET << 8);
        sceKernelSignalSema(g_semaId, 1);
        ret = 0;
    }
    return ret;
}

static inline s32 sasRevParam(SasCore *core, u32 delay, u32 feedback)
{
    s32 ret;

    if (delay >= 0x80)
        return SCE_SAS_ERROR_FX_DELAY;
    if (feedback >= 0x80)
        return SCE_SAS_ERROR_FX_FEEDBACK;

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        core->fx.word = ((core->fx.word & 0xFFFF) + (feedback << 24) + (delay << 16)) | (SAS_FX_PARAM_SET << 8);
        sceKernelSignalSema(g_semaId, 1);
        ret = 0;
    }
    return ret;
}

/* Subroutine __sceSasSetGrain - Address 0x00001E0C */
s32 __sceSasSetGrain(SasCore *core, s32 grain)
{
    s32 oldK1;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (core == NULL) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_ADDRESS;
    }
    if ((grain & 0x1F) != 0 || grain < 0x40 || grain > 0x800) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_GRAIN;
    }
    core->grain = grain >> 5;
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine __sceSasGetGrain - Address 0x00001E78 */
s32 __sceSasGetGrain(SasCore *core)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = SCE_SAS_ERROR_ADDRESS;
    if (core != NULL)
        ret = core->grain << 5;
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasSetOutputmode - Address 0x00001EB4 */
s32 __sceSasSetOutputmode(SasCore *core, u32 mode)
{
    s32 oldK1;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (core == NULL) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_ADDRESS;
    }
    if (mode >= 2) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_OUTPUT_MODE;
    }
    core->outputMode = mode;
    /* Reset the reverb delay and feedback. */
    if (mode == 1)
        core->fx.word = (core->fx.word & 0xFFFF) | (SAS_FX_PARAM_SET << 8);
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine __sceSasGetOutputmode - Address 0x00001F18 */
s32 __sceSasGetOutputmode(SasCore *core)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = SCE_SAS_ERROR_ADDRESS;
    if (core != NULL)
        ret = core->outputMode;
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasInit - Address 0x00001F50 */
s32 __sceSasInit(SasCore *core, s32 grain, s32 maxVoices, u32 outputMode, s32 sampleRate)
{
    s32 oldK1;
    s32 i;
    u32 mem;

    if (((u32)core & 0x3F) != 0 || !SAS_IS_RAM_ADDR(core))
        return SCE_SAS_ERROR_ADDRESS;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if ((grain & 0x1F) != 0 || grain < 0x40 || grain > 0x800) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_GRAIN;
    }
    if (sampleRate != 44100) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_SAMPLE_RATE;
    }
    if ((u32)(maxVoices - 1) >= SAS_VOICE_COUNT) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_MAX_VOICES;
    }
    if (outputMode >= 2) {
        pspSetK1(oldK1);
        return SCE_SAS_ERROR_OUTPUT_MODE;
    }

    for (i = 0; i < (s32)sizeof(SasCore); i++)
        ((u8 *)core)[i] = 0;

    mem = (u32)g_meMem;
    for (i = 0; i < SAS_VOICE_COUNT; i++) {
        SasVoice *voice = &core->voice[i];

        voice->meAddr = mem;
        mem += SAS_ME_VOICE_SIZE;
        voice->envState = -1;
        voice->attackMode = 0;
        voice->decayMode = 1;
        voice->sustainMode = 1;
        voice->releaseMode = 1;
        voice->unk30 = 7;
        voice->unk31 = 7;
        voice->pitch = voice->vol[0] = voice->vol[1] = voice->vol[2] = voice->vol[3] = 0x1000;
    }
    __builtin_memcpy(core->meVoice, core->voice, sizeof(core->voice));

    core->grain = grain / 32;
    core->meWork = mem;
    core->meEndFlag = -1;
    core->outputMode = outputMode;
    core->endFlag = -1;

    sasRevEVOL(core, 0, 0);
    sasRevVON(core, 1, 0);
    sasRevType(core, -1);
    sasRevParam(core, 0, 0);
    sceKernelDcacheWritebackInvalidateAll();
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine __sceSasRevVON - Address 0x000021F4 */
s32 __sceSasRevVON(SasCore *core, s32 dry, s32 wet)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = sasRevVON(core, dry, wet);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasRevEVOL - Address 0x000022C0 */
s32 __sceSasRevEVOL(SasCore *core, u32 volL, u32 volR)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = sasRevEVOL(core, volL, volR);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasRevType - Address 0x000023CC */
s32 __sceSasRevType(SasCore *core, s32 type)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = sasRevType(core, type);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasRevParam - Address 0x00002498 */
s32 __sceSasRevParam(SasCore *core, u32 delay, u32 feedback)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = sasRevParam(core, delay, feedback);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasSetPause- Address 0x00002580 */
s32 __sceSasSetPause(SasCore *core, u32 voiceBits, s32 pause)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        SasVoice *voice;

        for (voice = core->voice; voiceBits != 0; voiceBits >>= 1, voice++) {
            if (voiceBits & 1) {
                if (pause == 0)
                    voice->state &= ~SAS_VOICE_PAUSE_MASK;
                else if (core->busy == 0)
                    voice->state |= SAS_VOICE_PAUSED;
                else if ((voice->state & SAS_VOICE_PAUSE_MASK) == 0)
                    voice->state |= SAS_VOICE_PAUSE_REQ;
                else
                    voice->state |= SAS_VOICE_PAUSED;
            }
        }
        sceKernelSignalSema(g_semaId, 1);
        ret = 0;
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine __sceSasGetPauseFlag - Address 0x0000267C */
s32 __sceSasGetPauseFlag(SasCore *core)
{
    s32 oldK1;
    s32 ret;
    s32 i;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(core, sizeof(SasCore))) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    ret = sceKernelWaitSema(g_semaId, 1, NULL);
    if (ret >= 0) {
        ret = 0;
        for (i = SAS_VOICE_COUNT - 1; i >= 0; i--) {
            ret <<= 1;
            if ((core->voice[i].state & SAS_VOICE_PAUSE_MASK) != 0)
                ret |= 1;
        }
        sceKernelSignalSema(g_semaId, 1);
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine module_start - Address 0x0000273C */
s32 module_start(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    g_meMem = sceMeCalloc(SAS_ME_MEM_SIZE, 1);
    if (g_meMem == NULL)
        return 1;
    g_semaId = sceKernelCreateSema("SceSas", 0, 1, 1, NULL);
    return g_semaId < 0;
}

/* Subroutine module_stop - Address 0x000027A0 */
s32 module_stop(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    if (g_meMem != NULL)
        sceMeFree(g_meMem);
    sceKernelDeleteSema(g_semaId);
    return 0;
}
