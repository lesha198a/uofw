/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceIrDA_Driver (irda.prx): the "irda0:" device, a byte stream over the infrared port.
 *
 * The port is UART 5 of the Tachyon (an ARM PL011-like UART, here used with its IrDA SIR encoder). Received bytes are
 * moved into a ring buffer by the UART interrupt; written bytes are put into another ring buffer, which an alarm
 * empties into the UART's FIFO at the pace of the baud rate. An event flag tells readers that bytes arrived
 * (IRDA_EVF_RX) and writers that everything was sent (IRDA_EVF_TX_DONE). The device is powered and set up on the first
 * open and shut down on the last close; while it is open, a suspend / resume of the system turns the UART off / on
 * again.
 */

#include <common_imp.h>

#include <interruptman.h>
#include <iofilemgr_kernel.h>
#include <irda.h>
#include <lowio_gpio.h>
#include <lowio_sysreg.h>
#include <sysmem_suspend_kernel.h>
#include <sysmem_sysevent.h>
#include <threadman_kernel.h>

SCE_MODULE_INFO("sceIrDA_Driver", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_START
    | SCE_MODULE_ATTR_EXCLUSIVE_LOAD, 1, 4);
SCE_SDK_VERSION(SDK_VERSION);

/* UART 5 registers. */
#define IRDA_REG(off)                   (((vs32 *)0xBE540000)[(off) / 4])
#define IRDA_DR                         IRDA_REG(0x00) /* data; bits 8..11 are the receive error flags */
#define IRDA_RSR_ECR                    IRDA_REG(0x04) /* receive status / error clear */
#define IRDA_FR                         IRDA_REG(0x18) /* flags */
#define IRDA_REG_1C                     IRDA_REG(0x1C)
#define IRDA_ILPR                       IRDA_REG(0x20) /* IrDA low-power counter */
#define IRDA_IBRD                       IRDA_REG(0x24) /* integer baud rate divisor */
#define IRDA_FBRD                       IRDA_REG(0x28) /* fractional baud rate divisor */
#define IRDA_LCR_H                      IRDA_REG(0x2C) /* line control */
#define IRDA_CR                         IRDA_REG(0x30) /* control */
#define IRDA_IFLS                       IRDA_REG(0x34) /* interrupt FIFO level select */
#define IRDA_IMSC                       IRDA_REG(0x38) /* interrupt mask */
#define IRDA_MIS                        IRDA_REG(0x40) /* masked interrupt status */
#define IRDA_ICR                        IRDA_REG(0x44) /* interrupt clear */

#define IRDA_FR_BUSY                    0x08
#define IRDA_FR_RXFE                    0x10 /* receive FIFO empty */
#define IRDA_FR_TXFF                    0x20 /* transmit FIFO full */

#define IRDA_DR_ERROR                   0xF00

#define IRDA_CR_ENABLE                  0x001
#define IRDA_CR_SIREN                   0x002 /* IrDA SIR encoder enabled */
#define IRDA_CR_SIRLP                   0x004 /* IrDA SIR low-power mode */
#define IRDA_CR_TX_ON                   0x020 /* set while the alarm feeds the transmit FIFO (not a PL011 bit) */
#define IRDA_CR_TXE                     0x100 /* transmit enabled */
#define IRDA_CR_RXE                     0x200 /* receive enabled */

/* The UART clock, 24 MHz: its divisors are clock / (16 * baud), the fractional one in 1/64ths. */
#define IRDA_UART_CLOCK                 24000000

#define IRDA_UART_PORT                  5
#define IRDA_GPIO_PORT                  2 /* power of the infrared port (active low), on Tachyons before 0x500000 */
#define IRDA_INTR                       0x25

#define IRDA_EVF_RX                     0x10 /* bytes are waiting in the receive buffer */
#define IRDA_EVF_TX_DONE                0x20 /* the send buffer is empty */

#define IRDA_DEFAULT_BAUD               9600
#define IRDA_DEFAULT_BUF_SIZE           0x400

typedef struct {
    s32 oldTachyon; // 0
    s32 openCount; // 4
    s32 opened; // 8
    s32 (*busyCallback)(void); // 12 - never set in 6.60; returning nonzero fails the open
    s32 baud; // 16
    u32 txPeriod; // 20 - alarm period, the time 128 bits take at the baud rate
    s32 irdaMode; // 24
    s32 powerLocked; // 28
    s32 txCount; // 32
    s32 txReadPos; // 36
    s32 txWritePos; // 40
    s32 rxCount; // 44
    s32 rxReadPos; // 48
    s32 rxWritePos; // 52
    SceUID fplId; // 56
    s32 txBufSize; // 60
    s32 rxBufSize; // 64
    u8 *txBuf; // 68
    u8 *rxBuf; // 72
    SceUID evfId; // 76
    SceUID alarmId; // 80
} IrdaCtx;

static int irdaIoInit(SceIoDeviceEntry *entry);
static int irdaIoExit(SceIoDeviceEntry *entry);
static int irdaIoOpen(SceIoIob *iob, char *file, int flags, SceMode mode);
static int irdaIoClose(SceIoIob *iob);
static SceSSize irdaIoRead(SceIoIob *iob, void *data, SceSize len);
static SceSSize irdaIoWrite(SceIoIob *iob, const void *data, SceSize len);
static int irdaIoIoctl(SceIoIob *iob, int cmd, void *indata, SceSize inlen, void *outdata, SceSize outlen);
static int irdaIoDevctl(SceIoIob *iob, char *devname, int cmd, void *indata, SceSize inlen, void *outdata,
    SceSize outlen);
static s32 irdaSysEventHandler(s32 eventId, char *eventName, void *param, s32 *result);
static s32 irdaSetBaud(s32 baud);
static s32 irdaGetRxCount(s32 *count);
static s32 irdaWaitRx(void);
static s32 irdaClearRx(void);
static s32 irdaWaitTx(void);
static s32 irdaGetTxFree(s32 *count);
static s32 irdaClearTx(void);
static void irdaPowerUnlock(void);
static void irdaTxOn(void);
static s32 irdaOpen(void);
static s32 irdaClose(void);
static s32 irdaRead(u8 *data, SceSize len);
static s32 irdaWrite(const u8 *data, SceSize len);
static s32 irdaIntrHandler(s32 unk, void *arg);
static SceUInt irdaAlarmHandler(void *arg);
static s32 irdaRx(IrdaCtx *ctx);

static const SceIoDeviceFunction g_IrdaFunctions = {
    irdaIoInit,
    irdaIoExit,
    irdaIoOpen,
    irdaIoClose,
    irdaIoRead,
    irdaIoWrite,
    NULL, // lseek
    irdaIoIoctl,
    NULL, // remove
    NULL, // mkdir
    NULL, // rmdir
    NULL, // dopen
    NULL, // dclose
    NULL, // dread
    NULL, // getstat
    NULL, // chstat
    NULL, // rename
    NULL, // chdir
    NULL, // mount
    NULL, // umount
    irdaIoDevctl,
    NULL, // cancel
};

/* Both tables are read-only, as in the original (.rodata); the casts only drop const for the iofilemgr API. */
static const SceIoDeviceTable g_IrdaDevice = {
    "irda", 1 /* character device */, 0, NULL, (SceIoDeviceFunction *)&g_IrdaFunctions
};

static SceSysEventHandler g_IrdaSysEv = {
    .size = sizeof(SceSysEventHandler),
    .name = "SceIrda",
    .typeMask = 0x00FFFF00,
    .handler = irdaSysEventHandler,
};

static IrdaCtx g_Irda;

/* Subroutine IoIoctl - Address 0x00000000 */
static int irdaIoIoctl(SceIoIob *iob __attribute__((unused)), int cmd, void *indata, SceSize inlen, void *outdata,
    SceSize outlen)
{
    switch (cmd) {
    case SCE_IRDA_IOCTL_WAIT_RX:
        return irdaWaitRx();
    case SCE_IRDA_IOCTL_CLEAR_TX:
        return irdaClearTx();
    case SCE_IRDA_IOCTL_CLEAR_RX:
    case SCE_IRDA_IOCTL_CLEAR_RX_2:
        return irdaClearRx();
    case SCE_IRDA_IOCTL_NOP:
        return SCE_ERROR_OK;
    case SCE_IRDA_IOCTL_SET_BAUD:
        if (indata == NULL || inlen != 4)
            return SCE_ERROR_KERNEL_INVALID_ARGUMENT;
        return irdaSetBaud(*(s32 *)indata);
    case SCE_IRDA_IOCTL_WAIT_TX:
        return irdaWaitTx();
    case SCE_IRDA_IOCTL_GET_RX_COUNT:
        if (outdata == NULL || outlen != 4)
            return SCE_ERROR_KERNEL_INVALID_ARGUMENT;
        return irdaGetRxCount(outdata);
    case SCE_IRDA_IOCTL_GET_TX_FREE:
        if (outdata == NULL || outlen != 4)
            return SCE_ERROR_KERNEL_INVALID_ARGUMENT;
        return irdaGetTxFree(outdata);
    default:
        return SCE_ERROR_KERNEL_UNSUPPORTED_OPERATION;
    }
}

/* Subroutine IoDevctl - Address 0x00000188 */
static int irdaIoDevctl(SceIoIob *iob __attribute__((unused)), char *devname __attribute__((unused)), int cmd,
    void *indata, SceSize inlen, void *outdata, SceSize outlen)
{
    switch (cmd) {
    case SCE_IRDA_DEVCTL_SET_TX_BUF_SIZE:
        if (g_Irda.openCount != 0)
            return SCE_IRDA_ERROR_BUSY;
        if (indata == NULL || inlen != 4)
            return SCE_ERROR_KERNEL_INVALID_ARGUMENT;
        g_Irda.txBufSize = *(s32 *)indata;
        return SCE_ERROR_OK;
    case SCE_IRDA_DEVCTL_SET_IRDA_MODE:
        if (g_Irda.openCount != 0)
            return SCE_IRDA_ERROR_BUSY;
        if (indata == NULL || inlen != 4)
            return SCE_ERROR_KERNEL_INVALID_ARGUMENT;
        g_Irda.irdaMode = *(s32 *)indata;
        return SCE_ERROR_OK;
    case SCE_IRDA_DEVCTL_SET_RX_BUF_SIZE:
        if (g_Irda.openCount != 0)
            return SCE_IRDA_ERROR_BUSY;
        if (indata == NULL || inlen != 4)
            return SCE_ERROR_KERNEL_INVALID_ARGUMENT;
        g_Irda.rxBufSize = *(s32 *)indata;
        return SCE_ERROR_OK;
    case SCE_IRDA_DEVCTL_GET_IRDA_MODE:
        if (outdata == NULL || outlen != 4)
            return SCE_ERROR_KERNEL_INVALID_ARGUMENT;
        *(s32 *)outdata = g_Irda.irdaMode;
        return SCE_ERROR_OK;
    case SCE_IRDA_DEVCTL_GET_TX_BUF_SIZE:
        if (outdata == NULL || outlen != 4)
            return SCE_ERROR_KERNEL_INVALID_ARGUMENT;
        *(s32 *)outdata = g_Irda.txBufSize;
        return SCE_ERROR_OK;
    case SCE_IRDA_DEVCTL_GET_RX_BUF_SIZE:
        if (outdata == NULL || outlen != 4)
            return SCE_ERROR_KERNEL_INVALID_ARGUMENT;
        *(s32 *)outdata = g_Irda.rxBufSize;
        return SCE_ERROR_OK;
    default:
        return SCE_ERROR_KERNEL_UNSUPPORTED_OPERATION;
    }
}

/* Subroutine sub_00000324 - Address 0x00000324 */
static s32 irdaSetBaud(s32 baud)
{
    s32 intr;
    volatile u32 reg;

    if (g_Irda.openCount == 0)
        return SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR;

    if (baud != 9600 && baud != 14400 && baud != 19200 && baud != 38400 && baud != 57600 && baud != 115200)
        return SCE_IRDA_ERROR_INVALID_BAUD;

    intr = sceKernelCpuSuspendIntr();

    /* The UART takes new divisors when the line control register is written, with the UART disabled. */
    reg = IRDA_CR;
    reg &= ~IRDA_CR_ENABLE;
    IRDA_CR = reg;
    reg = IRDA_LCR_H;
    IRDA_IBRD = IRDA_UART_CLOCK / (baud * 16);
    if (g_Irda.irdaMode)
        IRDA_FBRD = 0;
    else
        IRDA_FBRD = (IRDA_UART_CLOCK * 64 / (baud * 16)) % 64;
    IRDA_LCR_H = reg;
    IRDA_ILPR = 13;
    reg = IRDA_CR;
    reg |= IRDA_CR_ENABLE;
    IRDA_CR = reg;

    g_Irda.baud = baud;
    g_Irda.txPeriod = (1000000 / baud) << 7;

    sceKernelCpuResumeIntr(intr);
    return SCE_ERROR_OK;
}

/* Subroutine sub_000004D4 - Address 0x000004D4 */
static s32 irdaGetRxCount(s32 *count)
{
    s32 intr;

    if (g_Irda.openCount == 0)
        return SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR;

    intr = sceKernelCpuSuspendIntr();
    *count = g_Irda.rxCount;
    sceKernelCpuResumeIntr(intr);
    return SCE_ERROR_OK;
}

/* Subroutine sub_00000530 - Address 0x00000530 */
static s32 irdaWaitRx(void)
{
    u32 bits;
    s32 ret;

    ret = sceKernelWaitEventFlag(g_Irda.evfId, IRDA_EVF_RX, SCE_KERNEL_EW_OR, &bits, NULL);
    if (ret > 0)
        ret = 0;
    return ret;
}

/* Subroutine sub_00000568 - Address 0x00000568 */
static s32 irdaClearRx(void)
{
    s32 intr;

    if (g_Irda.openCount == 0)
        return SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR;

    intr = sceKernelCpuSuspendIntr();

    g_Irda.rxReadPos = 0;
    g_Irda.rxWritePos = 0;
    g_Irda.rxCount = 0;
    /* Drain the receive FIFO. */
    while (!(IRDA_FR & IRDA_FR_RXFE))
        (void)IRDA_DR;
    IRDA_RSR_ECR = 0xFFFF;
    sceKernelClearEventFlag(g_Irda.evfId, ~IRDA_EVF_RX);

    sceKernelCpuResumeIntr(intr);
    return SCE_ERROR_OK;
}

/* Subroutine sub_0000061C - Address 0x0000061C */
static s32 irdaWaitTx(void)
{
    u32 bits;
    s32 ret;

    ret = sceKernelWaitEventFlag(g_Irda.evfId, IRDA_EVF_TX_DONE, SCE_KERNEL_EW_AND | SCE_KERNEL_EW_CLEAR_PAT, &bits,
        NULL);
    if (!(ret < 0))
        ret = 0;
    /* Sending is over: drop the power lock taken by irdaWrite(). */
    irdaPowerUnlock();
    return ret;
}

/* Subroutine sub_00000668 - Address 0x00000668 */
static s32 irdaGetTxFree(s32 *count)
{
    s32 intr;

    if (g_Irda.openCount == 0)
        return SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR;

    intr = sceKernelCpuSuspendIntr();
    *count = g_Irda.txBufSize - g_Irda.txCount;
    sceKernelCpuResumeIntr(intr);
    return SCE_ERROR_OK;
}

/* Subroutine sub_000006CC - Address 0x000006CC */
static s32 irdaClearTx(void)
{
    s32 intr;

    if (g_Irda.openCount == 0)
        return SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR;

    intr = sceKernelCpuSuspendIntr();

    g_Irda.txCount = 0;
    g_Irda.txReadPos = 0;
    g_Irda.txWritePos = 0;
    while (IRDA_FR & IRDA_FR_BUSY)
        ;
    sceKernelClearEventFlag(g_Irda.evfId, ~IRDA_EVF_TX_DONE);

    sceKernelCpuResumeIntr(intr);
    irdaPowerUnlock();
    return SCE_ERROR_OK;
}

/* Subroutine sub_00000760 - Address 0x00000760 */
static s32 irdaHwInit(void)
{
    u32 cr;

    if (sceSysregGetTachyonVersion() < 0x500000)
        sceGpioPortClear(1 << IRDA_GPIO_PORT); /* power the port on */

    sceSysregUartIoEnable(IRDA_UART_PORT);
    sceSysregUartClkEnable(IRDA_UART_PORT);

    IRDA_CR = IRDA_CR_RXE | IRDA_CR_TXE; /* UART disabled */
    IRDA_IBRD = IRDA_UART_CLOCK / (g_Irda.baud * 16);
    if (g_Irda.irdaMode)
        IRDA_FBRD = 0;
    else
        IRDA_FBRD = (IRDA_UART_CLOCK * 64 / (g_Irda.baud * 16)) % 64;
    IRDA_ILPR = 13;
    IRDA_LCR_H = 0x70; /* 8 bits, FIFOs enabled */
    IRDA_REG_1C = 0x280;
    IRDA_IFLS = 0;
    IRDA_IMSC = 0x50; /* receive and receive timeout interrupts */
    IRDA_RSR_ECR = 0xFFFF;
    cr = IRDA_CR_RXE | IRDA_CR_TXE | IRDA_CR_SIREN | IRDA_CR_ENABLE;
    if (g_Irda.irdaMode)
        cr = IRDA_CR_RXE | IRDA_CR_TXE | IRDA_CR_SIRLP | IRDA_CR_SIREN | IRDA_CR_ENABLE;
    IRDA_CR = cr;
    return SCE_ERROR_OK;
}

/* Subroutine sub_0000087C - Address 0x0000087C */
static s32 irdaHwExit(void)
{
    sceSysregUartIoDisable(IRDA_UART_PORT);
    sceSysregUartClkEnable(IRDA_UART_PORT); /* sic: the clock is not turned off */
    if (sceSysregGetTachyonVersion() < 0x500000)
        sceGpioPortSet(1 << IRDA_GPIO_PORT); /* power the port off */
    return SCE_ERROR_OK;
}

/* Subroutine sub_000008D0 - Address 0x000008D0 */
static s32 irdaResInit(void)
{
    /* Two blocks of rxBufSize bytes: the receive buffer, then the send buffer, although that one has txBufSize. */
    g_Irda.fplId = sceKernelCreateFpl("SceIrdaDriver", SCE_KERNEL_PRIMARY_KERNEL_PARTITION, 1, g_Irda.rxBufSize, 2,
        NULL);
    if (g_Irda.fplId < 0)
        return SCE_IRDA_ERROR_NO_RESOURCE;
    if (sceKernelTryAllocateFpl(g_Irda.fplId, (void **)&g_Irda.rxBuf) < 0)
        return SCE_IRDA_ERROR_NO_RESOURCE;
    if (sceKernelTryAllocateFpl(g_Irda.fplId, (void **)&g_Irda.txBuf) < 0)
        return SCE_IRDA_ERROR_NO_RESOURCE;

    sceKernelRegisterIntrHandler(IRDA_INTR, 2, irdaIntrHandler, &g_Irda, NULL);
    sceKernelEnableIntr(IRDA_INTR);

    g_Irda.evfId = sceKernelCreateEventFlag("SceIrdaDriver", SCE_KERNEL_EA_MULTI | 1, 0, NULL);
    if (g_Irda.evfId < 0)
        return SCE_IRDA_ERROR_NO_RESOURCE;
    return SCE_ERROR_OK;
}

/* Subroutine sub_000009B8 - Address 0x000009B8 */
static void irdaResExit(void)
{
    sceKernelDisableIntr(IRDA_INTR);
    sceKernelReleaseIntrHandler(IRDA_INTR);

    if (g_Irda.alarmId > 0) {
        sceKernelCancelAlarm(g_Irda.alarmId);
        g_Irda.alarmId = 0;
    }
    if (g_Irda.evfId > 0) {
        sceKernelDeleteEventFlag(g_Irda.evfId);
        g_Irda.evfId = 0;
    }
    if (g_Irda.fplId > 0) {
        sceKernelDeleteFpl(g_Irda.fplId);
        g_Irda.fplId = 0;
    }
}

/* Subroutine sub_00000A34 - Address 0x00000A34 */
static s32 irdaStartTx(IrdaCtx *ctx)
{
    if (ctx->alarmId == 0) {
        irdaTxOn();
        ctx->alarmId = sceKernelSetAlarm(100, irdaAlarmHandler, ctx);
        if (ctx->alarmId < 0)
            ctx->alarmId = 0;
    }
    return SCE_ERROR_OK;
}

/* Subroutine sub_00000A8C - Address 0x00000A8C */
static void irdaPowerLock(void)
{
    if (g_Irda.powerLocked == 0) {
        sceKernelPowerLock(0);
        g_Irda.powerLocked = 1;
    }
}

/* Subroutine sub_00000AD0 - Address 0x00000AD0 */
static void irdaPowerUnlock(void)
{
    if (g_Irda.powerLocked != 0) {
        sceKernelPowerUnlock(0);
        g_Irda.powerLocked = 0;
    }
}

/* Subroutine sub_00000B10 - Address 0x00000B10 */
static void irdaTxOn(void)
{
    volatile u32 cr = IRDA_CR;

    if (!(cr & IRDA_CR_TX_ON)) {
        cr &= ~IRDA_CR_ENABLE;
        IRDA_CR = cr;
        cr |= IRDA_CR_TX_ON | IRDA_CR_ENABLE;
        IRDA_CR = cr;
    }
}

/* Subroutine sub_00000B64 - Address 0x00000B64 */
static void irdaTxOff(void)
{
    volatile u32 cr = IRDA_CR;

    if (cr & IRDA_CR_TX_ON) {
        cr &= ~IRDA_CR_ENABLE;
        IRDA_CR = cr;
        cr &= ~IRDA_CR_TX_ON;
        cr |= IRDA_CR_ENABLE;
        IRDA_CR = cr;
    }
}

/* Subroutine sub_00000BC4 - Address 0x00000BC4 */
static s32 irdaAddDrv(void)
{
    return sceIoAddDrv((SceIoDeviceTable *)&g_IrdaDevice);
}

/* Subroutine sub_00000BE4 - Address 0x00000BE4 */
static s32 irdaDelDrv(void)
{
    sceIoDelDrv(g_IrdaDevice.dt_string);
    return SCE_ERROR_OK;
}

/* Subroutine IoInit - Address 0x00000C0C */
static int irdaIoInit(SceIoDeviceEntry *entry __attribute__((unused)))
{
    if (sceSysregGetTachyonVersion() < 0x500000) {
        g_Irda.oldTachyon = 1;
        sceGpioSetPortMode(IRDA_GPIO_PORT, 0); /* output */
    }
    g_Irda.irdaMode = 1;
    g_Irda.txBufSize = IRDA_DEFAULT_BUF_SIZE;
    g_Irda.rxBufSize = IRDA_DEFAULT_BUF_SIZE;
    sceKernelRegisterSysEventHandler(&g_IrdaSysEv);
    return SCE_ERROR_OK;
}

/* Subroutine IoExit - Address 0x00000C84 */
static int irdaIoExit(SceIoDeviceEntry *entry __attribute__((unused)))
{
    irdaClose();
    sceKernelUnregisterSysEventHandler(&g_IrdaSysEv);
    return SCE_ERROR_OK;
}

/* Subroutine IoOpen - Address 0x00000CB0 */
static int irdaIoOpen(SceIoIob *iob __attribute__((unused)), char *file __attribute__((unused)),
    int flags __attribute__((unused)), SceMode mode __attribute__((unused)))
{
    return irdaOpen();
}

/* Subroutine IoClose - Address 0x00000CCC */
static int irdaIoClose(SceIoIob *iob __attribute__((unused)))
{
    return irdaClose();
}

/* Subroutine IoRead - Address 0x00000CE8 */
static SceSSize irdaIoRead(SceIoIob *iob __attribute__((unused)), void *data, SceSize len)
{
    return irdaRead(data, len);
}

/* Subroutine IoWrite - Address 0x00000D08 */
static SceSSize irdaIoWrite(SceIoIob *iob __attribute__((unused)), const void *data, SceSize len)
{
    return irdaWrite(data, len);
}

/* Subroutine SysEventHandler - Address 0x00000D28 */
static s32 irdaSysEventHandler(s32 eventId, char *eventName __attribute__((unused)), void *param __attribute__((unused)),
    s32 *result __attribute__((unused)))
{
    switch (eventId) {
    case SCE_SYSTEM_SUSPEND_EVENT_PHASE0_12:
        if (g_Irda.openCount != 0)
            irdaHwExit();
        break;
    case SCE_SYSTEM_RESUME_EVENT_PHASE0_12:
        if (g_Irda.openCount != 0)
            irdaHwInit();
        break;
    }
    return SCE_ERROR_OK;
}

/* Subroutine sub_00000D94 - Address 0x00000D94 */
static s32 irdaOpen(void)
{
    s32 intr;
    s32 ret = SCE_ERROR_OK;

    if (g_Irda.openCount > 0)
        return SCE_IRDA_ERROR_ALREADY_OPEN;

    irdaPowerLock();
    if (g_Irda.openCount == 0) {
        g_Irda.baud = IRDA_DEFAULT_BAUD;
        g_Irda.txPeriod = (1000000 / g_Irda.baud) << 7;

        intr = sceKernelCpuSuspendIntr();
        if (g_Irda.busyCallback != NULL && g_Irda.busyCallback() != 0) {
            sceKernelCpuResumeIntr(intr);
            ret = SCE_IRDA_ERROR_BUSY;
        } else {
            g_Irda.opened = 1;
            sceKernelCpuResumeIntr(intr);
            irdaHwInit();
            if (irdaResInit() < 0)
                ret = SCE_IRDA_ERROR_NO_RESOURCE;
        }
        if (ret != SCE_ERROR_OK) {
            if (ret != (s32)SCE_IRDA_ERROR_BUSY) {
                irdaHwExit();
                irdaResExit();
                g_Irda.opened = 0;
            }
            irdaPowerUnlock();
            return ret;
        }
    }
    g_Irda.openCount++;

    irdaPowerUnlock();
    return ret;
}

/* Subroutine sub_00000EC0 - Address 0x00000EC0 */
static s32 irdaClose(void)
{
    irdaPowerLock();
    if (g_Irda.openCount == 0) {
        irdaPowerUnlock();
        return SCE_IRDA_ERROR_NOT_OPEN;
    }
    if (--g_Irda.openCount <= 0) {
        irdaHwExit();
        irdaResExit();
        g_Irda.opened = 0;
        g_Irda.openCount = 0;
    }
    irdaPowerUnlock();
    return SCE_ERROR_OK;
}

/* Subroutine sub_00000F3C - Address 0x00000F3C */
static s32 irdaRead(u8 *data, SceSize len)
{
    s32 intr;
    SceSize n;

    if (g_Irda.openCount == 0)
        return SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR;
    if (data == NULL)
        return SCE_ERROR_KERNEL_INVALID_ARGUMENT;

    intr = sceKernelCpuSuspendIntr();
    for (n = 0; g_Irda.rxCount != 0 && n < len; n++) {
        data[n] = g_Irda.rxBuf[g_Irda.rxReadPos];
        g_Irda.rxReadPos = (g_Irda.rxReadPos + 1) % g_Irda.rxBufSize;
        g_Irda.rxCount--;
    }
    sceKernelClearEventFlag(g_Irda.evfId, ~IRDA_EVF_RX);
    sceKernelCpuResumeIntr(intr);
    return n;
}

/* Subroutine sub_0000104C - Address 0x0000104C */
static s32 irdaWrite(const u8 *data, SceSize len)
{
    s32 intr;
    SceSize n;

    if (g_Irda.openCount == 0)
        return SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR;
    if (data == NULL)
        return SCE_ERROR_KERNEL_INVALID_ARGUMENT;

    /* Released once everything was sent, by irdaWaitTx() / irdaClearTx(). */
    irdaPowerLock();

    intr = sceKernelCpuSuspendIntr();
    sceKernelClearEventFlag(g_Irda.evfId, ~IRDA_EVF_TX_DONE);
    for (n = 0; g_Irda.txCount < g_Irda.txBufSize && n < len; n++) {
        g_Irda.txBuf[g_Irda.txWritePos] = data[n];
        g_Irda.txWritePos = (g_Irda.txWritePos + 1) % g_Irda.txBufSize;
        g_Irda.txCount++;
    }
    irdaStartTx(&g_Irda);
    sceKernelCpuResumeIntr(intr);
    return n;
}

/* Subroutine IntrHandler - Address 0x00001178 */
static s32 irdaIntrHandler(s32 unk __attribute__((unused)), void *arg)
{
    IRDA_ICR = IRDA_MIS;
    irdaRx(arg);
    return -1;
}

/* Subroutine AlarmHandler - Address 0x000011A4 */
static SceUInt irdaAlarmHandler(void *arg)
{
    IrdaCtx *ctx = arg;
    SceUInt next = ctx->txPeriod;

    if (IRDA_FR & IRDA_FR_TXFF)
        return next;

    while (!(IRDA_FR & IRDA_FR_TXFF) && ctx->txCount != 0) {
        IRDA_DR = ctx->txBuf[ctx->txReadPos];
        ctx->txReadPos = (ctx->txReadPos + 1) % ctx->txBufSize;
        ctx->txCount--;
    }
    if (ctx->txCount == 0 && !(IRDA_FR & IRDA_FR_BUSY)) {
        /* Everything was sent: stop the alarm. */
        irdaTxOff();
        sceKernelSetEventFlag(ctx->evfId, IRDA_EVF_TX_DONE);
        ctx->alarmId = 0;
        next = 0;
    }
    return next;
}

/* Subroutine sub_000012A0 - Address 0x000012A0 */
static s32 irdaRx(IrdaCtx *ctx)
{
    s32 got = 0;

    while (!(IRDA_FR & IRDA_FR_RXFE) && ctx->rxCount < ctx->rxBufSize) {
        u32 data = IRDA_DR & 0xFFFF;

        if (data & IRDA_DR_ERROR) {
            /* Drop the byte and clear the error. */
            IRDA_RSR_ECR = IRDA_RSR_ECR;
            continue;
        }
        ctx->rxBuf[ctx->rxWritePos] = data;
        ctx->rxWritePos = (ctx->rxWritePos + 1) % ctx->rxBufSize;
        ctx->rxCount++;
        got = 1;
    }
    if (got)
        sceKernelSetEventFlag(ctx->evfId, IRDA_EVF_RX);
    return SCE_ERROR_OK;
}

/* Subroutine module_start - Address 0x00001390 */
s32 module_start(SceSize argSize __attribute__((unused)), const void *argBlock __attribute__((unused)))
{
    if (irdaAddDrv() < 0)
        return SCE_KERNEL_NO_RESIDENT;
    return SCE_KERNEL_RESIDENT;
}

/* Subroutine module_stop - Address 0x000013B0 */
s32 module_stop(SceSize argSize __attribute__((unused)), const void *argBlock __attribute__((unused)))
{
    irdaDelDrv();
    return SCE_KERNEL_STOP_SUCCESS;
}

/* Subroutine module_reboot_before - Address 0x000013D0 */
s32 module_reboot_before(SceSize argSize __attribute__((unused)), const void *argBlock __attribute__((unused)))
{
    irdaDelDrv();
    return SCE_KERNEL_STOP_SUCCESS;
}
