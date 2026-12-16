/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef IRDA_H
#define IRDA_H

#include "common_header.h"

/*
 * sceIrDA_Driver (irda.prx): the "irda0:" device, a byte stream over the infrared port (UART 5 of the Tachyon, an
 * ARM PL011-like UART with its IrDA SIR encoder). Open it with sceIoOpen("irda0:", ...), read/write raw bytes, and
 * control it with the commands below.
 */

/* sceIoIoctl() commands on an open irda0: file. */
#define SCE_IRDA_IOCTL_SET_BAUD         0x05010001 /* in: s32 baud rate (9600, 14400, 19200, 38400, 57600, 115200) */
#define SCE_IRDA_IOCTL_GET_RX_COUNT     0x05020002 /* out: s32 number of received bytes waiting to be read */
#define SCE_IRDA_IOCTL_WAIT_RX          0x05001003 /* wait until there are received bytes */
#define SCE_IRDA_IOCTL_CLEAR_RX         0x05000004 /* drop received bytes */
#define SCE_IRDA_IOCTL_GET_TX_FREE      0x05020005 /* out: s32 free room in the send buffer */
#define SCE_IRDA_IOCTL_WAIT_TX          0x05001006 /* wait until every byte written has been sent */
#define SCE_IRDA_IOCTL_CLEAR_TX         0x05000007 /* drop bytes not yet sent */
#define SCE_IRDA_IOCTL_CLEAR_RX_2       0x05000008 /* same as SCE_IRDA_IOCTL_CLEAR_RX */
#define SCE_IRDA_IOCTL_NOP              0x05000009 /* does nothing */

/* sceIoDevctl("irda0:", ...) commands. The setters fail while the device is open. */
#define SCE_IRDA_DEVCTL_SET_IRDA_MODE   0x05110001 /* in: s32, nonzero (default): SIR low-power mode */
#define SCE_IRDA_DEVCTL_GET_IRDA_MODE   0x05120002 /* out: s32 */
#define SCE_IRDA_DEVCTL_SET_TX_BUF_SIZE 0x05110003 /* in: s32 send buffer size (default 1024) */
#define SCE_IRDA_DEVCTL_GET_TX_BUF_SIZE 0x05120004 /* out: s32 */
#define SCE_IRDA_DEVCTL_SET_RX_BUF_SIZE 0x05110005 /* in: s32 receive buffer size (default 1024) */
#define SCE_IRDA_DEVCTL_GET_RX_BUF_SIZE 0x05120006 /* out: s32 */

/* Error codes. */
#define SCE_IRDA_ERROR_INVALID_BAUD     0x802A0002 /* unsupported baud rate */
#define SCE_IRDA_ERROR_NOT_OPEN         0x802A0003 /* closed while not open */
#define SCE_IRDA_ERROR_ALREADY_OPEN     0x802A0004 /* opened twice */
#define SCE_IRDA_ERROR_NO_RESOURCE      0x802A0006 /* buffers, event flag could not be created */
#define SCE_IRDA_ERROR_BUSY             0x802A0007 /* device open (devctl setters), or the port is in use */

#endif /* IRDA_H */
