/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * Only for MATCHING=1 (see MATCHING_CFLAGS in the Makefile): GCC 3.3.6 may load the register number of the inline
 * functions of cop0.h into a register ("mfc0 $7,$$6"); macros keep it a constant.
 */
#include "common_imp.h"

#define pspCop0StateGet(reg)      ({ int _r; asm volatile("mfc0 %0, $%1" : "=r" (_r) : "i" (reg)); _r; })
#define pspCop0StateSet(reg, val) asm volatile("mtc0 %0, $%1" : : "r" (val), "i" (reg))
