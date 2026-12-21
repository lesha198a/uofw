/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef USBSTOR_H
#define USBSTOR_H

#include "common_header.h"

/*
 * sceUSB_Stor_Driver (usbstor.prx): the USB mass storage class driver. Other kernel modules can register handlers
 * for SCSI commands the driver does not know itself (vendor commands, see usbstorboot.prx), and move data of such a
 * command with sceUsbstorSendData() / sceUsbstorRecvData().
 */

/* Error codes. */
#define SCE_ERROR_USBSTOR_ALREADY_REGISTERED    0x80243102 /* the handler is already registered */
#define SCE_ERROR_USBSTOR_INVALID_ARGUMENT      0x80243103 /* NULL handler, no command function or bad attributes */
#define SCE_ERROR_USBSTOR_TOO_MANY_HANDLERS     0x80243104 /* 8 handlers are registered already */
#define SCE_ERROR_USBSTOR_NOT_REGISTERED        0x80243105 /* the handler is not registered */
#define SCE_ERROR_USBSTOR_BUSY                  0x80243106 /* the driver is in a state where handlers can't change */
#define SCE_ERROR_USBSTOR_NO_MEMORY             0x8024310A /* returned by usbstorboot when it can't get its buffers */
#define SCE_ERROR_USBSTOR_FAILED                0x80243101 /* invalid command wrapper, or the driver can't start */
#define SCE_ERROR_USBSTOR_INVALID_DIRECTION     0x80243107 /* the data of the command goes the other way */
#define SCE_ERROR_USBSTOR_TIMEOUT               0x80243108 /* a transfer timed out */
#define SCE_ERROR_USBSTOR_ABORTED               0x80243109 /* a transfer was aborted */
#define SCE_ERROR_USBSTOR_UNSUPPORTED_REQUEST   0x8024310B /* unknown control request */
#define SCE_ERROR_USBSTOR_INVALID_STATE         0x8024310C /* the subclass can only be set while starting */

/* Returned by a command handler for a command it does not handle: the driver then asks the next handler. */
#define SCE_USBSTOR_CMD_NOT_HANDLED             (-3)

/*
 * Command handler, registered with sceUsbstor_internal_489E6BF1(). The driver keeps a pointer to it, so it must stay
 * valid until sceUsbstor_internal_2CAFEFF1() removed it.
 */
typedef struct SceUsbstorHandler {
    u8 attr;        /* bits 0-2 and 6 only (0x40 in usbstorboot); other bits make the registration fail */
    u8 unk1;
    u8 unk2;        /* set to 0x40 or 0x80 by usbstorboot when a command fails on an internal error */
    u8 priority;    /* handlers are kept sorted by ascending priority; 0xFF puts it last */
    /*
     * Called for each command block (cdb) received; sense points to the sense data the driver returns on failure
     * (byte 1: sense key, 2: additional sense code, 3: its qualifier). Returns 0 on success, < 0 on failure or
     * SCE_USBSTOR_CMD_NOT_HANDLED.
     */
    s32 (*command)(void *unk, u8 *cdb, s8 *sense);
    s32 (*event)(u32 event);    /* usbstorboot cancels what it was doing on events 1 (and 4) */
    s32 (*start)(void);         /* usbstorboot allocates its buffers here */
    s32 (*stop)(void);          /* and frees them here */
} SceUsbstorHandler;

/* Registers a command handler. Returns 0 or a SCE_ERROR_USBSTOR_* error. */
s32 sceUsbstor_internal_489E6BF1(SceUsbstorHandler *handler);
/* Removes a command handler registered with sceUsbstor_internal_489E6BF1(). */
s32 sceUsbstor_internal_2CAFEFF1(SceUsbstorHandler *handler);

/* Sends size bytes of buf to the host as the data of the current command, waiting at most timeout microseconds. */
s32 sceUsbstorSendData(void *buf, SceSize size, u32 timeout);
/* Receives size bytes of data of the current command from the host into buf, waiting at most timeout microseconds. */
s32 sceUsbstorRecvData(void *buf, SceSize size, u32 timeout);

/* Returns the OR of the unk2 bytes of all the registered handlers. */
s32 sceUsbstorGetStatus(void);
/*
 * Copies at most len bytes of a string of the INQUIRY data of a LUN (id 0: 8 bytes, 1: 16, 2: 4, 3: 128 raw bytes)
 * to str. Returns the number of bytes copied or a SCE_ERROR_USBSTOR_* error.
 */
s32 sceUsbstorGetString(u32 lun, s32 id, char *str, SceSize len);
/* Returns the USB interface subclass. */
s32 sceUsbstorGetSubClass(void);
/* Sets the USB interface subclass (0-6). Only allowed from a handler's start function. */
s32 sceUsbstorSetSubClass(u32 subClass);

#endif /* USBSTOR_H */
