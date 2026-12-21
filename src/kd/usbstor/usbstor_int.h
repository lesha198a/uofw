/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Internal definitions of sceUSB_Stor_Driver (usbstor.prx). */

#ifndef USBSTOR_INT_H
#define USBSTOR_INT_H

#include <common_imp.h>
#include <usbbus.h>
#include <usbstor.h>

/* Imports without a prototype in usbbus.h. */
s32 sceUsbbdReqRecv(struct UsbdDeviceReq *req);
s32 sceUsbbdClearFIFO(struct UsbEndpoint *endp);
s32 sceUsbbdReqCancelAll(struct UsbEndpoint *endp);
s32 sceUsbbdStall(struct UsbEndpoint *endp);

/* sceUsbbdReqCancelAll() result after which the cancelled event has to be waited for. */
#define SCE_ERROR_USBBD_CANCEL_PENDING  0x80243006

/* Endpoints (indices in g_usbstorEndpoints). */
#define USBSTOR_EP_CONTROL              0
#define USBSTOR_EP_BULK_IN              1
#define USBSTOR_EP_BULK_OUT             2

#define USBSTOR_MAX_HANDLERS            8
#define USBSTOR_MAX_LUNS                8
#define USBSTOR_BUF_SIZE                512 /* size of sendBuf, zeroBuf and inquiryBuf */
#define USBSTOR_TIMEOUT                 1000000

/* Bits of g_usbstor.usbFlags. */
#define USBSTOR_USB_ATTACHED            0x1
#define USBSTOR_USB_RESET               0x2 /* Bulk-Only Mass Storage Reset received */
#define USBSTOR_USB_FUNC28              0x4

/* Bits of g_usbstor.state. */
#define USBSTOR_STATE_TIMEOUT           0x0001
#define USBSTOR_STATE_ABORTED           0x0002
#define USBSTOR_STATE_STALL_IN          0x0004
#define USBSTOR_STATE_STALL_OUT         0x0008
#define USBSTOR_STATE_STARTING          0x1000
#define USBSTOR_STATE_STARTED           0x2000
#define USBSTOR_STATE_BAD_CBW           0x4000

/* Bits of g_usbstor.evFlag. */
#define USBSTOR_EV_ATTACH               0x0001
#define USBSTOR_EV_DETACH               0x0002
#define USBSTOR_EV_FUNC28               0x0004
#define USBSTOR_EV_RESET                0x0008
#define USBSTOR_EV_CSW_SENT             0x0010
#define USBSTOR_EV_CBW_RECEIVED         0x0020
#define USBSTOR_EV_BULK_IN_DONE         0x0100
#define USBSTOR_EV_BULK_OUT_DONE        0x0200
#define USBSTOR_EV_BULK_IN_CANCELLED    0x0400
#define USBSTOR_EV_BULK_OUT_CANCELLED   0x0800
#define USBSTOR_EV_EXIT                 0x1000
#define USBSTOR_EV_EXITED               0x2000

/* Arguments of the handlers' event callback (first argument; the second one is g_usbstor.speed). */
#define USBSTOR_EVENT_ATTACH            1
#define USBSTOR_EVENT_DETACH            2
#define USBSTOR_EVENT_RESET             4

/* Command Block Wrapper (31 bytes), read with unaligned accesses. */
typedef struct {
    u32 signature;          /* 0x00: "USBC" */
    u32 tag;                /* 0x04 */
    u32 dataLength;         /* 0x08 */
    s8 flags;               /* 0x0C: bit 7 = data goes to the host */
    u8 lun;                 /* 0x0D */
    u8 cbLength;            /* 0x0E */
    u8 cb[16];              /* 0x0F */
} __attribute__((packed)) UsbstorCbw;

#define USBSTOR_CBW_SIZE                31
#define USBSTOR_CBW_SIGNATURE           0x43425355
#define USBSTOR_CSW_SIZE                13

/* Sense data of one LUN. */
typedef struct {
    u8 deferred;            /* 0x0: response code 0x71 instead of 0x70 */
    u8 key;                 /* 0x1 */
    u8 asc;                 /* 0x2 */
    u8 ascq;                /* 0x3 */
    u8 info[3];             /* 0x4: copied to bytes 15-17 of the REQUEST SENSE data */
    u8 unk7;                /* 0x7 */
} UsbstorSense;

/* Speed-independent copies of the descriptors handed to the bus driver. */
typedef struct {
    u8 bLength;
    u8 bDescriptorType;
    u16 bcdUSB;
    u8 bDeviceClass;
    u8 bDeviceSubClass;
    u8 bDeviceProtocol;
    u8 bMaxPacketSize0;
    u16 idVendor;
    u16 idProduct;
    u16 bcdDevice;
    u8 iManufacturer;
    u8 iProduct;
    u8 iSerialNumber;
    u8 bNumConfigurations;
    u8 unk18[2];            /* 0x12: padding, but copied with the descriptor */
} UsbstorDeviceDesc; /* size 20 */

typedef struct {
    u8 bLength;
    u8 bDescriptorType;
    u16 wTotalLength;
    u8 bNumInterfaces;
    u8 bConfigurationValue;
    u8 iConfiguration;
    u8 bmAttributes;
    u8 bMaxPower;           /* 0x08 */
    struct UsbInterfaces *interfaces; /* 0x0C */
    u8 *extra;              /* 0x10 */
    s32 extraLength;        /* 0x14 */
} UsbstorConfigDesc; /* size 0x18 */

typedef struct {
    u8 bLength;
    u8 bDescriptorType;
    u8 bEndpointAddress;
    u8 bmAttributes;
    u16 wMaxPacketSize;     /* 0x04 */
    u8 bInterval;           /* 0x06 */
    u8 *extra;              /* 0x08 */
    s32 extraLength;        /* 0x0C */
} UsbstorEndpointDesc; /* size 0x10 */

typedef struct {
    u8 bLength;
    u8 bDescriptorType;
    u8 bInterfaceNumber;
    u8 bAlternateSetting;
    u8 bNumEndpoints;
    u8 bInterfaceClass;
    u8 bInterfaceSubClass;  /* 0x06 */
    u8 bInterfaceProtocol;
    u8 iInterface;          /* 0x08 */
    UsbstorEndpointDesc *endpoints; /* 0x0C */
    u8 *extra;              /* 0x10 */
    s32 extraLength;        /* 0x14 */
} UsbstorInterfaceDesc; /* size 0x18 */

/* What UsbDriver.confp_hi / confp point to. */
typedef struct {
    UsbstorConfigDesc *config;          /* 0x0 */
    struct UsbInterfaces *interfaces;   /* 0x4 */
    UsbstorInterfaceDesc *interface;    /* 0x8 */
    UsbstorEndpointDesc *endpoint;      /* 0xC */
} UsbstorConfiguration;

/* Same layout as struct StringDescriptor, with room for 63 characters. */
typedef struct {
    u8 bLength;
    u8 bDescriptorType;
    u16 bString[63];
} UsbstorStringDesc;

/* The whole state of the driver, cleared by module_start. */
typedef struct {
    u32 subClass;                   /* 0x000 */
    u32 usbFlags;                   /* 0x004 */
    u32 state;                      /* 0x008 */
    s32 speed;                      /* 0x00C: 2 = high speed, else 1 */
    SceUsbstorHandler *handlers[USBSTOR_MAX_HANDLERS]; /* 0x010 */
    s32 numHandlers;                /* 0x030 */
    s32 lastHandler[USBSTOR_MAX_LUNS]; /* 0x034: handler which took the last command, -1 if none */
    u8 lunHandlers[USBSTOR_MAX_LUNS];  /* 0x054: handlers per LUN, without those with attr 0x40 */
    u32 maxLun;                     /* 0x05C */
    u32 maxPacketSize;              /* 0x060 */
    SceUID fpl;                     /* 0x064 */
    SceUID thread;                  /* 0x068 */
    SceUID evFlag;                  /* 0x06C */
    s32 dir;                        /* 0x070: data stage: 1 = from the host, 2 = to the host */
    u32 transferred;                /* 0x074 */
    u32 residue;                    /* 0x078 */
    u8 *ctrlBuf;                    /* 0x07C */
    u8 *sendBuf;                    /* 0x080 */
    u8 *zeroBuf;                    /* 0x084 */
    u8 *inquiryBuf;                 /* 0x088: IdStorage leaf 0x43 */
    struct UsbdDeviceReq ctrlReq;   /* 0x08C */
    struct UsbdDeviceReq bulkInReq; /* 0x0B4 */
    struct UsbdDeviceReq bulkOutReq;/* 0x0DC */
    struct UsbdDeviceReq cbwReq;    /* 0x104 */
    struct UsbdDeviceReq cswReq;    /* 0x12C */
    UsbstorCbw *cbw;                /* 0x154 */
    u8 *csw;                        /* 0x158 */
    UsbstorSense sense[USBSTOR_MAX_LUNS]; /* 0x15C */
} Usbstor; /* size 0x19C */

#endif /* USBSTOR_INT_H */
