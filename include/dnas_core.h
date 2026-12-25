/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/** @defgroup DNASCore DNAS Core library (libdnas_core)
 *  Client side of the DNAS authentication protocol.
 * @{
 */

#ifndef DNAS_CORE_H
#define DNAS_CORE_H

#include "common_header.h"
#include "dnas_error.h"

s32 sceDNASCoreInit(s32 type, s32 region);
s32 sceDNASCoreTerm(void);
s32 sceDNASCoreGetProductCode(u16 *productCode);
s32 sceDNASCoreCheckGameInfoFlag(void);
s32 sceDNASCoreGetHostname(char *hostname);
s32 sceDNASCoreGetHostnameBase(char *hostname);

/* HTTP proxy CONNECT */
s32 sceDNASCoreMakeProxyRequest(void);
s32 sceDNASCoreGetProxyRequest(u8 *buf, SceSize size);
s32 sceDNASCoreSetProxyResponse(const u8 *data, SceSize size);
s32 sceDNASCoreCheckProxyResponse(void);

/* Authentication exchange */
s32 sceDNASCoreMakeConnect(void);
s32 sceDNASCoreGetConnect(u8 *buf, SceSize size);
s32 sceDNASCoreSetChallenge(const u8 *data, SceSize size);
s32 sceDNASCoreCheckChallenge(char *hostname);
s32 sceDNASCoreMakeResponse(void);
s32 sceDNASCoreGetResponse(u8 *buf, SceSize size);
s32 sceDNASCoreSetResult(const u8 *data, SceSize size);
s32 sceDNASCoreCheckResult(void);

#endif // DNAS_CORE_H

/** @} */
