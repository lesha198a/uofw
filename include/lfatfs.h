/* Copyright (C) 2011, 2012 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef LFATFS_H
#define LFATFS_H

#include "common_header.h"

int sceLfatfsWaitReady(void);

/* Does nothing (returns 0). lflash_fatfmt passes it the firmware version, 0x06060010. */
s32 sceLFatFs_driver_F1FBA85F(u32 unk);

#endif /* LFATFS_H */
