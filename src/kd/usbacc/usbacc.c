/* Copyright (C) The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * uofw/src/kd/usbacc/usbacc.c
 *
 * sceUSB_Acc_Driver - USB accessory driver.
 *
 * Registers a USB bus driver for PSP accessories (camera, GPS, microphone,
 * etc.). Handles USB control requests (descriptor replies), manages the
 * accessory info block and the registered accessory types.
 */

#include <common_imp.h>
#include <interruptman.h>
#include <sysmem_utils_kernel.h>
#include <sysmem_user.h>
#include <threadman_kernel.h>
#include <usbbus.h>

SCE_MODULE_INFO("sceUSB_Acc_Driver", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_LOAD
                                              | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 3);
SCE_SDK_VERSION(SDK_VERSION);

// Error codes are derived from -> https://github.com/xerpi/psp-uvc-usb-video-class/blob/master/include/usb.h
#define SCE_ERROR_USB_INVALID_ARGUMENT        0x80243002
#define SCE_ERROR_USB_DRIVER_NOT_FOUND        0x80243005
#define SCE_ERROR_USB_BUS_DRIVER_NOT_STARTED  0x80243007

/* uOFW note: exact SCE name unknown, value verified from disassembly. */
#define SCE_ERROR_USB_BUS_NOT_READY           0x80243701

/* uOFW note: community USB headers call this PSP_USB_ERROR_ALREADY_DONE, value verified from disassembly. */
#define SCE_ERROR_USB_ALREADY_DONE            0x80243001

/* FPL for building USB descriptors at driver start. */
#define USBACC_FPL_SIZE                       368

/* Size of a received USB setup packet. */
#define USBACC_SETUP_SIZE                     8

int sceUsbbdReqRecv(struct UsbdDeviceReq *req);

/* USB device descriptor. */
typedef struct {
    u8 bLength;
    u8 bDescriptorType;
    u16 bcdUSB;
    u8 bDeviceClass;
    u8 bDeviceSubClass;
    u8 bDeviceProtocol;
    u8 bMaxPacketSize;
    u16 idVendor;
    u16 idProduct;
    u16 bcdDevice;
    u8 iManufacturer;
    u8 iProduct;
    u8 iSerialNumber;
    u8 bNumConfigurations;
    u8 pad[2];
} UsbAccDeviceDesc;

/* The descriptors below are followed by the links the USB bus driver needs. */
typedef struct {
    u8 desc[9]; /* 0x00 */
    void *interfaces; /* 0x0C */
    u8 *extra; /* 0x10 */
    s32 extraSize; /* 0x14 */
} UsbAccConfigDesc;

typedef struct {
    void *settings; /* 0x00 */
    void *unk4; /* 0x04 */
    u32 num; /* 0x08 */
} UsbAccInterfaces;

typedef struct {
    u8 desc[9]; /* 0x00 */
    void *endpoints; /* 0x0C */
    u8 *extra; /* 0x10 */
    s32 extraSize; /* 0x14 */
} UsbAccInterfaceDesc;

typedef struct {
    u8 desc[4]; /* 0x00 */
    u16 wMaxPacketSize; /* 0x04 */
    u8 bInterval; /* 0x06 */
    u8 *extra; /* 0x08 */
    s32 extraSize; /* 0x0C */
} UsbAccEndpointDesc;

/* The last entry of both lists is empty. */
typedef struct {
    UsbAccInterfaceDesc list[2];
} UsbAccInterfaceList;

typedef struct {
    UsbAccEndpointDesc list[2];
} UsbAccEndpointList;

/* One configuration (struct UsbDriver.confp). */
typedef struct {
    UsbAccConfigDesc *config;
    UsbAccInterfaces *interfaces;
    UsbAccInterfaceList *settings;
    UsbAccEndpointList *endpoints;
} UsbAccConf;

/* Templates of the descriptors; setupDescriptors() fills in the rest. */
static const UsbAccDeviceDesc g_devDescTemplate = {
    .bLength = 18,
    .bDescriptorType = 1,
    .bcdUSB = 0x200,
    .bcdDevice = 0x100,
    .bNumConfigurations = 1
};

static const UsbAccConfigDesc g_cfgDescTemplate = {
    .desc = { 0x09, 0x02, 0x19, 0x00, 0x01, 0x01, 0x00, 0xC0, 0x00 }
};

static const UsbAccInterfaces g_ifDescTemplate = {
    .num = 1
};

static const UsbAccInterfaceList g_ifDescTemplate2 = {
    { { .desc = { 0x09, 0x04, 0x00, 0x00, 0x01, 0xFF, 0x00, 0x00, 0x01 } } }
};

static const UsbAccEndpointList g_epDescTemplate = {
    { { .desc = { 0x07, 0x05, 0x81, 0x03 } } }
};

/* Control-request match table: {bmRequestType, bRequest} pairs (from 6.60 kd/usbacc.prx .rodata). */
typedef struct {
    u8 type;
    u8 req;
    u8 unk2[6];
} UsbAccReqEntry;

static const UsbAccReqEntry g_reqTable[2] = {
    { 0xC1, 0x01, { 0, 0, 0, 0, 0, 0 } },
    { 0x41, 0x01, { 0, 0, 0, 0, 0, 0 } }
};

/* USB string descriptor for the accessory (kept in .data like the original). */
static struct StringDescriptor g_strDesc = {
    0x1C, 0x03,
    { 'U', 'S', 'B', ' ', 'A', 'c', 'c', 'e', 's', 's', 'o', 'r', 'y' }
};

// Globals
static struct UsbEndpoint g_endpoints[2] = {
    { 0, 0, 0 },
    { 1, 0, 0 }
};

/* Interface list (kept in .data like the original, whose image carries
   infp[0] = NULL, infp[1] = NULL, num = 1; no code in this module ever
   touches it, so the file values are the runtime values). */
static struct UsbInterfaces g_interfaces __attribute__((section(".data"))) = {
    .infp = { NULL, NULL },
    .num = 1
};

static int recvCtl(int arg1, int arg2, struct DeviceRequest *req);
static int startFunc(int size, void *args);
static int stopFunc(int size, void *args);
static void attachFunc(int speed, void *arg2, void *arg3);
static void detachFunc(int arg1, int arg2, int arg3);
static void recvComplete(struct UsbdDeviceReq *req);
static void *setupDescriptors(s32 speed, UsbAccDeviceDesc *dev, UsbAccConf *conf, void *block);

struct UsbDriver g_drv = {
    .name = "USBAccBaseDriver",
    .endpoints = 2,
    .endp = g_endpoints,
    .intp = (struct UsbInterface *)&g_interfaces,
    .devp_hi = NULL,
    .confp_hi = NULL,
    .devp = NULL,
    .confp = NULL,
    .str = &g_strDesc,
    .recvctl = recvCtl,
    .func28 = NULL,
    .attach = (void *)attachFunc,
    .detach = (void *)detachFunc,
    .unk34 = 0,
    .start_func = startFunc,
    .stop_func = stopFunc,
    .link = NULL
};

/* The accessory info block: unaligned, as it comes from the receive buffer and goes to a user buffer. */
typedef struct {
    u8 data[8];
} UsbAccInfo;

typedef struct {
    u32 info[2]; // 0x00: last received accessory info
    u8 setup[USBACC_SETUP_SIZE]; // 0x08: last received setup packet
    struct UsbdDeviceReq req; // 0x10: posted async receive request
    void *fplBlock; // 0x38: descriptor scratch block from FPL
    SceUID fplId; // 0x3C: FPL id
    u16 type; // 0x40: registered accessory types
    u8 started; // 0x42: set to 1 when the driver starts, cleared on stop; never read back
    u8 attached; // 0x43
} UsbAccContext;

static UsbAccContext g_usbAcc;

static inline s32 checkAuthStat(void)
{
    if (sceUsbbdAccessoryGetAuthStat() != 0)
        return 0;
    return SCE_ERROR_USB_BUS_NOT_READY;
}

/* pspK1StaBufOk() with a given K1, which also refuses NULL. */
static inline s32 isBufOk(const void *ptr, u32 size, s32 k1)
{
    if (ptr == NULL)
        return 0;
    return (s32)((((u32)ptr + size) | (u32)ptr) & k1) >= 0;
}

// Subroutine sceUsbAccGetAuthStat - Address 0x00000000 - Aliases: sceUsbAcc_79A1C743, sceUsbAcc_driver_79A1C743 -- Done
// Exported in sceUsbAcc_internal, sceUsbAcc and sceUsbAcc_driver
/*
 * Returns the USB accessory auth status.
 *
 * Returns 0 on success.
 */
s32 sceUsbAccGetAuthStat(void)
{
    s32 ret;
    s32 intr = sceKernelCpuSuspendIntr();

    if (g_usbAcc.attached == 0)
        ret = SCE_ERROR_USB_BUS_DRIVER_NOT_STARTED;
    else
        ret = checkAuthStat();
    sceKernelCpuResumeIntr(intr);
    return ret;
}

// Subroutine sceUsbAccGetInfo - Address 0x00000068 - Aliases: sceUsbAcc_0CD7D4AA, sceUsbAcc_driver_0CD7D4AA -- Done
// Exported in sceUsbAcc_internal, sceUsbAcc and sceUsbAcc_driver
/*
 * Copies the 8-byte accessory info into arg when the caller address is valid.
 *
 * Returns 0 on success.
 */
s32 sceUsbAccGetInfo(u64 *arg)
{
    s32 ret = 0;
    s32 intr = sceKernelCpuSuspendIntr();

    if (g_usbAcc.attached == 0) {
        sceKernelCpuResumeIntr(intr);
        return SCE_ERROR_USB_BUS_DRIVER_NOT_STARTED;
    } else if (sceUsbbdAccessoryGetAuthStat() == 0) {
        sceKernelCpuResumeIntr(intr);
        return SCE_ERROR_USB_BUS_NOT_READY;
    } else {
        /* K1 is not changed, the original only writes it back. */
        s32 oldK1 = pspGetK1();
        s32 k1 = oldK1 << 11;

        if (!isBufOk(arg, sizeof(UsbAccInfo), k1))
            ret = SCE_ERROR_USB_INVALID_ARGUMENT;
        else
            *(UsbAccInfo *)arg = *(UsbAccInfo *)g_usbAcc.info;
        pspSetK1(oldK1);
        sceKernelCpuResumeIntr(intr);
        return ret;
    }
}

// Subroutine sceUsbAccIntrInReq - Address 0x00000154 - Alias: sceUsbAcc_internal_2A100C1F -- Done
// Exported in sceUsbAcc_internal
/*
 * Sends an accessory device request after validating and fixing up its size.
 *
 * The original queues the request on g_endpoints[1] (the second registered
 * endpoint, loaded from 0x0CAC in the 6.60 binary), not the first one.
 *
 * Returns 0 on success.
 */
s32 sceUsbAccIntrInReq(struct UsbdDeviceReq *req)
{
    u8 *data;

    if (g_usbAcc.attached == 0)
        return SCE_ERROR_USB_BUS_DRIVER_NOT_STARTED;
    data = req->data;
    if (data[3] > 0x3C)
        return SCE_ERROR_USB_INVALID_ARGUMENT;
    sceKernelDcacheWritebackRange(data, req->size);
    req->endp = &g_endpoints[1];
    req->size = data[3] + 4;
    return sceUsbbdReqSend(req);
}

// Subroutine recvCtl - Address 0x000001DC
/*
 * Handles a received USB control request (bmRequestType/bRequest dispatch,
 * descriptor replies, re-arming the receive).
 *
 * Returns 0 on success, -1 when the request is not handled.
 */
static int recvCtl(int arg1 __attribute__((unused)), int arg2, struct DeviceRequest *req)
{
    struct UsbdDeviceReq *devReq = &g_usbAcc.req;
    s32 i;

    *(UsbAccInfo *)g_usbAcc.setup = *(UsbAccInfo *)req;
    if (arg2 < 0)
        return -1;
    for (i = 0; i < 2; i++) {
        if (req->bmRequestType == g_reqTable[i].type && req->bRequest == g_reqTable[i].req)
            break;
    }
    if (i == 2)
        return -1;

    if ((s8)req->bmRequestType < 0) {
        /* IN request: reply with the request byte, or with 0 when the accessory
           type the host selected is fully registered. */
        u8 request = req->bRequest;

        if (request != 1)
            return -1;
        if (sceUsbbdAccessoryGetHostPowerStat() != 0
            && g_usbAcc.type == (g_usbAcc.type & ((u16 *)req)[1])) { /* wValue */
            *(u8 *)devReq->data = 0;
            sceUsbbdAccessoryAuthenticated();
        } else {
            *(u8 *)devReq->data = request;
        }
        devReq->size = 1;
        sceKernelDcacheWritebackRange(devReq->data, 1);
        sceUsbbdReqSend(devReq);
    } else {
        /* OUT request: only bRequest 1 re-arms the receive. The check can
           never fail here (both table entries carry bRequest 1 and the
           request already matched one of them), but the original has it. */
        if (req->bRequest != 1)
            return -1;
        sceKernelDcacheInvalidateRange(devReq->data, 64);
        devReq->size = 64;
        sceUsbbdReqRecv(devReq);
    }
    return 0;
}

// Subroutine startFunc - Address 0x00000340
/*
 * Starts the accessory driver: allocates the descriptor scratch block,
 * builds the descriptors and posts the initial receive request.
 *
 * Returns 0 on success, -1 on failure.
 */
static int startFunc(int size __attribute__((unused)), void *args __attribute__((unused)))
{
    struct UsbdDeviceReq *req;
    void *block = NULL;
    s32 ret;
    s32 i;

    /* The attribute value 256 has no named constant in any known PSP SDK or
       uOFW header; it is taken verbatim from the 6.60 disassembly. */
    g_usbAcc.fplId = sceKernelCreateFpl("SceUsbAcc", SCE_KERNEL_PRIMARY_KERNEL_PARTITION, 256,
                                        USBACC_FPL_SIZE, 1, NULL);
    if (g_usbAcc.fplId >= 0) {
        if (sceKernelTryAllocateFpl(g_usbAcc.fplId, &block) >= 0) {
            g_usbAcc.fplBlock = block;

            /* The 368-byte block holds the 64-byte receive buffer at its start
               (g_usbAcc.req.data), then two 152-byte descriptor builds: device
               descriptor (20), UsbAccConf (16) and the descriptors made by
               setupDescriptors(). The first build (speed 2) is the high-speed
               set, the second (speed 1) the full-speed set. */
            g_drv.devp_hi = block + 64;
            g_drv.confp_hi = block + 84;
            block += 100;
            block = setupDescriptors(2, g_drv.devp_hi, g_drv.confp_hi, block);
            g_drv.devp = block;
            g_drv.confp = block + 20;
            block += 36;
            block = setupDescriptors(1, g_drv.devp, g_drv.confp, block);

            g_usbAcc.info[0] = 0;
            g_usbAcc.attached = 0;
            g_usbAcc.info[1] = 0;
            for (i = 0; i < 2; i++)
                g_endpoints[i].transferred = 0;

            req = &g_usbAcc.req;
            req->endp = &g_endpoints[0];
            req->data = g_usbAcc.fplBlock;
            req->size = 64;
            req->unkc = 1;
            req->func = recvComplete;
            req->unk1c = 0;
            req->arg = NULL;
            req->recvsize = 0;
            req->retcode = 0;
            sceUsbbdAccessoryUseHostPower();
            g_usbAcc.started = 1;
            ret = 0;
        } else {
            sceKernelDeleteFpl(g_usbAcc.fplId);
            ret = -1;
        }
    } else {
        ret = -1;
    }
    return ret;
}

// Subroutine sceUsbAccRegisterType - Address 0x000004AC -- Done
// Exported in sceUsbAcc_internal
/*
 * Registers an accessory type bit.
 *
 * Returns 0 on success.
 */
s32 sceUsbAccRegisterType(u32 type)
{
    if ((g_usbAcc.type & type) != 0)
        return SCE_ERROR_USB_ALREADY_DONE;
    g_usbAcc.type |= type;
    return 0;
}

// Subroutine sceUsbAccUnregisterType - Address 0x000004E0 -- Done
// Exported in sceUsbAcc_internal
/*
 * Unregisters an accessory type bit.
 *
 * Returns 0 on success.
 */
s32 sceUsbAccUnregisterType(u32 type)
{
    if ((g_usbAcc.type & type) == 0)
        return SCE_ERROR_USB_DRIVER_NOT_FOUND;
    g_usbAcc.type &= ~type;
    return 0;
}

// Subroutine module_start - Address 0x00000518 -- Done
/*
 * Registers the accessory USB driver with the USB bus driver.
 *
 * Returns 0 on success.
 */
s32 module_start(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    if (sceUsbbdRegister(&g_drv) < 0)
        return 1;
    g_usbAcc.started = 0;
    g_usbAcc.type = 0;
    return 0;
}

// Subroutine module_stop - Address 0x00000558 -- Done
/*
 * Unregisters the accessory USB driver from the USB bus driver.
 *
 * Returns 0 on success.
 */
s32 module_stop(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    if (sceUsbbdUnregister(&g_drv) < 0)
        return 1;
    return 0;
}

// Subroutine stopFunc - Address 0x0000057C
/*
 * Stops the accessory driver: releases the descriptor scratch block.
 *
 * Like the original, this does not clear g_drv.devp/confp (or the hi
 * variants); they are left pointing into the freed block until the next
 * start.
 *
 * Returns 0 on success.
 */
static int stopFunc(int size __attribute__((unused)), void *args __attribute__((unused)))
{
    sceUsbbdAccessoryUnuseHostPower();
    sceKernelDeleteFpl(g_usbAcc.fplId);
    g_usbAcc.started = 0;

    return 0;
}

// Subroutine recvComplete - Address 0x000005B4
/*
 * Completion callback for the posted receive request: stores newly
 * received accessory info.
 */
static void recvComplete(struct UsbdDeviceReq *req)
{
    /* Only an OUT request with bRequest 1 carries a new accessory info block. */
    if (req->retcode == 0 && (s8)g_usbAcc.setup[0] >= 0 && g_usbAcc.setup[1] == 1)
        *(UsbAccInfo *)g_usbAcc.info = *(UsbAccInfo *)req->data;
}

// Subroutine attachFunc - Address 0x0000060C
/*
 * Marks the driver as attached.
 *
 * It returns no value (the original leaves the previous state in $v0).
 */
static void attachFunc(int speed __attribute__((unused)), void *arg2 __attribute__((unused)),
                      void *arg3 __attribute__((unused)))
{
    if (g_usbAcc.attached == 0)
        g_usbAcc.attached = 1;
}

// Subroutine detachFunc - Address 0x0000062C
/*
 * Marks the driver as detached and clears the runtime state.
 *
 * The original returns early, without touching anything, when the driver
 * was never attached.
 *
 * It returns no value (the original leaves an undefined value in $v0).
 */
static void detachFunc(int arg1 __attribute__((unused)), int arg2 __attribute__((unused)),
                      int arg3 __attribute__((unused)))
{
    s32 i;

    if (g_usbAcc.attached != 0) {
        g_usbAcc.attached = 0;
        g_usbAcc.info[0] = 0;
        g_usbAcc.info[1] = 0;
        for (i = 0; i < 2; i++)
            g_endpoints[i].transferred = 0;
    }
}

// Subroutine setupDescriptors - Address 0x00000670
/*
 * Builds one USB descriptor set in the FPL block.
 *
 * The configuration descriptor (24 bytes), the interfaces (12), the interface descriptors (48) and the endpoint
 * descriptors (32) are placed at block, conf receives their addresses.
 *
 * Returns the end of the used part of the block.
 */
static void *setupDescriptors(s32 speed, UsbAccDeviceDesc *dev, UsbAccConf *conf, void *block)
{
    conf->config = block;
    block += sizeof(UsbAccConfigDesc);
    conf->interfaces = block;
    block += sizeof(UsbAccInterfaces);
    conf->settings = block;
    block += sizeof(UsbAccInterfaceList);
    conf->endpoints = block;
    block += sizeof(UsbAccEndpointList);

    UsbAccConfigDesc *config = conf->config;
    UsbAccInterfaces *interfaces = conf->interfaces;
    UsbAccInterfaceList *settings = conf->settings;
    UsbAccEndpointList *endpoints = conf->endpoints;

    *dev = g_devDescTemplate;
    *config = g_cfgDescTemplate;
    *interfaces = g_ifDescTemplate;
    *settings = g_ifDescTemplate2;
    *endpoints = g_epDescTemplate;

    config->interfaces = interfaces;
    interfaces->settings = settings;
    settings->list[0].endpoints = endpoints;

    /* The packet size is 64 for both speeds, only the interval differs. */
    dev->bMaxPacketSize = 64;
    endpoints->list[0].wMaxPacketSize = 64;
    if (speed == 2)
        endpoints->list[0].bInterval = 7;
    else
        endpoints->list[0].bInterval = 8;
    return block;
}
