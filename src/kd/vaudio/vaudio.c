/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceVaudio_driver (vaudio.prx): a "virtual" audio channel. It owns the audio driver's SRC channel and feeds it from
 * two buffers of a work area, after an optional pass through the Media Engine (format conversion, sound effect,
 * automatic level control). Every state change is serialized by one semaphore.
 */

#include <common_imp.h>

#include <audio.h>
#include <modulemgr_init.h>
#include <sysmem_kernel.h>
#include <sysmem_utils_kernel.h>
#include <threadman_kernel.h>
#include <vaudio.h>

SCE_MODULE_INFO("sceVaudio_driver", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_START
    | SCE_MODULE_ATTR_EXCLUSIVE_LOAD, 1, 8);
SCE_SDK_VERSION(SDK_VERSION);

/* sceMeCore_driver (me_wrapper): run an ME command, without / with waiting for its result? */
s32 sceMeCore_driver_635397BB(s32 cmd, ...);
s32 sceMeCore_driver_FA398D71(s32 cmd, ...);

/* ME commands */
#define VAUDIO_ME_SRC_INIT          0x120 /* (work, inBits, outBits) */
#define VAUDIO_ME_ALC_INIT          0x121 /* (work, samples, gain, unk, unk, params) */
#define VAUDIO_ME_SRC_CONVERT       0x122 /* (state, in, out, alc) */
#define VAUDIO_ME_EQ_INIT           0x123 /* (work, samples, freq) */
#define VAUDIO_ME_CMD_124           0x124 /* (freq, samples), see sceVaudioChReserveWithDpc() */
#define VAUDIO_ME_CMD_125           0x125 /* (pcm, buf, meParam), see sceVaudioOutputBlocking() */
#define VAUDIO_ME_CMD_126           0x126 /* (), see sceVaudioChRelease() */

/* The work area: two PCM buffers, then the ME state. */
#define VAUDIO_WORK_SIZE            0xA300
#define VAUDIO_PCM_BUF_SIZE         0x2000
#define VAUDIO_ME_STATE_OFFSET      0x4000

#define VAUDIO_GAIN_UNITY           0x7FFFFF  /* 1.0 */
#define VAUDIO_GAIN_EFFECT          0x392CCF  /* ~0.45 (-7 dB) while an effect is on */
#define VAUDIO_ALC_PARAMS_DEFAULT   0x3333333

#define VAUDIO_VOLUME_MAX           0xFFFFF

/* g_vaudio.reconfig: the effect or ALC mode changed; the next output mutes, reconfigures the ME, then unmutes. */
#define VAUDIO_RECONFIG_NONE        0
#define VAUDIO_RECONFIG_PENDING     1
#define VAUDIO_RECONFIG_UNMUTE      2

/* g_vaudio.mode */
#define VAUDIO_MODE_SINGLE          0
#define VAUDIO_MODE_SECOND_HALF     1 /* buffering: the next output fills the 2nd half and plays the buffer */
#define VAUDIO_MODE_FIRST_HALF      2 /* buffering: the next output fills the 1st half */

/* Segments (address >> 29) that are cached: KU0 (0, 1), K0 (4), K2/K3 (6, 7). */
#define VAUDIO_IS_CACHED(p)         (((0xD3 >> ((u32)(p) >> 29)) & 1) != 0)
#define VAUDIO_CACHED(p)            ((void *)((u32)(p) & ~0x60000000))

typedef struct {
    u32 samples; // 0: sample frames per conversion
    u32 inSize; // 4: bytes per input sample frame
    u32 outSize; // 8: bytes per output sample frame
    u32 unk12;
    u8 srcWork[0x270]; // 16: ME work of the SRC/ALC commands
    u8 eqWork[0x6080]; // 640: ME work of VAUDIO_ME_EQ_INIT
} VaudioMeState;

typedef struct {
    SceUID fplId; // 0
    SceUID semaId; // 4
    u8 *work; // 8: the work area, uncached
    u16 samples; // 12: sample frames per buffer (both halves when buffering)
    s8 reconfig; // 14: one of VAUDIO_RECONFIG_*
    u8 format; // 15: 0 when the channel is not reserved
    s8 effect; // 16
    s8 bufIdx; // 17: the PCM buffer being filled
    u8 rateIdx; // 18: see vaudioRateIndex()
    s8 alcMode; // 19
    s8 mode; // 20: one of VAUDIO_MODE_*
    s16 meParam; // 22: < 0: output without the ME command 0x125
} SceVaudio;

static s32 vaudioOutput(s32 vol, void *buf);
static s32 vaudioChReserve(u32 samples, s32 freq, s32 format, s32 buffering, s32 meParam);
static u32 vaudioRateIndex(s32 freq);
static s32 vaudioSrcInit(VaudioMeState *st, u32 inBits, u32 outBits, s32 freq, u32 samples);
static s32 vaudioAlcInit(VaudioMeState *st, u32 samples, s32 gain, s32 unk1, s32 unk2, s32 params);
static s32 vaudioSrcConvert(VaudioMeState *st, void *in, void *out, s32 alc);

/* ALC parameters of each effect (1..4), by sampling rate index. */
static const s32 g_vaudioEffectParams[9][4] = { // 0x139C
    { 0x02343313, 0x04332234, 0x03224322, 0x01432331 },
    { 0x02343313, 0x04332234, 0x03224322, 0x01432331 },
    { 0x02343313, 0x04332234, 0x03224322, 0x01432331 },
    { 0x03433133, 0x03322343, 0x02243223, 0x04323313 },
    { 0x03433133, 0x03322343, 0x02243223, 0x04323313 },
    { 0x03433133, 0x03322343, 0x02243223, 0x04323313 },
    { 0x03433133, 0x03322343, 0x02243223, 0x04323313 },
    { 0x03433133, 0x03322343, 0x02243223, 0x04323313 },
    { 0x04331333, 0x03223433, 0x02432233, 0x03233133 },
};

/* Error codes of the ME commands -1..-8. */
static const s32 g_vaudioMeErrors[8] = { // 0x1430
    SCE_ERROR_INVALID_SIZE,
    SCE_ERROR_INVALID_POINTER,
    SCE_ERROR_NOT_INITIALIZED,
    SCE_ERROR_INVALID_FORMAT,
    0x80000002,
    SCE_ERROR_DFUNC,
    SCE_ERROR_DFUNC,
    SCE_ERROR_OK,
};

SceVaudio g_vaudio; // 0x1450

static inline void vaudioSetVolumeOffset(s32 offset)
{
    if (sceKernelApplicationType() == SCE_INIT_APPLICATION_VSH)
        sceAudioSetVolumeOffset(offset);
}

static inline VaudioMeState *vaudioMeState(void)
{
    return (VaudioMeState *)(g_vaudio.work + VAUDIO_ME_STATE_OFFSET);
}

static inline s32 vaudioAlcSetup(u32 samples)
{
    s32 effect = g_vaudio.effect;

    return vaudioAlcInit(vaudioMeState(), samples, (effect != 0) ? VAUDIO_GAIN_EFFECT : VAUDIO_GAIN_UNITY,
        VAUDIO_GAIN_UNITY, 0,
        (effect != 0) ? g_vaudioEffectParams[g_vaudio.rateIdx][effect - 1] : VAUDIO_ALC_PARAMS_DEFAULT);
}

static inline s32 vaudioMeError(s32 ret)
{
    if ((u32)(ret + 8) < 8)
        ret = g_vaudioMeErrors[-ret - 1];
    return ret;
}

/* Subroutine sceVaudioOutputBlocking - Address 0x00000000 */
s32 sceVaudioOutputBlocking(s32 vol, void *buf)
{
    s32 oldK1;
    s32 ret;
    s32 prev;
    s32 meParam;
    u32 frames;
    u8 *pcm;

    frames = g_vaudio.samples >> (g_vaudio.mode > 0);
    oldK1 = pspShiftK1();
    if (!pspK1DynBufOk(buf, frames * g_vaudio.format * 2)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    meParam = g_vaudio.meParam;
    if (meParam < 0) {
        ret = vaudioOutput(vol, buf);
        pspSetK1(oldK1);
        return ret;
    }

    if (buf != NULL)
        sceKernelDcacheWritebackRange(buf, frames * 4);
    prev = 0;
    for (;;) {
        pcm = g_vaudio.work + g_vaudio.bufIdx * VAUDIO_PCM_BUF_SIZE;
        if (g_vaudio.mode == VAUDIO_MODE_SECOND_HALF)
            pcm += frames * 4;
        ret = sceMeCore_driver_FA398D71(VAUDIO_ME_CMD_125, pcm, buf, meParam);
        if (ret < 0)
            break;
        if ((ret & 2) != 0)
            vaudioOutput(vol, pcm);
        else if (buf == NULL || prev != 0)
            break;
        if ((ret & 1) != 0) {
            prev = ret;
            if (ret == 1)
                break;
        }
    }

    /* The ME errors are dropped. */
    ret = SCE_ERROR_OK;
    if (buf == NULL)
        ret = vaudioOutput(vol, NULL);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceVaudioChReserveWithDpc - Address 0x0000019C */
s32 sceVaudioChReserveWithDpc(u32 samples, s32 freq, s32 format)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = sceKernelWaitSema(g_vaudio.semaId, 1, NULL);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    ret = sceMeCore_driver_635397BB(VAUDIO_ME_CMD_124, freq, samples);
    sceKernelSignalSema(g_vaudio.semaId, 1);
    pspSetK1(oldK1);
    if (ret >= 0)
        ret = vaudioChReserve(samples, freq, format, 1, 0x800);
    return ret;
}

/* Subroutine sceVaudioChRelease - Address 0x00000264 */
s32 sceVaudioChRelease(void)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = sceKernelWaitSema(g_vaudio.semaId, 1, NULL);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    sceAudioSRCOutputBlocking(0, NULL);
    ret = sceAudioSRCChRelease();
    if (ret >= 0) {
        if (g_vaudio.meParam > 0) {
            g_vaudio.meParam = -1;
            sceMeCore_driver_635397BB(VAUDIO_ME_CMD_126);
        }
        sceAudioSetFrequency(44100);
        if (g_vaudio.reconfig == VAUDIO_RECONFIG_UNMUTE) {
            g_vaudio.reconfig = VAUDIO_RECONFIG_NONE;
            vaudioSetVolumeOffset(0);
        }
        g_vaudio.format = 0;
    }
    sceKernelSignalSema(g_vaudio.semaId, 1);
    pspSetK1(oldK1);
    return ret;
}

/*
 * Subroutine sceVaudioSetEffectTypeInternal - Address 0x00000350
 * sceVaudioSetEffectType() returning @p ret on success.
 */
s32 sceVaudioSetEffectTypeInternal(u32 effect, s32 ret)
{
    s32 oldK1;
    s32 res;

    if (effect > SCE_VAUDIO_EFFECT_MAX)
        return SCE_ERROR_INVALID_INDEX;

    oldK1 = pspShiftK1();
    res = sceKernelWaitSema(g_vaudio.semaId, 1, NULL);
    if (res < 0) {
        pspSetK1(oldK1);
        return res;
    }
    if (g_vaudio.effect != (s32)effect) {
        g_vaudio.effect = effect;
        g_vaudio.reconfig = VAUDIO_RECONFIG_PENDING;
        if (sceAudioOutput2GetRestSample() <= 0)
            vaudioSetVolumeOffset(g_vaudio.effect != 0);
    }
    sceKernelSignalSema(g_vaudio.semaId, 1);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceVaudioSetAlcMode - Address 0x00000434 */
s32 sceVaudioSetAlcMode(s32 mode)
{
    s32 oldK1;
    s32 ret;

    if ((u32)mode > SCE_VAUDIO_ALC_ON)
        return SCE_ERROR_INVALID_INDEX;

    oldK1 = pspShiftK1();
    ret = sceKernelWaitSema(g_vaudio.semaId, 1, NULL);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    if (g_vaudio.alcMode != mode) {
        g_vaudio.alcMode = mode;
        g_vaudio.reconfig = VAUDIO_RECONFIG_PENDING;
    }
    sceKernelSignalSema(g_vaudio.semaId, 1);
    pspSetK1(oldK1);
    return SCE_ERROR_OK;
}

/* Subroutine sub_000004D0 - Address 0x000004D0 */
static s32 vaudioInit(void)
{
    s32 ret;
    void *mem;

    g_vaudio.semaId = sceKernelCreateSema("SceVaudio", SCE_KERNEL_SA_THPRI | 0x1, 1, 1, NULL);
    if (g_vaudio.semaId < 0)
        return g_vaudio.semaId;

    g_vaudio.fplId = sceKernelCreateFpl("SceVaudioWork", SCE_KERNEL_PRIMARY_USER_PARTITION,
        0x100 /* allocate from the top of the partition? */, VAUDIO_WORK_SIZE, 1, NULL);
    if (g_vaudio.fplId < 0) {
        sceKernelDeleteSema(g_vaudio.semaId);
        return g_vaudio.fplId;
    }
    ret = sceKernelAllocateFpl(g_vaudio.fplId, &mem, NULL);
    if (ret < 0) {
        sceKernelDeleteSema(g_vaudio.semaId);
        sceKernelDeleteFpl(g_vaudio.fplId);
        return ret;
    }
    /* Uncached alias: K1 (0xA...) for a kernel address, KU1 (0x4...) for a user one. */
    g_vaudio.work = (u8 *)((u32)mem | ((((s32)mem >> 31) + 2) << 29));
    return SCE_ERROR_OK;
}

/* Subroutine sceVaudioChReserve - Address 0x000005BC */
s32 sceVaudioChReserve(s32 samples, s32 freq, s32 format)
{
    return vaudioChReserve(samples, freq, format, 0, -1);
}

/* Subroutine sceVaudioChReserveBuffering - Address 0x000005DC */
s32 sceVaudioChReserveBuffering(s32 samples, s32 freq, s32 format)
{
    return vaudioChReserve(samples, freq, format, 1, -1);
}

/* Subroutine sceVaudioSetDpcSpeed - Address 0x000005FC */
s32 sceVaudioSetDpcSpeed(s32 meParam)
{
    if (g_vaudio.meParam < 0)
        return SCE_ERROR_NOT_INITIALIZED;
    if ((u32)(meParam - 0x400) > 0xC00)
        return SCE_ERROR_INVALID_VALUE;
    g_vaudio.meParam = meParam;
    return SCE_ERROR_OK;
}

/* Subroutine sceVaudioSetEffectType - Address 0x00000638 */
s32 sceVaudioSetEffectType(s32 effect)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = sceVaudioSetEffectTypeInternal(effect, SCE_ERROR_OK);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceVaudioGetNumberOfEffect - Address 0x00000668 */
s32 sceVaudioGetNumberOfEffect(void)
{
    /* Number of effect types? */
    return 5;
}

/* Subroutine module_start - Address 0x00000670 */
s32 module_start(SceSize argSize __attribute__((unused)), const void *argp __attribute__((unused)))
{
    if (vaudioInit() < 0)
        return SCE_KERNEL_NO_RESIDENT;
    return SCE_KERNEL_RESIDENT;
}

/* Subroutine module_stop - Address 0x00000690 */
s32 module_stop(SceSize argSize __attribute__((unused)), const void *argp __attribute__((unused)))
{
    if (g_vaudio.format != 0)
        sceVaudioChRelease();
    sceKernelDeleteSema(g_vaudio.semaId);
    sceKernelDeleteFpl(g_vaudio.fplId);
    return SCE_KERNEL_STOP_SUCCESS;
}

/*
 * Subroutine sub_000006E8 - Address 0x000006E8
 * Fill the current PCM buffer from @p buf (through the ME when an effect or the ALC is on) and output it once full.
 * @p buf NULL flushes the channel.
 */
static s32 vaudioOutput(s32 vol, void *buf)
{
    s32 ret;
    s32 res;
    s32 output;
    s32 alc;
    s32 i;
    s32 n;
    u8 *pcm;
    u8 *dst;

    ret = sceKernelWaitSema(g_vaudio.semaId, 1, NULL);
    if (ret < 0)
        return ret;
    if (g_vaudio.format == 0) {
        sceKernelSignalSema(g_vaudio.semaId, 1);
        return SCE_ERROR_NOT_INITIALIZED;
    }

    if (buf == NULL) {
        sceKernelMemset32((void *)((((u32)g_vaudio.work + VAUDIO_ME_STATE_OFFSET + 0x50) & ~0x3F) + 0x100), 0, 184);
        if (g_vaudio.mode == VAUDIO_MODE_SECOND_HALF) {
            /* Play the half-filled buffer padded with silence. */
            pcm = g_vaudio.work + g_vaudio.bufIdx * VAUDIO_PCM_BUF_SIZE;
            sceKernelMemset32(pcm + (g_vaudio.samples >> 1) * 4, 0, g_vaudio.samples * 2);
            ret = sceAudioSRCOutputBlocking(vol, pcm);
        }
        if (ret >= 0)
            ret = sceAudioSRCOutputBlocking(0, NULL);
        vaudioSetVolumeOffset(g_vaudio.effect != 0);
        g_vaudio.mode = (g_vaudio.mode != VAUDIO_MODE_SINGLE) ? VAUDIO_MODE_FIRST_HALF : VAUDIO_MODE_SINGLE;
        g_vaudio.bufIdx = 0;
        sceKernelSignalSema(g_vaudio.semaId, 1);
        return ret;
    }

    pcm = g_vaudio.work + g_vaudio.bufIdx * VAUDIO_PCM_BUF_SIZE;
    dst = pcm;
    output = 1;
    if (g_vaudio.mode > VAUDIO_MODE_SINGLE) {
        output = g_vaudio.mode & 1;
        if (output)
            dst = pcm + (g_vaudio.samples >> 1) * 4;
        g_vaudio.mode = output + 1;
    }

    alc = 0;
    if ((g_vaudio.samples & 7) == 0)
        alc = g_vaudio.alcMode & 1;
    if (g_vaudio.effect != 0 || alc != 0)
        ret = vaudioSrcConvert(vaudioMeState(), buf, dst, alc);
    else {
        dst = VAUDIO_CACHED(dst);
        pcm = VAUDIO_CACHED(pcm);
        if (g_vaudio.format == SCE_VAUDIO_FORMAT_2) {
            if (g_vaudio.mode > VAUDIO_MODE_SINGLE) {
                if (dst != VAUDIO_CACHED(buf))
                    sceKernelMemcpy(dst, buf, g_vaudio.samples * 2);
            } else
                pcm = buf; /* output the caller's buffer directly */
        } else {
            n = g_vaudio.samples * 2;
            for (i = 0; i < n; i++)
                ((s32 *)dst)[i] = ((s16 *)buf)[i];
        }
        ret = SCE_ERROR_OK;
    }

    if (ret >= 0 && output) {
        if (sceKernelApplicationType() != SCE_INIT_APPLICATION_VSH && g_vaudio.effect != 0)
            vol = (vol * 2 < VAUDIO_VOLUME_MAX) ? vol * 2 : VAUDIO_VOLUME_MAX;
        ret = sceAudioSRCOutputBlocking(vol, pcm);
        g_vaudio.bufIdx ^= 1;
    }

    if (g_vaudio.reconfig == VAUDIO_RECONFIG_UNMUTE) {
        g_vaudio.reconfig = VAUDIO_RECONFIG_NONE;
        vaudioSetVolumeOffset(g_vaudio.effect != 0);
    } else if (g_vaudio.reconfig == VAUDIO_RECONFIG_PENDING) {
        g_vaudio.reconfig = VAUDIO_RECONFIG_UNMUTE;
        vaudioSetVolumeOffset(-1);
        res = vaudioAlcSetup(g_vaudio.samples >> (g_vaudio.mode > VAUDIO_MODE_SINGLE));
        if (res < 0)
            ret = res;
    }
    sceKernelSignalSema(g_vaudio.semaId, 1);
    return ret;
}

/* Subroutine sub_00000AC8 - Address 0x00000AC8 */
static s32 vaudioChReserve(u32 samples, s32 freq, s32 format, s32 buffering, s32 meParam)
{
    s32 oldK1;
    s32 ret;
    s32 srcFreq;
    u32 len;

    if (samples - SCE_VAUDIO_SAMPLE_MIN > SCE_VAUDIO_SAMPLE_MAX - SCE_VAUDIO_SAMPLE_MIN)
        return SCE_ERROR_INVALID_SIZE;
    if (format != SCE_VAUDIO_FORMAT_4 && format != SCE_VAUDIO_FORMAT_2)
        return SCE_ERROR_INVALID_FORMAT;

    oldK1 = pspShiftK1();
    ret = sceKernelWaitSema(g_vaudio.semaId, 1, NULL);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    if (g_vaudio.format != 0) {
        sceKernelSignalSema(g_vaudio.semaId, 1);
        pspSetK1(oldK1);
        return SCE_ERROR_BUSY;
    }
    if (sceKernelApplicationType() != SCE_INIT_APPLICATION_VSH) {
        /* These two return with the semaphore held and K1 still shifted, as in the original. */
        if (samples != 256 && samples != 576 && samples != 1024 && samples != 1152 && samples != 2048)
            return SCE_ERROR_INVALID_SIZE;
        if (format != SCE_VAUDIO_FORMAT_2)
            return SCE_ERROR_INVALID_FORMAT;
    }

    /* Output 44.1 kHz (or 48 kHz for the VSH) directly, convert anything else to 44.1 kHz. */
    if (((freq == 48000 && sceKernelApplicationType() == SCE_INIT_APPLICATION_VSH) || freq == 44100)
        && sceAudioSetFrequency(freq) >= 0)
        srcFreq = 0;
    else {
        sceAudioSetFrequency(44100);
        srcFreq = freq;
    }

    g_vaudio.mode = VAUDIO_MODE_SINGLE;
    len = samples;
    if (buffering != 0 && samples <= 1024) {
        g_vaudio.mode = VAUDIO_MODE_FIRST_HALF;
        len = samples * 2;
    }
    g_vaudio.format = format;
    g_vaudio.samples = len;
    g_vaudio.rateIdx = vaudioRateIndex(freq);
    g_vaudio.bufIdx = 0;
    vaudioSrcInit(vaudioMeState(), format * 8, 16, freq, samples);
    ret = vaudioAlcSetup(samples);
    if (ret >= 0) {
        ret = sceAudioSRCChReserve(len, srcFreq, 2);
        if (ret >= 0)
            g_vaudio.meParam = meParam;
    }
    sceKernelSignalSema(g_vaudio.semaId, 1);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sub_00000D84 - Address 0x00000D84 */
static u32 vaudioRateIndex(s32 freq)
{
    switch (freq) {
    case 48000:
        return 1;
    case 32000:
        return 2;
    case 22050:
        return 3;
    case 24000:
        return 4;
    case 16000:
        return 5;
    case 11025:
        return 6;
    case 12000:
        return 7;
    case 8000:
        return 8;
    case 44100:
    default:
        return 0;
    }
}

/* Subroutine sub_00000E0C - Address 0x00000E0C */
static s32 vaudioSrcInit(VaudioMeState *st, u32 inBits, u32 outBits, s32 freq, u32 samples)
{
    s32 ret;

    ret = sceMeCore_driver_635397BB(VAUDIO_ME_SRC_INIT, st->srcWork, inBits, outBits);
    if (ret >= 0) {
        st->inSize = (inBits >> 3) * 2;
        st->outSize = (outBits >> 3) * 2;
        if ((samples & 7) == 0 && inBits == 16)
            ret = sceMeCore_driver_635397BB(VAUDIO_ME_EQ_INIT, st->eqWork, samples, freq);
    }
    return vaudioMeError(ret);
}

/* Subroutine sub_00000EF0 - Address 0x00000EF0 */
static s32 vaudioAlcInit(VaudioMeState *st, u32 samples, s32 gain, s32 unk1, s32 unk2, s32 params)
{
    s32 ret;

    ret = sceMeCore_driver_635397BB(VAUDIO_ME_ALC_INIT, st->srcWork, samples, gain, unk1, unk2, params);
    st->samples = samples;
    return vaudioMeError(ret);
}

/* Subroutine sub_00000F70 - Address 0x00000F70 */
static s32 vaudioSrcConvert(VaudioMeState *st, void *in, void *out, s32 alc)
{
    s32 ret;

    if (VAUDIO_IS_CACHED(in))
        sceKernelDcacheWritebackRange(in, st->samples * st->inSize);
    if (VAUDIO_IS_CACHED(out))
        sceKernelDcacheInvalidateRange(out, st->samples * st->outSize);
    ret = sceMeCore_driver_FA398D71(VAUDIO_ME_SRC_CONVERT, st, in, out, alc);
    return vaudioMeError(ret);
}
