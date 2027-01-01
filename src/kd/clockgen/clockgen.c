/* Copyright (C) 2011, 2012, 2013 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * uOFW/trunk/src/clockgen/clockgen.c
 *
 * sceClockgen_Driver - a driver for the PSP's CY27040 clock generator.
 *
 * The clockgen driver main function is to supply users with a simple way
 * to enable/disable audio and lepton (a DSP managing the UMD reader).
 *
 * The CY27040 clock generator is managed using three hardware registers:
 *       reg0: revision
 *       reg1: clock control (audio state, lepton state)
 *       reg2: spread-spectrum setting
 * Their current state is stored in ClockgenContext.curReg.
 * Also, their initial state is stored in ClockgenContext.oldReg.
 * These three registers are accessed through the PSP's I2C bus.
 *
 */

#include "clockgen_int.h"

#include <sysmem_sysevent.h>
#include <threadman_kernel.h>
#include <lowio_i2c.h>

SCE_MODULE_INFO(
    "sceClockgen_Driver",
    SCE_MODULE_KERNEL |
    SCE_MODULE_ATTR_CANT_STOP | SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START,
    1, 9
);
SCE_MODULE_BOOTSTART("_sceClockgenModuleStart");
SCE_MODULE_REBOOT_BEFORE("_sceClockgenModuleRebootBefore");
SCE_SDK_VERSION(SDK_VERSION);

/* The Cy27040's slave address used to communicate through the I2C bus */
#define PSP_CY27040_I2C_ADDR        (0xD2)

/* Retrieve all registers command. */
#define PSP_CY27040_CMD_ALL_REGS    (0)
/* Retrieve a register command. */
#define PSP_CY27040_CMD_REG(i)      ((i) - 128)

/* reg0: revision */
#define PSP_CY27040_REG_REVISION    (0)
/* reg1: clock control */
#define PSP_CY27040_REG_CLOCK       (1)
/* reg2: spread-spectrum control */
#define PSP_CY27040_REG_SS          (2)
/* Registers count */
#define PSP_CY27040_REG_COUNT       (3)

/* In reg1, used to manage the audio frequency */
#define PSP_CLOCK_AUDIO_FREQ        (1)
/* In reg1, used to enable/disable the lepton DSP */
#define PSP_CLOCK_LEPTON            (8)
/* In reg1, used to enable/disable audio */
#define PSP_CLOCK_AUDIO             (16)

// 0x000008F0
typedef struct {
    /* The mutex id */
    SceUID mutex;
    /* Current protocol mode */
    SceBool protocol;
    /* Current state of registers */
    u8 curReg[PSP_CY27040_REG_COUNT];
    /* Initial state of registers */
    u8 oldReg[PSP_CY27040_REG_COUNT];
    /* Padding */
    u16 padding;
} ClockgenContext;

static s32 _sceClockgenSysEventHandler(s32 eventId, char *eventName __attribute__((unused)), void *param __attribute__((unused)),
                                       s32 *result __attribute__((unused)));
static s32 _sceClockgenSetControl1(s32 bus, SceBool mode);
static s32 _cy27040_write_register(u32 idx, s32 val);

ClockgenContext g_Cy27040 = {
    .mutex = -1,
    .protocol = 0,
    .curReg = {0},
    .oldReg = {0}
};

// 0x00000900
SceSysEventHandler g_ClockGenSysEv = {
    .size = sizeof(SceSysEventHandler),
    .name = "SceClockgen",
    .typeMask = SCE_SUSPEND_EVENTS | SCE_RESUME_EVENTS,
    .handler = _sceClockgenSysEventHandler,
    .gp = 0,
    .busy = SCE_FALSE,
    .next = NULL,
    .reserved = {0}
};

/*
 * sceClockgenInit() and sceClockgenEnd() are also inlined into the module start and reboot functions of the original.
 */
static inline s32 clockgenInit(void)
{
    s32 mutexId;

    /* Set the I2C bus speed */
    sceI2cSetClock(4, 4);

    /* Create the mutex and register the sysevent handler */
    mutexId = sceKernelCreateMutex("SceClockgen", 1, 0, NULL);

    if (mutexId < 0)
        return mutexId;

    g_Cy27040.mutex = mutexId;

    sceKernelRegisterSysEventHandler(&g_ClockGenSysEv);

    return SCE_ERROR_OK;
}

static inline s32 clockgenEnd(void)
{
    /* Delete the mutex and unregister the sysevent handler */

    if (g_Cy27040.mutex >= 0) {
        sceKernelDeleteMutex(g_Cy27040.mutex);

        g_Cy27040.mutex = -1;
    }

    sceKernelUnregisterSysEventHandler(&g_ClockGenSysEv);

    return SCE_ERROR_OK;
}

/* Subroutine sceClockgenSetup - Address 0x00000000 */
s32 sceClockgenSetup(void)
{
    u8 recv[16];
    s8 trsm[16];
    s32 ret;
    s32 i;

    /*
     * Retrieve the state of the hardware registers and
     * store them in curReg and oldReg.
     */

    if (unlikely(g_Cy27040.protocol == 0)) {
        /* All registers in a single command */

        trsm[0] = PSP_CY27040_CMD_ALL_REGS;

        /* Send and receive data through the I2C bus. */
        ret = sceI2cMasterTransmitReceive(
            PSP_CY27040_I2C_ADDR, (u8 *)trsm, 1,
            PSP_CY27040_I2C_ADDR, recv, 16
        );

        if (ret < 0)
            return ret;

        for (i = 0; i < recv[0] && i < PSP_CY27040_REG_COUNT; i++) {
            g_Cy27040.curReg[i] = recv[i + 1];
            g_Cy27040.oldReg[i] = recv[i + 1];
        }
    }
    else {
        /* One register at a time */

        for (i = 0; i < PSP_CY27040_REG_COUNT; i++) {
            trsm[0] = PSP_CY27040_CMD_REG(i);

            /* Send and receive data through the I2C bus. */
            ret = sceI2cMasterTransmitReceive(
                PSP_CY27040_I2C_ADDR, (u8 *)trsm, 1,
                PSP_CY27040_I2C_ADDR, recv, 1
            );

            if (ret < 0)
                return ret;

            g_Cy27040.curReg[i] = recv[0];
            g_Cy27040.oldReg[i] = recv[0];
        }
    }

    return SCE_ERROR_OK;
}

/* Subroutine sceClockgenSetSpectrumSpreading - Address 0x000000F8 */
s32 sceClockgenSetSpectrumSpreading(s32 mode)
{
    s32 regSS;
    s32 ret;
    s32 res;

    if (mode < 0) {
        /* Invalid argument, try to restore the initial spread-spectrum state. */

        regSS = g_Cy27040.oldReg[PSP_CY27040_REG_SS] & 0x7;
        ret = mode;

        if (regSS == (g_Cy27040.curReg[PSP_CY27040_REG_SS] & 0x7))
            return ret;
    }
    else {
        /* Choose a value according to the Cy27040 revision. */

        switch(g_Cy27040.curReg[PSP_CY27040_REG_REVISION] & 0xF) {
        case 0x8:
        case 0xF:
        case 0x7:
        case 0x3:
        case 0x9:
        case 0xA:
            if (mode < 2) {
                regSS = 0;
                ret = 0;
            } else if (mode < 7) {
                regSS = 1;
                ret = 5;
            } else if (mode < 15) {
                regSS = 2;
                ret = 10;
            } else if (mode < 25) {
                regSS = 4;
                ret = 20;
            } else {
                regSS = 6;
                ret = 30;
            }
            break;
        case 0x4:
            if (mode < 2) {
                regSS = 0;
                ret = 0;
            } else if (mode < 7) {
                regSS = 1;
                ret = 5;
            } else if (mode < 12) {
                regSS = 2;
                ret = 10;
            } else if (mode < 17) {
                regSS = 3;
                ret = 15;
            } else if (mode < 22) {
                regSS = 4;
                ret = 20;
            } else if (mode < 27) {
                regSS = 5;
                ret = 25;
            } else {
                regSS = 6;
                ret = 30;
            }
            break;
        default:
            return SCE_ERROR_NOT_SUPPORTED;
        }
    }

    /* Try to update the spread-spectrum register. */

    res = sceKernelLockMutex(g_Cy27040.mutex, 1, NULL);
    if (res < 0)
        return res;

    g_Cy27040.curReg[PSP_CY27040_REG_SS] = regSS | (g_Cy27040.curReg[PSP_CY27040_REG_SS] & ~7);
    res = _cy27040_write_register(PSP_CY27040_REG_SS, g_Cy27040.curReg[PSP_CY27040_REG_SS]);

    sceKernelUnlockMutex(g_Cy27040.mutex, 1);
    if (res < 0)
        return res;

    return ret;
}

/* Subroutine _sceClockgenModuleStart - Address 0x000002B4 */
int _sceClockgenModuleStart(SceSize argSize __attribute__((unused)), const void *argBlock __attribute__((unused)))
{
    clockgenInit();

    g_Cy27040.protocol = 1;
    sceClockgenSetup();

    return SCE_ERROR_OK;
}

/* Subroutine _sceClockgenModuleRebootBefore - Address 0x00000320 */
s32 _sceClockgenModuleRebootBefore(void *arg0 __attribute__((unused)), s32 arg1 __attribute__((unused)), s32 arg2 __attribute__((unused)), s32 arg3 __attribute__((unused)))
{
    s32 curRegSS = g_Cy27040.curReg[PSP_CY27040_REG_SS];
    s32 oldRegSS = g_Cy27040.oldReg[PSP_CY27040_REG_SS];
    s32 oldMode = oldRegSS & 7;

    /* Spread-spectrum mode changed since its initial state, restore it */

    if ((curRegSS & 7) != oldMode)
        _cy27040_write_register(PSP_CY27040_REG_SS, (curRegSS & ~7) | oldMode);

    clockgenEnd();

    return SCE_ERROR_OK;
}

/* Subroutine sceClockgenInit - Address 0x00000398 */
s32 sceClockgenInit(void)
{
    return clockgenInit();
}

/* Subroutine sceClockgenEnd - Address 0x000003EC */
s32 sceClockgenEnd(void)
{
    return clockgenEnd();
}

/* Subroutine sceClockgenSetProtocol - Address 0x00000438 */
s32 sceClockgenSetProtocol(u32 prot)
{
    g_Cy27040.protocol = prot;

    return SCE_ERROR_OK;
}

/* Subroutine sceClockgenGetRevision - Address 0x00000448 */
s32 sceClockgenGetRevision(void)
{
    return g_Cy27040.curReg[PSP_CY27040_REG_REVISION];
}

/* Subroutine sceClockgenGetRegValue - Address 0x00000454 */
s32 sceClockgenGetRegValue(u32 idx)
{
    if (idx >= PSP_CY27040_REG_COUNT)
        return SCE_ERROR_INVALID_INDEX;

    return g_Cy27040.curReg[idx];
}

/* Subroutine sceClockgenAudioClkSetFreq - Address 0x0000047C */
s32 sceClockgenAudioClkSetFreq(u32 freq)
{
    SceBool mode;

    /* Lower sample rates are supported because they are divisible by these */

    switch (freq) {
    case 44100:
        mode = SCE_FALSE;
        break;
    case 48000:
        mode = SCE_TRUE;
        break;
    default:
        return SCE_ERROR_INVALID_VALUE;
    }
    return _sceClockgenSetControl1(PSP_CLOCK_AUDIO_FREQ, mode);
}

/* Subroutine sceClockgenAudioClkEnable - Address 0x000004BC */
s32 sceClockgenAudioClkEnable(void)
{
    return _sceClockgenSetControl1(PSP_CLOCK_AUDIO, 1);
}

/* Subroutine sceClockgenAudioClkDisable - Address 0x000004DC */
s32 sceClockgenAudioClkDisable(void)
{
    return _sceClockgenSetControl1(PSP_CLOCK_AUDIO, 0);
}

/* Subroutine sceClockgenLeptonClkEnable - Address 0x000004FC */
s32 sceClockgenLeptonClkEnable(void)
{
    return _sceClockgenSetControl1(PSP_CLOCK_LEPTON, 1);
}

/* Subroutine sceClockgenLeptonClkDisable - Address 0x0000051C */
s32 sceClockgenLeptonClkDisable(void)
{
    return _sceClockgenSetControl1(PSP_CLOCK_LEPTON, 0);
}

/* Subroutine _sceClockgenSysEventHandler - Address 0x0000053C */
static s32 _sceClockgenSysEventHandler(
    s32 eventId,
    char *eventName __attribute__((unused)),
    void *param __attribute__((unused)),
    s32 *result __attribute__((unused)))
{
    if (eventId == 0x10000)
        goto suspend;

    /* Lower events are unknown. They may be used for debugging. */
    if (eventId > 0x10000 && unlikely(eventId == 0x100000)) {
        /* Resume event? Lepton is disabled. Other settings are restored and controls are unblocked. */
        g_Cy27040.curReg[PSP_CY27040_REG_CLOCK] &= ~PSP_CLOCK_LEPTON;

        _cy27040_write_register(PSP_CY27040_REG_CLOCK, g_Cy27040.curReg[PSP_CY27040_REG_CLOCK]);
        _cy27040_write_register(PSP_CY27040_REG_SS, g_Cy27040.curReg[PSP_CY27040_REG_SS]);

        sceKernelUnlockMutex(g_Cy27040.mutex, 1);
    }
end:
    return SCE_ERROR_OK;

suspend:
    /* Sleep event? Spread-spectrum and clock control are blocked. */
    sceKernelTryLockMutex(g_Cy27040.mutex, 1);
    goto end;
}

/* Subroutine _sceClockgenSetControl1 - Address 0x000005DC */
static s32 _sceClockgenSetControl1(s32 bus, SceBool mode)
{
    s32 ret;
    u8 regClk;
    u8 newRegClk;

    ret = sceKernelLockMutex(g_Cy27040.mutex, 1, NULL);

    if (ret < 0)
        return ret;

    regClk = g_Cy27040.curReg[PSP_CY27040_REG_CLOCK];
    ret = (regClk & bus) != 0;

    if (!mode) {
        /* Force bit zero */

        newRegClk = regClk & ~bus;
    }
    else {
        /* Force bit one */

        newRegClk = regClk | bus;
    }

    /* Register has changed, update it. */

    if (newRegClk != regClk) {
        g_Cy27040.curReg[PSP_CY27040_REG_CLOCK] = newRegClk;

        _cy27040_write_register(PSP_CY27040_REG_CLOCK, newRegClk);
    }

    sceKernelUnlockMutex(g_Cy27040.mutex, 1);

    return ret;
}

/* Subroutine _cy27040_write_register - Address 0x00000680 */
static s32 _cy27040_write_register(u32 idx, s32 val)
{
    s8 trsm[16];
    s32 ret;

    if (idx >= PSP_CY27040_REG_COUNT)
        return SCE_ERROR_INVALID_INDEX;

    /* First byte: command, second byte: value */

    trsm[0] = PSP_CY27040_CMD_REG(idx);
    trsm[1] = val;

    /* Send data through the I2C bus. */

    ret = sceI2cMasterTransmit(PSP_CY27040_I2C_ADDR, (u8 *)trsm, 2);

    return ret < 0 ? ret : SCE_ERROR_OK;
}
