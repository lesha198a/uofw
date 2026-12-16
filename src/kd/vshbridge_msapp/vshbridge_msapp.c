/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceVshBridge_MSApp_Driver (vshbridge_msapp.prx): the kernel bridge of the VSH applications run from the Memory Stick
 * (msapp). Its user library, sceVshBridge_msapp, can only be called from a VSH-level thread (user level 3 or more;
 * from a lower level it executes a break and returns SCE_ERROR_PRIV_REQUIRED). It
 * - forwards to the sceMSAudio, sceMgVideo, sceImpose and sceMeCore drivers,
 * - loads one of a fixed list of kernel modules,
 * - reads the XMB theme and sound settings and checks the parental lock password from the system registry,
 * - reads a bitmap of the built-in wallpapers from flash0:/vsh/resource,
 * - tells whether the PSP is a PSP Go (model 4, 05g; 5, 7 and 9 would be the 06g, 08g and 10g, never released).
 *
 * At start it allocates two small fixed pools of a random size (0x100-0x400 bytes) in the user partition, so that
 * the memory layout of the application differs from boot to boot.
 * It also registers a system event handler which notifies up to three power callbacks; nothing in this module ever
 * sets them (the full sceVshBridge has the functions to register them).
 */

#include <common_imp.h>

#include <iofilemgr_kernel.h>
#include <modulemgr_kernel.h>
#include <modulemgr_options.h>
#include <power_kernel.h>
#include <registry.h>
#include <sysmem_kernel.h>
#include <sysmem_sysclib.h>
#include <sysmem_sysevent.h>
#include <sysmem_user.h>
#include <threadman_kernel.h>

SCE_MODULE_INFO("sceVshBridge_MSApp_Driver", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_START
    | SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_CANT_STOP, 1, 3);
SCE_SDK_VERSION(SDK_VERSION);

/* Imports without a header yet. */
s32 sceMSAudio_driver_024211B5(s32 arg0, s32 arg1, s32 arg2);
s32 sceMSAudio_driver_19474552(s32 arg0);
s32 sceMSAudio_driver_543DBDD7(void);
s32 sceMSAudio_driver_59B4EE6D(s32 arg0);
s32 sceMSAudio_driver_8B9839FB(s32 arg0, s32 arg1);
s32 sceMSAudio_driver_B7DB5AC6(void);
s32 sceMgVideo_driver_2C046DAE(s32 arg0, s32 arg1, s32 arg2, s32 arg3, s32 arg4);
s32 sceMgVideo_driver_37E95490(s32 arg0, s32 arg1, s32 arg2, s32 arg3, s32 arg4, s32 arg5);
s32 sceMgVideo_driver_39712740(s32 arg0);
s32 sceMgVideo_driver_3F5EC8C7(s32 arg0);
s32 sceMgVideo_driver_44B6C121(void);
s32 sceMgVideo_driver_5BDB10E1(s32 arg0, s32 arg1);
s32 sceMgVideo_driver_62FF3C70(s32 arg0);
s32 sceMgVideo_driver_68E28BCE(s32 arg0);
s32 sceMgVideo_driver_6F1D18F4(s32 arg0, s32 arg1, s32 arg2, s32 arg3);
s32 sceMgVideo_driver_7894CCE9(s32 arg0);
s32 sceMgVideo_driver_85471E34(s32 arg0, s32 arg1);
s32 sceMgVideo_driver_8CFD3E08(s32 arg0, s32 arg1, s32 arg2, s32 arg3, s32 arg4, s32 arg5);
s32 sceMgVideo_driver_B593C4A9(void);
s32 sceMgVideo_driver_C189C37B(s32 arg0, s32 arg1, s32 arg2, s32 arg3);
s32 sceImpose_driver_0F067E16(void);
s32 sceImpose_driver_B3EAE8F0(void);
s32 sceImpose_driver_DC3BECFF(s32 arg0);
s32 sceMeBootStart(s32 arg0);

#define VSH_USER_LEVEL          3 /* sceKernelGetUserLevel() of a VSH thread */

#define FPL_ATTR_HIGHMEM        0x4000 /* allocate the pool from the top of the partition */

#define NUM_POWER_CALLBACKS     3

/* The wallpaper bitmaps: 12 (01-12.bmp) and 15 (13-27.bmp) images of 0x1820 bytes, one after the other. */
#define WALLPAPER_SIZE          0x1820
#define WALLPAPER_NUM_FIRST     12

/* How a module of g_modules is started; unused (all NULL). */
typedef struct {
    SceUID mpIdText;
    SceSize args;
    void *argp;
} VshBridgeModuleOpt;

typedef struct {
    const char *path;
    const VshBridgeModuleOpt *opt;
} VshBridgeModule;

typedef struct {
    char category[32];
    char key[32];
} VshBridgeRegKey;

static s32 vshBridgeSysEventHandler(s32 eventId, char *eventName, void *param, s32 *result);

SceUID g_powerCallbacks[NUM_POWER_CALLBACKS]; /* 0x00001CD0 */
SceUID g_powerEvf; /* 0x00001CDC */

SceSysEventHandler g_sysEventHandler = { /* 0x00001C90 */
    .size = sizeof(SceSysEventHandler),
    .name = "vshBridge_msapp",
    .typeMask = SCE_SUSPEND_EVENTS | SCE_RESUME_EVENTS,
    .handler = vshBridgeSysEventHandler,
    .gp = 0,
    .busy = SCE_FALSE,
    .next = NULL,
    .reserved = { 0 },
};

/* Subroutine sub_000000E0 - Address 0x000000E0 */
static s32 vshBridgeInitPower(void)
{
    s32 i;

    for (i = 0; i < NUM_POWER_CALLBACKS; i++)
        g_powerCallbacks[i] = 0;

    g_powerEvf = sceKernelCreateEventFlag("VshPowerCB", SCE_KERNEL_EA_MULTI, 0, NULL);
    if (g_powerEvf < 0)
        return SCE_ERROR_EVENT_FLAG;

    sceKernelRegisterSysEventHandler(&g_sysEventHandler);
    return SCE_ERROR_OK;
}

/* Subroutine module_start - Address 0x00000000 - Aliases: sceVshBridge_msapp_driver_39B14120 */
s32 module_start(SceSize argSize __attribute__((unused)), const void *argBlock __attribute__((unused)))
{
    u32 rand;
    u32 size;

    vshBridgeInitPower();

    rand = sceKernelGetSystemTimeLow() & 0xF;

    size = 0;
    switch (rand & 3) {
    default:
    case 0:
        size += 0x100;
        /* fall through */
    case 1:
        size += 0x100;
        /* fall through */
    case 2:
        size += 0x100;
        /* fall through */
    case 3:
        size += 0x100;
        break;
    }
    sceKernelCreateFpl("SceVshRandomTopPadding", SCE_KERNEL_PRIMARY_USER_PARTITION, 0, size, 1, NULL);

    size = 0;
    switch (rand >> 2) {
    default:
    case 0:
        size += 0x100;
        /* fall through */
    case 1:
        size += 0x100;
        /* fall through */
    case 2:
        size += 0x100;
        /* fall through */
    case 3:
        size += 0x100;
        break;
    }
    sceKernelCreateFpl("SceVshRandomBottomPadding", SCE_KERNEL_PRIMARY_USER_PARTITION, FPL_ATTR_HIGHMEM, size, 1,
        NULL);

    return SCE_ERROR_OK;
}

/*
 * Notify the registered power callbacks of arg; if wait is set, wait until each of them has set its bit (1 << index)
 * of the event flag.
 */
/* Subroutine sub_0000100C - Address 0x0000100C */
static void vshBridgeNotifyPowerCallbacks(s32 arg, s32 wait)
{
    s32 i;
    s32 state;
    u32 bits;

    bits = 0;
    state = sceKernelSuspendDispatchThread();
    for (i = 0; i < NUM_POWER_CALLBACKS; i++) {
        if (g_powerCallbacks[i] != 0) {
            sceKernelNotifyCallback(g_powerCallbacks[i], arg);
            bits |= 1 << i;
        }
    }
    sceKernelClearEventFlag(g_powerEvf, 0);
    sceKernelResumeDispatchThread(state);

    if (wait != 0 && bits != 0)
        sceKernelWaitEventFlag(g_powerEvf, bits, SCE_KERNEL_EW_CLEAR_PAT, NULL, NULL);
}

/* Subroutine sub_00000150 - Address 0x00000150 */
static s32 vshBridgeSysEventHandler(s32 eventId, char *eventName __attribute__((unused)), void *param,
    s32 *result __attribute__((unused)))
{
    switch (eventId) {
    case SCE_SYSTEM_SUSPEND_EVENT_PHASE2_15:
        vshBridgeNotifyPowerCallbacks(!((SceSysEventSuspendPayload *)param)->isStandbyOrRebootRequested
            ? SCE_POWER_CALLBACKARG_SUSPENDING : SCE_POWER_CALLBACKARG_STANDINGBY, 1);
        break;

    case SCE_SYSTEM_RESUME_EVENT_PHASE1_0:
        vshBridgeNotifyPowerCallbacks(SCE_POWER_CALLBACKARG_RESUMING, 0);
        break;

    case SCE_SYSTEM_RESUME_EVENT_PHASE1_1:
    case SCE_SYSTEM_RESUME_EVENT_PHASE1_2:
        break;

    case SCE_SYSTEM_RESUME_EVENT_COMPLETED:
        vshBridgeNotifyPowerCallbacks(SCE_POWER_CALLBACKARG_RESUME_COMP, 0);
        break;
    }
    return 0;
}

/* Load and start a module; returns its ID, or the error, or the stop status if it stopped right away. */
/* Subroutine sub_000010FC - Address 0x000010FC */
static s32 vshBridgeLoadStartModule(const VshBridgeModule *mod)
{
    SceUID modId;
    s32 ret;
    s32 status;
    SceSize args;
    void *argp;
    SceKernelLMOption opt;

    argp = NULL;
    args = 0;
    opt.size = sizeof(SceKernelLMOption);
    opt.mpIdData = 0;
    opt.flags = 0;
    opt.position = 0;
    opt.access = 0;
    opt.creserved[0] = 0;
    opt.creserved[1] = 0;
    if (mod->opt == NULL)
        opt.mpIdText = 0;
    else {
        opt.mpIdText = mod->opt->mpIdText;
        argp = mod->opt->argp;
        args = mod->opt->args;
    }

    modId = sceKernelLoadModuleForKernel(mod->path, 0, &opt);
    if (modId < 0)
        return modId;

    ret = sceKernelStartModule(modId, args, argp, &status, NULL);
    if (ret <= 0) {
        sceKernelUnloadModule(modId);
        return ret;
    }
    return modId;
}

/* Read a key of the system registry; returns 0, or -1 if it is missing, of another type or bigger than size. */
/* Subroutine sub_000011C4 - Address 0x000011C4 */
static s32 vshBridgeGetRegKey(const char *category, const char *key, u32 type, void *buf, SceSize size)
{
    struct RegParam reg;
    u32 regHandle;
    u32 catHandle;
    u32 keyHandle;
    u32 keyType;
    SceSize keySize;

    memset(&reg, 0, sizeof(reg));
    reg.regtype = 1;
    strncpy(reg.name, "/system", sizeof(reg.name) - 1);
    reg.namelen = 7;
    reg.unk3 = 1;
    reg.unk2 = 1;

    if (sceRegOpenRegistry(&reg, 2, &regHandle) != 0)
        return -1;

    if (sceRegOpenCategory(regHandle, category, 2, &catHandle) != 0) {
        sceRegCloseRegistry(regHandle);
        return -1;
    }

    if (sceRegGetKeyInfo(catHandle, key, &keyHandle, &keyType, &keySize) == 0 && keyType == type
        && (s32)keySize <= (s32)size && sceRegGetKeyValue(catHandle, keyHandle, buf, size) == 0) {
        sceRegFlushCategory(catHandle);
        sceRegCloseCategory(catHandle);
        sceRegFlushRegistry(regHandle);
        sceRegCloseRegistry(regHandle);
        return 0;
    }

    sceRegCloseCategory(catHandle);
    sceRegCloseRegistry(regHandle);
    return -1;
}

/* Load and start module number index (0-9) of the list below. */
/* Subroutine sceVshBridge_msapp_16C6FA21 - Address 0x000001E0 */
s32 sceVshBridge_msapp_16C6FA21(u32 index)
{
    s32 oldK1;
    s32 ret;
    VshBridgeModule modules[10] = {
        { "flash0:/kd/usbacc.prx", NULL },
        { "flash0:/kd/usb1seg.prx", NULL },
        { "flash0:/kd/mgr.prx", NULL },
        { "flash0:/kd/mlnbridge.prx", NULL },
        { "flash0:/kd/libaudiocodec2.prx", NULL },
        { "flash0:/kd/vaudio.prx", NULL },
        { "flash0:/kd/chnnlsv.prx", NULL },
        { "flash0:/kd/msaudio.prx", NULL },
        { "flash0:/kd/g729.prx", NULL },
        { "flash0:/kd/mlnbridge_msapp.prx", NULL },
    };

    if (sceKernelGetUserLevel() < VSH_USER_LEVEL) {
        pspBreak(0);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    if (index >= 10)
        return SCE_ERROR_INVALID_ID;

    oldK1 = pspShiftK1();
    ret = vshBridgeLoadStartModule(&modules[index]);
    pspSetK1(oldK1);
    return ret;
}

/* Read a theme/sound setting of the registry: 0 color_mode, 1 system_color, 2 wallpaper_mode, 3 operation_sound_mode. */
/* Subroutine sceVshBridge_msapp_A3193F14 - Address 0x0000028C */
s32 sceVshBridge_msapp_A3193F14(u32 index)
{
    s32 oldK1;
    s32 value;
    VshBridgeRegKey keys[4] = {
        { "/CONFIG/SYSTEM/XMB/THEME", "color_mode" },
        { "/CONFIG/SYSTEM/XMB/THEME", "system_color" },
        { "/CONFIG/SYSTEM/XMB/THEME", "wallpaper_mode" },
        { "/CONFIG/SYSTEM/SOUND", "operation_sound_mode" },
    };

    if (sceKernelGetUserLevel() < VSH_USER_LEVEL) {
        pspBreak(0);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    oldK1 = pspShiftK1();
    if (index >= 4) {
        pspSetK1(oldK1);
        return SCE_ERROR_KERNEL_ILLEGAL_PERMISSION;
    }

    if (vshBridgeGetRegKey(keys[index].category, keys[index].key, REG_TYPE_INT, &value, sizeof(value)) < 0)
        value = -1;

    pspSetK1(oldK1);
    return value;
}

/* Read wallpaper number index (0-26) into buf. */
/* Subroutine sceVshBridge_msapp_D0F7E7BF - Address 0x000003C4 */
s32 sceVshBridge_msapp_D0F7E7BF(s32 index, void *buf, SceSize size)
{
    s32 oldK1;
    SceUID fd;
    SceOff offset;
    s32 ret;

    fd = -1;
    if (sceKernelGetUserLevel() < VSH_USER_LEVEL) {
        pspBreak(0);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    oldK1 = pspShiftK1();
    if (size < WALLPAPER_SIZE) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_SIZE;
    }
    if (!pspK1DynBufOk(buf, size)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    if (index >= 0 && index < WALLPAPER_NUM_FIRST) {
        fd = sceIoOpen("flash0:/vsh/resource/01-12_03g.bmp", SCE_FENCRYPTED | SCE_O_RDONLY, 0);
        if (fd < 0)
            fd = sceIoOpen("flash0:/vsh/resource/01-12.bmp", SCE_FENCRYPTED | SCE_O_RDONLY, 0);
        offset = index * WALLPAPER_SIZE;
    } else if (index >= WALLPAPER_NUM_FIRST) {
        fd = sceIoOpen("flash0:/vsh/resource/13-27.bmp", SCE_FENCRYPTED | SCE_O_RDONLY, 0);
        offset = (index - WALLPAPER_NUM_FIRST) * WALLPAPER_SIZE;
    }
    if (fd < 0) {
        pspSetK1(oldK1);
        return fd;
    }

    ret = sceIoLseek(fd, offset, SCE_SEEK_SET);
    if (ret >= 0) {
        ret = sceIoRead(fd, buf, WALLPAPER_SIZE);
        if (ret >= 0) {
            sceIoClose(fd);
            pspSetK1(oldK1);
            return SCE_ERROR_OK;
        }
    }
    sceIoClose(fd);
    pspSetK1(oldK1);
    return ret;
}

/* Check the 4-digit parental lock password; returns 0 if it matches, -1 if not. */
/* Subroutine sceVshBridge_msapp_90E21B74 - Address 0x00000570 */
s32 sceVshBridge_msapp_90E21B74(const char *password, s32 size)
{
    s32 oldK1;
    s32 ret;
    char regPassword[5];

    ret = -1;
    if (sceKernelGetUserLevel() < VSH_USER_LEVEL) {
        pspBreak(0);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    oldK1 = pspShiftK1();
    if (!pspK1DynBufOk(password, size)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (size < 4) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_SIZE;
    }

    *(u32 *)regPassword = 0;
    regPassword[4] = '\0';
    if (vshBridgeGetRegKey("/CONFIG/SYSTEM/LOCK", "password", REG_TYPE_BIN, regPassword, sizeof(regPassword)) == 0
        && password[0] == regPassword[0] && password[1] == regPassword[1] && password[2] == regPassword[2]
        && password[3] == regPassword[3])
        ret = 0;

    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceVshBridge_msapp_driver_92A3B940 - Address 0x00000688 */
s32 sceVshBridge_msapp_driver_92A3B940(void)
{
    sceKernelUnregisterSysEventHandler(&g_sysEventHandler);
    return SCE_ERROR_OK;
}

/* Calls of a driver by a VSH thread. */
#define VSH_BRIDGE(call) \
    if (sceKernelGetUserLevel() < VSH_USER_LEVEL) { \
        pspBreak(0); \
        return SCE_ERROR_PRIV_REQUIRED; \
    } \
    return call;

/* The same, called with the K1 of a kernel caller. */
#define VSH_BRIDGE_K1(call) \
    s32 oldK1; \
    s32 ret; \
    if (sceKernelGetUserLevel() < VSH_USER_LEVEL) { \
        pspBreak(0); \
        return SCE_ERROR_PRIV_REQUIRED; \
    } \
    oldK1 = pspShiftK1(); \
    ret = call; \
    pspSetK1(oldK1); \
    return ret;

/* Subroutine sceVshBridge_msapp_CE32CBEF - Address 0x000006AC */
s32 sceVshBridge_msapp_CE32CBEF(void)
{
    VSH_BRIDGE(sceMSAudio_driver_543DBDD7());
}

/* Subroutine sceVshBridge_msapp_E5DA5E95 - Address 0x000006EC */
s32 sceVshBridge_msapp_E5DA5E95(void)
{
    VSH_BRIDGE(sceMSAudio_driver_B7DB5AC6());
}

/* Subroutine sceVshBridge_msapp_6CAEB765 - Address 0x0000072C */
s32 sceVshBridge_msapp_6CAEB765(s32 arg0)
{
    VSH_BRIDGE(sceMSAudio_driver_19474552(arg0));
}

/* Subroutine sceVshBridge_msapp_53BFD101 - Address 0x00000774 */
s32 sceVshBridge_msapp_53BFD101(s32 arg0)
{
    VSH_BRIDGE(sceMSAudio_driver_59B4EE6D(arg0));
}

/* Subroutine sceVshBridge_msapp_E174218C - Address 0x000007BC */
s32 sceVshBridge_msapp_E174218C(s32 arg0, s32 arg1, s32 arg2)
{
    VSH_BRIDGE(sceMSAudio_driver_024211B5(arg0, arg1, arg2));
}

/* Subroutine sceVshBridge_msapp_9AE8C0AC - Address 0x00000824 */
s32 sceVshBridge_msapp_9AE8C0AC(s32 arg0, s32 arg1)
{
    VSH_BRIDGE(sceMSAudio_driver_8B9839FB(arg0, arg1));
}

/* Subroutine sceVshBridge_msapp_B30A7A02 - Address 0x0000087C */
s32 sceVshBridge_msapp_B30A7A02(s32 arg0)
{
    VSH_BRIDGE_K1(sceMeBootStart(arg0));
}

/* Subroutine sceVshBridge_msapp_FC427071 - Address 0x000008D4 */
s32 sceVshBridge_msapp_FC427071(void)
{
    VSH_BRIDGE(sceMgVideo_driver_44B6C121());
}

/* Subroutine sceVshBridge_msapp_4E45C872 - Address 0x00000914 */
s32 sceVshBridge_msapp_4E45C872(void)
{
    VSH_BRIDGE(sceMgVideo_driver_B593C4A9());
}

/* Subroutine sceVshBridge_msapp_E015B063 - Address 0x00000954 */
s32 sceVshBridge_msapp_E015B063(s32 arg0)
{
    VSH_BRIDGE(sceMgVideo_driver_7894CCE9(arg0));
}

/* Subroutine sceVshBridge_msapp_A2470ABD - Address 0x0000099C */
s32 sceVshBridge_msapp_A2470ABD(s32 arg0, s32 arg1, s32 arg2, s32 arg3)
{
    VSH_BRIDGE(sceMgVideo_driver_C189C37B(arg0, arg1, arg2, arg3));
}

/* Subroutine sceVshBridge_msapp_48D65527 - Address 0x00000A14 */
s32 sceVshBridge_msapp_48D65527(s32 arg0, s32 arg1, s32 arg2, s32 arg3, s32 arg4, s32 arg5)
{
    VSH_BRIDGE(sceMgVideo_driver_8CFD3E08(arg0, arg1, arg2, arg3, arg4, arg5));
}

/* Subroutine sceVshBridge_msapp_4D92785C - Address 0x00000AAC */
s32 sceVshBridge_msapp_4D92785C(s32 arg0)
{
    VSH_BRIDGE(sceMgVideo_driver_68E28BCE(arg0));
}

/* Subroutine sceVshBridge_msapp_8B6CDA8D - Address 0x00000AF4 */
s32 sceVshBridge_msapp_8B6CDA8D(s32 arg0, s32 arg1)
{
    VSH_BRIDGE(sceMgVideo_driver_5BDB10E1(arg0, arg1));
}

/* Subroutine sceVshBridge_msapp_2FB66EE1 - Address 0x00000B4C */
s32 sceVshBridge_msapp_2FB66EE1(s32 arg0)
{
    VSH_BRIDGE(sceMgVideo_driver_3F5EC8C7(arg0));
}

/* Subroutine sceVshBridge_msapp_56F05CF5 - Address 0x00000B94 */
s32 sceVshBridge_msapp_56F05CF5(s32 arg0, s32 arg1, s32 arg2, s32 arg3)
{
    VSH_BRIDGE(sceMgVideo_driver_6F1D18F4(arg0, arg1, arg2, arg3));
}

/* Subroutine sceVshBridge_msapp_800BF85D - Address 0x00000C0C */
s32 sceVshBridge_msapp_800BF85D(s32 arg0, s32 arg1, s32 arg2, s32 arg3, s32 arg4, s32 arg5)
{
    VSH_BRIDGE(sceMgVideo_driver_37E95490(arg0, arg1, arg2, arg3, arg4, arg5));
}

/* Subroutine sceVshBridge_msapp_FAAC778F - Address 0x00000CA4 */
s32 sceVshBridge_msapp_FAAC778F(s32 arg0)
{
    VSH_BRIDGE(sceMgVideo_driver_62FF3C70(arg0));
}

/* Subroutine sceVshBridge_msapp_5AAA31CF - Address 0x00000CEC */
s32 sceVshBridge_msapp_5AAA31CF(s32 arg0)
{
    VSH_BRIDGE(sceMgVideo_driver_39712740(arg0));
}

/* Subroutine sceVshBridge_msapp_468A5503 - Address 0x00000D34 */
s32 sceVshBridge_msapp_468A5503(s32 arg0, s32 arg1, s32 arg2, s32 arg3, s32 arg4)
{
    VSH_BRIDGE(sceMgVideo_driver_2C046DAE(arg0, arg1, arg2, arg3, arg4));
}

/* Subroutine sceVshBridge_msapp_4CCA087A - Address 0x00000DBC */
s32 sceVshBridge_msapp_4CCA087A(s32 arg0, s32 arg1)
{
    VSH_BRIDGE(sceMgVideo_driver_85471E34(arg0, arg1));
}

/* Subroutine sceVshBridge_msapp_CA719C34 - Address 0x00000E14 */
s32 sceVshBridge_msapp_CA719C34(void)
{
    VSH_BRIDGE_K1(sceImpose_driver_B3EAE8F0());
}

/* Subroutine sceVshBridge_msapp_639C3CB3 - Address 0x00000E60 */
s32 sceVshBridge_msapp_639C3CB3(s32 arg0)
{
    VSH_BRIDGE_K1(sceImpose_driver_DC3BECFF(arg0));
}

/* Subroutine sceVshBridge_msapp_5894C339 - Address 0x00000EB8 */
s32 sceVshBridge_msapp_5894C339(void)
{
    VSH_BRIDGE_K1(sceImpose_driver_0F067E16());
}

/* Whether the PSP is a PSP Go: model 4 (PSP_GO, 05g), or 5, 7 or 9 (06g, 08g and 10g, never released). */
/* Subroutine sceVshBridge_msapp_0212DA4A - Address 0x00000F04 */
s32 sceVshBridge_msapp_0212DA4A(void)
{
    s32 oldK1;
    u32 model;
    s32 ret;

    if (sceKernelGetUserLevel() < VSH_USER_LEVEL) {
        pspBreak(0);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    oldK1 = pspShiftK1();
    model = sceKernelGetModel();
    pspSetK1(oldK1);

    ret = 0;
    if (model == 4 || model == 5 || model == 7 || model == 9)
        ret = 1;
    return ret;
}

/* The same as sceVshBridge_msapp_0212DA4A(). */
/* Subroutine sceVshBridge_msapp_1463101C - Address 0x00000F88 */
s32 sceVshBridge_msapp_1463101C(void)
{
    s32 oldK1;
    u32 model;
    s32 ret;

    if (sceKernelGetUserLevel() < VSH_USER_LEVEL) {
        pspBreak(0);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    oldK1 = pspShiftK1();
    model = sceKernelGetModel();
    pspSetK1(oldK1);

    ret = 0;
    if (model == 4 || model == 5 || model == 7 || model == 9)
        ret = 1;
    return ret;
}
