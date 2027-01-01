/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* The CA certificates from flash and the verification of the server certificate chain. */

#include "libdnas_int.h"

/* 0x00003C74, < 0 while the certificates are not loaded */
s32 g_dnasCertState = -1;

/* 0x0000405C */
s32 g_dnasCaCertNum;

/* 0x00004060 */
void *g_dnasCaCerts[5];

/* Subroutine dnasFreeCaCerts - Address 0x00001DE4 */
void dnasFreeCaCerts(void)
{
    s32 i;

    for (i = 0; i < 5; i++) {
        if (g_dnasCaCerts[i] != NULL)
            SSLCERT_free(g_dnasCaCerts[i]);
        g_dnasCaCerts[i] = NULL;
    }
}

/* Subroutine dnasCheckCommonName - Address 0x00001E90 */
s32 dnasCheckCommonName(void *name, const u8 *hostname)
{
    s32 i;
    s32 count;
    s32 found;
    void *entry;
    s32 j;
    char *oidString;
    char commonName[128];
    void *oid;
    s32 oidLen;
    u8 *value;
    s32 valueLen;
    u8 unk2[8];

    found = 0;
    count = SSLCERT_NAME_get_entry_count(name);
    if (g_dnasCertState < 0)
        return SCE_DNAS_LIB_ERROR_CERT_STATE;
    for (i = 0; i < count; i++) {
        entry = SSLCERT_NAME_get_entry(name, i);
        if (SSLCERT_NAME_ENTRY_get_info(entry, 0, &oid, &oidLen, unk2, &value, &valueLen) != 0) {
            oidString = SSLCERT_OID_to_string(oid, oidLen, 0);
            if (oidString == NULL)
                oidString = "<UNKNOWN>";
            if (sceNetStrcmp(oidString, "commonName") == 0 && valueLen < 0x7F) {
                sceKernelMemcpy(commonName, value, valueLen);
                commonName[valueLen] = '\0';
                if ((s32)sceNetStrlen((const char *)hostname) == valueLen && sceNetStrcasecmp(commonName, (const char *)hostname) == 0)
                    found = 1;
            }
            for (j = 0; j < valueLen; j++)
                ;
        }
    }
    if (found == 1)
        return 0;
    return -1;
}

/* Subroutine dnasVerifyCert - Address 0x00002098 */
s32 dnasVerifyCert(void *unk __attribute__((unused)), void **certs, s32 certNum, SceDnasLibContext *ctx,
                   u32 *verifyResult)
{
    s32 n;
    s32 k;
    s32 i;
    s32 j;
    s32 ret;
    void *name;
    void *caName;
    void *subjectName;
    void *pubkey;
    SceDnasLibContext *dnasCtx;
    SceSize fingerprintLen;
    char hostname[128];
    u8 constraintsUnk[4];
    u32 pathLen;
    s32 isCa;
    u8 digest[20];
    s32 serialLen;
    u8 *serial;
    u8 serialUnk[12];

    pubkey = NULL;
    pathLen = 10;
    dnasCtx = ctx;
    if (g_dnasCertState < 0) {
        dnasCtx->sslError = SCE_DNAS_LIB_ERROR_CERT_STATE;
        goto fail;
    }
    if (certNum == 0) {
        dnasCtx->sslError = SCE_DNAS_LIB_ERROR_NO_CERT;
        goto fail;
    }
    for (n = 0; n < certNum; n++) {
        if (SSLCERT_get_serialNumber_info(certs[n], serialUnk, &serial, &serialLen) != 0) {
            for (k = 0; k < serialLen; k++)
                ;
            if (serial != NULL) {
                CRYPTO_free((char *)serial);
                serial = NULL;
            }
        }
        name = SSLCERT_get_issuer_name(certs[n]);
        if (name == NULL)
            *verifyResult = 2;
        SSLCERT_fingerprint(certs[n], digest, &fingerprintLen);
        for (k = 0; k < (s32)fingerprintLen; k++)
            ;
    }
    name = SSLCERT_get_subject_name(certs[0]);
    if (name != NULL && dnasCtx->type != 1) {
        sceDNASCoreGetHostnameBase(hostname);
        ret = dnasCheckCommonName(name, (u8 *)hostname);
        if (ret < 0) {
            dnasCtx->sslError = SCE_DNAS_LIB_ERROR_CERT_HOSTNAME;
            goto fail;
        }
    }
    for (i = 0; ; i++) {
        name = SSLCERT_get_issuer_name(certs[i]);
        for (j = 0; j < g_dnasCaCertNum; j++) {
            caName = SSLCERT_get_issuer_name(g_dnasCaCerts[j]);
            if (name != NULL && caName != NULL && SSLCERT_NAME_cmp(caName, name) == 0)
                goto found;
        }
        if (i + 1 >= certNum) {
            dnasCtx->sslError = SCE_DNAS_LIB_ERROR_CERT_UNKNOWN_CA;
            goto fail;
        }
        subjectName = SSLCERT_get_subject_name(certs[i + 1]);
        if (name == NULL || subjectName == NULL || SSLCERT_NAME_cmp(name, subjectName) != 0) {
            dnasCtx->sslError = SCE_DNAS_LIB_ERROR_CERT_CHAIN;
            goto fail;
        }
    }

found:
    pubkey = SSLCERT_get_pubkey(g_dnasCaCerts[j]);
    if (pubkey == NULL) {
        dnasCtx->sslError = SCE_DNAS_LIB_ERROR_OUT_OF_MEMORY;
        *verifyResult = 0x11;
        goto fail;
    }
    if (SSLCERT_verify(certs[i], pubkey) == 0) {
        dnasCtx->sslError = SCE_DNAS_LIB_ERROR_CERT_SIGNATURE;
        pubkey = NULL;
        goto fail;
    }
    for (n = i; n >= 0; n--) {
        if (n > 0 && SSLCERT_get_basic_constraints_int(certs[n], constraintsUnk, &pathLen, &isCa) == 1) {
            if (isCa == 0)
                dnasCtx->sslError = SCE_DNAS_LIB_ERROR_CERT_CHAIN;
            else if (pathLen + 1 < (u32)n)
                goto fail;
        }
    }
    *verifyResult = 0;
    return 1;

fail:
    return 0;
}

/* Subroutine dnasPemDecode - Address 0x000025F0 */
s32 dnasPemDecode(const u8 *pem, u8 *out, SceSize *outLen, SceSize outSize)
{
    s32 ret;
    u8 *p;
    u8 *lf;
    u8 *end;
    u8 *cr;
    u32 lineLen;
    u32 len;
    u32 total;
    s32 decode;

    ret = 0;
    total = 0;
    lineLen = 0;
    len = 0;
    if (out != NULL)
        decode = 1;
    else
        decode = 0;

    p = (u8 *)sceNetStrchr((const char *)pem, '-');
    if (p == NULL) {
        ret = SCE_DNAS_LIB_ERROR_PEM_FORMAT;
        goto error;
    }
    p = (u8 *)sceNetStrchr((char *)p, '\n');
    if (p == NULL) {
        ret = SCE_DNAS_LIB_ERROR_PEM_FORMAT;
        goto error;
    }
    end = (u8 *)sceNetStrchr((char *)p, '-');
    if (end == NULL) {
        ret = SCE_DNAS_LIB_ERROR_PEM_FORMAT;
        goto error;
    }
    p++;
    while (p < end) {
        lf = (u8 *)sceNetStrchr((char *)p, '\n');
        if (lf == NULL) {
            ret = SCE_DNAS_LIB_ERROR_PEM_FORMAT;
            goto error;
        }
        cr = (u8 *)sceNetStrchr((char *)p, '\r');
        if (cr != NULL && cr < lf)
            lineLen = lf - p - 1;
        else
            lineLen = lf - p;
        len = (lineLen >> 2) * 3;
        if (decode == 1) {
            if (outSize < total + len) {
                ret = SCE_DNAS_LIB_ERROR_OUT_OF_MEMORY;
                goto error;
            }
            ret = dnasBase64Decode(out + total, p, lineLen);
            if (ret < 0)
                goto error;
            len = ret;
        }
        total += len;
        p = lf + 1;
    }
    if (outLen != NULL) {
        if (decode == 1)
            *outLen = total;
        else
            *outLen = total + 1;
    }
    return 0;

error:
    return ret;
}

/* Subroutine dnasLoadCaCerts - Address 0x000028C8 */
s32 dnasLoadCaCerts(void)
{
    s32 i;
    s32 ret;
    u8 *buf;
    u8 *der;
    void *cert;
    u32 type;
    u32 mask;
    SceCertListEntry *list;
    SceSize size;
    SceSize used;
    u8 *data;

    size = 0;
    used = 0;
    buf = NULL;
    der = NULL;
    cert = NULL;
    type = 3;
    mask = 0x1F;
    ret = sceLoadCertFromFlash(type, mask, NULL, NULL, 0, &size);
    if (ret < 0)
        goto error;
    if (size != 0x1BBC) {
        ret = SCE_DNAS_LIB_ERROR_CA_LIST_SIZE;
        goto error;
    }
    buf = CRYPTO_malloc(size);
    if (buf == NULL) {
        ret = SCE_DNAS_LIB_ERROR_OUT_OF_MEMORY;
        goto error;
    }
    ret = sceLoadCertFromFlash(type, mask, &list, buf, size, &used);
    if (ret < 0)
        goto error;
    if (list == NULL)
        goto error;
    if (ret != 5) {
        ret = SCE_DNAS_LIB_ERROR_CA_LIST_COUNT;
        goto error;
    }
    g_dnasCaCertNum = ret;
    dnasFreeCaCerts();
    sceKernelMemset(g_dnasCaCerts, 0, g_dnasCaCertNum * sizeof(g_dnasCaCerts[0]));
    for (i = 0; list != NULL; i++) {
        ret = dnasPemDecode((const u8 *)list->data, NULL, &size, 0);
        if (ret < 0)
            goto error;
        der = CRYPTO_malloc(size);
        if (der == NULL) {
            ret = SCE_DNAS_LIB_ERROR_OUT_OF_MEMORY;
            goto error;
        }
        ret = dnasPemDecode((const u8 *)list->data, der, &used, size);
        if (ret < 0)
            goto error;
        data = der;
        cert = SSLCERT_from_binary(NULL, &data, used);
        if (cert == NULL) {
            ret = SCE_DNAS_LIB_ERROR_OUT_OF_MEMORY;
            goto error;
        }
        if (der != NULL) {
            CRYPTO_free((char *)der);
            der = NULL;
        }
        g_dnasCaCerts[i] = cert;
        list = list->next;
    }
    if (buf != NULL)
        CRYPTO_free((char *)buf);
    return 0;

error:
    dnasFreeCaCerts();
    if (buf != NULL)
        CRYPTO_free((char *)buf);
    if (der != NULL)
        CRYPTO_free((char *)der);
    return ret;
}

/* Subroutine dnasSslInit - Address 0x00002C08 */
s32 dnasSslInit(SceDnasLibContext *ctx)
{
    s32 ret;

    ret = 0;
    if (g_dnasCertState >= 0)
        return SCE_DNAS_LIB_ERROR_CERT_STATE;
    if (ctx->sslCtx == NULL) {
        ctx->sslCtx = SSL_CTX_new(SSLv3_client_method());
        if (ctx->sslCtx == NULL) {
            ret = SCE_DNAS_LIB_ERROR_OUT_OF_MEMORY;
            goto end;
        }
        SSL_CTX_ctrl(ctx->sslCtx, 0x20, 0x2000FFFF, NULL);
        SSL_CTX_set_verify(ctx->sslCtx, 5, NULL);
        SSL_CTX_set_app_verify_cb(ctx->sslCtx, dnasVerifyCert, (char *)ctx);
        SSL_CTX_set_client_cert_cb(ctx->sslCtx, NULL);
    }
    ret = dnasLoadCaCerts();
    if (ret >= 0)
        g_dnasCertState = 1;

end:
    return ret;
}

/* Subroutine dnasSslTerm - Address 0x00002D5C */
void dnasSslTerm(SceDnasLibContext *ctx)
{
    if (g_dnasCertState >= 0) {
        dnasFreeCaCerts();
        g_dnasCaCertNum = 0;
        if (ctx->sslCtx != NULL) {
            SSL_CTX_free(ctx->sslCtx);
            ctx->sslCtx = NULL;
        }
        g_dnasCertState = -1;
    }
}
