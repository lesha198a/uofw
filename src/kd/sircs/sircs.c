/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceSIRCS_IrDA_Driver (sircs.prx): sends and receives Sony SIRC remote control codes with the SIRCS controller of
 * the Tachyon. The infrared LED and receiver are shared with the IrDA UART, so the module also links the "irda0:"
 * device driver of irda.prx (../irda/irda_driver.c, built with IRDA_SIRCS_LOCK) and keeps the two exclusive:
 * sceSircsSend/Receive fail while the device is open, and the device does not open while a SIRCS call runs.
 *
 * The controller works on pulse words: bit 16 set for a mark (light on), the low 16 bits the length in units of
 * 25 us (a leader is 96 units = 2.4 ms, a "1" mark 48 units, a "0" mark and every space 24 units).
 */

#include <common_imp.h>

#include <interruptman.h>
#include <lowio_gpio.h>
#include <lowio_sysreg.h>
#include <sircs.h>
#include <sysmem_suspend_kernel.h>
#include <threadman_kernel.h>

#include "../irda/irda_driver.h"

SCE_MODULE_INFO("sceSIRCS_IrDA_Driver", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_START
    | SCE_MODULE_ATTR_EXCLUSIVE_LOAD, 1, 4);
SCE_SDK_VERSION(SDK_VERSION);

/* SIRCS controller registers. */
#define SIRCS_REG(off)                  (((vs32 *)0xBE340000)[(off) / 4])
#define SIRCS_CTRL                      SIRCS_REG(0x00)
#define SIRCS_TX_CLK                    SIRCS_REG(0x04)
#define SIRCS_RX_CLK                    SIRCS_REG(0x08)
#define SIRCS_REG_0C                    SIRCS_REG(0x0C)
#define SIRCS_STAT                      SIRCS_REG(0x10)
#define SIRCS_DATA                      SIRCS_REG(0x14)
#define SIRCS_RX_RESET                  SIRCS_REG(0x18)
#define SIRCS_RX_ENABLE                 SIRCS_REG(0x1C)

#define SIRCS_CTRL_RX                   0x0100 /* receive mode */
#define SIRCS_CTRL_TX                   0x0200 /* transmit mode */
#define SIRCS_CTRL_TX_LAST              0x0800 /* the last word is in the FIFO */
#define SIRCS_CTRL_TX_START             0x1200
#define SIRCS_CTRL_TX_MASK              0x1A00
#define SIRCS_CTRL_RX_START             0x6500
#define SIRCS_CTRL_RX_MASK              0x6500

#define SIRCS_STAT_RX_ABORT             0x01
#define SIRCS_STAT_RX_ERROR             0x02
#define SIRCS_STAT_RX_EMPTY             0x10 /* receive FIFO empty */
#define SIRCS_STAT_TX_FULL              0x20 /* transmit FIFO full */

#define SIRCS_INTR                      0x0E

/* On Tachyons before 0x500000, GPIO port 2 drives the infrared LED: low for SIRCS, high for IrDA. */
#define SIRCS_GPIO_PORT                 2
#define SIRCS_GPIO_MASK                 (1 << SIRCS_GPIO_PORT)

/* Pulse words. */
#define SIRCS_MARK                      0x10000
#define SIRCS_LEN(w)                    ((w) & 0xFFFF)
#define SIRCS_LEN_LEADER                96
#define SIRCS_LEN_ONE                   48
#define SIRCS_LEN_UNIT                  24
#define SIRCS_LEN_TOLERANCE             5

/* Event flag bits. */
#define SIRCS_EVF_TX_DONE               0x001
#define SIRCS_EVF_RX_DONE               0x100
#define SIRCS_EVF_RX_ABORT              0x200
#define SIRCS_EVF_RX_ERROR              0x400

/* A frame lasts 45 ms. */
#define SIRCS_FRAME_USEC                45000

/* 1 leader + 2 per bit, up to 20 bits for a frame to send; up to 43 words received (7 + 15 bits). */
#define SIRCS_BUF_SIZE                  44
#define SIRCS_RX_MAX                    43

typedef struct {
    s32 oldTachyon; // 0
    s32 powerLocked; // 4
    u32 txTotal; // 8
    u32 txCount; // 12
    u32 *txPtr; // 16
    u32 rxMax; // 20
    u32 rxCount; // 24
    u32 *rxPtr; // 28
    SceUID semaId; // 32
    SceUID evfId; // 36
    s32 busy; // 40
} SceSircs;

static s32 sircsIntrHandler(void);
static void sircsPowerLock(void);
static void sircsPowerUnlock(void);
static s32 sircsIsBusy(void);
static s32 sircsEncode(SceSircsData *data, u32 *buf);
static s32 sircsDecode(SceSircsData *data, u32 *buf, u32 count);

static SceSircs g_Sircs;

#define ABS(x)                          (((x) < 0) ? -(x) : (x))

/* Whether the length of a pulse word is len, give or take 4 units. */
static inline s32 sircsLenNear(u32 word, s32 len)
{
    return ABS((s32)SIRCS_LEN(word) - len) < SIRCS_LEN_TOLERANCE;
}

/* Subroutine sceSircsInit - Address 0x00000000 */
s32 sceSircsInit(void)
{
    s32 ret;

    g_Sircs.oldTachyon = 0;
    g_Sircs.powerLocked = 0;
    g_Sircs.txTotal = 0;
    g_Sircs.txCount = 0;
    g_Sircs.txPtr = NULL;
    g_Sircs.rxMax = 0;
    g_Sircs.rxCount = 0;
    g_Sircs.rxPtr = NULL;
    g_Sircs.semaId = 0;
    g_Sircs.evfId = 0;
    g_Sircs.busy = 0;
    if (sceSysregGetTachyonVersion() < 0x500000) {
        g_Sircs.oldTachyon = 1;
        sceGpioSetPortMode(SIRCS_GPIO_PORT, 0);
    }

    ret = sceKernelRegisterIntrHandler(SIRCS_INTR, 2, sircsIntrHandler, NULL, NULL);
    if (ret < 0)
        return ret;

    ret = sceKernelCreateSema("SceSIRCS", 1, 1, 1, NULL);
    if (ret < 0)
        goto release_intr;
    g_Sircs.semaId = ret;

    ret = sceKernelCreateEventFlag("SceSIRCS", 1, 0, NULL);
    if (ret < 0)
        goto delete_sema;
    g_Sircs.evfId = ret;
    g_Sircs.busy = 0;
    g_Sircs.powerLocked = 0;

    ret = irdaAddDrv();
    if (ret < 0)
        goto delete_evf;
    irdaSetBusyCallback(sircsIsBusy);
    return SCE_ERROR_OK;

delete_evf:
    sceKernelDeleteEventFlag(g_Sircs.evfId);
delete_sema:
    sceKernelDeleteSema(g_Sircs.semaId);
release_intr:
    sceKernelReleaseIntrHandler(SIRCS_INTR);
    return ret;
}

/* Subroutine sub_00000140 - Address 0x00000140 */
static s32 sircsIntrHandler(void)
{
    if (SIRCS_CTRL & SIRCS_CTRL_TX) {
        if (g_Sircs.txCount < g_Sircs.txTotal) {
            /* Refill the transmit FIFO; mark the end once the last word is in. */
            while (!(SIRCS_STAT & SIRCS_STAT_TX_FULL) && g_Sircs.txCount < g_Sircs.txTotal) {
                SIRCS_DATA = *(g_Sircs.txPtr++);
                g_Sircs.txCount++;
            }
            if (g_Sircs.txCount >= g_Sircs.txTotal)
                SIRCS_CTRL |= SIRCS_CTRL_TX_LAST;
        } else {
            SIRCS_CTRL &= ~SIRCS_CTRL_TX_MASK;
            sceKernelSetEventFlag(g_Sircs.evfId, SIRCS_EVF_TX_DONE);
        }
    } else if (SIRCS_CTRL & SIRCS_CTRL_RX) {
        if (SIRCS_STAT & SIRCS_STAT_RX_ABORT) {
            SIRCS_CTRL &= ~SIRCS_CTRL_RX_MASK;
            sceKernelSetEventFlag(g_Sircs.evfId, SIRCS_EVF_RX_ABORT);
        } else if (SIRCS_STAT & SIRCS_STAT_RX_ERROR) {
            SIRCS_CTRL &= ~SIRCS_CTRL_RX_MASK;
            SIRCS_RX_RESET = 1;
            sceKernelSetEventFlag(g_Sircs.evfId, SIRCS_EVF_RX_ERROR);
        } else {
            while (g_Sircs.rxCount < g_Sircs.rxMax && !(SIRCS_STAT & SIRCS_STAT_RX_EMPTY)) {
                u32 word = SIRCS_DATA;
                if (g_Sircs.rxCount == 0) {
                    /* Skip everything up to a leader mark. */
                    if (!(word & SIRCS_MARK) || !sircsLenNear(word, SIRCS_LEN_LEADER))
                        continue;
                } else if (((g_Sircs.rxCount & 1) && (word & SIRCS_MARK))
                    || (!(g_Sircs.rxCount & 1) && !(word & SIRCS_MARK))) {
                    /* Marks and spaces must alternate. */
                    SIRCS_CTRL &= ~SIRCS_CTRL_RX_MASK;
                    sceKernelSetEventFlag(g_Sircs.evfId, SIRCS_EVF_RX_ERROR);
                    continue;
                }
                *(g_Sircs.rxPtr++) = word;
                g_Sircs.rxCount++;
            }
        }
        if (g_Sircs.rxCount >= g_Sircs.rxMax) {
            SIRCS_CTRL &= ~SIRCS_CTRL_RX_MASK;
            sceKernelSetEventFlag(g_Sircs.evfId, SIRCS_EVF_RX_DONE);
        }
    }
    return -1;
}

/* Subroutine sceSircsSend - Address 0x00000450 */
s32 sceSircsSend(SceSircsData *data, s32 count)
{
    u32 buf[SIRCS_BUF_SIZE];
    SceKernelSysClock clock;
    u32 outBits;
    u32 sec;
    s32 usec;
    s32 oldK1;
    s32 intr;
    s32 ret;
    s32 i;

    oldK1 = pspShiftK1();
    if (sceKernelIsIntrContext()) {
        pspSetK1(oldK1);
        return SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
    }
    if (!pspK1StaBufOk(data, sizeof(u32))) {
        pspSetK1(oldK1);
        return SCE_ERROR_KERNEL_ILLEGAL_ADDR;
    }
    if (data->type != SCE_SIRCS_TYPE_12BIT && data->type != SCE_SIRCS_TYPE_15BIT
        && data->type != SCE_SIRCS_TYPE_20BIT) {
        pspSetK1(oldK1);
        return SCE_ERROR_SIRCS_INVALID_TYPE;
    }

    intr = sceKernelCpuSuspendIntr();
    if (irdaIsOpened()) {
        sceKernelCpuResumeIntr(intr);
        pspSetK1(oldK1);
        return SCE_ERROR_SIRCS_BUSY;
    }
    g_Sircs.busy = 1;
    sceKernelCpuResumeIntr(intr);

    ret = sceKernelWaitSema(g_Sircs.semaId, 1, NULL);
    if (ret < 0) {
        pspSetK1(oldK1);
        g_Sircs.busy = 0;
        return ret;
    }

    sircsPowerLock();
    sceSysregSircsClkEnable();
    sceSysregSircsIoEnable();
    if (g_Sircs.oldTachyon)
        sceGpioPortClear(SIRCS_GPIO_MASK);

    sircsEncode(data, buf);

    SIRCS_CTRL = 0xA0;
    SIRCS_TX_CLK = 20;
    SIRCS_REG_0C = 7;
    sceKernelEnableIntr(SIRCS_INTR);

    for (i = 0; i < count; i++) {
        u32 start;

        /* The leader, its space, then a mark and a space per bit. */
        g_Sircs.txTotal = data->type * 2 + 2;
        g_Sircs.txCount = 0;
        g_Sircs.txPtr = buf;
        sceKernelClearEventFlag(g_Sircs.evfId, ~0);
        while (!(SIRCS_STAT & SIRCS_STAT_TX_FULL)) {
            SIRCS_DATA = *(g_Sircs.txPtr++);
            g_Sircs.txCount++;
        }

        start = sceKernelGetSystemTimeLow();
        SIRCS_CTRL |= SIRCS_CTRL_TX_START;
        sceKernelWaitEventFlag(g_Sircs.evfId, SIRCS_EVF_TX_DONE, SCE_KERNEL_EW_OR | SCE_KERNEL_EW_CLEAR_ALL,
            &outBits, NULL);

        clock.low = sceKernelGetSystemTimeLow() - start;
        clock.hi = 0;
        sceKernelSysClock2USec(&clock, (unsigned int *)&sec, (unsigned int *)&usec);
        if (usec < SIRCS_FRAME_USEC)
            sceKernelDelayThread(SIRCS_FRAME_USEC - usec);
    }

    sceKernelDisableIntr(SIRCS_INTR);
    if (g_Sircs.oldTachyon)
        sceGpioPortSet(SIRCS_GPIO_MASK);
    sceSysregSircsClkDisable();
    sceSysregSircsIoDisable();
    g_Sircs.busy = 0;
    sircsPowerUnlock();
    sceKernelSignalSema(g_Sircs.semaId, 1);

    pspSetK1(oldK1);
    return SCE_ERROR_OK;
}

/* Subroutine sceSircsReceive - Address 0x00000750 */
s32 sceSircsReceive(SceSircsData *data, SceUInt timeout)
{
    u32 buf[SIRCS_BUF_SIZE];
    u32 outBits;
    s32 oldK1;
    s32 intr;
    s32 ret;

    oldK1 = pspShiftK1();
    if (sceKernelIsIntrContext()) {
        pspSetK1(oldK1);
        return SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
    }
    if (!pspK1StaBufOk(data, sizeof(u32))) {
        pspSetK1(oldK1);
        return SCE_ERROR_KERNEL_ILLEGAL_ADDR;
    }

    intr = sceKernelCpuSuspendIntr();
    if (irdaIsOpened()) {
        sceKernelCpuResumeIntr(intr);
        pspSetK1(oldK1);
        return SCE_ERROR_SIRCS_BUSY;
    }
    g_Sircs.busy = 1;
    sceKernelCpuResumeIntr(intr);

    ret = sceKernelWaitSema(g_Sircs.semaId, 1, NULL);
    if (ret < 0) {
        pspSetK1(oldK1);
        g_Sircs.busy = 0;
        return ret;
    }

    sircsPowerLock();
    sceSysregSircsClkEnable();
    sceSysregSircsIoEnable();
    if (g_Sircs.oldTachyon)
        sceGpioPortClear(SIRCS_GPIO_MASK);

    SIRCS_CTRL = 0x5C;
    SIRCS_RX_ENABLE = 1;
    SIRCS_RX_CLK = 20;
    /* Drain the receive FIFO. */
    while (!(SIRCS_STAT & SIRCS_STAT_RX_EMPTY))
        (void)SIRCS_DATA;
    SIRCS_RX_RESET = 1;
    sceKernelEnableIntr(SIRCS_INTR);

    g_Sircs.rxMax = SIRCS_RX_MAX;
    g_Sircs.rxCount = 0;
    g_Sircs.rxPtr = buf;
    sceKernelClearEventFlag(g_Sircs.evfId, ~0);
    SIRCS_CTRL |= SIRCS_CTRL_RX_START;

    ret = sceKernelWaitEventFlag(g_Sircs.evfId, SIRCS_EVF_RX_DONE | SIRCS_EVF_RX_ABORT | SIRCS_EVF_RX_ERROR,
        SCE_KERNEL_EW_OR | SCE_KERNEL_EW_CLEAR_ALL, &outBits, (timeout != 0) ? &timeout : NULL);

    sceKernelDisableIntr(SIRCS_INTR);
    SIRCS_CTRL &= ~SIRCS_CTRL_RX_MASK;
    SIRCS_RX_ENABLE = 0;
    if (g_Sircs.oldTachyon)
        sceGpioPortSet(SIRCS_GPIO_MASK);
    sceSysregSircsClkDisable();
    sceSysregSircsIoDisable();

    if (ret == (s32)SCE_ERROR_KERNEL_WAIT_TIMEOUT)
        ret = (g_Sircs.rxCount == 0) ? SCE_ERROR_SIRCS_RECV_TIMEOUT : SCE_ERROR_SIRCS_RECV_ABORTED;
    else if (ret == SCE_ERROR_OK) {
        if (outBits & SIRCS_EVF_RX_ABORT)
            ret = SCE_ERROR_SIRCS_RECV_ABORTED;
        else if (outBits & SIRCS_EVF_RX_ERROR)
            ret = SCE_ERROR_SIRCS_RECV_ERROR;
        else
            ret = sircsDecode(data, buf, g_Sircs.rxCount);
    }

    g_Sircs.busy = 0;
    sircsPowerUnlock();
    sceKernelSignalSema(g_Sircs.semaId, 1);

    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sub_00000A08 - Address 0x00000A08 */
static void sircsPowerLock(void)
{
    if (g_Sircs.powerLocked)
        return;
    sceKernelPowerLock(0);
    g_Sircs.powerLocked = 1;
}

/* Subroutine sub_00000A4C - Address 0x00000A4C */
static void sircsPowerUnlock(void)
{
    if (!g_Sircs.powerLocked)
        return;
    sceKernelPowerUnlock(0);
    g_Sircs.powerLocked = 0;
}

/* Subroutine sub_00000A8C - Address 0x00000A8C */
static s32 sircsIsBusy(void)
{
    return g_Sircs.busy;
}

/* Release what sceSircsInit() set up (inlined in module_stop, module_reboot_before and sceSircsEnd). */
static inline s32 sircsEnd(void)
{
    if (g_Sircs.oldTachyon)
        sceGpioPortSet(SIRCS_GPIO_MASK);
    sceSysregSircsClkDisable();
    sceSysregSircsIoDisable();
    sceKernelReleaseIntrHandler(SIRCS_INTR);
    sceKernelDeleteSema(g_Sircs.semaId);
    sceKernelDeleteEventFlag(g_Sircs.evfId);
    irdaDelDrv();
    sircsPowerUnlock();
    return SCE_ERROR_OK;
}

/* Subroutine module_start - Address 0x00000A98 */
s32 module_start(SceSize argSize __attribute__((unused)), const void *argBlock __attribute__((unused)))
{
    if (sceSircsInit() < 0)
        return SCE_KERNEL_NO_RESIDENT;
    return SCE_KERNEL_RESIDENT;
}

/* Subroutine module_stop - Address 0x00000AB8 */
s32 module_stop(SceSize argSize __attribute__((unused)), const void *argBlock __attribute__((unused)))
{
    irdaDelDrv();
    return sircsEnd();
}

/* Subroutine module_reboot_before - Address 0x00000B3C */
s32 module_reboot_before(SceSize argSize __attribute__((unused)), const void *argBlock __attribute__((unused)))
{
    return sircsEnd();
}

/* Subroutine sceSircsEnd - Address 0x00000BB8 */
s32 sceSircsEnd(void)
{
    return sircsEnd();
}

/*
 * Subroutine sub_00000C34 - Address 0x00000C34
 *
 * Build the pulse words of a frame into buf; returns the frame length in units of 0.5 us.
 */
static s32 sircsEncode(SceSircsData *data, u32 *buf)
{
    u32 cmd = data->cmd;
    u32 devAddr = data->devAddr;
    s32 len;
    s32 bit;

    *(buf++) = SIRCS_MARK | SIRCS_LEN_LEADER;
    *(buf++) = SIRCS_LEN_UNIT;
    len = 3000;

    for (bit = 1; bit < 0x80; bit <<= 1) {
        if (cmd & bit) {
            *(buf++) = SIRCS_MARK | SIRCS_LEN_ONE;
            len += 1200;
        } else {
            *(buf++) = SIRCS_MARK | SIRCS_LEN_UNIT;
            len += 600;
        }
        *(buf++) = SIRCS_LEN_UNIT;
        len += 600;
    }

    for (bit = 1; bit < (1 << (data->type - 7)); bit <<= 1) {
        if (devAddr & bit) {
            *(buf++) = SIRCS_MARK | SIRCS_LEN_ONE;
            len += 1200;
        } else {
            *(buf++) = SIRCS_MARK | SIRCS_LEN_UNIT;
            len += 600;
        }
        *(buf++) = SIRCS_LEN_UNIT;
        len += 600;
    }
    return len;
}

/*
 * Subroutine sub_00000D28 - Address 0x00000D28
 *
 * Decode the pulse words received: a leader, 7 command bits, then address bits up to the leader of the next frame.
 */
static s32 sircsDecode(SceSircsData *data, u32 *buf, u32 count __attribute__((unused)))
{
    u8 cmd = 0;
    u16 devAddr = 0;
    s32 i;

    if (!(buf[0] & SIRCS_MARK) || !sircsLenNear(buf[0], SIRCS_LEN_LEADER))
        return SCE_ERROR_SIRCS_BAD_LEADER;
    buf++;

    for (i = 0; i < 7; i++) {
        if ((buf[0] & SIRCS_MARK) || !sircsLenNear(buf[0], SIRCS_LEN_UNIT))
            return SCE_ERROR_SIRCS_BAD_CMD;
        if ((buf[1] & SIRCS_MARK) && sircsLenNear(buf[1], SIRCS_LEN_ONE))
            cmd |= 1 << i;
        else if (!(buf[1] & SIRCS_MARK) || !sircsLenNear(buf[1], SIRCS_LEN_UNIT))
            return SCE_ERROR_SIRCS_BAD_CMD;
        buf += 2;
    }

    for (i = 0; i < 16; i++) {
        if ((buf[0] & SIRCS_MARK) || !sircsLenNear(buf[0], SIRCS_LEN_UNIT)) {
            /* Not a bit: this must be the leader of the next frame. */
            if (!(buf[1] & SIRCS_MARK) || !sircsLenNear(buf[1], SIRCS_LEN_LEADER))
                return SCE_ERROR_SIRCS_BAD_END;
            data->type = i + 7;
            data->cmd = cmd;
            data->devAddr = devAddr;
            return SCE_ERROR_OK;
        }
        if ((buf[1] & SIRCS_MARK) && sircsLenNear(buf[1], SIRCS_LEN_ONE))
            devAddr |= 1 << i;
        else if (!(buf[1] & SIRCS_MARK) || !sircsLenNear(buf[1], SIRCS_LEN_UNIT))
            return SCE_ERROR_SIRCS_BAD_ADDR;
        buf += 2;
    }
    return SCE_ERROR_SIRCS_RECV_ERROR;
}
