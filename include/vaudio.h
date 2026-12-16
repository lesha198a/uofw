/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef VAUDIO_H
#define VAUDIO_H

#include "common_header.h"

/*
 * sceVaudio_driver (vaudio.prx): a "virtual" audio channel on top of the audio driver's SRC channel. Samples go
 * through the Media Engine, which can convert them, apply a sound effect and an automatic level control (ALC) before
 * they are output at 44.1 kHz.
 */

/* Number of sample frames of a channel, see sceVaudioChReserve(). */
#define SCE_VAUDIO_SAMPLE_MIN           256
#define SCE_VAUDIO_SAMPLE_MAX           2048

/* Sample formats, see sceVaudioChReserve(): bytes per sample frame?. */
#define SCE_VAUDIO_FORMAT_2             2
#define SCE_VAUDIO_FORMAT_4             4 /* VSH only */

/* Sound effects, see sceVaudioSetEffectType(). */
#define SCE_VAUDIO_EFFECT_OFF           0
#define SCE_VAUDIO_EFFECT_MAX           4

/* ALC modes, see sceVaudioSetAlcMode(). */
#define SCE_VAUDIO_ALC_OFF              0
#define SCE_VAUDIO_ALC_ON               1

/**
 * Output one buffer of samples, waiting until it can be queued.
 *
 * @param vol The volume, as sceAudioSRCOutputBlocking().
 * @param buf The samples, or NULL to flush the channel.
 *
 * @return 0 on success, otherwise < 0.
 */
s32 sceVaudioOutputBlocking(s32 vol, void *buf);

/**
 * Reserve the channel.
 *
 * @param samples The number of sample frames of an output buffer, SCE_VAUDIO_SAMPLE_MIN to SCE_VAUDIO_SAMPLE_MAX.
 *                Outside of the VSH only 256, 576, 1024, 1152 and 2048 are accepted.
 * @param freq The sampling frequency (8000 to 48000 Hz). Except 44100 Hz (and 48000 Hz for the VSH) it is
 *             converted by the SRC channel.
 * @param format One of SCE_VAUDIO_FORMAT_*.
 *
 * @return >= 0 on success, otherwise < 0.
 */
s32 sceVaudioChReserve(s32 samples, s32 freq, s32 format);

/**
 * Reserve the channel, with double buffering of up to 1024 samples per buffer. See sceVaudioChReserve().
 */
s32 sceVaudioChReserveBuffering(s32 samples, s32 freq, s32 format);

/**
 * Release the channel.
 *
 * @return 0 on success, otherwise < 0.
 */
s32 sceVaudioChRelease(void);

/**
 * Select the sound effect.
 *
 * @param effect SCE_VAUDIO_EFFECT_OFF to SCE_VAUDIO_EFFECT_MAX.
 *
 * @return 0 on success, otherwise < 0.
 */
s32 sceVaudioSetEffectType(s32 effect);

/**
 * Turn the automatic level control on or off. It only works with a number of samples that is a multiple of 8.
 *
 * @param mode One of SCE_VAUDIO_ALC_*.
 *
 * @return 0 on success, otherwise < 0.
 */
s32 sceVaudioSetAlcMode(s32 mode);

#endif /* VAUDIO_H */
