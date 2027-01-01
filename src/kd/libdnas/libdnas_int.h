/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef LIBDNAS_INT_H
#define LIBDNAS_INT_H

#include <common_imp.h>
#include <cert_loader.h>
#include <dnas_core.h>
#include <libdnas_user.h>
#include <net/pspnet.h>
#include <net/pspnet_inet.h>
#include <net/pspnet_resolver.h>
#include <threadman_kernel.h>
#include <usersystemlib_kernel.h>

/* SceDnasLibContext.state */
#define DNAS_LIB_STATE_IDLE             0
#define DNAS_LIB_STATE_CONNECT          1
#define DNAS_LIB_STATE_CHALLENGE        2
#define DNAS_LIB_STATE_RESPONSE         3
#define DNAS_LIB_STATE_RESULT           4

/* Bits of SceDnasLibContext.cmdEvfId */
#define DNAS_LIB_CMD_START              0x1
#define DNAS_LIB_CMD_STOP               0x2
#define DNAS_LIB_CMD_TERM               0x4

typedef struct {
    u8 len; // 0x0
    u8 family; // 0x1
    u16 port; // 0x2, network byte order
    u32 addr __attribute__((packed)); // 0x4, stored with swl/swr
    u8 zero[8]; // 0x8
} SceDnasSockaddrIn; // size = 0x10, alignment 2

typedef struct {
    SceUID thid; // 0x0
    SceUID cmdEvfId; // 0x4, "SceDNASInternal": DNAS_LIB_CMD_*
    SceUID evfId; // 0x8, "SceDNASExternal": SCE_DNAS_EVENT_*
    s32 state; // 0xC, DNAS_LIB_STATE_*
    u32 eventBits; // 0x10, last bits set in evfId
    s32 result; // 0x14
    s32 sock; // 0x18
    s32 resolverId; // 0x1C
    s32 useProxy; // 0x20
    s32 redirectCount; // 0x24
    s32 sslError; // 0x28, set by the certificate verify callback
    u16 port; // 0x2C, server or proxy port, host byte order
    char hostname[0x80]; // 0x2E, server or proxy host name
    SceDnasSockaddrIn addr; // 0xAE
    s32 isResolved; // 0xC0, addr is valid
    void *ssl; // 0xC4, SSL
    void *sslCtx; // 0xC8, SSL_CTX
    void *sslSession; // 0xCC, SSL_SESSION
    s32 type; // 0xD0, first argument of sceDNASCoreInit()
    s32 region; // 0xD4, second argument of sceDNASCoreInit()
} SceDnasLibContext; // size = 0xD8

/* A state handler of the thread. It returns nothing; the outputs are the next state and the event bits. */
typedef void (*SceDnasStateFunc)(SceDnasLibContext *ctx, s32 prevState, s32 *nextState, u32 *eventBits);

/* Imports without a header. */
s32 sceNetApctlGetInfo(s32 code, void *info);

void *CRYPTO_malloc(s32 size);
void CRYPTO_free(char *ptr);
void *BIO_new_socket(s32 sock, s32 closeFlag);
void *SSLv3_client_method(void);
void *SSL_CTX_new(void *method);
void SSL_CTX_free(void *ctx);
s32 SSL_CTX_ctrl(void *ctx, s32 cmd, s32 larg, void *parg);
void SSL_CTX_set_verify(void *ctx, s32 mode, void *callback);
void SSL_CTX_set_app_verify_cb(void *ctx, void *callback, char *arg);
void SSL_CTX_set_client_cert_cb(void *ctx, void *callback);
void *SSL_new(void *ctx);
void SSL_free(void *ssl);
s32 SSL_clear(void *ssl);
s32 SSL_shutdown(void *ssl);
s32 SSL_read(void *ssl, void *buf, s32 len);
s32 SSL_write(void *ssl, const void *buf, s32 len);
s32 SSL_get_error(void *ssl, s32 ret);
void SSL_set_bio(void *ssl, void *rbio, void *wbio);
void SSL_set_connect_state(void *ssl);
s32 SSL_set_session(void *ssl, void *session);
void *SSL_get_session(void *ssl);
void SSL_SESSION_free(void *session);
void SSL_SESSION_reference_inc(void *session);
void *SSLCERT_from_binary(void *cert, u8 **data, s32 len);
void SSLCERT_free(void *cert);
s32 SSLCERT_verify(void *cert, void *pubkey);
void *SSLCERT_get_pubkey(void *cert);
void *SSLCERT_get_subject_name(void *cert);
void *SSLCERT_get_issuer_name(void *cert);
s32 SSLCERT_get_serialNumber_info(void *cert, void *unk, u8 **data, s32 *len);
s32 SSLCERT_get_basic_constraints_int(void *cert, void *unk, u32 *pathLen, s32 *isCa);
s32 SSLCERT_fingerprint(void *cert, u8 *digest, SceSize *len);
s32 SSLCERT_NAME_cmp(void *a, void *b);
s32 SSLCERT_NAME_get_entry_count(void *name);
void *SSLCERT_NAME_get_entry(void *name, s32 index);
s32 SSLCERT_NAME_ENTRY_get_info(void *entry, s32 unk, void **oid, s32 *oidLen, void *unk2, u8 **value,
                                s32 *valueLen);
char *SSLCERT_OID_to_string(void *oid, s32 oidLen, s32 unk);

/* libdnas.c */
void dnasResetSession(SceDnasLibContext *ctx);
s32 dnasPollStop(SceDnasLibContext *ctx, s32 *request, u32 waitMode);
s32 dnasThread(SceSize args, void *argp);
void dnasStateIdle(SceDnasLibContext *ctx, s32 prevState, s32 *nextState, u32 *eventBits);
void dnasStateConnect(SceDnasLibContext *ctx, s32 prevState, s32 *nextState, u32 *eventBits);
void dnasStateChallenge(SceDnasLibContext *ctx, s32 prevState, s32 *nextState, u32 *eventBits);
void dnasStateResponse(SceDnasLibContext *ctx, s32 prevState, s32 *nextState, u32 *eventBits);
void dnasStateResult(SceDnasLibContext *ctx, s32 prevState, s32 *nextState, u32 *eventBits);

/* net.c */
s32 dnasGetProxyConfig(SceDnasLibContext *ctx);
s32 dnasConnect(SceDnasLibContext *ctx);
u16 dnasHtons(u16 value);
s32 dnasSslWrite(SceDnasLibContext *ctx, const void *buf, SceSize len);
s32 dnasSslRead(SceDnasLibContext *ctx, void *buf, SceSize len);
s32 dnasSslClose(SceDnasLibContext *ctx);
void dnasSslSaveSession(SceDnasLibContext *ctx);
s32 dnasSslAttach(SceDnasLibContext *ctx);
s32 dnasOpenConnection(SceDnasLibContext *ctx);
s32 dnasCloseSocket(SceDnasLibContext *ctx);

/* cert.c */
void dnasFreeCaCerts(void);
s32 dnasCheckCommonName(void *name, const u8 *hostname);
s32 dnasVerifyCert(void *unk, void **certs, s32 certNum, SceDnasLibContext *ctx, u32 *verifyResult);
s32 dnasPemDecode(const u8 *pem, u8 *out, SceSize *outLen, SceSize outSize);
s32 dnasLoadCaCerts(void);
s32 dnasSslInit(SceDnasLibContext *ctx);
void dnasSslTerm(SceDnasLibContext *ctx);

/* exchange.c */
s32 dnasProxyConnect(SceDnasLibContext *ctx);
s32 dnasSendConnect(SceDnasLibContext *ctx);
s32 dnasRecvChallenge(SceDnasLibContext *ctx, s32 *redirect);
s32 dnasSendResponse(SceDnasLibContext *ctx);
s32 dnasRecvResult(SceDnasLibContext *ctx);

/* base64.c */
s32 dnasBase64Decode(u8 *out, const u8 *in, SceSize len);

#endif // LIBDNAS_INT_H
