/* Copyright (C) 2011, 2012 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef LOWIO_DDR_H
#define LOWIO_DDR_H

#include "common_header.h"

int sceDdrFlush(int);

int sceDdrGetPowerDownCounter(void);
int sceDdrSetPowerDownCounter(s32 counter);

/* power passes the DDR strength as the only argument, but the function ignores it and uses $a1 instead. */
s32 sceDdr_driver_0BAAE4C5(s32 strength);

s32 sceDdrChangePllClock(u32 pllOutSelect);

s32 sceDdr_driver_95B9A692(void);

#endif /* LOWIO_DDR_H */
