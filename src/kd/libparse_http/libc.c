/* Copyright (C) 2011 - 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * uOFW/trunk/src/kd/libparse_http/libc.c
 *
 * String functions linked statically into the original module. They are compiled with other flags than the rest.
 */

#include <common_imp.h>

#include "libc.h"

/* Subroutine parseHttpStrlen - Address 0x00000698 */
u32 parseHttpStrlen(const char *s)
{
    u32 len = 0;

    if (s == NULL)
        return 0;
    while (*s++ != '\0')
        len++;
    return len;
}

/* Subroutine parseHttpStrncmp - Address 0x000006CC */
s32 parseHttpStrncmp(const char *s1, const char *s2, s32 n)
{
    if (s1 == NULL || s2 == NULL) {
        if (s1 == s2)
            return 0;
        return (s1 == NULL) ? -1 : 1;
    }
    n--;
    while (n >= 0 && *s1 == *s2++) {
        if (*s1++ == '\0')
            return 0;
        n--;
    }
    return (n < 0) ? 0 : *s1 - *(s2 - 1);
}
