/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef USBMIC_H
#define USBMIC_H

#include "common_header.h"

/*
 * sceUSBMic_Driver (usbmic.prx): a USB audio microphone ("USB Accessory Mic") plugged into the PSP's USB port, which
 * the PSP talks to as a USB device. Captured samples are signed 16-bit mono PCM; the device sends them at 44100 Hz
 * and the driver downsamples to 22050 or 11025 Hz on request.
 *
 * Call sceUsbMicInputInit() or sceUsbMicInputInitEx() once, then sceUsbMicInput() (asynchronous: wait with
 * sceUsbMicWaitInputEnd() or poll with sceUsbMicPollInputEnd()) or sceUsbMicInputBlocking().
 */

/* Error codes. */
#define SCE_ERROR_USBMIC_NO_INPUT               0x80243801 /* no input requested since the last init */
#define SCE_ERROR_USBMIC_INVALID_POINTER        0x80243804 /* parameter or buffer not accessible to the caller */
#define SCE_ERROR_USBMIC_INVALID_MAX_SAMPLES    0x80243806 /* sample count <= 0 or not a multiple of 64 */
#define SCE_ERROR_USBMIC_INVALID_SAMPLERATE     0x8024380A /* not 44100, 22050 or 11025 */
#define SCE_ERROR_USBMIC_BUSY                   0x80243810 /* an input is already in progress */
#define SCE_ERROR_USBMIC_NOT_CONNECTED          0x80243820 /* no microphone, or it was unplugged during the input */
#define SCE_ERROR_USBMIC_NOT_STARTED            0x80243821 /* the USB driver has not been started */

/*
 * Microphone settings for sceUsbMicInputInitEx(). The driver keeps the low 16 bits of each field and sends them to
 * the microphone as they are (see sceUsbMicInputInit() for the values it uses); their meaning is unknown.
 */
typedef struct {
    s32 unk0;
    s32 unk4;
    s32 unk8;
    s32 unk12;
    s32 unk16;
    s32 unk20;
} SceUsbMicInputInitExParam;

/**
 * Sets the microphone up. Same as sceUsbMicInputInitEx() with { unk1, unk2, unk3, 0, 3, 2 }.
 *
 * @return 0 on success, < 0 on error.
 */
s32 sceUsbMicInputInit(s32 unk1, s32 unk2, s32 unk3);

/**
 * Sets the microphone up and forgets the last input. When the microphone talks to the PSP through the USB
 * accessory protocol, also stops its streaming and waits until it has stopped.
 *
 * @param param The settings.
 *
 * @return 0 on success, < 0 on error.
 */
s32 sceUsbMicInputInitEx(SceUsbMicInputInitExParam *param);

/**
 * Starts recording into a buffer, and returns at once.
 *
 * @param maxSamples Number of samples to record, a multiple of 64.
 * @param sampleRate 44100, 22050 or 11025.
 * @param buf Buffer for maxSamples 16-bit samples. NULL stops the input in progress.
 *
 * @return 0 on success, < 0 on error.
 */
s32 sceUsbMicInput(s32 maxSamples, s32 sampleRate, s16 *buf);

/**
 * Same as sceUsbMicInput(), then waits for the end of the input.
 *
 * @return maxSamples on success, < 0 on error.
 */
s32 sceUsbMicInputBlocking(s32 maxSamples, s32 sampleRate, s16 *buf);

/**
 * Waits for the end of the input started by sceUsbMicInput().
 *
 * @return 0 on success, < 0 on error.
 */
s32 sceUsbMicWaitInputEnd(void);

/**
 * Checks whether an input is in progress.
 *
 * @return 0 when no input is in progress (the last one ended), 1 otherwise, < 0 on error.
 */
s32 sceUsbMicPollInputEnd(void);

/**
 * Gets the number of samples recorded so far by the last input.
 *
 * @return The number of samples, < 0 on error.
 */
s32 sceUsbMicGetInputLength(void);

#endif /* USBMIC_H */
