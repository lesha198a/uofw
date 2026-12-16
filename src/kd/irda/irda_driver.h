/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef IRDA_DRIVER_H
#define IRDA_DRIVER_H

#include <common_header.h>

/* The IrDA device driver (irda_driver.c), linked into irda.prx and sircs.prx. */

/* Add / remove the "irda" device. */
s32 irdaAddDrv(void);
s32 irdaDelDrv(void);

#ifdef IRDA_SIRCS_LOCK
/* Whether the device is open (the port is in use by IrDA). */
s32 irdaIsOpened(void);
/* Set a function called when the device is opened: when it returns nonzero, the open fails (port busy). */
void irdaSetBusyCallback(s32 (*callback)(void));
#endif

#endif /* IRDA_DRIVER_H */
