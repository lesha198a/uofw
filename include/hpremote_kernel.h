/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * Headphone remote (sceHP_Remote_Driver) kernel API.
 */

#ifndef HPREMOTE_KERNEL_H
#define HPREMOTE_KERNEL_H

#include "common_header.h"

/** Remote keys. */
enum SceHprmKeys {
    SCE_HPRM_KEY_PLAYPAUSE = 0x01,
    SCE_HPRM_KEY_FORWARD = 0x04,
    SCE_HPRM_KEY_BACK = 0x08,
    SCE_HPRM_KEY_VOL_UP = 0x10,
    SCE_HPRM_KEY_VOL_DOWN = 0x20,
    SCE_HPRM_KEY_HOLD = 0x80
};

/** Remote key transitions accumulated since the last read. */
typedef struct {
    u32 uiMake; // 0
    u32 uiBreak; // 4
    u32 uiPress; // 8
    u32 uiRelease; // 12
} SceHprmLatch;

/** Driver hook run from the VBlank handler when the plug state changes. */
typedef void (*SceHprmHookFunc)(u8 hpConnect, u32 unk, s8 headphone, s8 remote, s8 microphone, void *arg);

s32 sceHprmInit(void);
s32 sceHprmResume(void);
s32 sceHprmSuspend(void);
s32 sceHprmEnd(void);
s32 sceHprmRegisterCallback(s32 slot, SceUID cbid);
s32 sceHprmUnregitserCallback(s32 slot);
s32 sceHprmPeekCurrentKey(u32 *key);
s32 sceHprmPeekLatch(SceHprmLatch *latch);
s32 sceHprmReadLatch(SceHprmLatch *latch);
s32 sceHprmGetHpDetect(void);
s32 sceHprmIsHeadphoneExist(void);
s32 sceHprmIsRemoteExist(void);
s32 sceHprmIsMicrophoneExist(void);
s32 sceHprmPeekSircsBuffer(void);
s32 sceHprmReadSircsBuffer(void);

/** The internal state of the driver. */
typedef struct SceHprm SceHprm;

/** Turns the remote off until sceHprm_driver_C00DE13F() or a resume. */
s32 sceHprm_driver_06C478D4(void);
/** Gets values the remote sent when it was connected; SCE_ERROR_NOT_FOUND without a remote. */
s32 sceHprm_driver_0B83352B(s32 *arg0, s32 *arg1, s32 *arg2, s32 *arg3);
s32 sceHprm_driver_1C3525DD(void);
s32 sceHprm_driver_2E1A7B7C(void);
/** Sets the remote keys that cause a power tick when they change. */
s32 sceHprm_driver_2F17A548(u32 keys);
s32 sceHprm_driver_301063CC(void);
/** Sets the hook that is called when the plug state changes. */
s32 sceHprm_driver_8AEC8EE9(SceHprmHookFunc hook, void *arg);
/** Sets both values to 0. */
s32 sceHprm_driver_8C728BB4(s32 *arg0, s32 *arg1);
s32 sceHprm_driver_9BDE174B(void);
s32 sceHprm_driver_A0B1A19B(void);
u32 sceHprm_driver_B2BEADB8(void);
/** Returns the state of the main thread and optionally a pointer to the internal state. */
s32 sceHprm_driver_B6895C1C(SceHprm **info);
/** Makes the main thread detect the remote again, as after a resume. */
s32 sceHprm_driver_C00DE13F(void);
/** Gets the keys set by sceHprm_driver_2F17A548(). */
s32 sceHprm_driver_D3F17366(u32 *keys);
s32 sceHprm_driver_DC895B2B(void);
s32 sceHprm_driver_DFE72E99(void);

#endif /* HPREMOTE_KERNEL_H */
