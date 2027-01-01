/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceUSB_Stor_Driver (usbstor.prx): the USB mass storage class driver (Bulk-Only Transport). SCSI commands are
 * handled by the handlers registered by other kernel modules.
 */

#include <common_imp.h>

#include <idstorage.h>
#include <interruptman.h>
#include <sysmem_sysclib.h>
#include <sysmem_utils_kernel.h>
#include <threadman_kernel.h>
#include <usbbus.h>
#include <usbstor.h>

#include "usbstor_int.h"

SCE_MODULE_INFO("sceUSB_Stor_Driver", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_LOAD
    | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 5);
SCE_SDK_VERSION(SDK_VERSION);

/* Class requests handled on the control endpoint: bmRequestType | (bRequest << 8). */
#define USBSTOR_REQUEST_RESET           0xFF21
#define USBSTOR_REQUEST_GET_MAX_LUN     0xFEA1

/* Bits of SceUsbstorHandler.attr; a handler with any other bit set can't be registered. */
#define USBSTOR_ATTR_LUN_MASK           0x07
#define USBSTOR_ATTR_NO_LUN             0x40 /* not counted in lunHandlers and maxLun */

/* Size of the INQUIRY record of one LUN in inquiryBuf (the records start at offset 4). */
#define USBSTOR_INQUIRY_SIZE            0x9C

/* SCSI operation codes the driver treats specially. */
#define USBSTOR_SCSI_REQUEST_SENSE      0x03
#define USBSTOR_SCSI_INQUIRY            0x12

/* The handlers' event callbacks also get the USB speed. */
typedef s32 (*UsbstorEventFunc)(u32 event, s32 speed);

static s32 usbstorRecvControl(s32 arg1, s32 arg2, struct DeviceRequest *req);
static s32 usbstorFunc28(s32 arg1, s32 arg2, s32 arg3);
static s32 usbstorAttach(s32 speed, void *arg2, void *arg3);
static s32 usbstorDetach(s32 arg1, s32 arg2, s32 arg3);
static s32 usbstorStart(s32 args, void *argp);
static s32 usbstorStop(s32 args, void *argp);
static void usbstorEp0Done(struct UsbdDeviceReq *req);
static void usbstorCbwDone(struct UsbdDeviceReq *req);
static void usbstorCswDone(struct UsbdDeviceReq *req);
static void usbstorBulkOutDone(struct UsbdDeviceReq *req);
static void usbstorBulkInDone(struct UsbdDeviceReq *req);
static s32 usbstorThread(SceSize args, void *argp);
static s32 usbstorInitLuns(void);
static s32 usbstorProcessCbw(void);
static s32 usbstorSendSense(s32 lun, u8 *cdb);
static s32 usbstorBulkSend(u32 timeout);
static s32 usbstorBulkRecv(u32 timeout);
static void *usbstorInitDescriptors(s32 speed, UsbstorDeviceDesc *devDesc, UsbstorConfiguration *conf, void *work);
static s32 usbstorCancelBulk(s32 endpoint);

/* 0x0000231C */
static const UsbstorDeviceDesc g_usbstorDeviceDesc = {
    18, 1, 0x200, 0, 0, 0, 0, 0, 0, 0x100, 0, 0, 3, 1, { 0, 0 }
};
/* 0x00002330 */
static const UsbstorConfigDesc g_usbstorConfigDesc = {
    9, 2, 0x20, 1, 1, 0, 0xC0, 1, NULL, NULL, 0
};
/* 0x00002348 */
static const struct UsbInterfaces g_usbstorInterfacesDesc = {
    { NULL, NULL }, 1
};
/* 0x00002354: the second entry is empty */
static const UsbstorInterfaceDesc g_usbstorInterfaceDesc[2] = {
    { 9, 4, 0, 0, 2, 8, 5, 0x50, 1, NULL, NULL, 0 }
};
/* 0x00002384: the third entry is empty */
static const UsbstorEndpointDesc g_usbstorEndpointDesc[3] = {
    { 7, 5, 0x81, 2, 0, 0, NULL, 0 },
    { 7, 5, 0x02, 2, 0, 0, NULL, 0 }
};

/* 0x000023C0 */
UsbstorStringDesc g_usbstorStringDesc = {
    0x22, 3, { 'U', 'S', 'B', ' ', 'M', 'a', 's', 's', ' ', 'S', 't', 'o', 'r', 'a', 'g', 'e' }
};
/* 0x00002440 */
struct UsbEndpoint g_usbstorEndpoints[3] = {
    { 0, 0, 0 },
    { 1, 0, 0 },
    { 2, 0, 0 }
};
/* 0x00002464 */
struct UsbInterfaces g_usbstorInterfaces = {
    { NULL, NULL }, 1
};
/* 0x00002470 */
struct UsbDriver g_usbstorDriver = {
    "USBStor_Driver",
    3,
    g_usbstorEndpoints,
    (struct UsbInterface *)&g_usbstorInterfaces,
    NULL,
    NULL,
    NULL,
    NULL,
    (struct StringDescriptor *)&g_usbstorStringDesc,
    (void *)usbstorRecvControl, /* the casts are only for s32 (long) against int */
    (void *)usbstorFunc28,
    (void *)usbstorAttach,
    (void *)usbstorDetach,
    0,
    (void *)usbstorStart,
    (void *)usbstorStop,
    NULL
};
/* 0x000024C0 */
Usbstor g_usbstor;

/* Subroutine usbstorRecvControl - Address 0x00000000 */
static s32 usbstorRecvControl(s32 arg1 __attribute__((unused)), s32 arg2, struct DeviceRequest *req)
{
    s32 i;

    if (arg2 < 0)
        return SCE_ERROR_USBSTOR_UNSUPPORTED_REQUEST;

    switch (*(u16 *)req) {
    case USBSTOR_REQUEST_RESET:
        g_usbstor.usbFlags |= USBSTOR_USB_RESET;
        for (i = 0; i < g_usbstor.numHandlers; i++) {
            if (g_usbstor.handlers[i]->event != NULL)
                ((UsbstorEventFunc)(void *)g_usbstor.handlers[i]->event)(USBSTOR_EVENT_RESET, g_usbstor.speed);
        }
        sceUsbbdReqCancelAll(&g_usbstorEndpoints[USBSTOR_EP_BULK_IN]);
        sceUsbbdReqCancelAll(&g_usbstorEndpoints[USBSTOR_EP_BULK_OUT]);
        sceUsbbdClearFIFO(&g_usbstorEndpoints[USBSTOR_EP_BULK_IN]);
        sceUsbbdClearFIFO(&g_usbstorEndpoints[USBSTOR_EP_BULK_OUT]);
        sceKernelSetEventFlag(g_usbstor.evFlag, USBSTOR_EV_RESET);
        return 0;

    case USBSTOR_REQUEST_GET_MAX_LUN:
        g_usbstor.ctrlBuf[0] = g_usbstor.maxLun;
        sceKernelDcacheWritebackRange(g_usbstor.ctrlReq.data, 64);
        sceUsbbdReqSend(&g_usbstor.ctrlReq);
        return 0;
    }

    return SCE_ERROR_USBSTOR_UNSUPPORTED_REQUEST;
}

/* Subroutine usbstorAttach - Address 0x00000134 */
static s32 usbstorAttach(s32 speed, void *arg2 __attribute__((unused)), void *arg3 __attribute__((unused)))
{
    s32 i;

    if (speed == 2) {
        g_usbstor.maxPacketSize = 512;
        g_usbstor.speed = 2;
    } else {
        g_usbstor.maxPacketSize = 64;
        g_usbstor.speed = 1;
    }

    for (i = 0; i < g_usbstor.numHandlers; i++) {
        if (g_usbstor.handlers[i]->event != NULL)
            ((UsbstorEventFunc)(void *)g_usbstor.handlers[i]->event)(USBSTOR_EVENT_ATTACH, g_usbstor.speed);
    }
    g_usbstor.usbFlags |= USBSTOR_USB_ATTACHED;
    return sceKernelSetEventFlag(g_usbstor.evFlag, USBSTOR_EV_ATTACH);
}

/* Subroutine sceUsbstorSendData - Address 0x00000210 */
s32 sceUsbstorSendData(void *buf, SceSize size, u32 timeout)
{
    u32 offset;
    u32 rest;
    u32 copy;
    s32 sent;
    s32 ret;

    offset = g_usbstor.transferred;
    rest = g_usbstor.cbw->dataLength - offset;

    if (buf == NULL)
        return SCE_ERROR_USBSTOR_INVALID_ARGUMENT;

    if (size == 0)
        return 0;

    g_usbstor.dir = 2;
    g_usbstor.transferred = offset + size;

    if (g_usbstor.cbw->flags >= 0)
        return SCE_ERROR_USBSTOR_INVALID_DIRECTION;

    if (offset >= g_usbstor.cbw->dataLength)
        return 0;

    if (rest < size)
        size = rest;

    sent = 0;
    if ((size & (g_usbstor.maxPacketSize - 1)) == 0 && g_usbstor.bulkInReq.size == 0) {
        g_usbstor.bulkInReq.data = buf;
        g_usbstor.bulkInReq.size = size;
        sent = usbstorBulkSend(timeout);
    } else {
        g_usbstor.bulkInReq.data = g_usbstor.sendBuf;
        while (size != 0) {
            copy = USBSTOR_BUF_SIZE - g_usbstor.bulkInReq.size;
            if (size < copy)
                copy = size;
            memcpy((u8 *)g_usbstor.bulkInReq.data + g_usbstor.bulkInReq.size, buf, copy);
            buf = (u8 *)buf + copy;
            g_usbstor.bulkInReq.size += copy;
            size -= copy;
            sent += copy;
            if ((u32)g_usbstor.bulkInReq.size < USBSTOR_BUF_SIZE)
                break;
            ret = usbstorBulkSend(timeout);
            if (ret < 0)
                return ret;
        }
    }

    return sent;
}

/* Subroutine sceUsbstorRecvData - Address 0x00000384 */
s32 sceUsbstorRecvData(void *buf, SceSize size, u32 timeout)
{
    u32 offset;
    u32 rest;

    offset = g_usbstor.transferred;
    rest = g_usbstor.cbw->dataLength - offset;

    if (buf == NULL)
        return SCE_ERROR_USBSTOR_INVALID_ARGUMENT;

    if (size == 0)
        return 0;

    g_usbstor.dir = 1;
    g_usbstor.transferred = offset + size;

    if (g_usbstor.cbw->flags < 0)
        return SCE_ERROR_USBSTOR_INVALID_DIRECTION;

    if (offset >= g_usbstor.cbw->dataLength)
        return 0;

    if (rest < size)
        size = rest;

    g_usbstor.bulkOutReq.data = buf;
    g_usbstor.bulkOutReq.size = size;
    return usbstorBulkRecv(timeout);
}

/* Subroutine sceUsbstorRegisterHdlr - Address 0x0000041C */
s32 sceUsbstorRegisterHdlr(SceUsbstorHandler *handler)
{
    s32 i;
    s32 j;
    u32 lun;

    if (g_usbstor.state & USBSTOR_STATE_STARTED)
        return SCE_ERROR_USBSTOR_BUSY;

    if (handler == NULL)
        return SCE_ERROR_USBSTOR_INVALID_ARGUMENT;

    if (handler->command == NULL)
        return SCE_ERROR_USBSTOR_INVALID_ARGUMENT;

    if (handler->attr & ~(USBSTOR_ATTR_LUN_MASK | USBSTOR_ATTR_NO_LUN))
        return SCE_ERROR_USBSTOR_INVALID_ARGUMENT;

    if (g_usbstor.numHandlers >= USBSTOR_MAX_HANDLERS)
        return SCE_ERROR_USBSTOR_TOO_MANY_HANDLERS;

    for (i = 0; i < g_usbstor.numHandlers; i++) {
        if (g_usbstor.handlers[i] == handler)
            return SCE_ERROR_USBSTOR_ALREADY_REGISTERED;
    }

    if (handler->priority == 0xFF) {
        i = g_usbstor.numHandlers;
    } else {
        for (i = 0; i < g_usbstor.numHandlers; i++) {
            if (handler->priority < g_usbstor.handlers[i]->priority)
                break;
        }
        for (j = g_usbstor.numHandlers; j > i; j--)
            g_usbstor.handlers[j] = g_usbstor.handlers[j - 1];
    }

    g_usbstor.handlers[i] = handler;
    g_usbstor.numHandlers++;

    if (!(handler->attr & USBSTOR_ATTR_NO_LUN)) {
        lun = handler->attr & USBSTOR_ATTR_LUN_MASK;
        g_usbstor.maxLun = (g_usbstor.maxLun < lun) ? lun : g_usbstor.maxLun;
        g_usbstor.lunHandlers[lun]++;
    }

    return 0;
}

/* Subroutine sceUsbstorUnregisterHdlr - Address 0x000005B0 */
s32 sceUsbstorUnregisterHdlr(SceUsbstorHandler *handler)
{
    s32 i;
    u32 lun;
    u32 maxLun;

    if (g_usbstor.state & USBSTOR_STATE_STARTED)
        return SCE_ERROR_USBSTOR_BUSY;

    if (handler == NULL)
        return SCE_ERROR_USBSTOR_INVALID_ARGUMENT;

    if (g_usbstor.numHandlers == 0)
        return SCE_ERROR_USBSTOR_INVALID_ARGUMENT;

    for (i = 0; i < g_usbstor.numHandlers; i++) {
        if (g_usbstor.handlers[i] == handler)
            break;
    }

    if (i == g_usbstor.numHandlers)
        return SCE_ERROR_USBSTOR_NOT_REGISTERED;

    for (; i < g_usbstor.numHandlers - 1; i++)
        g_usbstor.handlers[i] = g_usbstor.handlers[i + 1];
    g_usbstor.numHandlers--;

    if (!(handler->attr & USBSTOR_ATTR_NO_LUN)) {
        g_usbstor.lunHandlers[handler->attr & USBSTOR_ATTR_LUN_MASK]--;
        maxLun = 0;
        for (i = 0; i < g_usbstor.numHandlers; i++) {
            lun = g_usbstor.handlers[i]->attr & USBSTOR_ATTR_LUN_MASK;
            maxLun = (maxLun < lun) ? lun : maxLun;
        }
        g_usbstor.maxLun = maxLun;
    }

    return 0;
}

/* Subroutine sceUsbstorGetString - Address 0x000006D0 */
s32 sceUsbstorGetString(u32 lun, s32 id, char *str, SceSize len)
{
    u8 *record;
    s8 *src;
    SceSize size;
    SceSize i;
    s32 isText;
    s8 c;

    if (str == NULL)
        return SCE_ERROR_USBSTOR_INVALID_ARGUMENT;

    if (lun >= USBSTOR_MAX_LUNS || lun * USBSTOR_INQUIRY_SIZE + 4 + USBSTOR_INQUIRY_SIZE > USBSTOR_BUF_SIZE)
        return SCE_ERROR_USBSTOR_INVALID_ARGUMENT;

    record = g_usbstor.inquiryBuf + 4 + lun * USBSTOR_INQUIRY_SIZE;

    switch (id) {
    case 0:
        src = (s8 *)record;
        size = 8;
        isText = 1;
        break;

    case 1:
        src = (s8 *)record + 8;
        size = 16;
        isText = 1;
        break;

    case 2:
        src = (s8 *)record + 0x18;
        size = 4;
        isText = 1;
        break;

    case 3:
        src = (s8 *)record + 0x1C;
        size = 128;
        isText = 0;
        break;

    default:
        return SCE_ERROR_USBSTOR_INVALID_ARGUMENT;
    }

    if (size < len)
        len = size;

    if (isText == 1) {
        for (i = 0; i < len; i++) {
            c = src[i];
            if (c < ' ' || c == 0x7F)
                str[i] = ' ';
            else
                str[i] = c;
        }
    } else {
        memcpy(str, src, len);
    }

    return len;
}

/* Subroutine sceUsbstorGetStatus - Address 0x00000808 */
s32 sceUsbstorGetStatus(void)
{
    s32 oldK1 = pspShiftK1();
    s32 status;
    s32 i;

    status = 0;
    for (i = 0; i < g_usbstor.numHandlers; i++)
        status |= g_usbstor.handlers[i]->unk2;

    pspSetK1(oldK1);
    return status;
}

/* Subroutine usbstorInitLuns - Address 0x00000848 */
static s32 usbstorInitLuns(void)
{
    s32 i;

    for (i = 0; i < USBSTOR_MAX_LUNS; i++) {
        g_usbstor.lastHandler[i] = -1;
        g_usbstor.sense[i].deferred = 0;
        g_usbstor.sense[i].key = 0;
        g_usbstor.sense[i].asc = 0;
        g_usbstor.sense[i].ascq = 0;
        g_usbstor.sense[i].info[0] = 0;
        g_usbstor.sense[i].info[1] = 0;
        g_usbstor.sense[i].info[2] = 0;
        g_usbstor.sense[i].unk7 = 0;
    }

    return 0;
}

/* Subroutine usbstorProcessCbw - Address 0x0000089C */
static s32 usbstorProcessCbw(void)
{
    UsbstorSense *sense;
    u8 *csw;
    u32 stall = 0;
    u32 dataLength;
    u32 lun;
    u32 rest;
    u32 size;
    u32 tag;
    u32 residue;
    u8 opcode;
    s32 result = SCE_USBSTOR_CMD_NOT_HANDLED;
    s32 i;
    SceUsbstorHandler *handler;

    if (g_usbstor.cbwReq.recvsize != USBSTOR_CBW_SIZE || g_usbstor.cbw->signature != USBSTOR_CBW_SIGNATURE) {
        g_usbstor.state |= USBSTOR_STATE_STALL_IN;
        sceUsbbdStall(&g_usbstorEndpoints[USBSTOR_EP_BULK_IN]);
        g_usbstor.state |= USBSTOR_STATE_BAD_CBW;
        return SCE_ERROR_USBSTOR_FAILED;
    }

    dataLength = g_usbstor.cbw->dataLength;
    opcode = g_usbstor.cbw->cb[0];
    lun = g_usbstor.cbw->lun & 0xF;
    if (lun > USBSTOR_MAX_LUNS - 1)
        lun = USBSTOR_MAX_LUNS - 1;

    g_usbstor.bulkInReq.size = 0;
    g_usbstor.transferred = 0;
    g_usbstor.residue = 0;
    g_usbstor.dir = (g_usbstor.cbw->flags < 0) ? 2 : 1;

    sense = &g_usbstor.sense[lun];
    if (g_usbstor.lunHandlers[lun] == 0) {
        sense->key = 5;
        sense->asc = 0x25;
        sense->ascq = 0;
        g_usbstor.lastHandler[lun] = -1;
    }

    if (opcode == USBSTOR_SCSI_REQUEST_SENSE) {
        if (g_usbstor.lastHandler[lun] >= 0) {
            handler = g_usbstor.handlers[g_usbstor.lastHandler[lun]];
            if (handler->unk1 != 0 && handler->command != NULL)
                result = handler->command((void *)lun, g_usbstor.cbw->cb, (s8 *)sense);
        }
        if (result == SCE_USBSTOR_CMD_NOT_HANDLED)
            result = usbstorSendSense(lun, g_usbstor.cbw->cb);
    } else if (g_usbstor.lunHandlers[lun] == 0) {
        if (opcode == USBSTOR_SCSI_INQUIRY) {
            for (i = 0; i < g_usbstor.numHandlers; i++) {
                handler = g_usbstor.handlers[i];
                if (handler->attr == 0 && handler->command != NULL) {
                    result = handler->command((void *)lun, g_usbstor.cbw->cb, (s8 *)sense);
                    if (result != SCE_USBSTOR_CMD_NOT_HANDLED)
                        break;
                }
            }
        } else {
            result = -1;
        }
    } else {
        sense->deferred = 0;
        sense->key = 0;
        sense->asc = 0;
        sense->ascq = 0;
        sense->info[0] = 0;
        sense->info[1] = 0;
        sense->info[2] = 0;
        sense->unk7 = 0;
        for (i = 0; i < g_usbstor.numHandlers; i++) {
            handler = g_usbstor.handlers[i];
            if (handler->command != NULL
                && ((handler->attr & USBSTOR_ATTR_NO_LUN) || (handler->attr & USBSTOR_ATTR_LUN_MASK) == lun)) {
                result = handler->command((void *)lun, g_usbstor.cbw->cb, (s8 *)sense);
                if (result != SCE_USBSTOR_CMD_NOT_HANDLED) {
                    g_usbstor.lastHandler[lun] = i;
                    break;
                }
            }
        }
    }

    if (result == SCE_USBSTOR_CMD_NOT_HANDLED) {
        result = -1;
        sense->key = 5;
        sense->asc = 0x20;
        sense->ascq = 0;
        g_usbstor.lastHandler[lun] = -1;
    }

    /* Move the data the command handler did not. */
    if ((g_usbstor.usbFlags & (USBSTOR_USB_ATTACHED | USBSTOR_USB_FUNC28)) == USBSTOR_USB_ATTACHED
        && !(g_usbstor.state & USBSTOR_STATE_ABORTED)) {
        if (dataLength == 0) {
            if (g_usbstor.transferred != 0)
                result = -2;
        } else if (g_usbstor.cbw->flags & 0x80) {
            if (g_usbstor.dir == 1) {
                result = -2;
            } else if (g_usbstor.transferred > dataLength) {
                result = -2;
            } else if (g_usbstor.state & USBSTOR_STATE_TIMEOUT) {
                result = -2;
            } else if (g_usbstor.transferred != dataLength) {
                if (g_usbstor.transferred < dataLength) {
                    rest = dataLength - g_usbstor.transferred;
                    g_usbstor.residue = rest;
                    memset(g_usbstor.zeroBuf, 0, USBSTOR_BUF_SIZE);
                    while (rest != 0) {
                        size = USBSTOR_BUF_SIZE;
                        if (rest <= USBSTOR_BUF_SIZE)
                            size = rest;
                        rest -= size;
                        if (sceUsbstorSendData(g_usbstor.zeroBuf, size, USBSTOR_TIMEOUT) < 0) {
                            result = -2;
                            break;
                        }
                    }
                }
            }
            if (g_usbstor.bulkInReq.size != 0 && result != -2) {
                if (usbstorBulkSend(USBSTOR_TIMEOUT) < 0)
                    result = -2;
            }
        } else {
            if (g_usbstor.dir == 2) {
                result = -2;
                stall |= USBSTOR_STATE_STALL_OUT;
                g_usbstor.state |= USBSTOR_STATE_STALL_OUT;
            } else if (g_usbstor.state & USBSTOR_STATE_TIMEOUT) {
                stall |= USBSTOR_STATE_STALL_OUT;
                g_usbstor.state |= USBSTOR_STATE_STALL_OUT;
            } else if (g_usbstor.transferred != dataLength) {
                if (g_usbstor.transferred < dataLength) {
                    rest = dataLength - g_usbstor.transferred;
                    g_usbstor.residue = rest;
                    while (rest != 0) {
                        size = USBSTOR_BUF_SIZE;
                        if (rest <= USBSTOR_BUF_SIZE)
                            size = rest;
                        rest -= size;
                        if (sceUsbstorRecvData(g_usbstor.zeroBuf, size, USBSTOR_TIMEOUT) < 0) {
                            stall |= USBSTOR_STATE_STALL_OUT;
                            g_usbstor.state |= USBSTOR_STATE_STALL_OUT;
                            break;
                        }
                    }
                } else if (g_usbstor.transferred > dataLength) {
                    result = -2;
                }
            }
        }
    }

    if ((g_usbstor.usbFlags & (USBSTOR_USB_ATTACHED | USBSTOR_USB_FUNC28)) != USBSTOR_USB_ATTACHED
        || (g_usbstor.state & USBSTOR_STATE_ABORTED)) {
        sense->key = 2;
        sense->asc = 0x54;
        sense->ascq = 0;
        g_usbstor.lastHandler[lun] = -1;
        g_usbstor.state &= ~USBSTOR_STATE_ABORTED;
        return SCE_ERROR_USBSTOR_ABORTED;
    }

    if (g_usbstor.state & USBSTOR_STATE_TIMEOUT) {
        sense->key = 2;
        sense->asc = 0x54;
        sense->ascq = 0;
        g_usbstor.lastHandler[lun] = -1;
        g_usbstor.state &= ~USBSTOR_STATE_TIMEOUT;
    }

    /* Command Status Wrapper: "USBS", tag, residue, status. */
    csw = g_usbstor.csw;
    csw[0] = 'U';
    csw[1] = 'S';
    csw[2] = 'B';
    csw[3] = 'S';

    csw = g_usbstor.csw;
    tag = g_usbstor.cbw->tag;
    csw[4] = tag;
    csw[5] = tag >> 8;
    csw[6] = tag >> 16;
    csw[7] = tag >> 24;

    csw = g_usbstor.csw;
    residue = g_usbstor.residue;
    csw[8] = residue;
    csw[9] = residue >> 8;
    csw[10] = residue >> 16;
    csw[11] = residue >> 24;

    switch (result) {
    case 0:
        g_usbstor.csw[12] = 0;
        break;

    default:
        stall |= USBSTOR_STATE_STALL_IN;
        g_usbstor.csw[12] = 2;
        g_usbstor.state |= USBSTOR_STATE_STALL_IN;
        break;

    case -1:
        g_usbstor.csw[12] = 1;
        break;
    }

    if (stall & USBSTOR_STATE_STALL_IN)
        sceUsbbdStall(&g_usbstorEndpoints[USBSTOR_EP_BULK_IN]);

    if (stall & USBSTOR_STATE_STALL_OUT)
        sceUsbbdStall(&g_usbstorEndpoints[USBSTOR_EP_BULK_OUT]);

    return 0;
}

/* Subroutine usbstorSendSense - Address 0x00000F38 */
static s32 usbstorSendSense(s32 lun, u8 *cdb)
{
    UsbstorSense *sense = &g_usbstor.sense[lun];
    u8 data[18] = { 0 };
    u32 size;

    size = cdb[4];

    data[0] = sense->deferred ? 0x71 : 0x70;
    data[2] = sense->key;
    data[7] = 10;
    data[12] = sense->asc;
    data[13] = sense->ascq;
    data[15] = sense->info[0];
    data[16] = sense->info[1];
    data[17] = sense->info[2];

    if (size > sizeof(data))
        size = sizeof(data);

    if (sceUsbstorSendData(data, size, USBSTOR_TIMEOUT) < 0)
        return -1;

    sense->deferred = 0;
    sense->key = 0;
    sense->asc = 0;
    sense->ascq = 0;
    sense->info[0] = 0;
    sense->info[1] = 0;
    sense->info[2] = 0;
    sense->unk7 = 0;
    return 0;
}

/* Inlined in usbstorStart and sceUsbstorSetSubClass. */
static inline s32 usbstorDoSetSubClass(u32 subClass)
{
    if ((g_usbstor.state & (USBSTOR_STATE_STARTING | USBSTOR_STATE_STARTED)) != USBSTOR_STATE_STARTING)
        return SCE_ERROR_USBSTOR_INVALID_STATE;

    if (subClass > 6)
        return SCE_ERROR_USBSTOR_INVALID_ARGUMENT;

    g_usbstor.subClass = subClass;
    ((UsbstorConfiguration *)g_usbstorDriver.confp_hi)->interface->bInterfaceSubClass = subClass;
    ((UsbstorConfiguration *)g_usbstorDriver.confp)->interface->bInterfaceSubClass = subClass;
    return 0;
}

/* Subroutine usbstorStart - Address 0x00001018 */
static s32 usbstorStart(s32 args __attribute__((unused)), void *argp __attribute__((unused)))
{
    u8 *block;
    s32 i;
    s32 j;

    g_usbstor.usbFlags = 0;
    g_usbstor.state = 0;
    g_usbstor.speed = 1;

    g_usbstor.fpl = sceKernelCreateFpl("SceUsbstor", 1, 0, 2128, 1, NULL);
    if (g_usbstor.fpl < 0)
        return SCE_ERROR_USBSTOR_NO_MEMORY;

    if (sceKernelTryAllocateFpl(g_usbstor.fpl, (void **)&block) < 0) {
        sceKernelDeleteFpl(g_usbstor.fpl);
        return SCE_ERROR_USBSTOR_NO_MEMORY;
    }

    g_usbstorDriver.devp_hi = block;
    g_usbstorDriver.confp_hi = block + sizeof(UsbstorDeviceDesc);
    block += sizeof(UsbstorDeviceDesc) + sizeof(UsbstorConfiguration);
    block = usbstorInitDescriptors(2, g_usbstorDriver.devp_hi, g_usbstorDriver.confp_hi, block);

    g_usbstorDriver.devp = block;
    g_usbstorDriver.confp = block + sizeof(UsbstorDeviceDesc);
    block += sizeof(UsbstorDeviceDesc) + sizeof(UsbstorConfiguration);
    block = usbstorInitDescriptors(1, g_usbstorDriver.devp, g_usbstorDriver.confp, block);

    block = (u8 *)(((u32)block + 63) & ~63);
    g_usbstor.cbw = (UsbstorCbw *)block;
    block += 64;
    g_usbstor.csw = block;
    block += 64;
    g_usbstor.ctrlBuf = block;
    block += 64;
    g_usbstor.sendBuf = block;
    block += USBSTOR_BUF_SIZE;
    g_usbstor.zeroBuf = block;
    block += USBSTOR_BUF_SIZE;
    g_usbstor.inquiryBuf = block;
    block += USBSTOR_BUF_SIZE;
    memset(g_usbstor.inquiryBuf, 0, USBSTOR_BUF_SIZE);

    g_usbstor.evFlag = sceKernelCreateEventFlag("SceUsbstor", 0x201, 0, NULL);
    if (g_usbstor.evFlag < 0)
        goto deleteFpl;

    g_usbstor.thread = sceKernelCreateThread("SceUsbstor", usbstorThread, 40, 0x800, 0x100001, NULL);
    if (g_usbstor.thread < 0)
        goto deleteEventFlag;

    g_usbstor.ctrlReq.endp = &g_usbstorEndpoints[USBSTOR_EP_CONTROL];
    g_usbstor.ctrlReq.data = g_usbstor.ctrlBuf;
    g_usbstor.ctrlReq.size = 1;
    g_usbstor.ctrlReq.unkc = 1;
    g_usbstor.ctrlReq.func = usbstorEp0Done;
    g_usbstor.ctrlReq.recvsize = 0;
    g_usbstor.ctrlReq.retcode = 0;
    g_usbstor.ctrlReq.unk1c = 0;
    g_usbstor.ctrlReq.arg = NULL;

    g_usbstor.bulkInReq.endp = &g_usbstorEndpoints[USBSTOR_EP_BULK_IN];
    g_usbstor.bulkInReq.data = g_usbstor.sendBuf;
    g_usbstor.bulkInReq.size = 0;
    g_usbstor.bulkInReq.unkc = 0;
    g_usbstor.bulkInReq.func = usbstorBulkInDone;
    g_usbstor.bulkInReq.recvsize = 0;
    g_usbstor.bulkInReq.retcode = 0;
    g_usbstor.bulkInReq.unk1c = 0;
    g_usbstor.bulkInReq.arg = NULL;

    g_usbstor.bulkOutReq.endp = &g_usbstorEndpoints[USBSTOR_EP_BULK_OUT];
    g_usbstor.bulkOutReq.data = NULL;
    g_usbstor.bulkOutReq.size = 0;
    g_usbstor.bulkOutReq.unkc = 0;
    g_usbstor.bulkOutReq.func = usbstorBulkOutDone;
    g_usbstor.bulkOutReq.recvsize = 0;
    g_usbstor.bulkOutReq.retcode = 0;
    g_usbstor.bulkOutReq.unk1c = 0;
    g_usbstor.bulkOutReq.arg = NULL;

    g_usbstor.cbwReq.endp = &g_usbstorEndpoints[USBSTOR_EP_BULK_OUT];
    g_usbstor.cbwReq.data = g_usbstor.cbw;
    g_usbstor.cbwReq.size = USBSTOR_CBW_SIZE;
    g_usbstor.cbwReq.unkc = 0;
    g_usbstor.cbwReq.func = usbstorCbwDone;
    g_usbstor.cbwReq.recvsize = 0;
    g_usbstor.cbwReq.retcode = 0;
    g_usbstor.cbwReq.unk1c = 0;
    g_usbstor.cbwReq.arg = NULL;

    g_usbstor.cswReq.endp = &g_usbstorEndpoints[USBSTOR_EP_BULK_IN];
    g_usbstor.cswReq.data = g_usbstor.csw;
    g_usbstor.cswReq.size = USBSTOR_CSW_SIZE;
    g_usbstor.cswReq.unkc = 0;
    g_usbstor.cswReq.func = usbstorCswDone;
    g_usbstor.cswReq.recvsize = 0;
    g_usbstor.cswReq.retcode = 0;
    g_usbstor.cswReq.unk1c = 0;
    g_usbstor.cswReq.arg = NULL;

    if (sceIdStorageIsFormatted())
        sceIdStorageLookup(0x43, 0, g_usbstor.inquiryBuf, USBSTOR_BUF_SIZE);

    g_usbstor.state |= USBSTOR_STATE_STARTING;
    usbstorDoSetSubClass(5);

    for (i = 0; i < g_usbstor.numHandlers; i++) {
        if (g_usbstor.handlers[i]->start != NULL) {
            g_usbstor.handlers[i]->unk2 = 0;
            if (g_usbstor.handlers[i]->start() < 0) {
                for (j = 0; j < i; j++) {
                    if (g_usbstor.handlers[j]->stop != NULL)
                        g_usbstor.handlers[j]->stop();
                }
                goto deleteThread;
            }
        }
    }

    g_usbstor.state |= USBSTOR_STATE_STARTED;
    if (sceKernelStartThread(g_usbstor.thread, 0, NULL) < 0) {
        g_usbstor.state &= ~(USBSTOR_STATE_STARTING | USBSTOR_STATE_STARTED);
        goto deleteThread;
    }

    return 0;

deleteThread:
    sceKernelDeleteThread(g_usbstor.thread);
deleteEventFlag:
    sceKernelDeleteEventFlag(g_usbstor.evFlag);
deleteFpl:
    sceKernelDeleteFpl(g_usbstor.fpl);
    return SCE_ERROR_USBSTOR_FAILED;
}

/* Subroutine usbstorStop - Address 0x00001424 */
static s32 usbstorStop(s32 args __attribute__((unused)), void *argp __attribute__((unused)))
{
    s32 i;

    if (g_usbstor.usbFlags & USBSTOR_USB_ATTACHED)
        return SCE_ERROR_USBSTOR_BUSY;

    sceKernelSetEventFlag(g_usbstor.evFlag, USBSTOR_EV_EXIT);
    sceKernelWaitEventFlag(g_usbstor.evFlag, USBSTOR_EV_EXITED, SCE_KERNEL_EW_CLEAR_PAT, NULL, NULL);

    for (i = g_usbstor.numHandlers - 1; i >= 0; i--) {
        if (g_usbstor.handlers[i]->stop != NULL)
            g_usbstor.handlers[i]->stop();
    }

    sceKernelTerminateDeleteThread(g_usbstor.thread);
    sceKernelDeleteEventFlag(g_usbstor.evFlag);
    sceKernelDeleteFpl(g_usbstor.fpl);
    g_usbstor.state &= ~(USBSTOR_STATE_STARTING | USBSTOR_STATE_STARTED);
    return 0;
}

/* Subroutine sceUsbstorGetSubClass - Address 0x00001504 */
s32 sceUsbstorGetSubClass(void)
{
    return g_usbstor.subClass;
}

/* Subroutine sceUsbstorSetSubClass - Address 0x00001510 */
s32 sceUsbstorSetSubClass(u32 subClass)
{
    return usbstorDoSetSubClass(subClass);
}

/* Subroutine module_start - Address 0x00001570 */
s32 module_start(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    memset(&g_usbstor, 0, sizeof(g_usbstor));
    if (sceUsbbdRegister(&g_usbstorDriver) < 0)
        return 1;
    return 0;
}

/* Subroutine module_stop - Address 0x000015A8 */
s32 module_stop(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    if (sceUsbbdUnregister(&g_usbstorDriver) < 0)
        return 1;
    return 0;
}

/* Subroutine usbstorBulkSend - Address 0x000015CC */
static s32 usbstorBulkSend(u32 timeout)
{
    u32 bits;
    s32 ret;

    if (g_usbstor.bulkInReq.retcode > 0)
        return SCE_ERROR_USBSTOR_ALREADY_REGISTERED;

    if (g_usbstor.usbFlags & USBSTOR_USB_RESET)
        return SCE_ERROR_USBSTOR_ABORTED;

    sceKernelDcacheWritebackRange(g_usbstor.bulkInReq.data, (g_usbstor.bulkInReq.size + 63) & ~63);
    ret = sceUsbbdReqSend(&g_usbstor.bulkInReq);
    if (ret < 0)
        return ret;

    ret = sceKernelWaitEventFlag(g_usbstor.evFlag, USBSTOR_EV_BULK_IN_DONE | USBSTOR_EV_BULK_IN_CANCELLED,
                                 SCE_KERNEL_EW_OR | SCE_KERNEL_EW_CLEAR_PAT, &bits, &timeout);
    g_usbstor.bulkInReq.size = 0;

    if (!(bits & USBSTOR_EV_BULK_IN_CANCELLED) && g_usbstor.bulkInReq.retcode >= 0) {
        if (ret == 0)
            return g_usbstor.bulkInReq.recvsize;

        if (ret == (s32)SCE_ERROR_KERNEL_WAIT_TIMEOUT) {
            usbstorCancelBulk(USBSTOR_EP_BULK_IN);
            g_usbstor.state |= USBSTOR_STATE_TIMEOUT;
            return SCE_ERROR_USBSTOR_TIMEOUT;
        }
    }

    g_usbstor.state |= USBSTOR_STATE_ABORTED;
    return SCE_ERROR_USBSTOR_ABORTED;
}

/* Subroutine usbstorBulkRecv - Address 0x000016D0 */
static s32 usbstorBulkRecv(u32 timeout)
{
    u32 bits;
    s32 ret;

    if (g_usbstor.bulkOutReq.retcode > 0)
        return SCE_ERROR_USBSTOR_ALREADY_REGISTERED;

    if (g_usbstor.usbFlags & USBSTOR_USB_RESET)
        return SCE_ERROR_USBSTOR_ABORTED;

    sceKernelDcacheInvalidateRange(g_usbstor.bulkOutReq.data, (g_usbstor.bulkOutReq.size + 63) & ~63);
    ret = sceUsbbdReqRecv(&g_usbstor.bulkOutReq);
    if (ret < 0)
        return ret;

    ret = sceKernelWaitEventFlag(g_usbstor.evFlag, USBSTOR_EV_BULK_OUT_DONE | USBSTOR_EV_BULK_OUT_CANCELLED,
                                 SCE_KERNEL_EW_OR | SCE_KERNEL_EW_CLEAR_PAT, &bits, &timeout);

    if (!(bits & USBSTOR_EV_BULK_OUT_CANCELLED) && g_usbstor.bulkOutReq.retcode >= 0) {
        if (ret == 0)
            return g_usbstor.bulkOutReq.recvsize;

        if (ret == (s32)SCE_ERROR_KERNEL_WAIT_TIMEOUT) {
            usbstorCancelBulk(USBSTOR_EP_BULK_OUT);
            g_usbstor.state |= USBSTOR_STATE_TIMEOUT;
            return SCE_ERROR_USBSTOR_TIMEOUT;
        }
    }

    g_usbstor.state |= USBSTOR_STATE_ABORTED;
    return SCE_ERROR_USBSTOR_ABORTED;
}

/* Subroutine usbstorDetach - Address 0x000017D0 */
static s32 usbstorDetach(s32 arg1 __attribute__((unused)), s32 arg2 __attribute__((unused)),
                         s32 arg3 __attribute__((unused)))
{
    s32 i;

    for (i = 0; i < g_usbstor.numHandlers; i++) {
        if (g_usbstor.handlers[i]->event != NULL)
            ((UsbstorEventFunc)(void *)g_usbstor.handlers[i]->event)(USBSTOR_EVENT_DETACH, g_usbstor.speed);
    }
    g_usbstor.usbFlags &= ~USBSTOR_USB_ATTACHED;
    return sceKernelSetEventFlag(g_usbstor.evFlag, USBSTOR_EV_DETACH);
}

/* Subroutine usbstorFunc28 - Address 0x00001874 */
static s32 usbstorFunc28(s32 arg1 __attribute__((unused)), s32 arg2 __attribute__((unused)),
                         s32 arg3 __attribute__((unused)))
{
    g_usbstor.usbFlags |= USBSTOR_USB_FUNC28;
    return sceKernelSetEventFlag(g_usbstor.evFlag, USBSTOR_EV_FUNC28);
}

/* Subroutine usbstorEp0Done - Address 0x000018A8 */
static void usbstorEp0Done(struct UsbdDeviceReq *req __attribute__((unused)))
{
}

/* Subroutine usbstorCbwDone - Address 0x000018B0 */
static void usbstorCbwDone(struct UsbdDeviceReq *req)
{
    if (req->retcode < 0) {
        if (req->retcode == -3) {
            sceKernelSetEventFlag(g_usbstor.evFlag, USBSTOR_EV_BULK_OUT_CANCELLED);
            sceKernelClearEventFlag(g_usbstor.evFlag, ~USBSTOR_EV_BULK_OUT_CANCELLED);
        }
    } else {
        sceKernelSetEventFlag(g_usbstor.evFlag, USBSTOR_EV_CBW_RECEIVED);
    }
}

/* Subroutine usbstorCswDone - Address 0x00001914 */
static void usbstorCswDone(struct UsbdDeviceReq *req)
{
    if (req->retcode < 0) {
        if (req->retcode == -3) {
            sceKernelSetEventFlag(g_usbstor.evFlag, USBSTOR_EV_BULK_IN_CANCELLED);
            sceKernelClearEventFlag(g_usbstor.evFlag, ~USBSTOR_EV_BULK_IN_CANCELLED);
        }
    } else {
        sceKernelSetEventFlag(g_usbstor.evFlag, USBSTOR_EV_CSW_SENT);
    }
}

/* Subroutine usbstorBulkOutDone - Address 0x00001978 */
static void usbstorBulkOutDone(struct UsbdDeviceReq *req)
{
    if (req->retcode < 0) {
        if (req->retcode == -3) {
            sceKernelSetEventFlag(g_usbstor.evFlag, USBSTOR_EV_BULK_OUT_CANCELLED);
            sceKernelClearEventFlag(g_usbstor.evFlag, ~USBSTOR_EV_BULK_OUT_CANCELLED);
        }
    } else {
        sceKernelSetEventFlag(g_usbstor.evFlag, USBSTOR_EV_BULK_OUT_DONE);
    }
}

/* Subroutine usbstorBulkInDone - Address 0x000019DC */
static void usbstorBulkInDone(struct UsbdDeviceReq *req)
{
    if (req->retcode < 0) {
        if (req->retcode == -3) {
            sceKernelSetEventFlag(g_usbstor.evFlag, USBSTOR_EV_BULK_IN_CANCELLED);
            sceKernelClearEventFlag(g_usbstor.evFlag, ~USBSTOR_EV_BULK_IN_CANCELLED);
        }
    } else {
        sceKernelSetEventFlag(g_usbstor.evFlag, USBSTOR_EV_BULK_IN_DONE);
    }
}

/* Subroutine usbstorThread - Address 0x00001A40 */
static s32 usbstorThread(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    SceUInt timeout;
    SceUInt *timeoutPtr;
    u32 bits;
    s32 useTimeout;
    s32 phase = 0; /* 1: queue the reception of a CBW, 2: queue the CSW, 0: only wait */
    s32 intr;
    s32 ret;

    for (;;) {
        useTimeout = 0;
        switch (phase) {
        case 0:
            break;

        case 1:
            if (g_usbstor.cbwReq.retcode > 0)
                usbstorCancelBulk(USBSTOR_EP_BULK_OUT);
            sceKernelDcacheInvalidateRange(g_usbstor.cbwReq.data, 64);
            if (sceUsbbdReqRecv(&g_usbstor.cbwReq) < 0)
                useTimeout = 1;
            else
                useTimeout = (g_usbstor.state & USBSTOR_STATE_STALL_OUT) != 0;
            break;

        case 2:
            if (g_usbstor.cswReq.retcode > 0)
                usbstorCancelBulk(USBSTOR_EP_BULK_IN);
            sceKernelDcacheWritebackRange(g_usbstor.cswReq.data, 64);
            if (sceUsbbdReqSend(&g_usbstor.cswReq) < 0) {
                phase = 1;
                continue;
            }
            useTimeout = (g_usbstor.state & USBSTOR_STATE_STALL_IN) != 0;
            break;
        }

        timeoutPtr = useTimeout ? &timeout : NULL;
        timeout = 1000;
        ret = sceKernelWaitEventFlag(g_usbstor.evFlag,
                                     USBSTOR_EV_ATTACH | USBSTOR_EV_DETACH | USBSTOR_EV_FUNC28 | USBSTOR_EV_RESET
                                     | USBSTOR_EV_CSW_SENT | USBSTOR_EV_CBW_RECEIVED | USBSTOR_EV_EXIT,
                                     SCE_KERNEL_EW_OR | SCE_KERNEL_EW_CLEAR_PAT, &bits, timeoutPtr);
        if (ret < 0) {
            if (timeoutPtr != NULL)
                continue;
            break;
        }

        intr = sceKernelCpuSuspendIntr();
        g_usbstor.usbFlags &= ~USBSTOR_USB_RESET;
        sceKernelCpuResumeIntr(intr);

        if (bits & USBSTOR_EV_EXIT)
            break;

        if (bits & USBSTOR_EV_FUNC28) {
            phase = g_usbstor.cbwReq.retcode < 0;
            intr = sceKernelCpuSuspendIntr();
            g_usbstor.usbFlags &= ~USBSTOR_USB_FUNC28;
            sceKernelCpuResumeIntr(intr);
        }

        if (bits & USBSTOR_EV_DETACH) {
            phase = 0;
            g_usbstor.state &= ~(USBSTOR_STATE_STALL_IN | USBSTOR_STATE_STALL_OUT);
        } else if (bits & USBSTOR_EV_ATTACH) {
            usbstorInitLuns();
            phase = 1;
        } else if (bits & USBSTOR_EV_RESET) {
            usbstorCancelBulk(USBSTOR_EP_BULK_IN);
            usbstorCancelBulk(USBSTOR_EP_BULK_OUT);
            usbstorInitLuns();
            phase = 1;
            g_usbstor.state &= ~USBSTOR_STATE_BAD_CBW;
        } else if (bits & USBSTOR_EV_CSW_SENT) {
            phase = 1;
            g_usbstor.state &= ~USBSTOR_STATE_STALL_IN;
        } else if (bits & USBSTOR_EV_CBW_RECEIVED) {
            if (g_usbstor.state & USBSTOR_STATE_BAD_CBW) {
                phase = 1;
                continue;
            }
            g_usbstor.state &= ~(USBSTOR_STATE_TIMEOUT | USBSTOR_STATE_ABORTED | USBSTOR_STATE_STALL_OUT);
            ret = usbstorProcessCbw();
            if (ret == 0)
                phase = 2;
            else if (ret == (s32)SCE_ERROR_USBSTOR_FAILED)
                phase = 1;
            else
                phase = ret != (s32)SCE_ERROR_USBSTOR_ABORTED;
        }
    }

    sceKernelSetEventFlag(g_usbstor.evFlag, USBSTOR_EV_EXITED);
    return 0;
}

/* Subroutine usbstorInitDescriptors - Address 0x00001CB0 */
static void *usbstorInitDescriptors(s32 speed, UsbstorDeviceDesc *devDesc, UsbstorConfiguration *conf, void *work)
{
    u8 *ptr = work;

    conf->config = (UsbstorConfigDesc *)ptr;
    ptr += sizeof(UsbstorConfigDesc);
    conf->interfaces = (struct UsbInterfaces *)ptr;
    ptr += sizeof(struct UsbInterfaces);
    conf->interface = (UsbstorInterfaceDesc *)ptr;
    ptr += sizeof(g_usbstorInterfaceDesc);
    conf->endpoint = (UsbstorEndpointDesc *)ptr;
    ptr += sizeof(g_usbstorEndpointDesc);

    *devDesc = g_usbstorDeviceDesc;
    *conf->config = g_usbstorConfigDesc;
    *conf->interfaces = g_usbstorInterfacesDesc;
    __builtin_memcpy(conf->interface, g_usbstorInterfaceDesc, sizeof(g_usbstorInterfaceDesc));
    __builtin_memcpy(conf->endpoint, g_usbstorEndpointDesc, sizeof(g_usbstorEndpointDesc));

    conf->config->interfaces = conf->interfaces;
    conf->interfaces->infp[0] = (struct InterfaceDescriptor *)conf->interface;
    conf->interface->endpoints = conf->endpoint;

    if (speed == 2)
        conf->endpoint[0].wMaxPacketSize = conf->endpoint[1].wMaxPacketSize = 512;
    else
        conf->endpoint[0].wMaxPacketSize = conf->endpoint[1].wMaxPacketSize = 64;

    devDesc->bMaxPacketSize0 = 64;
    return ptr;
}

/* Subroutine usbstorCancelBulk - Address 0x00001EDC */
static s32 usbstorCancelBulk(s32 endpoint)
{
    SceUInt timeout = USBSTOR_TIMEOUT;
    struct UsbEndpoint *endp;
    u32 bit;

    if (endpoint == USBSTOR_EP_BULK_IN) {
        endp = &g_usbstorEndpoints[USBSTOR_EP_BULK_IN];
        bit = USBSTOR_EV_BULK_IN_CANCELLED;
    } else {
        endp = &g_usbstorEndpoints[USBSTOR_EP_BULK_OUT];
        bit = USBSTOR_EV_BULK_OUT_CANCELLED;
    }

    if (sceUsbbdReqCancelAll(endp) == (s32)SCE_ERROR_USBBD_CANCEL_PENDING) {
        if (sceKernelWaitEventFlag(g_usbstor.evFlag, bit, SCE_KERNEL_EW_CLEAR_PAT, NULL, &timeout) < 0)
            return SCE_ERROR_USBSTOR_TIMEOUT;
    }

    sceUsbbdClearFIFO(endp);
    return 0;
}

/* 0x00002050 sceUsbbdStall is an import stub: nothing to write. */
