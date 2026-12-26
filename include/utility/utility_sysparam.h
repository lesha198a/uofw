/* Copyright (C) 2011 - 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/utility/utility_sysparam.h
 *
 * The system parameters of the sceUtility library (only what uOFW modules use so far).
 */

#ifndef UTILITY_SYSPARAM_H
#define UTILITY_SYSPARAM_H

#include <common/types.h>

/* Integer system parameters. */
#define SCE_UTILITY_SYSTEMPARAM_ID_INT_ADHOC_CHANNEL    2 /* 0: automatic, otherwise 1, 6 or 11. */

/**
 * Gets an integer system parameter.
 *
 * @param id One of SCE_UTILITY_SYSTEMPARAM_ID_INT_*.
 * @param value Receives the parameter's value.
 *
 * @return 0 on success, otherwise < 0.
 */
s32 sceUtilityGetSystemParamInt(s32 id, s32 *value);

/* String system parameters. */
#define SCE_UTILITY_SYSTEMPARAM_ID_STRING_NICKNAME      1

/**
 * Gets a string system parameter.
 *
 * @param id One of SCE_UTILITY_SYSTEMPARAM_ID_STRING_*.
 * @param str Receives the string.
 * @param size The size of str.
 *
 * @return 0 on success, otherwise < 0.
 */
s32 sceUtilityGetSystemParamString(s32 id, char *str, SceSize size);

#endif /* UTILITY_SYSPARAM_H */
