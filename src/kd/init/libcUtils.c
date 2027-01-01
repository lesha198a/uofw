/* Copyright (C) 2011, 2012, 2013 The uOFW team
   See the file COPYING for copying permission.
*/

#include <common_imp.h>

#include "libcUtils.h"

/* Subroutine strcpy256 - Address 0x00000028 */
void strcpy256(char *dest, char *src)
{
    s32 i;
    for (i = 254; i >= 0; i--) {
        char c = (i == 0) ? '\0' : *src;
        src++;
        *dest = c;
        if (c == '\0')
            break;
        dest++;
    }
}

/* Subroutine wcscpy256 - Address 0x00000054 */
void wcscpy256(short *dest, short *src) 
{
    s32 i;
    for (i = 254; i >= 0; i--) {
        short c = (i == 0) ? '\0' : *src;
        src++;
        *dest = c;
        if (c == '\0')
            break;
        dest++;
    }
}
