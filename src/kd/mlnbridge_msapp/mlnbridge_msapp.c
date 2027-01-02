#include <common_imp.h>
#include <modulemgr_kernel.h>
#include <registry.h>
#include <sysmem_kernel.h>
#include <sysmem_sysclib.h>

SCE_MODULE_INFO("sceMlnBridge_MSApp_Driver", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_START | SCE_MODULE_ATTR_EXCLUSIVE_LOAD, 1, 1);
SCE_MODULE_BOOTSTART("_mlnMlnBridgeMSAppStart");
SCE_MODULE_STOP("_mlnMlnBridgeMSAppStop");
SCE_SDK_VERSION(SDK_VERSION);

// Headers
/* sceRtcGetCurrentSecureTick, imported under its second sceRtc_driver NID */
extern s32 sceRtc_driver_CEEF238F(u64 *tick);
extern s32 sceDve_driver_253B69B6(u32, u32, u32);

typedef struct {
    SceUID mpid;
    SceSize args;
    void *argp;
} ModuleOption;

typedef struct {
    const char *path;
    ModuleOption *option; /* Optional. */
} ModuleInfo;

// Subroutine sub_00000318 - Address 0x00000318
int sub_00000318(ModuleInfo *moduleInfo) {
    SceKernelLMOption option = { sizeof(SceKernelLMOption), 0, 0, 0, 0, 0, {0} };
    SceSize args = 0;
    void *argp = NULL;
    SceUID modId;
    s32 modResult;
    s32 res;

    if (moduleInfo->option != NULL) {
        option.mpIdText = moduleInfo->option->mpid;
        args = moduleInfo->option->args;
        argp = moduleInfo->option->argp;
    }
    modId = sceKernelLoadModuleForKernel(moduleInfo->path, 0, &option);
    if (modId >= 0) {
        res = sceKernelStartModule(modId, args, argp, &modResult, NULL);
        if (res <= 0) {
            sceKernelUnloadModule(modId);
            return res;
        }
    }
    return modId;
}

// Subroutine sub_000003E0 - Address 0x000003E0
u32 sub_000003E0(const char *dirName, const char *keyName, void *data, SceSize len) {
    s32 res;
    struct RegParam regParam;
    u32 regHandle, catHandle, keyHandle, type;
    SceSize size;

    memset(&regParam, 0, sizeof(regParam));
    regParam.regtype = 1;
    strncpy(regParam.name, "/system", 255);
    regParam.namelen = 7;
    regParam.unk2 = 1;
    regParam.unk3 = 1;

    res = sceRegOpenRegistry(&regParam, 2, &regHandle);
    
    if (res == 0) {    
        res = sceRegOpenCategory(regHandle, dirName, 2, &catHandle);
        
        if (res == 0) {
            res = sceRegGetKeyInfo(catHandle, keyName, &keyHandle, &type, &size);
            
            if (((res == 0) && (type == REG_TYPE_BIN)) && ((s32)size <= (s32)len)) {
                res = sceRegGetKeyValue(catHandle, keyHandle, data, len);
                
                if (res == 0) {
                    sceRegFlushCategory(catHandle);
                    sceRegCloseCategory(catHandle);
                    sceRegFlushRegistry(regHandle);
                    sceRegCloseRegistry(regHandle);
                    return 0;
                }
            }
            
            sceRegCloseCategory(catHandle);
        }
        
        sceRegCloseRegistry(regHandle);
    }
    
    return -1;
}

/*
  Subroutine mlnConfirmParentalPassword - Address 0x00000000 
  Exported in sceMlnBridge_msapp
 */
s32 mlnConfirmParentalPassword(const char *ptr, s32 size) {
    char data[5] = { 0 };
    s32 res = SCE_ERROR_PRIV_REQUIRED;
    s32 oldK1 = pspShiftK1();

    if (pspK1DynBufOk(ptr, size)) {
        if (size >= 4) {
            // Read password data from registry
            res = sub_000003E0("/CONFIG/SYSTEM/LOCK", "password", data, 5);

            // 0 only if the first four bytes are the same
            if (res != 0 || ptr[0] != data[0] || ptr[1] != data[1] || ptr[2] != data[2] || ptr[3] != data[3])
                res = -1;
        }
        else {
            res = SCE_ERROR_INVALID_SIZE; // Handle size error
        }
    }

    pspSetK1(oldK1);
    return res;
}

/*
 Subroutine module_start - Address 0x000000F0 - Aliases: _mlnMlnBridgeMSAppStart
 Exported in syslib
 Exported in sceMlnBridge_msapp_driver
 */
s32 _mlnMlnBridgeMSAppStart(SceSize args __attribute__((unused)), const void *argp __attribute__((unused))) {
    return SCE_ERROR_OK;
}

/*
 Subroutine module_stop - Address 0x000000F8 - Aliases: _mlnMlnBridgeMSAppStop
 Exported in syslib
 Exported in sceMlnBridge_msapp_driver
 */
s32 _mlnMlnBridgeMSAppStop(SceSize args __attribute__((unused)), const void *argp __attribute__((unused))) {
    return SCE_ERROR_OK;
}

/*
 Subroutine mlnRtcGetCurrentSecureTick - Address 0x00000100
 Exported in sceMlnBridge_msapp
 */
s32 mlnRtcGetCurrentSecureTick(u64 *tick) {
    s32 res = SCE_ERROR_PRIV_REQUIRED;
    s32 oldK1 = pspShiftK1();

    //0x128
    if (!pspK1StaBufOk(tick, 8))
        goto end;
    res = sceRtc_driver_CEEF238F(tick);
end:

    //0x138
    pspSetK1(oldK1);
    return res;
}

/*
 Subroutine mlnLoadModule - Address 0x0000014C 
 Exported in sceMlnBridge_msapp
 0x00000814: "flash0:/vsh/module/mlncmn.prx"
 0x00000834: "flash0:/vsh/module/mcore.prx"
 */
s32 mlnLoadModule(u32 arg0) {
    s32 res = -1;
    ModuleInfo modules[4] = {
        { "flash0:/vsh/module/mlncmn.prx", NULL },
        { "flash0:/vsh/module/mcore.prx", NULL },
        { "flash0:/vsh/module/mlnapp_proxy.prx", NULL },
        { "flash0:/vsh/module/mlnbb.prx", NULL }
    };

    s32 oldK1 = pspGetK1();

    //0x1B4
    if (arg0 >= 4)
        goto end;
    oldK1 = pspShiftK1();
    res = sub_00000318(&modules[arg0]);
    pspSetK1(oldK1);

    //0x1C8
    return res;

end:

    //0x1C8
    return res;
}

/*
 ok
 Subroutine mlnLoadNpCommerce2StoreModule - Address 0x000001D8 
 Exported in sceMlnBridge_msapp
 "flash0:/kd/np_commerce2_store.prx" ref
 */
s32 mlnLoadNpCommerce2StoreModule(void) {
    s32 res = 0;
    ModuleInfo module = {
        "flash0:/kd/np_commerce2_store.prx",
        NULL
    };
    
    s32 oldK1 = pspShiftK1();
    res = sub_00000318(&module);
    pspSetK1(oldK1);
    return res;
}

/*
 Subroutine mlnSetCGMSACopyNever - Address 0x00000220 
 Exported in sceMlnBridge_msapp
 */
s32 mlnSetCGMSACopyNever(void) {
    s32 oldK1 = pspShiftK1();
    s32 model = sceKernelGetModel();
    s32 res = 0;
    
    if (model != PSP_1000 && model != PSP_11000) { // Checking if model is a PSP Phat or PSP Street
        res = sceDve_driver_253B69B6(-1, 0, 3); // This function does not exist for PSP 1000's also 4th argument is 0
    }
    
    pspSetK1(oldK1);
    return res;
}
 
/*
 Subroutine mlnCapabilityHasSbrSupport - Address 0x00000284  
 Exported in sceMlnBridge_msapp
*/
s32 mlnCapabilityHasSbrSupport(void) {
    s32 oldK1 = pspShiftK1();
    s32 res = sceKernelGetModel();
    pspSetK1(oldK1);
    return res != PSP_1000; // Checking if model is not PSP_1000
}

/*
 Subroutine mlnCapabilityHasBluetooth - Address 0x000002B4 
 Exported in sceMlnBridge_msapp
*/
s32 mlnCapabilityHasBluetooth(void) {
    s32 oldK1 = pspShiftK1();
    u32 model = sceKernelGetModel();
    pspSetK1(oldK1);
    s32 res = 0;
    
    if (model == PSP_GO || model == 5 || model == 7 || model == 9) { // Checking if model is PSP GO
        res = 1;
    }
    
    return res;
}
