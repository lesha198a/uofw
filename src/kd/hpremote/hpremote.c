/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * Headphone remote driver: detects what is plugged into the headphone jack and talks to the remote over UART4.
 */

#include <common_imp.h>
#include <ctrl.h>
#include <interruptman.h>
#include <lowio_sysreg.h>
#include <syscon.h>
#include <sysmem_kdebug.h>
#include <sysmem_kernel.h>
#include <sysmem_suspend_kernel.h>
#include <sysmem_sysclib.h>
#include <sysmem_sysevent.h>
#include <threadman_kernel.h>

#include "hpremote_int.h"

SCE_MODULE_INFO("sceHP_Remote_Driver", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_CANT_STOP | SCE_MODULE_ATTR_EXCLUSIVE_LOAD
    | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 7);
SCE_SDK_VERSION(SDK_VERSION);

static void hprmUartInit(void);
static void hprmHRPowerCallback(s32 power, void *argp);
static s32 hprmVblankHandler(s32 subIntrNum, void *arg);
static s32 hprmUartService(void);
static s32 hprmMainThread(SceSize args, void *argp);
static s32 hprmLatchReset(void);
static void hprmNotifyCallbacks(void);
static s32 hprmSysEventHandler(s32 eventId, char *eventName, void *param, s32 *result);
static void hprmHPConnectCallback(s32 connect, void *argp);
static s32 hprmUartIntrHandler(s32 intrNum, void *arg);
static s32 hprmSendCommand(u8 *data, s32 len);
static s32 hprmRecvPacket(u8 *buf, s32 len, s32 waitSync);
static s32 hprmUartPutByte(u8 byte);
static s32 hprmUartFlushRx(void);
static s32 hprmUartGetByte(u32 timeout);

/* 0x2600 */
static SceSysEventHandler g_hprmSysEvent = {
    .size = sizeof(SceSysEventHandler),
    .name = "SceHpRemote",
    .typeMask = 0x00FFFF00,
    .handler = hprmSysEventHandler
};

/* 0x2640 */
static u8 g_hprmCmd0201[] = { 0x02, 0x01 };

/* 0x2644 */
static u8 g_hprmCmd0200[] = { 0x02, 0x00 };

/* 0x2650 */
static SceHprm g_hprm;

/* Subroutine sceHprmInit - Address 0x00000000 */
s32 sceHprmInit(void)
{
    s32 i;
    u8 connect;

    memset(&g_hprm, 0, sizeof(g_hprm));
    for (i = 0; i < HPRM_CALLBACK_COUNT; i++)
        g_hprm.callbacks[i] = -1;
    g_hprm.baryonVersion = _sceSysconGetBaryonVersion();
    g_hprm.unk1BC = 49;
    sceSysregUartClkEnable(4);
    hprmUartInit();
    sceKernelRegisterIntrHandler(SCE_HPREMOTE_INT, 2, hprmUartIntrHandler, NULL, NULL);
    sceKernelEnableIntr(SCE_HPREMOTE_INT);
    sceKernelRegisterSubIntrHandler(SCE_VBLANK_INT, 24, hprmVblankHandler, 0);
    sceKernelEnableSubIntr(SCE_VBLANK_INT, 24);
    g_hprm.evId = sceKernelCreateEventFlag("SceHprm", 0x201, 0, NULL);
    g_hprm.unk1B4 = 9;

    connect = sceSysconGetHPConnect();
    g_hprm.hpHistory = connect ? -1 : 0;
    g_hprm.hpConnect = connect;
    g_hprm.hpConnectRaw = connect;
    switch (connect) {
    case 0:
        g_hprm.unk1C4 = 0;
        sceKernelSetEventFlag(g_hprm.evId, HPRM_EV_HP_DISCONNECT);
        g_hprm.microphoneExist = 0;
        g_hprm.headphoneExist = 0;
        g_hprm.remoteExist = 0;
        break;
    case 1:
        g_hprm.unk1C4 = 0;
        sceKernelSetEventFlag(g_hprm.evId, HPRM_EV_HP_CONNECT);
        if (g_hprm.unk1C4 == 0)
            g_hprm.headphoneExist = connect;
        else
            g_hprm.headphoneExist = 0;
        g_hprm.microphoneExist = -1;
        g_hprm.remoteExist = -1;
        break;
    }

    g_hprm.notify = 1;
    g_hprm.hrPower = sceSysconGetHRPowerStatus();
    if (g_hprm.hrPower == 1)
        sceKernelSetEventFlag(g_hprm.evId, HPRM_EV_HR_POWER_ON);
    else
        sceKernelSetEventFlag(g_hprm.evId, HPRM_EV_HR_POWER_OFF);

    sceSysconSetHPConnectCallback(hprmHPConnectCallback, NULL);
    sceSysconSetHRPowerCallback(hprmHRPowerCallback, NULL);
    sceKernelRegisterSysEventHandler(&g_hprmSysEvent);
    g_hprm.thId = sceKernelCreateThread("SceHpRemote", hprmMainThread, 16, 2048, 0x00100001, NULL);
    sceHprm_driver_2F17A548(0x3D);
    sceKernelStartThread(g_hprm.thId, 0, NULL);
    return SCE_ERROR_OK;
}

/* Subroutine sceHprmResume - Address 0x00000228 */
s32 sceHprmResume(void)
{
    u8 connect;
    u32 clearBits;
    u32 setBits;

    g_hprm.suspended = 0;
    sceSysregUartClkEnable(4);
    hprmUartInit();
    sceHprm_driver_C00DE13F();
    hprmHRPowerCallback(sceSysconGetHRPowerStatus(), NULL);

    connect = sceSysconGetHPConnect();
    g_hprm.hpHistory = connect ? -1 : 0;
    g_hprm.unk1B4 = 9;
    g_hprm.unk1D8 = 0;
    g_hprm.hpConnect = connect;
    g_hprm.hpConnectRaw = connect;
    g_hprm.unk1D0 = 0;
    g_hprm.unk1D4 = 0;
    if (connect == 0) {
        clearBits = HPRM_EV_HP_CONNECT;
        setBits = HPRM_EV_HP_DISCONNECT;
    } else {
        clearBits = HPRM_EV_HP_DISCONNECT;
        setBits = HPRM_EV_HP_CONNECT;
    }
    sceKernelClearEventFlag(g_hprm.evId, ~clearBits);
    sceKernelSetEventFlag(g_hprm.evId, setBits);

    g_hprm.unk1C4 = 0;
    if (g_hprm.hpConnect == 1)
        g_hprm.headphoneExist = g_hprm.hpConnect;
    g_hprm.notify = 1;
    return SCE_ERROR_OK;
}

/* Subroutine hprmUartInit - Address 0x0000030C */
static void hprmUartInit(void)
{
    vu32 *uart = (vu32 *)HPRM_UART_DR;

    uart[HPRM_UART_REG(CR)] = 0x300;
    uart[HPRM_UART_REG(IBRD)] = 312;
    uart[HPRM_UART_REG(FBRD)] = 32;
    uart[HPRM_UART_REG(LCRH)] = 0x70;
    uart[HPRM_UART_REG(IFLS)] = 0;
    uart[HPRM_UART_REG(IMSC)] = 0x10;
    uart[HPRM_UART_REG(RSR)] = uart[HPRM_UART_REG(RSR)];
    uart[HPRM_UART_REG(CR)] = 0x301;
}

/* Subroutine hprmHRPowerCallback - Address 0x00000350 */
static void hprmHRPowerCallback(s32 power, void *argp)
{
    (void)argp;

    g_hprm.hrPower = power;
    if (power != 0) {
        sceKernelClearEventFlag(g_hprm.evId, ~HPRM_EV_HR_POWER_OFF);
        sceKernelSetEventFlag(g_hprm.evId, HPRM_EV_HR_POWER_ON);
    } else {
        sceSysregUartIoDisable(4);
        sceKernelClearEventFlag(g_hprm.evId, ~HPRM_EV_HR_POWER_ON);
        sceKernelSetEventFlag(g_hprm.evId, HPRM_EV_HR_POWER_OFF);
    }
}

/* Subroutine hprmVblankHandler - Address 0x000003BC */
static s32 hprmVblankHandler(s32 subIntrNum, void *arg)
{
    u32 clearBits;
    u32 setBits;
    u8 connect;
    u8 low;

    (void)subIntrNum;
    (void)arg;

    hprmUartService();
    /* Read once: hprmHPConnectCallback() can change it at any time. */
    connect = g_hprm.hpConnectRaw;
    setBits = 0;
    clearBits = 0;
    g_hprm.hpHistory = (g_hprm.hpHistory << 1) | (connect & 1);
    if ((u32)((g_hprm.hpHistory & 3) - 1) < 2) {
        if (connect != 0) {
            g_hprm.timer = 6;
        } else {
            g_hprm.timer = 0;
            clearBits = HPRM_EV_TIMER;
        }
    }

    low = g_hprm.hpHistory;
    if ((low == 0 || low == 0xFF) && g_hprm.hpConnect != connect) {
        g_hprm.hpConnect = connect;
        if (connect != 0) {
            setBits = HPRM_EV_HP_CONNECT;
            clearBits = HPRM_EV_HP_DISCONNECT;
            g_hprm.timer = 6;
            g_hprm.microphoneExist = -1;
            g_hprm.headphoneExist = 1;
            g_hprm.remoteExist = -1;
        } else {
            g_hprm.unk1CC = 0;
            clearBits = HPRM_EV_HP_CONNECT | HPRM_EV_TIMER;
            setBits = HPRM_EV_HP_DISCONNECT;
            g_hprm.unk1D0 = 0;
            g_hprm.unk1D4 = 0;
            g_hprm.unk1D8 = 0;
            g_hprm.headphoneExist = 0;
            g_hprm.remoteExist = 0;
            g_hprm.microphoneExist = 0;
            g_hprm.unk1C4 = 0;
            g_hprm.timer = 0;
        }
        g_hprm.notify = 1;
    }

    if (clearBits != 0)
        sceKernelClearEventFlag(g_hprm.evId, ~clearBits);
    if (setBits != 0)
        sceKernelSetEventFlag(g_hprm.evId, setBits);

    if (g_hprm.notify) {
        g_hprm.notify = 0;
        if (g_hprm.hook != NULL) {
            s32 oldGp = pspSetGp(g_hprm.hookGp);

            g_hprm.hook(g_hprm.hpConnect, g_hprm.unk1C4, g_hprm.headphoneExist, g_hprm.remoteExist,
                        g_hprm.microphoneExist, g_hprm.hookArg);
            pspSetGp(oldGp);
        }
        hprmNotifyCallbacks();
    }

    if (g_hprm.timer != 0) {
        g_hprm.timer--;
        if (g_hprm.timer == 0)
            sceKernelSetEventFlag(g_hprm.evId, HPRM_EV_TIMER);
    }
    return -1;
}

/* Subroutine hprmUartService - Address 0x0000058C */
static s32 hprmUartService(void)
{
    s32 intr;
    s32 received;

    intr = sceKernelCpuSuspendIntr();
    while (!(HW(HPRM_UART_FR) & HPRM_UART_FR_TXFF) && g_hprm.txCount != 0) {
        HW(HPRM_UART_DR) = g_hprm.txBuf[g_hprm.txReadPos];
        g_hprm.txReadPos = (g_hprm.txReadPos + 1) % HPRM_UART_BUF_SIZE;
        g_hprm.txCount--;
    }

    received = 0;
    while (!(HW(HPRM_UART_FR) & HPRM_UART_FR_RXFE) && g_hprm.rxCount < HPRM_UART_BUF_SIZE) {
        u16 data = HW(HPRM_UART_DR);

        if (!(data & 0xF00)) {
            g_hprm.rxBuf[g_hprm.rxWritePos] = data;
            g_hprm.rxWritePos = (g_hprm.rxWritePos + 1) % HPRM_UART_BUF_SIZE;
            received = 1;
            g_hprm.rxCount++;
        }
    }
    if (received)
        sceKernelSetEventFlag(g_hprm.evId, HPRM_EV_RX_DATA);
    sceKernelCpuResumeIntr(intr);
    return 0;
}

/* Run the UART and return the number of received bytes (inlined in the original). */
static inline s32 hprmUartRxCount(void)
{
    s32 intr;
    s32 count;

    intr = sceKernelCpuSuspendIntr();
    hprmUartService();
    count = g_hprm.rxCount;
    sceKernelCpuResumeIntr(intr);
    return count;
}

/* Subroutine hprmMainThread - Address 0x00000704 */
static s32 hprmMainThread(SceSize args, void *argp)
{
    u8 buf[64];
    u8 buf2[64];
    u32 bits;
    s32 timeout;
    u32 waitBits;

    (void)args;
    (void)argp;

    HW(HPRM_UART_LCRH) = 0x71;
    sceSysregUartIoDisable(4);
    sceSysconCtrlHRPower(0);
    if (sceSysconGetHPConnect() == 0) {
        g_hprm.state = 4;
        waitBits = 1;
        timeout = -1;
    } else {
        g_hprm.unk1B8 = 2;
        g_hprm.state = 6;
        waitBits = 0;
        timeout = 1000000;
        if (sceSysregGetTachyonVersion() > 0x4FFFFF)
            sceSysregUartIoEnable(4);
    }

    for (;;) {
        bits = 0;
        if (timeout == 0) {
            sceKernelPollEventFlag(g_hprm.evId, HPRM_EV_EXIT | HPRM_EV_STOP | HPRM_EV_TIMER | HPRM_EV_RESUME,
                                   SCE_KERNEL_EW_OR, &bits);
        } else if (timeout < 0) {
            sceKernelWaitEventFlag(g_hprm.evId,
                                   waitBits | HPRM_EV_EXIT | HPRM_EV_STOP | HPRM_EV_TIMER | HPRM_EV_RESUME,
                                   SCE_KERNEL_EW_OR, &bits, NULL);
        } else {
            sceKernelWaitEventFlag(g_hprm.evId,
                                   waitBits | HPRM_EV_EXIT | HPRM_EV_STOP | HPRM_EV_TIMER | HPRM_EV_RESUME,
                                   SCE_KERNEL_EW_OR, &bits, (SceUInt *)&timeout);
        }

        if (bits & HPRM_EV_STOP) {
            g_hprm.state = 0;
            sceKernelClearEventFlag(g_hprm.evId, ~HPRM_EV_STOP);
        } else if (bits & HPRM_EV_RESUME) {
            if (sceSysconGetHPConnect() != 0) {
                g_hprm.state = 5;
            } else {
                g_hprm.state = 4;
                sceKernelClearEventFlag(g_hprm.evId, ~HPRM_EV_RESUME);
            }
        } else if (g_hprm.state >= 5 && (bits & HPRM_EV_HP_DISCONNECT)) {
            if (sceSysconGetHPConnect() != 0) {
                g_hprm.state = 5;
            } else if (g_hprm.unk1B4 == 0) {
                g_hprm.state = 1;
            } else {
                g_hprm.state = 2;
                g_hprm.unk1B4--;
            }
            bits &= ~HPRM_EV_TIMER;
        } else if (g_hprm.state >= 9 && (bits & HPRM_EV_HR_POWER_OFF)) {
            if (g_hprm.unk1B4 == 0) {
                g_hprm.state = 1;
            } else {
                g_hprm.state = 2;
                g_hprm.unk1B4--;
            }
            bits &= ~HPRM_EV_TIMER;
        }

        if (bits & HPRM_EV_EXIT)
            break;
        if (bits & HPRM_EV_TIMER) {
            sceKernelClearEventFlag(g_hprm.evId, ~HPRM_EV_TIMER);
            g_hprm.unk1C4 = 0;
            continue;
        }

        timeout = 0;
        switch (g_hprm.state) {
        case 0:
        case 1:
        case 2:
            hprmLatchReset();
            HW(HPRM_UART_LCRH) = 0x71;
            sceSysregUartIoDisable(4);
            waitBits = 0;
            sceSysconCtrlHRPower(0);
            if (g_hprm.state == 0) {
                g_hprm.state = 3;
                timeout = -1;
            } else if (g_hprm.state == 1) {
                waitBits = HPRM_EV_HP_DISCONNECT;
                g_hprm.state = 3;
            } else {
                waitBits = HPRM_EV_HP_CONNECT;
                g_hprm.state = 4;
                timeout = -1;
            }
            break;

        case 3:
            if (bits & HPRM_EV_HP_DISCONNECT) {
                g_hprm.state = 4;
                g_hprm.unk1B4 = 9;
                waitBits = HPRM_EV_HP_CONNECT;
                timeout = -1;
            } else {
                sceHprm_driver_A0B1A19B();
                waitBits = HPRM_EV_HP_DISCONNECT;
                timeout = -1;
            }
            break;

        case 4:
            if (bits & HPRM_EV_HP_CONNECT) {
                g_hprm.unk1B8 = 2;
                g_hprm.state = 6;
            } else {
                waitBits = HPRM_EV_HP_CONNECT;
                timeout = -1;
            }
            break;

        case 5:
            sceKernelClearEventFlag(g_hprm.evId, ~HPRM_EV_RESUME);
            hprmLatchReset();
            HW(HPRM_UART_LCRH) = 0x71;
            sceSysregUartIoDisable(4);
            sceSysconCtrlHRPower(0);
            if (sceSysregGetTachyonVersion() > 0x4FFFFF) {
                HW(HPRM_UART_LCRH) = 0x71;
                sceSysregUartIoEnable(4);
            }
            g_hprm.state = 6;
            timeout = 1000000;
            waitBits = 0;
            break;

        case 6:
            sceHprm_driver_A0B1A19B();
            if (sceSysconCtrlHRPower(1) == (s32)SCE_SYSCON_ERROR_UNK83) {
                timeout = 1000000;
                waitBits = 0;
            } else {
                g_hprm.state = 7;
                waitBits = HPRM_EV_HR_POWER_ON;
                timeout = 2000000;
            }
            break;

        case 7:
            sceHprm_driver_A0B1A19B();
            if (bits & HPRM_EV_HR_POWER_ON) {
                s32 intr;

                g_hprm.state = 8;
                waitBits = HPRM_EV_HR_POWER_OFF | HPRM_EV_RX_DATA | HPRM_EV_HP_DISCONNECT;
                g_hprm.cmdSeq = 1;
                g_hprm.unk1A9 = 0;
                intr = sceKernelCpuSuspendIntr();
                g_hprm.rxReadPos = 0;
                g_hprm.rxWritePos = 0;
                g_hprm.rxCount = 0;
                g_hprm.txReadPos = 0;
                g_hprm.txWritePos = 0;
                g_hprm.txCount = 0;
                while (!(HW(HPRM_UART_FR) & HPRM_UART_FR_RXFE))
                    HW(HPRM_UART_DR);
                HW(HPRM_UART_RSR) = 0;
                sceKernelClearEventFlag(g_hprm.evId, ~HPRM_EV_RX_DATA);
                sceKernelCpuResumeIntr(intr);
                HW(HPRM_UART_LCRH) = 0x70;
                sceSysregUartIoEnable(4);
            } else {
                g_hprm.state = 5;
            }
            break;

        case 8:
            if (hprmRecvPacket(buf, 64, 1) < 0) {
                g_hprm.notify = 1;
                g_hprm.remoteExist = 0;
                g_hprm.microphoneExist = 0;
                if (g_hprm.unk1B8 != 0) {
                    g_hprm.state = 5;
                    g_hprm.unk1B8--;
                } else {
                    g_hprm.state = 1;
                }
            } else {
                switch (buf[1] & 0xFE) {
                case 0x80:
                    g_hprm.unk1D0 = buf[2];
                    g_hprm.unk1D4 = buf[3];
                    g_hprm.unk1D8 = buf[4];
                    break;
                case 0x82:
                    if ((u32)(g_hprm.unk1D4 - 1) < 3) {
                        g_hprm.unk1DC = buf[2];
                        g_hprm.unk1E0 = buf[3];
                        g_hprm.unk1E4 = (buf[4] << 8) | buf[5];
                    }
                    g_hprm.state = 10;
                    break;
                default:
                    Kprintf("Unknown packet: 0x%02X\n", buf[1] & 0xFE);
                    break;
                }
            }
            break;

        case 9:
            break;

        case 10:
            if (hprmSendCommand(g_hprmCmd0201, 2) < 0) {
                g_hprm.state = 5;
            } else {
                g_hprm.unk1B8 = 2;
                g_hprm.state = 11;
                if (g_hprm.unk1D4 == 1) {
                    g_hprm.remoteExist = 1;
                    g_hprm.notify = 1;
                }
            }
            break;

        case 11:
            if (g_hprm.unk1CC != 0) {
                g_hprm.unk1CC--;
                sceHprm_driver_A0B1A19B();
            }
            if (bits & HPRM_EV_UNK100)
                sceKernelClearEventFlag(g_hprm.evId, ~HPRM_EV_UNK100);
            if (hprmUartRxCount() != 0) {
                g_hprm.state = 12;
            } else {
                s32 ret = hprmSendCommand(g_hprmCmd0200, 2);

                if (ret == -1) {
                    g_hprm.state = 12;
                } else if (ret < 0) {
                    g_hprm.state = 5;
                } else {
                    timeout = 1000000;
                    waitBits = HPRM_EV_HR_POWER_OFF | HPRM_EV_UNK100 | HPRM_EV_RX_DATA | HPRM_EV_HP_DISCONNECT;
                }
            }
            break;

        case 12: {
            s32 ret = hprmRecvPacket(buf2, 64, 0);

            if (ret == -1) {
                g_hprm.state = 11;
            } else if (ret == -2) {
                g_hprm.state = 5;
            } else {
                switch (buf2[1] & 0xFE) {
                case 0x80:
                case 0x82:
                    g_hprm.state = 8;
                    g_hprm.cmdSeq = 1;
                    g_hprm.unk1A9 = 0;
                    break;
                case 0x84: {
                    s32 intr;
                    u32 key;
                    u32 changed;

                    intr = sceKernelCpuSuspendIntr();
                    key = (buf2[3] << 8) | buf2[2];
                    changed = g_hprm.currentKey ^ key;
                    g_hprm.latch.uiPress |= key;
                    g_hprm.latch.uiRelease |= ~key;
                    g_hprm.latch.uiMake |= changed & key;
                    g_hprm.latch.uiBreak |= changed & ~key;
                    g_hprm.latchCount++;
                    g_hprm.currentKey = key;
                    sceKernelCpuResumeIntr(intr);
                    if (changed & 0x300)
                        g_hprm.notify = 1;
                    g_hprm.headphoneExist = (key >> 8) & 1;
                    g_hprm.microphoneExist = (key >> 9) & 1;
                    if (changed & g_hprm.powerTickKeys) {
                        if (sceSysconGetHoldSwitch() == 0)
                            sceKernelPowerTick(SCE_KERNEL_POWER_TICK_SUSPENDONLY);
                    }
                    hprmNotifyCallbacks();
                    break;
                }
                }
                if (hprmUartRxCount() == 0)
                    g_hprm.state = 11;
            }
            break;
        }
        }
    }

    HW(HPRM_UART_LCRH) = 0x71;
    sceSysregUartIoDisable(4);
    if (sceSysconGetHRPowerStatus() == 1)
        sceSysconCtrlHRPower(0);
    return 0;
}

/* Subroutine hprmLatchReset - Address 0x00000F60 */
static s32 hprmLatchReset(void)
{
    s32 intr;

    intr = sceKernelCpuSuspendIntr();
    g_hprm.latchCount = 1;
    g_hprm.currentKey = 0;
    g_hprm.latch.uiPress = 0;
    g_hprm.latch.uiRelease = 0;
    g_hprm.latch.uiMake = 0;
    g_hprm.latch.uiBreak = 0;
    sceKernelCpuResumeIntr(intr);
    return 0;
}

/* Subroutine hprmNotifyCallbacks - Address 0x00000FAC */
static void hprmNotifyCallbacks(void)
{
    s32 arg;
    s32 i;

    arg = (g_hprm.headphoneExist == 1);
    if (g_hprm.remoteExist == 1)
        arg |= 2;
    if (g_hprm.microphoneExist == 1)
        arg |= 4;

    for (i = 0; i < HPRM_CALLBACK_COUNT; i++) {
        SceUID cbid = g_hprm.callbacks[i];

        if (cbid >= 0)
            sceKernelNotifyCallback(cbid, arg);
    }
}

/* Subroutine sceHprmRegisterCallback - Address 0x0000103C */
s32 sceHprmRegisterCallback(s32 slot, SceUID cbid)
{
    SceSysmemUidCB *uid;
    s32 oldK1;
    s32 intr;
    s32 ret;
    s32 i;
    s32 perm;

    oldK1 = pspShiftK1();
    if ((u32)(slot + 1) >= HPRM_CALLBACK_COUNT + 1) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_INDEX;
    }
    if (pspK1IsUserMode() && slot >= HPRM_CALLBACK_USER_COUNT) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (sceKernelGetThreadmanIdType(cbid) != SCE_KERNEL_TMID_Callback) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_ID;
    }
    if (sceKernelGetUIDcontrolBlock(cbid, &uid) != 0) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    /* The attributes are read for the kernel too. */
    perm = uid->attr & 2;
    perm = pspK1IsUserMode() ? perm : 2;
    if (perm == 0) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    intr = sceKernelCpuSuspendIntr();
    if (slot != -1) {
        ret = SCE_ERROR_ALREADY;
        if (g_hprm.callbacks[slot] < 0) {
            g_hprm.callbacks[slot] = cbid;
            ret = 0;
        }
    } else {
        ret = SCE_ERROR_NOT_SUPPORTED;
        if (pspK1IsUserMode()) {
            ret = SCE_ERROR_OUT_OF_MEMORY;
            for (i = 0; i < HPRM_CALLBACK_USER_COUNT; i++) {
                if (g_hprm.callbacks[i] < 0) {
                    g_hprm.callbacks[i] = cbid;
                    ret = i;
                    break;
                }
            }
        }
    }
    sceKernelCpuResumeIntr(intr);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceHprmUnregitserCallback - Address 0x000011AC */
s32 sceHprmUnregitserCallback(s32 slot)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if ((u32)slot >= HPRM_CALLBACK_COUNT) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_INDEX;
    }
    if (pspK1IsUserMode() && slot >= HPRM_CALLBACK_USER_COUNT) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = SCE_ERROR_NOT_FOUND;
    if (g_hprm.callbacks[slot] >= 0) {
        g_hprm.callbacks[slot] = -1;
        ret = 0;
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceHprm_driver_A0B1A19B - Address 0x00001220 */
s32 sceHprm_driver_A0B1A19B(void)
{
    u32 model = ((u32)g_hprm.baryonVersion >> 16) & 0xF0;

    if (model != 0 && model != 0x10 && g_hprm.unk1C4 == 0) {
        sceCtrlUpdateCableTypeReq();
        if (g_hprm.timer == 0)
            g_hprm.timer = 6;
    }
    return 0;
}

/* Subroutine sceHprm_driver_0B83352B - Address 0x00001290 */
s32 sceHprm_driver_0B83352B(s32 *arg0, s32 *arg1, s32 *arg2, s32 *arg3)
{
    if (g_hprm.unk1D4 == 0)
        return SCE_ERROR_NOT_FOUND;
    if (arg0 != NULL)
        *arg0 = g_hprm.unk1D0;
    if (arg1 != NULL)
        *arg1 = g_hprm.unk1D4;
    if (arg2 != NULL)
        *arg2 = g_hprm.unk1D8;
    if (arg3 != NULL)
        *arg3 = g_hprm.unk1E4;
    return 0;
}

/* Subroutine sceHprm_driver_C00DE13F - Address 0x000012F0 */
s32 sceHprm_driver_C00DE13F(void)
{
    sceKernelSetEventFlag(g_hprm.evId, HPRM_EV_RESUME);
    return 0;
}

/* Subroutine sceHprm_driver_2F17A548 - Address 0x00001318 */
s32 sceHprm_driver_2F17A548(u32 keys)
{
    g_hprm.powerTickKeys = keys;
    return 0;
}

/* Subroutine sceHprmPeekCurrentKey - Address 0x00001328 */
s32 sceHprmPeekCurrentKey(u32 *key)
{
    s32 oldK1;

    oldK1 = pspShiftK1();
    if (!pspK1PtrOk(key)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    *key = pspK1IsUserMode() ? g_hprm.currentKey & 0x8D : g_hprm.currentKey;
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceHprmPeekLatch - Address 0x00001370 */
s32 sceHprmPeekLatch(SceHprmLatch *latch)
{
    s32 oldK1;
    s32 intr;
    s32 ret;

    oldK1 = pspShiftK1();
    intr = sceKernelCpuSuspendIntr();
    if (!pspK1PtrOk(latch)) {
        sceKernelCpuResumeIntr(intr);
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (pspK1IsUserMode()) {
        latch->uiMake = g_hprm.latch.uiMake & 0x8D;
        latch->uiBreak = g_hprm.latch.uiBreak & 0x8D;
        latch->uiPress = g_hprm.latch.uiPress & 0x8D;
        latch->uiRelease = g_hprm.latch.uiRelease & 0x8D;
    } else {
        *latch = g_hprm.latch;
    }
    ret = g_hprm.latchCount;
    sceKernelCpuResumeIntr(intr);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceHprmReadLatch - Address 0x0000144C */
s32 sceHprmReadLatch(SceHprmLatch *latch)
{
    s32 oldK1;
    s32 intr;
    s32 ret;

    oldK1 = pspShiftK1();
    intr = sceKernelCpuSuspendIntr();
    if (!pspK1PtrOk(latch)) {
        sceKernelCpuResumeIntr(intr);
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (pspK1IsUserMode()) {
        latch->uiMake = g_hprm.latch.uiMake & 0x8D;
        latch->uiBreak = g_hprm.latch.uiBreak & 0x8D;
        latch->uiPress = g_hprm.latch.uiPress & 0x8D;
        latch->uiRelease = g_hprm.latch.uiRelease & 0x8D;
    } else {
        *latch = g_hprm.latch;
    }
    g_hprm.latch.uiMake = 0;
    g_hprm.latch.uiBreak = 0;
    g_hprm.latch.uiPress = 0;
    g_hprm.latch.uiRelease = 0;
    ret = g_hprm.latchCount;
    g_hprm.latchCount = 0;
    sceKernelCpuResumeIntr(intr);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine module_start - Address 0x00001540 */
s32 module_start(SceSize args, void *argp)
{
    (void)args;
    (void)argp;

    sceHprmInit();
    return 0;
}

/* Subroutine module_reboot_before - Address 0x00001560 */
s32 module_reboot_before(SceSize args, void *argp)
{
    (void)args;
    (void)argp;

    sceSysconSetHPConnectCallback(NULL, NULL);
    sceSysconSetHRPowerCallback(NULL, NULL);
    sceKernelUnregisterSysEventHandler(&g_hprmSysEvent);
    sceKernelSetEventFlag(g_hprm.evId, HPRM_EV_EXIT);
    sceKernelWaitThreadEnd(g_hprm.thId, NULL);
    sceKernelDeleteThread(g_hprm.thId);
    sceKernelDeleteEventFlag(g_hprm.evId);
    sceKernelReleaseSubIntrHandler(SCE_VBLANK_INT, 24);
    sceKernelReleaseIntrHandler(SCE_HPREMOTE_INT);
    sceSysregUartIoDisable(4);
    return 0;
}

/* Subroutine sceHprmEnd - Address 0x000015F0 */
s32 sceHprmEnd(void)
{
    sceSysconSetHPConnectCallback(NULL, NULL);
    sceSysconSetHRPowerCallback(NULL, NULL);
    sceKernelUnregisterSysEventHandler(&g_hprmSysEvent);
    sceKernelSetEventFlag(g_hprm.evId, HPRM_EV_EXIT);
    sceKernelWaitThreadEnd(g_hprm.thId, NULL);
    sceKernelDeleteThread(g_hprm.thId);
    sceKernelDeleteEventFlag(g_hprm.evId);
    sceKernelReleaseSubIntrHandler(SCE_VBLANK_INT, 24);
    sceKernelReleaseIntrHandler(SCE_HPREMOTE_INT);
    sceSysregUartIoDisable(4);
    return 0;
}

/* Subroutine sceHprmSuspend - Address 0x00001680 */
s32 sceHprmSuspend(void)
{
    g_hprm.suspended = 1;
    sceSysregUartIoDisable(4);
    sceSysregUartClkDisable(4);
    return 0;
}

/* Subroutine sceHprm_driver_8AEC8EE9 - Address 0x000016B4 */
s32 sceHprm_driver_8AEC8EE9(SceHprmHookFunc hook, void *arg)
{
    s32 intr;

    intr = sceKernelCpuSuspendIntr();
    g_hprm.hook = hook;
    g_hprm.hookGp = pspGetGp();
    g_hprm.hookArg = arg;
    sceKernelCpuResumeIntr(intr);
    return 0;
}

/* Subroutine sceHprm_driver_2E1A7B7C - Address 0x00001708 */
s32 sceHprm_driver_2E1A7B7C(void)
{
    return 0;
}

/* Subroutine sceHprmGetHpDetect - Address 0x00001710 */
s32 sceHprmGetHpDetect(void)
{
    return g_hprm.hpConnect;
}

/* Subroutine sceHprm_driver_1C3525DD - Address 0x0000171C */
s32 sceHprm_driver_1C3525DD(void)
{
    return 0;
}

/* Subroutine sceHprm_driver_DFE72E99 - Address 0x00001724 */
s32 sceHprm_driver_DFE72E99(void)
{
    return 0;
}

/* Subroutine sceHprmIsHeadphoneExist - Address 0x0000172C */
s32 sceHprmIsHeadphoneExist(void)
{
    return g_hprm.headphoneExist;
}

/* Subroutine sceHprmIsRemoteExist - Address 0x00001738 */
s32 sceHprmIsRemoteExist(void)
{
    return pspMax(g_hprm.remoteExist, 0);
}

/* Subroutine sceHprmIsMicrophoneExist - Address 0x0000174C */
s32 sceHprmIsMicrophoneExist(void)
{
    return pspMax(g_hprm.microphoneExist, 0);
}

/* Subroutine sceHprm_driver_9BDE174B - Address 0x00001760 */
s32 sceHprm_driver_9BDE174B(void)
{
    return g_hprm.unk1BC;
}

/* Subroutine sceHprm_driver_B2BEADB8 - Address 0x0000176C */
u32 sceHprm_driver_B2BEADB8(void)
{
    return g_hprm.unk1C4;
}

/* Subroutine sceHprm_driver_06C478D4 - Address 0x00001778 */
s32 sceHprm_driver_06C478D4(void)
{
    sceKernelSetEventFlag(g_hprm.evId, HPRM_EV_STOP);
    return 0;
}

/* Subroutine sceHprm_driver_B6895C1C - Address 0x000017A0 */
s32 sceHprm_driver_B6895C1C(SceHprm **info)
{
    if (info != NULL)
        *info = &g_hprm;
    return g_hprm.state;
}

/* Subroutine sceHprm_driver_D3F17366 - Address 0x000017BC */
s32 sceHprm_driver_D3F17366(u32 *keys)
{
    if (keys != NULL)
        *keys = g_hprm.powerTickKeys;
    return 0;
}

/* Subroutine sceHprmPeekSircsBuffer - Address 0x000017D4 */
s32 sceHprmPeekSircsBuffer(void)
{
    return 0;
}

/* Subroutine sceHprmReadSircsBuffer - Address 0x000017DC */
s32 sceHprmReadSircsBuffer(void)
{
    return 0;
}

/* Subroutine sceHprm_driver_DC895B2B - Address 0x000017E4 */
s32 sceHprm_driver_DC895B2B(void)
{
    return 0;
}

/* Subroutine sceHprm_driver_8C728BB4 - Address 0x000017EC */
s32 sceHprm_driver_8C728BB4(s32 *arg0, s32 *arg1)
{
    if (arg0 != NULL)
        *arg0 = 0;
    if (arg1 != NULL)
        *arg1 = 0;
    return 0;
}

/* Subroutine sceHprm_driver_301063CC - Address 0x00001804 */
s32 sceHprm_driver_301063CC(void)
{
    return 0;
}

/* Subroutine hprmSysEventHandler - Address 0x0000180C */
static s32 hprmSysEventHandler(s32 eventId, char *eventName, void *param, s32 *result)
{
    (void)eventName;
    (void)param;
    (void)result;

    switch (eventId) {
    case SCE_SYSTEM_SUSPEND_EVENT_START:
        g_hprm.suspended = 1;
        break;
    case SCE_SYSTEM_SUSPEND_EVENT_PHASE0_12:
        g_hprm.suspended = 1;
        sceSysregUartIoDisable(4);
        sceSysregUartClkDisable(4);
        break;
    case SCE_SYSTEM_RESUME_EVENT_PHASE0_12:
        sceHprmResume();
        break;
    }
    return 0;
}

/* Subroutine hprmHPConnectCallback - Address 0x00001894 */
static void hprmHPConnectCallback(s32 connect, void *argp)
{
    (void)argp;

    g_hprm.hpConnectRaw = connect;
}

/* Subroutine hprmUartIntrHandler - Address 0x000018A0 */
static s32 hprmUartIntrHandler(s32 intrNum, void *arg)
{
    vu32 *uart = (vu32 *)HPRM_UART_DR;

    (void)intrNum;
    (void)arg;

    uart[HPRM_UART_REG(ICR)] = uart[HPRM_UART_REG(MIS)];
    hprmUartService();
    return -1;
}

/* Subroutine hprmSendCommand - Address 0x000018C8 */
static s32 hprmSendCommand(u8 *data, s32 len)
{
    u8 pkt[64];
    u8 chk;
    s32 n;
    s32 i;
    s32 tries;
    s32 ret;

    pkt[0] = 0xFD;
    pkt[1] = (data[0] & ~1) | g_hprm.cmdSeq;
    chk = pkt[1];
    n = 2;
    for (i = 1; i < len; i++) {
        u8 c = data[i];

        if (c >= 0xF0) {
            pkt[n] = 0xFF;
            chk = ~chk;
            n++;
        }
        pkt[n] = c;
        chk ^= c;
        n++;
    }
    pkt[n] = chk;
    n++;
    pkt[n] = 0xFE;
    n++;

    tries = 0;
    while (tries < 10) {
        if (hprmUartRxCount() != 0)
            return -1;
        /* A failed write is retried without being counted. */
        if (hprmUartPutByte(0xF0) >= 0) {
            ret = hprmUartGetByte(40000);
            if (ret >= 0) {
                if (ret == 0xF0)
                    return -1;
                if (ret == 0xF8) {
                    s32 intr = sceKernelCpuSuspendIntr();

                    for (i = 0; i < n; i++) {
                        g_hprm.txBuf[g_hprm.txWritePos] = pkt[i];
                        g_hprm.txWritePos = (g_hprm.txWritePos + 1) % HPRM_UART_BUF_SIZE;
                        g_hprm.txCount++;
                    }
                    hprmUartService();
                    sceKernelCpuResumeIntr(intr);
                    ret = hprmUartGetByte(40000);
                    if (ret >= 0 && (ret ^ (s8)g_hprm.cmdSeq) == 0xFA)
                        break;
                }
            }
            tries++;
        }
    }
    if (tries >= 10)
        return -2;
    g_hprm.cmdSeq ^= 1;
    return 0;
}

/* Subroutine hprmRecvPacket - Address 0x00001B08 */
static s32 hprmRecvPacket(u8 *buf, s32 len, s32 waitSync)
{
    s32 n;
    s32 c;
    s32 ret;
    s32 escaped;
    u8 chk;
    s32 i;

    if (waitSync) {
        hprmUartFlushRx();
        c = hprmUartGetByte(5000000);
        if (c < 0 || c != 0xF0)
            return -2;
    }
    ret = hprmUartPutByte(0xF8);
    if (ret < 0)
        return ret;

    n = 0;
    chk = 0;
    escaped = 0;
    while (n < len) {
        c = hprmUartGetByte(40000);
        if (c < 0)
            return -1;
        if (n == 0 && c == 0xF0)
            continue;
        if (escaped) {
            escaped = 0;
            buf[n] = c;
            n++;
        } else if (c == 0xFF) {
            escaped = 1;
        } else {
            buf[n] = c;
            n++;
            if (c == 0xFE)
                break;
            if (c >= 0xF0) {
                if (n == 1 && c == 0xFD)
                    continue;
                chk = 0xFF;
                break;
            }
        }
        chk ^= c;
    }

    if (n >= 3 && buf[0] == 0xFD && chk == 0 && buf[n - 1] == 0xFE) {
        hprmUartPutByte((buf[1] & 1) | 0xFA);
        return ((u8)(buf[1] - 0x80) < 0x70) ? n : -1;
    }
    /* An empty delay loop. */
    for (i = n; i > 0; i--)
        ;
    return -1;
}

/* Subroutine hprmUartPutByte - Address 0x00001CCC */
static s32 hprmUartPutByte(u8 byte)
{
    s32 intr;
    s32 ret;

    intr = sceKernelCpuSuspendIntr();
    ret = SCE_ERROR_BUSY;
    if (g_hprm.txCount != 0 && !(HW(HPRM_UART_FR) & HPRM_UART_FR_TXFF))
        hprmUartService();
    if (g_hprm.txCount == 0 && !(HW(HPRM_UART_FR) & HPRM_UART_FR_TXFF)) {
        HW(HPRM_UART_DR) = byte;
        sceKernelCpuResumeIntr(intr);
        return 0;
    }
    if (g_hprm.txCount < HPRM_UART_BUF_SIZE) {
        g_hprm.txBuf[g_hprm.txWritePos] = byte;
        g_hprm.txWritePos = (g_hprm.txWritePos + 1) % HPRM_UART_BUF_SIZE;
        ret = 0;
        g_hprm.txCount++;
    }
    sceKernelCpuResumeIntr(intr);
    return ret;
}

/* Subroutine hprmUartFlushRx - Address 0x00001DD4 */
static s32 hprmUartFlushRx(void)
{
    s32 intr;
    s32 ret;

    intr = sceKernelCpuSuspendIntr();
    if (g_hprm.rxCount == 0)
        hprmUartService();
    if (g_hprm.rxCount == 0) {
        sceKernelCpuResumeIntr(intr);
        ret = 0;
    } else {
        g_hprm.rxReadPos = (g_hprm.rxReadPos + g_hprm.rxCount - 1) % HPRM_UART_BUF_SIZE;
        g_hprm.rxCount = 1;
        sceKernelCpuResumeIntr(intr);
        ret = 1;
    }
    return ret;
}

/* Subroutine hprmUartGetByte - Address 0x00001E80 */
static s32 hprmUartGetByte(u32 timeout)
{
    u32 bits;
    s32 intr;
    s32 ret;
    u8 c;

    intr = sceKernelCpuSuspendIntr();
    if (g_hprm.rxCount == 0)
        hprmUartService();
    if (g_hprm.rxCount == 0) {
        sceKernelClearEventFlag(g_hprm.evId, ~HPRM_EV_RX_DATA);
        sceKernelCpuResumeIntr(intr);
        for (;;) {
            ret = sceKernelWaitEventFlag(g_hprm.evId, HPRM_EV_EXIT | HPRM_EV_HR_POWER_OFF | HPRM_EV_TIMER
                                         | HPRM_EV_RX_DATA | HPRM_EV_HP_DISCONNECT, SCE_KERNEL_EW_OR, &bits, &timeout);
            if (ret == (s32)SCE_ERROR_KERNEL_WAIT_TIMEOUT)
                return ret;
            if (bits & (HPRM_EV_EXIT | HPRM_EV_HR_POWER_OFF | HPRM_EV_HP_DISCONNECT))
                return -1;
            if (!(bits & HPRM_EV_TIMER))
                break;
            sceKernelClearEventFlag(g_hprm.evId, ~HPRM_EV_TIMER);
            g_hprm.unk1C4 = 0;
        }
        intr = sceKernelCpuSuspendIntr();
    }

    c = g_hprm.rxBuf[g_hprm.rxReadPos];
    g_hprm.rxReadPos = (g_hprm.rxReadPos + 1) % HPRM_UART_BUF_SIZE;
    g_hprm.rxCount--;
    if (g_hprm.rxCount == 0)
        sceKernelClearEventFlag(g_hprm.evId, ~HPRM_EV_RX_DATA);
    sceKernelCpuResumeIntr(intr);
    return c;
}
