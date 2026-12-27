/* Copyright (C) 2011, 2012 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef INTERRUPTMAN_H
#define INTERRUPTMAN_H

#include "common_header.h"
#include "loadcore.h"

enum SceInterrupts {
    SCE_GPIO_INT = 4,
    SCE_ATA_INT  = 5,
    SCE_UMD_INT  = 6,
    SCE_MSCM0_INT = 7,
    SCE_WLAN_INT  = 8,
    SCE_AUDIO_INT = 10,
    SCE_I2C_INT   = 12,
    SCE_SIRCS_INT = 14,
    SCE_SYSTIMER0_INT = 15,
    SCE_SYSTIMER1_INT = 16,
    SCE_SYSTIMER2_INT = 17,
    SCE_SYSTIMER3_INT = 18,
    SCE_THREAD0_INT   = 19,
    SCE_NAND_INT      = 20,
    SCE_DMACPLUS_INT  = 21,
    SCE_DMA0_INT      = 22,
    SCE_DMA1_INT      = 23,
    SCE_MEMLMD_INT    = 24,
    SCE_GE_INT        = 25,
    SCE_VBLANK_INT = 30,
    SCE_MECODEC_INT  = 31,
    SCE_HPREMOTE_INT = 36,
    SCE_MSCM1_INT    = 60,
    SCE_MSCM2_INT    = 61,
    SCE_THREAD1_INT  = 65,
    SCE_INTERRUPT_INT = 66
};

typedef enum {
    SCE_KERNEL_INTR_VBLANK_SUB_INTR_CONTROLLER = 19,
    SCE_KERNEL_INTR_VBLANK_SUB_INTR_POWER      = 26,
} SceKernelIntrVBlankSubIntr;

typedef struct {   
    // Handler address
    s32 handler; // 0
    // GP of the module
    s32 gp; // 4
    // Argument given by sceKernelRegisterSubIntrHandler
    s32 arg; // 8
    s32 numCalls; // 12
    s32 u16, u20;
    // See disableCb
    s32 enableCb; // 24
    // Pointer to the callback called by sceKernelDisableSubIntr(), that takes the same arguments as it
    s32 disableCb; // 28
    // See disableCb
    s32 suspendCb; // 32
    // See disableCb
    s32 resumeCb; // 36
    // See disableCb
    s32 isOccuredCb; // 40
    s32 u44;
    // The number of sub interrupts
    u32 numSubIntrs : 8; // 48
    // The interrupt level (1 to 3)
    u32 level : 2;
    // Whether a user mode handler is accepted
    u32 userMode : 1;
    u32 unk11 : 4;
    // Whether the calls are not counted
    u32 noLogging : 1;
    u32 intrNum : 8; // 50
    u32 unk24 : 7;
    u32 unk31 : 1;
    s32 u52, u56, u60;
} SubInterrupt; // Size: 64

typedef struct {   
    s32 size; // 0
    s32 u4;
    // Callback called before setting sub interrupt, when registering
    s32 (*cbRegBefore)(s32, s32, void*, void*); // 8
    // Callback called after
    s32 (*cbRegAfter)(s32, s32, void*, void*); // 12
    // Callback called before resetting handler to 0
    s32 (*cbRelBefore)(s32, s32); // 16
    // Callback called after
    s32 (*cbRelAfter)(s32, s32); // 20
    s32 (*cbEnable)(s32, s32); // 24
    s32 (*cbDisable)(s32, s32); // 28
    s32 (*cbSuspend)(s32, s32, s32*); // 32
    s32 (*cbResume)(s32, s32, s32); // 36
    s32 (*cbIsOccured)(s32, s32); // 40
} SceIntrCb; // Size: 44

// Arg4 in sceKernelRegisterIntrHandler()
typedef struct {   
    // Handler address, sometimes OR'ed with 2 ?!?
    s32 handler; // 0
    // GP of the module
    s32 gp; // 4
    // Argument given by sceKernelRegisterIntrHandler
    void *arg; // 8
    s32 numCalls; // 12
    s32 minClockLo; // 16
    s32 minClockHi; // 20
    s32 maxClockLo; // 24
    s32 maxClockHi; // 28
    s32 totalClockLo; // 32
    s32 totalClockHi; // 36
    // Pointer to sub interrupts
    SubInterrupt *subIntrs; // 40
    // Some value set by sceKernelRegisterIntrHandler, using arg4 SubIntrInfo.callbacks, contains some handlers ran by sceKernelRegisterSubIntrHandler
    SceIntrCb *cb; // 44
    // The number of sub interrupts
    u32 numSubIntrs : 8; // 48
    // The interrupt level (1 to 3)
    u32 level : 2;
    u32 unk10 : 1;
    // Whether a sub interrupt accepts a user mode handler
    u32 userMode : 1;
    u32 unk12 : 3;
    // Whether the calls are not counted
    u32 noLogging : 1;
    u32 intrNum : 8; // 50
    u32 unk24 : 7;
    u32 unk31 : 1;
    s32 u52, u56, u60;
} Interrupt; // Size: 64

typedef struct {
    s32 size; // must be 12
    s32 numSubIntrs; // 4
    SceIntrCb *callbacks; // 8
} SubIntrInfo; // Size: 12

typedef struct {
    // Must be 12
    s32 size;
    // The number of sub interrupts
    s32 attr;
    void *cb;
} SceIntrHandler;

/** The information of sceKernelQueryIntrHandlerInfo(). */
typedef struct {
    /** Must be 56. */
    s32 size; // 0
    s32 handler; // 4
    void *arg; // 8
    s32 gp; // 12
    s16 intrNum; // 16
    s16 numSubIntrs; // 18
    s16 level; // 20
    s16 enabled; // 22
    s32 numCalls; // 24
    s32 unk28; // 28
    s32 totalClockLo; // 32
    s32 totalClockHi; // 36
    s32 minClockLo; // 40
    s32 minClockHi; // 44
    s32 maxClockLo; // 48
    s32 maxClockHi; // 52
} SceIntrHandlerInfo; // Size: 56

typedef s32 (*MonitorCb)(s32 intrNum, s32 subIntrNum, s32, s32, s32, s32, u8);

s32 sceKernelRegisterIntrHandler(u32 intrNum, s32 arg1, void *func, void *arg3, SceIntrHandler *handler);
s32 sceKernelSetUserModeIntrHanlerAcceptable(u32 intrNum, s32 subIntrNum, s32 setBit);
s32 sceKernelReleaseIntrHandler(u32 intrNum);
s32 sceKernelSetIntrLevel(u32 intrNum, s32 num);
s32 sceKernelSetIntrLogging(u32 intrNum, s32 arg1);
s32 sceKernelEnableIntr(u32 intrNum);
s32 sceKernelSuspendIntr(u32 intrNum, s32 *enabled);
s32 sceKernelResumeIntr(u32 intrNum, s32 enabled);
void ReleaseContextHooks();
void InterruptManagerForKernel_E790EAED(s32 (*arg0)(), s32 (*arg1)());
s32 sceKernelCallSubIntrHandler(s32 intrNum, s32 subIntrNum, s32 arg2, s32 arg3);
s32 sceKernelGetUserIntrStack();
s32 sceKernelRegisterSubIntrHandler(u32 intrNum, s32 subIntrNum, void *handler, void *arg);
s32 sceKernelReleaseSubIntrHandler(u32 intrNum, s32 subIntrNum);
s32 sceKernelEnableSubIntr(u32 intrNum, s32 subIntrNum);
s32 sceKernelDisableSubIntr(u32 intrNum, s32 subIntrNum);
s32 sceKernelSuspendSubIntr(u32 intrNum, s32 subIntrNum, s32 *enabled);
s32 sceKernelResumeSubIntr(u32 intrNum, s32 subIntrNum, s32 enabled);
s32 sceKernelIsSubInterruptOccured(u32 intrNum, s32 subIntrNum);
s32 sceKernelQueryIntrHandlerInfo(u32 intrNum, s32 subIntrNum, SceIntrHandlerInfo *info);
s32 sceKernelSetPrimarySyscallHandler(s32 syscallId, void (*syscall)());
void sceKernelCpuEnableIntr();
s32 InterruptManagerForKernel_6FCBA912(s32 set);
s32 sceKernelClearIntrLogging(u32 intrNum);
s32 sceKernelIsInterruptOccurred(u32 intrNum);
s32 sceKernelDisableIntr(u32 intrNum);
void RegisterSubIntrruptMonitor(MonitorCb before, MonitorCb after);
void ReleaseSubIntrruptMonitor();
s32 UnSupportIntr(u32 intrNum);
s32 InterruptManagerForKernel_8DFBD787();
s32 QueryIntrHandlerInfoForUser();
s32 sceKernelRegisterUserSpaceIntrStack(s32 addr, s32 size, s32 arg2);
s32 sceKernelGetCpuClockCounter();
u64 sceKernelGetCpuClockCounterWide();
u32 InterruptManagerForKernel_6DDA4D7B();
u32 InterruptManagerForKernel_E6FB16E3();
s32 sceKernelRegisterSystemCallTable(SceSyscallTable *newMap);
s32 sceKernelQuerySystemCall(void (*sysc)());
void InterruptManagerForKernel_E526B767(s32 arg);
s32 sceKernelGetSyscallRA(void);
s32 sceKernelCpuSuspendIntr(void);
void sceKernelCpuResumeIntr(s32 intr);
void sceKernelCpuResumeIntrWithSync(s32 intr);
s32 sceKernelIsIntrContext(void);
int sceKernelCallUserIntrHandler(int, int, int, int, int, int);

#endif /* INTERRUPTMAN_H */
