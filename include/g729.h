/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef G729_H
#define G729_H

#include "common_header.h"

/*
 * sceG729 (g729.prx): ITU-T G.729 speech encoder/decoder running on the Media Engine. A frame is 80 16-bit PCM
 * samples (10 ms at 8 kHz). Up to G729_MAX_INSTANCES encoders and decoders can be open at once.
 */

#define SCE_G729_ERROR_NO_RESOURCE      0x80680000 /* resource creation failed, or no free instance */
#define SCE_G729_ERROR_INVALID_PARAM    0x80680001
#define SCE_G729_ERROR_NOT_READY        0x80680002 /* no resource, or the instance is not open */
#define SCE_G729_ERROR_BUSY             0x80680003 /* resource already created, or an instance still open */
#define SCE_G729_ERROR_INVALID_NUM      0x80680005 /* too many instances requested */

#define G729_MAX_INSTANCES              4

/* Size in bytes of one PCM frame. */
#define G729_PCM_FRAME_SIZE             160

/* Encoder bit rates (sceG729EncodeInit() mode): the size of an encoded frame. */
#define G729_ENCODE_MODE_6400           0 /* G.729 Annex D, 8 bytes */
#define G729_ENCODE_MODE_8000           1 /* G.729, 10 bytes */
#define G729_ENCODE_MODE_11800          2 /* G.729 Annex E, 15 bytes */

/**
 * Create the memory of @p num encoder instances.
 *
 * @param num The number of instances, at most G729_MAX_INSTANCES.
 *
 * @return 0 on success, otherwise < 0.
 */
s32 sceG729EncodeInitResource(u32 num);

/**
 * Free the encoder memory. Fails if an encoder instance is still open.
 *
 * @return 0 on success, otherwise < 0.
 */
s32 sceG729EncodeTermResource(void);

/**
 * Open an encoder instance.
 *
 * @param mode One of G729_ENCODE_MODE_*.
 * @param unk 0 or 1, passed to the Media Engine (voice activity detection?).
 *
 * @return The instance id on success, otherwise < 0.
 */
s32 sceG729EncodeInit(s32 mode, u32 unk);

/**
 * Reset an encoder instance to the state of sceG729EncodeInit().
 *
 * @return >= 0 on success, otherwise < 0.
 */
s32 sceG729EncodeReset(s32 id);

/**
 * Close an encoder instance.
 *
 * @return 0 on success, otherwise < 0.
 */
s32 sceG729EncodeExit(s32 id);

/**
 * Encode one frame.
 *
 * @param id The instance.
 * @param in G729_PCM_FRAME_SIZE bytes of PCM, 2-byte aligned.
 * @param out Receives the encoded frame (8, 10 or 15 bytes depending on the mode).
 *
 * @return >= 0 on success, otherwise < 0.
 */
s32 sceG729EncodeCore(s32 id, const void *in, void *out);

/** Like sceG729EncodeInitResource(), for decoders. */
s32 sceG729DecodeInitResource(u32 num);

/** Like sceG729EncodeTermResource(), for decoders. */
s32 sceG729DecodeTermResource(void);

/**
 * Open a decoder instance.
 *
 * @return The instance id on success, otherwise < 0.
 */
s32 sceG729DecodeInit(void);

/**
 * Reset a decoder instance to the state of sceG729DecodeInit().
 *
 * @return @p id on success, otherwise < 0.
 */
s32 sceG729DecodeReset(s32 id);

/** Like sceG729EncodeExit(), for decoders. */
s32 sceG729DecodeExit(s32 id);

/**
 * Decode one frame.
 *
 * @param id The instance.
 * @param bits The size of the frame in bits: 0 (no frame), 15 or 16 (comfort noise frame, G.729 Annex B),
 *             64, 80 or 118 (speech frame at 6.4, 8 or 11.8 kbit/s).
 * @param unk 0 or 1, passed to the Media Engine (frame erasure flag?).
 * @param in The encoded frame, (bits + 7) / 8 bytes.
 * @param out Receives G729_PCM_FRAME_SIZE bytes of PCM, 2-byte aligned.
 *
 * @return >= 0 on success, otherwise < 0.
 */
s32 sceG729DecodeCore(s32 id, u32 bits, u32 unk, const void *in, void *out);

#endif /* G729_H */
