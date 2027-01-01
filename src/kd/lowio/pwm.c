/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* lowio, PWM (0xBE300000, 3 channels). */

#include <common_imp.h>
#include <sysmem_sysevent.h>

#include "lowio_int.h"

#define PWM_CHANNEL_COUNT       3

/* The registers of one channel. */
typedef struct {
    vu32 ctrl;      /* 0x00: bits 0-5: clock setting, bit 15: busy */
    vu32 enable;    /* 0x04 */
    vu32 update;    /* 0x08 */
    vu32 unkC;      /* 0x0C */
    vu32 period;    /* 0x10 */
    vu32 duty;      /* 0x14 */
    vu32 unk18[2];  /* 0x18 */
} ScePwmRegs;

#define g_pwmRegs               ((ScePwmRegs *)0xBE300000)

/* g_pwmState values. */
#define PWM_STATE_STOPPED       0
#define PWM_STATE_RUNNING       1
#define PWM_STATE_STOPPING      2

static s32 pwmSysEventHandler(s32 eventId, char *eventName, void *param, s32 *result);

/* 0xC684 */
static SceSysEventHandler g_pwmSysEvent = {
    sizeof(SceSysEventHandler), "ScePwm", 0x00FFFF00, pwmSysEventHandler, 0, 0, NULL, { 0 }
};

static u8 g_pwmState[PWM_CHANNEL_COUNT]; /* 0xC848 */

/* Subroutine pwmHwInit - Address 0x0000386C */
static s32 pwmHwInit(void)
{
    s32 i;

    sysregPwmClkEnable();
    sysregPwmIoEnable();

    for (i = 0; i < PWM_CHANNEL_COUNT; i++) {
        if ((g_pwmRegs[i].enable & 1) != 0)
            g_pwmState[i] = PWM_STATE_RUNNING;
        else
            g_pwmState[i] = PWM_STATE_STOPPED;
    }

    sceKernelRegisterSysEventHandler(&g_pwmSysEvent);
    return 0;
}

/* Subroutine pwmHwResume - Address 0x000038D8 */
static s32 pwmHwResume(void)
{
    s32 i;

    sysregPwmClkEnable();
    sysregPwmIoEnable();

    for (i = 0; i < PWM_CHANNEL_COUNT; i++) {
        if ((g_pwmRegs[i].enable & 1) != 0)
            g_pwmState[i] = PWM_STATE_RUNNING;
        else
            g_pwmState[i] = PWM_STATE_STOPPED;
    }

    return 0;
}

/* Subroutine pwmSysEventHandler - Address 0x00003938 */
static s32 pwmSysEventHandler(s32 eventId, char *eventName __attribute__((unused)), void *param,
    s32 *result __attribute__((unused)))
{
    s32 i;

    switch (eventId) {
    case SCE_SYSTEM_RESUME_EVENT_PHASE0_4:
        pwmHwResume();
        break;
    case SCE_SYSTEM_SUSPEND_EVENT_PHASE0_4:
        if (((SceSysEventSuspendPayload *)param)->isStandbyOrRebootRequested != 2) {
            sysregPwmIoDisable();
            sysregPwmClkDisable();

            for (i = 0; i < PWM_CHANNEL_COUNT; i++)
                g_pwmState[i] = PWM_STATE_STOPPED;
        }
        break;
    }
    return 0;
}

/* Subroutine scePwm_driver_94552DD4 - Address 0x000039C0 */
s32 scePwm_driver_94552DD4(u32 channel, u32 clock, u16 period, u16 duty)
{
    ScePwmRegs *regs;
    s32 state;
    s32 ret;

    if (channel >= PWM_CHANNEL_COUNT) {
        ret = SCE_ERROR_INVALID_INDEX;
        goto end;
    }

    regs = &g_pwmRegs[channel];
    while ((regs->ctrl & 0x8000) != 0)
        ;

    state = g_pwmState[channel];
    if (state == PWM_STATE_STOPPING) {
        if ((regs->enable & 1) != 0) {
            ret = SCE_ERROR_BUSY;
            goto end;
        }
        state = PWM_STATE_STOPPED;
    }

    g_pwmState[channel] = PWM_STATE_RUNNING;
    ret = state;
    regs->ctrl = clock & 0x3F;
    regs->period = period;
    regs->duty = duty;
    regs->update = 1;
    regs->enable = 1;

end:
    return ret;
}

/* Subroutine scePwm_driver_B99A9B50 - Address 0x00003A60 */
s32 scePwm_driver_B99A9B50(u32 channel)
{
    ScePwmRegs *regs = &g_pwmRegs[channel];
    s32 state;
    s32 ret;

    if (channel >= PWM_CHANNEL_COUNT) {
        ret = SCE_ERROR_INVALID_INDEX;
        goto end;
    }

    state = g_pwmState[channel];
    if (state == PWM_STATE_STOPPING) {
        if ((regs->enable & 1) == 0) {
            g_pwmState[channel] = PWM_STATE_STOPPED;
            state = PWM_STATE_STOPPED;
        }
    }

    ret = 0;
    if (state != PWM_STATE_STOPPED) {
        regs->enable = 0;
        ret = state;
        g_pwmState[channel] = PWM_STATE_STOPPING;
        if ((regs->enable & 1) == 0)
            g_pwmState[channel] = PWM_STATE_STOPPED;
    }

end:
    return ret;
}

/* Subroutine scePwm_driver_14FB5CD9 - Address 0x00003AE8 */
s32 scePwm_driver_14FB5CD9(u32 channel, u16 period, u16 duty)
{
    ScePwmRegs *regs;

    if (channel >= PWM_CHANNEL_COUNT)
        return SCE_ERROR_INVALID_INDEX;

    if (g_pwmState[channel] == PWM_STATE_STOPPING)
        return SCE_ERROR_BUSY;

    regs = &g_pwmRegs[channel];
    regs->period = period;
    regs->duty = duty;
    regs->update = 1;

    return 0;
}

/* Subroutine scePwm_driver_36F98EBA - Address 0x00003B48 */
s32 scePwm_driver_36F98EBA(u32 channel, u16 *period, u16 *duty, u32 *unkC)
{
    ScePwmRegs *regs;
    s32 state;

    if (channel >= PWM_CHANNEL_COUNT)
        return SCE_ERROR_INVALID_INDEX;

    regs = &g_pwmRegs[channel];
    if (period != NULL)
        *period = regs->period;
    if (duty != NULL)
        *duty = regs->duty;
    if (unkC != NULL)
        *unkC = regs->unkC;

    state = g_pwmState[channel];
    if (state == PWM_STATE_STOPPING) {
        if ((regs->enable & 1) == 0)
            g_pwmState[channel] = PWM_STATE_STOPPED;
        state = PWM_STATE_STOPPED;
    }

    return state;
}

/* Subroutine scePwm_driver_D67982F3 - Address 0x00003BD0 */
s32 scePwm_driver_D67982F3(u32 channel)
{
    if (channel >= PWM_CHANNEL_COUNT)
        return SCE_ERROR_INVALID_INDEX;

    return g_pwmRegs[channel].update & 1;
}

/* Subroutine pwmInit - Address 0x00003BFC */
s32 pwmInit(SceSize argSize __attribute__((unused)), const void *argp __attribute__((unused)))
{
    pwmHwInit();
    return 0;
}

/* Subroutine pwmEnd - Address 0x00003C1C */
s32 pwmEnd(SceSize argSize __attribute__((unused)))
{
    sceKernelUnregisterSysEventHandler(&g_pwmSysEvent);
    return 0;
}

/* Subroutine scePwm_driver_12CCFDDD - Address 0x00003C40 */
s32 scePwm_driver_12CCFDDD(u32 channel, u16 *period, u16 *duty)
{
    return scePwm_driver_36F98EBA(channel, period, duty, NULL);
}
