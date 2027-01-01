/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/** @defgroup DNASLib DNAS library (libdnas)
 *  Runs the DNAS authentication over SSL in its own thread.
 * @{
 */

#ifndef LIBDNAS_USER_H
#define LIBDNAS_USER_H

#include "common_header.h"
#include "dnas_error.h"

/* Bits set in the event flag of sceDNASGetEventFlag() */
#define SCE_DNAS_EVENT_ERROR                0x01
#define SCE_DNAS_EVENT_STOPPED              0x02
#define SCE_DNAS_EVENT_STARTED              0x04
#define SCE_DNAS_EVENT_CONNECT_SENT         0x08
#define SCE_DNAS_EVENT_CHALLENGE_DONE       0x10
#define SCE_DNAS_EVENT_RESPONSE_SENT        0x20
#define SCE_DNAS_EVENT_DONE                 0x40
#define SCE_DNAS_EVENT_REDIRECT             0x80

s32 sceDNASInit(s32 type, s32 priority);
void sceDNASTerm(void);
s32 sceDNASNetStart(void);
s32 sceDNASInternalStart(s32 region);
s32 sceDNASStop(void);
s32 sceDNASGetEventFlag(SceUID *evfId);
s32 sceDNASGetState(s32 *state, s32 *result);
s32 sceDNASGetProductCode(u16 *productCode);

#endif // LIBDNAS_USER_H

/** @} */
