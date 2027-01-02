/* Copyright (C) 2011, 2012, 2013, 2014 The uOFW team
   See the file COPYING for copying permission.
*/

/* Installs, checks and removes the activation data of the PlayStation Network (flash2:/act.dat). */

#include <common_imp.h>
#include <iofilemgr_kernel.h>
#include <openpsid_kernel.h>
#include <sysmem_sysclib.h>
#include <threadman_kernel.h>

SCE_MODULE_INFO("sceNpInstall_Driver", SCE_MODULE_KIRK_SEMAPHORE_LIB | SCE_MODULE_KERNEL
    | SCE_MODULE_ATTR_EXCLUSIVE_START | SCE_MODULE_ATTR_EXCLUSIVE_LOAD, 1, 1);
SCE_SDK_VERSION(0x06060002); /* not SDK_VERSION: this module was built with 6.60.0002 */

#define SCE_NP_INSTALL_ERROR_INVALID_ARGUMENT       0x80550980
#define SCE_NP_INSTALL_ERROR_READ_WRITE             0x80550981
#define SCE_NP_INSTALL_ERROR_NOT_ACTIVATED          0x80550982
#define SCE_NP_INSTALL_ERROR_ALREADY_ACTIVATED      0x80550983
#define SCE_NP_INSTALL_ERROR_TOO_EARLY              0x80550984

#define ACT_DAT_PATH                "flash2:/act.dat"
#define ACT_DAT_SIZE                0x1038

/* The activation message of the server: a header, followed by the encrypted act.dat. */
#define ACTIVATION_HEADER_SIZE      0x50
#define ACTIVATION_ACT_DAT_SIZE     0x1040
#define ACTIVATION_SIZE             (ACTIVATION_HEADER_SIZE + ACTIVATION_ACT_DAT_SIZE)

#define CHALLENGE_SEED_SIZE         0x20
#define CHALLENGE_SIZE              0x80
#define CHALLENGE_KEY_SIZE          0x40

#define TICK_1970_01_01             0x00DCBFFEFF2BC000ULL

#define DEACTIVATION_TIMEOUT        (5 * 1000 * 1000)

/* The start of act.dat. */
typedef struct {
    u32 version; /* 0 */
    u32 licenseType; /* 4 */
    u32 accountId[2]; /* 8 */
} ActDatHeader; /* size: 16 */

typedef struct {
    u8 size; /* 0 */
    u8 unk1; /* 1 */
    u8 unk2[14]; /* 2 */
    u8 seed[CHALLENGE_SEED_SIZE]; /* 16 */
} ActivationRequest; /* size: 48 */

s32 sceKernelTerminateThread(SceUID thid);
s32 sceRtc_driver_89FA4262(u64 *destTick, const u64 *srcTick, s64 numSecs); /* sceRtcTickAddSeconds */
s32 sceRtc_driver_CEEF238F(u64 *tick); /* sceRtcGetCurrentSecureTick */
s32 sceOpenPSIDGetPSID(void *psid, s32 type);
s32 scePcactAuth1BB(s32 type, void *psid, void *request, u64 *time, void *challenge, void *key);
s32 scePcactAuth2BB(void *data, void *key, void *actKey);
s32 sceNpDrmDecActivation(void *actDat, void *actKey);
s32 sceNpDrmVerifyAct(void *actDat);

static s32 getChallenge(s32 type, void *seed, void *challenge, void *key);
static s32 installActivation(void *data, SceSize size, void *key);
static s32 checkActivation(u32 *accountId);
static s32 deactivationThread(SceSize args, void *argp);
static s32 deactivate(void);

/* 0x9C0: the key of the activation data. */
static u8 g_actKey[16];
/* 0x9D0: no challenge of type 0 before this time (30 seconds after one of type 1). */
static u64 g_nextTick;
/* 0x9D8 */
static s32 g_deactivationResult;

/* Subroutine module_start - Address 0x00000000 */
s32 module_start(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    return 0;
}

/* Subroutine module_stop - Address 0x00000008 */
s32 module_stop(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    return 0;
}

/* Subroutine sceNpInstallGetChallenge - Address 0x00000010 */
s32 sceNpInstallGetChallenge(s32 type, void *seed, void *challenge, void *key)
{
    s32 oldK1 = pspShiftK1();
    s32 ret = SCE_ERROR_PRIV_REQUIRED;

    if (pspK1StaBufOk(seed, CHALLENGE_SEED_SIZE) && pspK1StaBufOk(challenge, CHALLENGE_SIZE)
        && pspK1StaBufOk(key, CHALLENGE_KEY_SIZE))
        ret = getChallenge(type, seed, challenge, key);

    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceNpInstallActivation - Address 0x00000088 */
s32 sceNpInstallActivation(void *data, SceSize size, void *key)
{
    s32 oldK1 = pspShiftK1();
    s32 ret = SCE_ERROR_PRIV_REQUIRED;

    if (pspK1DynBufOk(data, size) && pspK1StaBufOk(key, CHALLENGE_KEY_SIZE))
        ret = installActivation(data, size, key);

    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceNpInstallCheckActivation - Address 0x000000F4 */
s32 sceNpInstallCheckActivation(u32 *accountId)
{
    s32 oldK1 = pspShiftK1();
    s32 ret = SCE_ERROR_PRIV_REQUIRED;

    if (pspK1StaBufOk(accountId, 8))
        ret = checkActivation(accountId);

    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceNpInstallDeactivation - Address 0x00000140 */
s32 sceNpInstallDeactivation(void)
{
    s32 oldK1 = pspShiftK1();
    s32 ret = deactivate();

    pspSetK1(oldK1);
    return ret;
}

/* Subroutine getChallenge - Address 0x0000016C */
static s32 getChallenge(s32 type, void *seed, void *challenge, void *key)
{
    u8 psid[16];
    ActivationRequest request;
    u64 tick;
    u64 time;
    s32 authType;
    s32 fd = -1;
    s32 ret;

    if (seed == NULL || key == NULL || challenge == NULL)
        return SCE_NP_INSTALL_ERROR_INVALID_ARGUMENT;

    ret = sceRtc_driver_CEEF238F(&tick);
    if (ret < 0)
        return ret;

    switch (type) {
    case 0:
        authType = 0;
        if (tick < g_nextTick)
            return SCE_NP_INSTALL_ERROR_TOO_EARLY;
        break;
    case 1:
        fd = sceIoOpen(ACT_DAT_PATH, SCE_O_ENCRYPTED | SCE_O_RDONLY, 0);
        authType = 1;
        ret = SCE_NP_INSTALL_ERROR_ALREADY_ACTIVATED;
        if (fd >= 0)
            goto end;
        break;
    case 2:
        authType = 2;
        break;
    default:
        return SCE_NP_INSTALL_ERROR_INVALID_ARGUMENT;
    }

    memset(&request, 0, sizeof(request));
    request.size = 16;
    request.unk1 = 0;
    memcpy(request.seed, seed, sizeof(request.seed));
    /* Milliseconds since 1970. */
    time = (tick - TICK_1970_01_01) / 1000;

    ret = sceOpenPSIDGetPSID(psid, 1);
    if (ret < 0)
        return ret;

    ret = scePcactAuth1BB(authType, psid, &request, &time, challenge, key);
    if (type == 1)
        ret = sceRtc_driver_89FA4262(&g_nextTick, &tick, 30);
end:
    if (fd >= 0)
        sceIoClose(fd);
    return ret;
}

/* Subroutine installActivation - Address 0x00000374 */
static s32 installActivation(void *data, SceSize size, void *key)
{
    void *actDat = data + ACTIVATION_HEADER_SIZE;
    s32 fd;
    s32 ret;

    if (data == NULL || size != ACTIVATION_SIZE || key == NULL)
        return SCE_NP_INSTALL_ERROR_INVALID_ARGUMENT;

    ret = scePcactAuth2BB(data, key, g_actKey);
    if (ret >= 0)
        ret = sceNpDrmDecActivation(actDat, g_actKey);
    if (ret >= 0)
        ret = sceNpDrmVerifyAct(actDat);
    if (ret >= 0) {
        fd = sceIoOpen(ACT_DAT_PATH, SCE_O_ENCRYPTED | SCE_O_CREAT | SCE_O_TRUNC | SCE_O_WRONLY, 0666);
        ret = fd;
        if (fd >= 0) {
            ret = sceIoWrite(fd, actDat, ACT_DAT_SIZE);
            if (ret != ACT_DAT_SIZE && ret >= 0)
                ret = SCE_NP_INSTALL_ERROR_READ_WRITE;
            sceIoClose(fd);
        }
    }

    /* Leave no broken file behind. */
    if (ret < 0)
        sceIoRemove(ACT_DAT_PATH);
    memset(actDat, 0, ACTIVATION_ACT_DAT_SIZE);
    memset(key, 0, CHALLENGE_KEY_SIZE);
    memset(g_actKey, 0, sizeof(g_actKey));
    return ret;
}

/* Subroutine checkActivation - Address 0x000004C4 */
static s32 checkActivation(u32 *accountId)
{
    ActDatHeader header;
    s32 fd;
    s32 ret;

    if (accountId == NULL)
        return SCE_NP_INSTALL_ERROR_INVALID_ARGUMENT;

    fd = sceIoOpen(ACT_DAT_PATH, SCE_O_ENCRYPTED | SCE_O_RDONLY, 0);
    ret = SCE_NP_INSTALL_ERROR_NOT_ACTIVATED;
    if (fd >= 0) {
        ret = sceIoRead(fd, &header, sizeof(header));
        if (ret == sizeof(header)) {
            accountId[0] = header.accountId[0];
            accountId[1] = header.accountId[1];
        } else if (ret >= 0) {
            ret = SCE_NP_INSTALL_ERROR_READ_WRITE;
        }
    }
    if (fd >= 0)
        sceIoClose(fd);
    return ret;
}

/* Subroutine deactivationThread - Address 0x00000580 */
static s32 deactivationThread(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    g_deactivationResult = sceIoRemove(ACT_DAT_PATH);
    return 0;
}

/* Subroutine deactivate - Address 0x000005AC */
static s32 deactivate(void)
{
    SceUInt timeout = DEACTIVATION_TIMEOUT;
    SceUID thid;
    s32 ret;

    thid = sceKernelCreateThread("SceNpDeactivation", deactivationThread, 32, 0x4000, 0, NULL);
    if (thid < 0)
        return thid;

    g_deactivationResult = 0;
    ret = sceKernelStartThread(thid, 0, NULL);
    if (ret >= 0) {
        ret = sceKernelWaitThreadEnd(thid, &timeout);
        if (ret >= 0)
            return g_deactivationResult;
    }

    sceKernelTerminateThread(thid);
    sceKernelDeleteThread(thid);
    return ret;
}
