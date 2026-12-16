/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceAvcodec_wrapper (avcodec.prx): the kernel front ends of the Media Engine audio and video decoders
 * (sceAudiocodec, sceVideocodec: the code of audiocodec_260.prx and videocodec_260.prx), the DMACplus copies and
 * color space conversion (sceMpegbase) and the JPEG decoder (sceJpeg).
 */

#include <common_imp.h>

#include "avcodec_int.h"

SCE_MODULE_INFO("sceAvcodec_wrapper", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_START
    | SCE_MODULE_ATTR_EXCLUSIVE_LOAD, 1, 2);
SCE_MODULE_BOOTSTART("sceAvcodecStartEntry");
SCE_MODULE_STOP("sceAvcodecEndEntry");
SCE_SDK_VERSION(SDK_VERSION);

/* Subroutine sceAvcodecStartEntry - Address 0x00004284 */
s32 sceAvcodecStartEntry(SceSize argc __attribute__((unused)), void *argp __attribute__((unused)))
{
    mpegBaseInit();
    videocodecStart();
    jpegInit();
    return SCE_ERROR_OK;
}

/* Subroutine sceAvcodecEndEntry - Address 0x000042B4 */
s32 sceAvcodecEndEntry(SceSize argc __attribute__((unused)), void *argp __attribute__((unused)))
{
    mpegBaseEnd();
    jpegEnd();
    return SCE_ERROR_OK;
}
