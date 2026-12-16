/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef CERT_LOADER_H
#define CERT_LOADER_H

#include "common_header.h"

/*
 * sceCert_Loader (cert_loader.prx) hands out the X.509 CA certificates stored in flash0:/data/cert/CA_LIST.cer.
 * The certificates are grouped in types 1..10 (type 0 means "every type"); in each type, a bit of a mask selects a
 * certificate. The meaning of the types (issuer / use) is not known.
 */

/* One loaded certificate, as linked into the list given to sceLoadCertFromFlash(). */
typedef struct SceCertListEntry {
    char *data; // the certificate, NUL-terminated
    struct SceCertListEntry *next;
} SceCertListEntry;

/**
 * Do nothing.
 *
 * @return 0.
 */
s32 sceLoadCertInit(void);

/**
 * Do nothing.
 *
 * @return 0.
 */
s32 sceLoadCertEnd(void);

/**
 * Load CA certificates from flash.
 *
 * Every selected certificate is copied into @p buf, NUL-terminated and padded to 4 bytes, followed by its
 * SceCertListEntry; the entries are appended to the list at @p list. Pass NULL for @p list or @p buf to only count
 * the certificates and the buffer size they need.
 *
 * @param type The certificate type, 1..10, or 0 for all the types the caller's SDK version knows of.
 * @param mask The certificates of the type to load, one bit each, or -1 for all of them. Ignored for type 0.
 * @param list Receives the list of the loaded certificates.
 * @param buf The buffer receiving the certificates and their list entries.
 * @param bufSize The size of @p buf.
 * @param outSize Receives the size used (or needed) in @p buf. Can be NULL.
 *
 * @return The number of certificates on success, otherwise < 0.
 */
s32 sceLoadCertFromFlash(u32 type, u32 mask, SceCertListEntry **list, u8 *buf, SceSize bufSize, SceSize *outSize);

#endif /* CERT_LOADER_H */
