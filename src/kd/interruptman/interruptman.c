/* Copyright (C) 2011, 2012 The uOFW team
   See the file COPYING for copying permission.
*/

#include <common_imp.h>
#include <exceptionman.h>
#include <sysmem_kernel.h>
#include <sysmem_suspend_kernel.h>

#include <interruptman.h>

#include "interruptman.h"
#include "start.h"

SceResidentLibraryEntryTable intrEntry = {
    .libName = "InterruptManager",
    .version = {
        0x11,
        0
    },
    .attribute = 0x4000,
    .len = 4,
    .vStubCount = 0,
    .stubCount = 9,
    .entryTable = (void*)(s32[]) {
        0x5CB5A78B,
        0x7860E0DC,
        0x8A389411,
        0xCA04A2B9,
        0xD2E8363F,
        0xD61E6961,
        0xEEE43F47,
        0xFB8E22EC,
        0xFC4374B8,
        (s32)sceKernelSuspendSubIntr,
        (s32)sceKernelResumeSubIntr,
        (s32)sceKernelDisableSubIntr,
        (s32)sceKernelRegisterSubIntrHandler,
        (s32)QueryIntrHandlerInfoForUser,
        (s32)sceKernelReleaseSubIntrHandler,
        (s32)sceKernelRegisterUserSpaceIntrStack,
        (s32)sceKernelEnableSubIntr,
        (s32)sceKernelIsSubInterruptOccured
    },
    .unk16 = 0,
    .unk18 = 0,
    .unk19 = 0
};

// 0x3458
SCE_MODULE_INFO("sceInterruptManager", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_CANT_STOP | SCE_MODULE_ATTR_EXCLUSIVE_LOAD |
                                       SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 9);
SCE_MODULE_BOOTSTART("IntrManInit");
SCE_MODULE_REBOOT_BEFORE("IntrManTerminate");
SCE_SDK_VERSION(SDK_VERSION);

SceSyscallTable g_emptyTable = { // 0x3810
    .next = NULL,
    .seed = 0,
    .funcTableSize = 0,
    .tableSize = 0,
};

SceSyscallTable g_syscallTable = { // 0x3700
    .next = &g_emptyTable,
    .seed = 0,
    .funcTableSize = 64 * sizeof(void *),
    .tableSize = sizeof(SceSyscallTable) + 64 * sizeof(void *),
    .syscalls = {
        sub_0CC0, sub_0CC0, sub_0864, sub_0CC0,
        sub_0CC0, sub_0CC0, sub_0CC0, sub_0CC0,
        sub_0ECC, sub_0EF8, sub_0F20, sub_0F58,
        sub_0FE4, sub_0FF0, sub_0F64, sub_0FA4,
        sub_0FF8, sub_1000, sub_1008, sub_0EC0,
        sub_1010, sub_0CC0, sub_0CC0, sub_0CC0,
        sub_0CC0, sub_0CC0, sub_0CC0, sub_0CC0,
        sub_0CC0, sub_0CC0, sub_0CC0, sub_0CC0,
        sub_0CC0, sub_0CC0, sub_0CC0, sub_0CC0,
        sub_0CC0, sub_0CC0, sub_0CC0, sub_0CC0,
        sub_0CC0, sub_0CC0, sub_0CC0, sub_0CC0,
        sub_0CC0, sub_0CC0, sub_0CC0, sub_0CC0,
        sub_0CC0, sub_0CC0, sub_0CC0, sub_0CC0,
        sub_0CC0, sub_0CC0, sub_0CC0, sub_0CC0,
        sub_0CC0, sub_0CC0, sub_0CC0, sub_0CC0,
        sub_0CC0, sub_0CC0, sub_0CC0, sub_0CC0
    }
};

s8 g_stackBottom[672]; // 0x3820?

s8 g_stackMiddle[7232]; // 0x3AC0

s8 g_stackTop[304]; // 0x5700

s8 g_syscCtx[16]; // 0x5830

/* The number of interrupts: 64 of the interrupt controller, then 4 of the CPU. */
#define NUM_INTR                    68
#define NUM_INTC_INTR               64

/* The first interrupts of the CPU, with their bits in the status register. */
#define INTR_SOFT0                  64
#define INTR_SOFT1                  65
#define INTR_THREAD1                66
#define INTR_CPU_TIMER              67

#define STATUS_IM                   0xFF00
#define STATUS_IM_INTC              0x0400

#define NUM_INTR_LEVELS             4

/* A handler value of 1 is an interrupt which is not supported (see UnSupportIntr()). */
#define INTR_UNSUPPORTED            1

#define USER_INTR_STACK_SIZE        0x2000

#define INTR_BIT(intrNum)           (1 << ((intrNum) & 0x1F))

/* start.S uses the offsets of these fields. */
typedef struct
{
    s32 enabledMask[NUM_INTR_LEVELS][2]; // 0 - the enabled interrupts of each level (and of the levels below)
    s32 unk32[8][2]; // 32
    s8 unused2; // 96
    u8 opt2; // 97
    u8 opt; // 98
    s8 unused3; // 99
    MonitorCb monitorCbBefore; // 100
    MonitorCb monitorCbAfter; // 104
    s32 unused; // 108
    s32 intrStack; // 112
    s32 intrStackArg; // 116
    u32 clockCounterLo; // 120
    u32 clockCounterHi; // 124
    Interrupt intr[NUM_INTR]; // 128
    s32 subIntrMemoryPoolId; // 4480
    s32 intcState[2]; // 4484
    s32 count; // 4492
    s32 compare; // 4496
    s32 unk4500[11]; // 4500
} InterruptInfo; // size: 4544

InterruptInfo intInfo; // 0x5840

static inline s32 cpuIntrMask(s32 intrNum)
{
    if (intrNum == INTR_SOFT0)
        return 0x100;
    if (intrNum == INTR_SOFT1)
        return 0x200;
    if (intrNum == INTR_THREAD1)
        return 0x1000;
    if (intrNum == INTR_CPU_TIMER)
        return 0x8000;
    return 0;
}

static inline s32 isIntcIntrEnabled(s32 intrNum)
{
    return ((u32)intInfo.enabledMask[NUM_INTR_LEVELS - 1][intrNum >> 5] >> (intrNum & 0x1F)) & 1;
}

static inline SceBool hasNoHandler(Interrupt *intr)
{
    return intr->handler == 0 || (intr->handler & 3) == INTR_UNSUPPORTED;
}

/* A user may only use the sub interrupts which accept user mode handlers. */
static inline SceBool isSubIntrValid(Interrupt *intr, s32 subIntrNum)
{
    if (subIntrNum < 0 || subIntrNum >= intr->numSubIntrs)
        return SCE_FALSE;
    if (pspK1IsUserMode() && (!intr->userMode || !intr->subIntrs[subIntrNum].userMode))
        return SCE_FALSE;
    return SCE_TRUE;
}

/* Subroutine module_bootstart - Address 0x000010E8 */
s32 IntrManInit(SceSize argSize __attribute__((unused)), const void *argBlock __attribute__((unused)))
{
    s32 i;
    s32 ret;
    s32 oldIntr = sceKernelCpuSuspendIntr();

    pspCop0CtrlSet(COP0_CTRL_IS_INTERRUPT, 0);
    pspCop0CtrlSet(COP0_CTRL_SP_KERNEL, (s32)g_stackTop);
    pspCop0CtrlSet(COP0_CTRL_SP_USER, 0);

    mymemset(&intInfo, 0, sizeof(InterruptInfo));
    intInfo.opt = 1;
    sub_1030();
    ReleaseContextHooks();

    for (i = 0; i < NUM_INTR; i++) {
        intInfo.intr[i].minClockLo = -1;
        intInfo.intr[i].minClockHi = -1;
    }

    sceKernelRegisterExceptionHandler(EXCEP_INT, (void *)intrExcepHandler);
    sceKernelRegisterPriorityExceptionHandler(EXCEP_INT, 3, (void *)intrExcepHandler2);
    sceKernelRegisterExceptionHandler(EXCEP_SYS, (void *)syscallExcepHandler);
    sceKernelRegisterIntrHandler(INTR_CPU_TIMER, 0, sub_0000, NULL, NULL);
    sceKernelRegisterSuspendHandler(29, SuspendIntc, 0);
    sceKernelRegisterResumeHandler(29, ResumeIntc, 0);
    sceKernelSetIntrLogging(INTR_CPU_TIMER, 0);

    pspCop0StateSet(COP0_STATE_STATUS, (pspCop0StateGet(COP0_STATE_STATUS) & ~STATUS_IM) | STATUS_IM_INTC);
    sceKernelEnableIntr(INTR_CPU_TIMER);
    pspCop0StateSet(COP0_STATE_COUNT, 0);
    pspCop0StateSet(COP0_STATE_COMPARE, 0x80000000);
    sceKernelCpuResumeIntr(oldIntr);

    ret = sceKernelRegisterLibrary(&intrEntry);
    return pspMin(ret, 0);
}

/* Subroutine sceKernelRegisterIntrHandler - Address 0x0000123C */
s32 sceKernelRegisterIntrHandler(u32 intrNum, s32 arg1, void *func, void *arg3, SceIntrHandler *handler)
{
    Interrupt *intr;
    s32 oldIntr;
    s32 heapId;
    s32 level;
    s32 ret = 0;

    if (sceKernelIsIntrContext())
        return SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
    if (intrNum >= NUM_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;
    if (handler != NULL && handler->size != sizeof(SceIntrHandler))
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT_ARGUMENT;

    oldIntr = sceKernelCpuSuspendIntr();
    if (handler != NULL && handler->attr > 0 && intInfo.subIntrMemoryPoolId == 0) {
        heapId = sceKernelCreateHeap(SCE_KERNEL_PRIMARY_KERNEL_PARTITION, 0x800, 1, "SceInterruptManager");
        ret = heapId;
        if (heapId > 0) {
            ret = 0;
            intInfo.subIntrMemoryPoolId = heapId;
        }
        if (ret != 0)
            goto exit;
    }

    intr = &intInfo.intr[intrNum];
    if (!hasNoHandler(intr)) {
        ret = SCE_ERROR_KERNEL_HANDLER_ALREADY_EXISTS;
        goto exit;
    }
    if ((s32)func >= 0) {
        ret = SCE_ERROR_KERNEL_INVALID_INTERRUPT;
        goto exit;
    }

    intr->subIntrs = NULL;
    intr->cb = NULL;
    if (handler != NULL && handler->attr > 0) {
        s32 size = handler->attr * sizeof(SubInterrupt);
        SubInterrupt *subIntrs = sceKernelAllocHeapMemory(intInfo.subIntrMemoryPoolId, size);

        if (subIntrs != NULL)
            mymemset(subIntrs, 0, size);
        intr->subIntrs = subIntrs;
        if (subIntrs == NULL) {
            ret = SCE_ERROR_KERNEL_NO_MEMORY;
            goto exit;
        }
        intr->cb = handler->cb;
    }

    sceKernelSuspendIntr(intrNum, NULL);
    level = 0;
    if (intr->handler != INTR_UNSUPPORTED && intrNum < NUM_INTC_INTR)
        level = NUM_INTR_LEVELS - 1;
    intr->level = level;
    intr->handler = (s32)func | (arg1 != 0 ? 2 : 0);
    intr->gp = sceKernelGetModuleGPByAddressForKernel((u32)func);
    intr->arg = arg3;
    intr->numSubIntrs = 0;
    if (handler != NULL)
        intr->numSubIntrs = handler->attr;
    intr->noLogging = intInfo.opt;
    intr->unk31 = 0;
    intr->intrNum = intrNum;

exit:
    sceKernelCpuResumeIntr(oldIntr);
    return ret;
}

/* Subroutine sceKernelSetUserModeIntrHanlerAcceptable - Address 0x0000149C */
s32 sceKernelSetUserModeIntrHanlerAcceptable(u32 intrNum, s32 subIntrNum, s32 setBit)
{
    Interrupt *intr;
    s32 oldIntr;
    s32 i;
    s32 ret;

    if (sceKernelIsIntrContext())
        return SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
    if (intrNum >= NUM_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;

    oldIntr = sceKernelCpuSuspendIntr();
    intr = &intInfo.intr[intrNum];
    if (hasNoHandler(intr))
        ret = SCE_ERROR_KERNEL_HANDLER_NOTFOUND;
    else if (subIntrNum < 0 || subIntrNum >= intr->numSubIntrs)
        ret = SCE_ERROR_KERNEL_INVALID_INTERRUPT;
    else {
        intr->subIntrs[subIntrNum].userMode = (setBit != 0);
        intr->userMode = 0;
        /* The original checks the same sub interrupt every time, not sub interrupt i. */
        for (i = 0; i < intr->numSubIntrs; i++) {
            if (intr->subIntrs[subIntrNum].userMode) {
                intr->userMode = 1;
                break;
            }
        }
        if (intr->userMode)
            sceKernelSetIntrLevel(intrNum, 2);
        ret = 0;
    }
    sceKernelCpuResumeIntr(oldIntr);
    return ret;
}

/* Subroutine sceKernelReleaseIntrHandler - Address 0x00001600 */
s32 sceKernelReleaseIntrHandler(u32 intrNum)
{
    Interrupt *intr;
    s32 oldIntr;
    s32 ret;

    if (sceKernelIsIntrContext())
        return SCE_ERROR_KERNEL_CANNOT_BE_CALLED_FROM_INTERRUPT;
    if (intrNum >= NUM_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;

    oldIntr = sceKernelCpuSuspendIntr();
    intr = &intInfo.intr[intrNum];
    if (intr->handler == 0)
        ret = SCE_ERROR_KERNEL_HANDLER_NOTFOUND;
    else {
        if (intr->level == 0)
            intr->handler = INTR_UNSUPPORTED;
        else {
            intr->handler = 0;
            sceKernelSuspendIntr(intrNum, NULL);
        }
        intr->cb = NULL;
        if (intr->subIntrs != NULL)
            sceKernelFreeHeapMemory(intInfo.subIntrMemoryPoolId, intr->subIntrs);
        intr->subIntrs = NULL;
        ret = 0;
    }
    sceKernelCpuResumeIntr(oldIntr);
    return ret;
}

/* Subroutine sceKernelSetIntrLevel - Address 0x000016E4 */
s32 sceKernelSetIntrLevel(u32 intrNum, s32 num)
{
    Interrupt *intr;
    s32 oldIntr;

    if (intrNum >= NUM_INTC_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;
    if (num < 1 || num >= NUM_INTR_LEVELS)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT_LEVEL;

    oldIntr = sceKernelCpuSuspendIntr();
    intr = &intInfo.intr[intrNum];
    if (hasNoHandler(intr)) {
        sceKernelCpuResumeIntr(oldIntr);
        return SCE_ERROR_KERNEL_HANDLER_NOTFOUND;
    }
    if (intr->userMode && num != 2) {
        sceKernelCpuResumeIntr(oldIntr);
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT_LEVEL;
    }

    if (isIntcIntrEnabled(intrNum)) {
        if ((s32)intr->level < num)
            InterruptDisableInTable(intrNum);
        intr->level = num;
        sub_29B0(intrNum);
    } else
        intr->level = num;
    sceKernelCpuResumeIntr(oldIntr);
    return 0;
}

/* Subroutine sceKernelSetIntrLogging - Address 0x00001828 */
s32 sceKernelSetIntrLogging(u32 intrNum, s32 arg1)
{
    s32 oldIntr;

    if (intrNum >= NUM_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;

    oldIntr = sceKernelCpuSuspendIntr();
    if (arg1 != 0)
        intInfo.intr[intrNum].noLogging = 0;
    else
        intInfo.intr[intrNum].noLogging = 1;
    sceKernelCpuResumeIntr(oldIntr);
    return 0;
}

/* Subroutine sceKernelEnableIntr - Address 0x000018A8 */
s32 sceKernelEnableIntr(u32 intrNum)
{
    s32 oldIntr;
    s32 ret = 0;

    if (intrNum >= NUM_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;

    oldIntr = sceKernelCpuSuspendIntr();
    if (intInfo.intr[intrNum].handler == 0)
        ret = SCE_ERROR_KERNEL_HANDLER_NOTFOUND;
    else if ((s32)intrNum < NUM_INTC_INTR)
        sub_29B0(intrNum);
    else {
        s32 mask = cpuIntrMask(intrNum);

        pspCop0StateSet(COP0_STATE_STATUS, pspCop0StateGet(COP0_STATE_STATUS) | mask);
    }
    sceKernelCpuResumeIntr(oldIntr);
    return ret;
}

/* Subroutine sceKernelSuspendIntr - Address 0x00001988 */
s32 sceKernelSuspendIntr(u32 intrNum, s32 *enabled)
{
    s32 oldIntr;
    s32 mask;
    s32 ret = 0;

    if (intrNum >= NUM_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;

    oldIntr = sceKernelCpuSuspendIntr();
    mask = cpuIntrMask(intrNum);
    if (intInfo.intr[intrNum].handler == 0) {
        ret = SCE_ERROR_KERNEL_HANDLER_NOTFOUND;
        if (enabled != NULL)
            *enabled = 0;
    } else if (enabled != NULL) {
        if ((s32)intrNum < NUM_INTC_INTR)
            *enabled = isIntcIntrEnabled(intrNum);
        else
            *enabled = pspCop0StateGet(COP0_STATE_STATUS) & STATUS_IM & mask;
    }

    if ((s32)intrNum < NUM_INTC_INTR)
        AllLevelInterruptDisable(intrNum);
    else
        pspCop0StateSet(COP0_STATE_STATUS, pspCop0StateGet(COP0_STATE_STATUS) & ~mask);
    sceKernelCpuResumeIntr(oldIntr);
    return ret;
}

/* Subroutine sceKernelResumeIntr - Address 0x00001ABC */
s32 sceKernelResumeIntr(u32 intrNum, s32 enabled)
{
    s32 oldIntr;
    s32 mask;
    s32 ret = 0;

    if (intrNum >= NUM_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;

    oldIntr = sceKernelCpuSuspendIntr();
    mask = cpuIntrMask(intrNum);
    if (intInfo.intr[intrNum].handler == 0) {
        ret = SCE_ERROR_KERNEL_HANDLER_NOTFOUND;
        enabled = 0;
    }

    if ((s32)intrNum < NUM_INTC_INTR) {
        if (enabled != 0)
            sub_29B0(intrNum);
        else
            AllLevelInterruptDisable(intrNum);
    } else if (enabled != 0)
        pspCop0StateSet(COP0_STATE_STATUS, pspCop0StateGet(COP0_STATE_STATUS) | mask);
    else
        pspCop0StateSet(COP0_STATE_STATUS, pspCop0StateGet(COP0_STATE_STATUS) & ~mask);
    sceKernelCpuResumeIntr(oldIntr);
    return ret;
}

/* Subroutine ReleaseContextHooks - Address 0x00001BE8 */
void ReleaseContextHooks()
{
    InterruptManagerForKernel_E790EAED(sub_091C, sub_091C);
}

/* Subroutine InterruptManagerForKernel_E790EAED - Address 0x00001C10 */
void InterruptManagerForKernel_E790EAED(s32 (*arg0)(), s32 (*arg1)())
{
    s32 oldIntr = sceKernelCpuSuspendIntr();

    /* Put "jal arg1" and "jal arg0" into the interrupt handler. */
    mod_0468 = 0x0C000000 + (((u32)arg1 & 0x0FFFFFFF) >> 2);
    pspCache(0x1A, &mod_0468);
    pspCache(0x08, &mod_0468);
    mod_0400 = 0x0C000000 + (((u32)arg0 & 0x0FFFFFFF) >> 2);
    pspCache(0x1A, &mod_0400);
    pspCache(0x08, &mod_0400);
    sceKernelCpuResumeIntr(oldIntr);
}

/* Subroutine sceKernelCallSubIntrHandler - Address 0x00001C84 */
s32 sceKernelCallSubIntrHandler(s32 intrNum, s32 subIntrNum, s32 arg2, s32 arg3)
{
    SubInterrupt *subIntr = &intInfo.intr[intrNum].subIntrs[subIntrNum];
    s32 handler = subIntr->handler;
    s32 oldGp;
    s32 ret;

    if ((u32)handler < 2)
        return SCE_ERROR_KERNEL_HANDLER_NOTFOUND;

    if (intInfo.monitorCbBefore != NULL) {
        if (!subIntr->noLogging)
            subIntr->numCalls++;
        intInfo.monitorCbBefore(intrNum, subIntrNum, arg2, subIntr->arg, arg3, handler, intInfo.opt2);
    }

    oldGp = pspGetGp();
    pspSetGp(subIntr->gp);
    if (handler < 0)
        ret = ((s32 (*)(s32, s32, s32))handler)(arg2, subIntr->arg, arg3);
    else
        ret = sceKernelCallUserIntrHandler(arg2, subIntr->arg, arg3, 0, handler, sceKernelGetUserIntrStack());
    pspSetGp(oldGp);

    if (intInfo.monitorCbAfter != NULL)
        intInfo.monitorCbAfter(intrNum, subIntrNum, arg2, subIntr->arg, arg3, ret, intInfo.opt2);
    return ret;
}

/* Subroutine sceKernelGetUserIntrStack - Address 0x00001DE4 */
s32 sceKernelGetUserIntrStack()
{
    if (intInfo.opt2 != 0)
        return *(s32 *)(pspCop0CtrlGet(COP0_CTRL_SP_KERNEL) + 180);
    return intInfo.intrStack;
}

/* Subroutine sceKernelRegisterSubIntrHandler - Address 0x00001E08 */
s32 sceKernelRegisterSubIntrHandler(u32 intrNum, s32 subIntrNum, void *handler, void *arg)
{
    Interrupt *intr;
    SubInterrupt *subIntr;
    s32 oldK1;
    s32 oldIntr;
    s32 isUserHandler = ((s32)handler >= 0);
    s32 ret = 0;

    if (intrNum >= NUM_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;

    oldK1 = pspShiftK1();
    oldIntr = sceKernelCpuSuspendIntr();
    intr = &intInfo.intr[intrNum];
    if (intr->handler == 0) {
        ret = SCE_ERROR_KERNEL_HANDLER_NOTFOUND;
        goto exit;
    }

    if (isUserHandler) {
        /* The original neither resumes the interrupts nor restores K1 here. */
        if (intInfo.intrStack == 0)
            return SCE_ERROR_KERNEL_INVALID_INTERRUPT;
        if (!intr->userMode) {
            ret = SCE_ERROR_KERNEL_INVALID_INTERRUPT;
            goto exit;
        }
    } else if (pspK1IsUserMode()) {
        ret = SCE_ERROR_KERNEL_INVALID_INTERRUPT;
        goto exit;
    }

    if (subIntrNum < 0 || subIntrNum >= intr->numSubIntrs) {
        ret = SCE_ERROR_KERNEL_INVALID_INTERRUPT;
        goto exit;
    }
    subIntr = &intr->subIntrs[subIntrNum];
    if (subIntr->handler != 0) {
        ret = SCE_ERROR_KERNEL_HANDLER_ALREADY_EXISTS;
        goto exit;
    }
    if (isUserHandler && !subIntr->userMode) {
        ret = SCE_ERROR_KERNEL_INVALID_INTERRUPT;
        goto exit;
    }

    if (intr->cb != NULL && intr->cb->cbRegBefore != NULL) {
        ret = intr->cb->cbRegBefore(intrNum, subIntrNum, handler, arg);
        if (ret != 0)
            goto exit;
    }
    subIntr->handler = (s32)handler;
    subIntr->gp = sceKernelGetModuleGPByAddressForKernel((u32)handler);
    subIntr->arg = (s32)arg;
    subIntr->numSubIntrs = 0;
    subIntr->level = NUM_INTR_LEVELS - 1;
    subIntr->noLogging = intr->noLogging;
    subIntr->unk31 = 1;
    if (intr->cb != NULL && intr->cb->cbRegAfter != NULL)
        ret = intr->cb->cbRegAfter(intrNum, subIntrNum, handler, arg);
    if (ret != 0)
        subIntr->handler = 0;

exit:
    sceKernelCpuResumeIntr(oldIntr);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceKernelReleaseSubIntrHandler - Address 0x0000201C */
s32 sceKernelReleaseSubIntrHandler(u32 intrNum, s32 subIntrNum)
{
    Interrupt *intr;
    SubInterrupt *subIntr;
    s32 oldK1;
    s32 oldIntr;
    s32 oldHandler;
    s32 ret = 0;

    if (intrNum >= NUM_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;

    oldK1 = pspShiftK1();
    oldIntr = sceKernelCpuSuspendIntr();
    intr = &intInfo.intr[intrNum];
    if (intr->handler == 0) {
        ret = SCE_ERROR_KERNEL_HANDLER_NOTFOUND;
        goto exit;
    }
    if (subIntrNum < 0 || subIntrNum >= intr->numSubIntrs) {
        ret = SCE_ERROR_KERNEL_INVALID_INTERRUPT;
        goto exit;
    }
    subIntr = &intr->subIntrs[subIntrNum];
    if (subIntr->handler == 0 || (subIntr->handler < 0 && pspK1IsUserMode())) {
        ret = SCE_ERROR_KERNEL_HANDLER_NOTFOUND;
        goto exit;
    }

    if (intr->cb != NULL && intr->cb->cbRelBefore != NULL) {
        ret = intr->cb->cbRelBefore(intrNum, subIntrNum);
        if (ret != 0)
            goto exit;
    }
    oldHandler = subIntr->handler;
    subIntr->handler = 0;
    if (intr->cb != NULL && intr->cb->cbRelAfter != NULL)
        ret = intr->cb->cbRelAfter(intrNum, subIntrNum);
    if (ret != 0)
        subIntr->handler = oldHandler;

exit:
    sceKernelCpuResumeIntr(oldIntr);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceKernelEnableSubIntr - Address 0x00002178 */
s32 sceKernelEnableSubIntr(u32 intrNum, s32 subIntrNum)
{
    Interrupt *intr;
    s32 oldK1;
    s32 oldIntr;
    s32 ret;

    if (intrNum >= NUM_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;

    oldK1 = pspShiftK1();
    oldIntr = sceKernelCpuSuspendIntr();
    intr = &intInfo.intr[intrNum];
    if (!isSubIntrValid(intr, subIntrNum))
        ret = SCE_ERROR_KERNEL_INVALID_INTERRUPT;
    else if (intr->handler == 0 || intr->cb == NULL || intr->cb->cbEnable == NULL)
        ret = SCE_ERROR_KERNEL_HANDLER_NOTFOUND;
    else
        ret = intr->cb->cbEnable(intrNum, subIntrNum);
    sceKernelCpuResumeIntr(oldIntr);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceKernelDisableSubIntr - Address 0x00002284 */
s32 sceKernelDisableSubIntr(u32 intrNum, s32 subIntrNum)
{
    Interrupt *intr;
    s32 oldK1;
    s32 oldIntr;
    s32 ret;

    if (intrNum >= NUM_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;

    oldK1 = pspShiftK1();
    oldIntr = sceKernelCpuSuspendIntr();
    intr = &intInfo.intr[intrNum];
    if (!isSubIntrValid(intr, subIntrNum))
        ret = SCE_ERROR_KERNEL_INVALID_INTERRUPT;
    else if (intr->handler == 0 || intr->cb == NULL || intr->cb->cbDisable == NULL)
        ret = SCE_ERROR_KERNEL_HANDLER_NOTFOUND;
    else
        ret = intr->cb->cbDisable(intrNum, subIntrNum);
    sceKernelCpuResumeIntr(oldIntr);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceKernelSuspendSubIntr - Address 0x00002390 */
s32 sceKernelSuspendSubIntr(u32 intrNum, s32 subIntrNum, s32 *enabled)
{
    Interrupt *intr;
    s32 oldK1;
    s32 oldIntr;
    s32 ret;

    if (intrNum >= NUM_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;

    oldK1 = pspShiftK1();
    if (!pspK1PtrOk(enabled)) {
        pspSetK1(oldK1);
        return SCE_ERROR_KERNEL_ILLEGAL_ADDR;
    }
    oldIntr = sceKernelCpuSuspendIntr();
    intr = &intInfo.intr[intrNum];
    if (!isSubIntrValid(intr, subIntrNum))
        ret = SCE_ERROR_KERNEL_INVALID_INTERRUPT;
    else if (intr->handler == 0 || intr->cb == NULL || intr->cb->cbSuspend == NULL) {
        ret = SCE_ERROR_KERNEL_HANDLER_NOTFOUND;
        if (enabled != NULL)
            *enabled = 0;
    } else
        ret = intr->cb->cbSuspend(intrNum, subIntrNum, enabled);
    sceKernelCpuResumeIntr(oldIntr);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceKernelResumeSubIntr - Address 0x000024D4 */
s32 sceKernelResumeSubIntr(u32 intrNum, s32 subIntrNum, s32 enabled)
{
    Interrupt *intr;
    s32 oldK1;
    s32 oldIntr;
    s32 ret;

    if (intrNum >= NUM_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;

    oldK1 = pspShiftK1();
    oldIntr = sceKernelCpuSuspendIntr();
    intr = &intInfo.intr[intrNum];
    if (!isSubIntrValid(intr, subIntrNum))
        ret = SCE_ERROR_KERNEL_INVALID_INTERRUPT;
    else if (intr->handler == 0 || intr->cb == NULL || intr->cb->cbResume == NULL)
        ret = SCE_ERROR_KERNEL_HANDLER_NOTFOUND;
    else
        ret = intr->cb->cbResume(intrNum, subIntrNum, enabled);
    sceKernelCpuResumeIntr(oldIntr);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceKernelIsSubInterruptOccured - Address 0x000025F0 */
s32 sceKernelIsSubInterruptOccured(u32 intrNum, s32 subIntrNum)
{
    Interrupt *intr;
    s32 oldK1;
    s32 oldIntr;
    s32 ret;

    if (intrNum >= NUM_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;

    oldK1 = pspShiftK1();
    oldIntr = sceKernelCpuSuspendIntr();
    intr = &intInfo.intr[intrNum];
    if (!isSubIntrValid(intr, subIntrNum))
        ret = SCE_ERROR_KERNEL_INVALID_INTERRUPT;
    else if (intr->handler == 0 || intr->cb == NULL || intr->cb->cbIsOccured == NULL)
        ret = SCE_ERROR_KERNEL_HANDLER_NOTFOUND;
    else
        ret = intr->cb->cbIsOccured(intrNum, subIntrNum);
    sceKernelCpuResumeIntr(oldIntr);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceKernelQueryIntrHandlerInfo - Address 0x000026FC */
s32 sceKernelQueryIntrHandlerInfo(u32 intrNum, s32 subIntrNum, SceIntrHandlerInfo *info)
{
    Interrupt *intr;
    s32 oldIntr;
    s32 enabled;

    if (intrNum >= NUM_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;
    if (info->size != sizeof(SceIntrHandlerInfo))
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT_ARGUMENT;

    oldIntr = sceKernelCpuSuspendIntr();
    intr = &intInfo.intr[intrNum];
    if (intr->numSubIntrs != 0) {
        if (subIntrNum >= 0 && subIntrNum < intr->numSubIntrs) {
            if (intr->subIntrs != NULL)
                intr = (Interrupt *)&intr->subIntrs[subIntrNum];
            else
                subIntrNum = 0;
        } else if (subIntrNum != -1) {
            sceKernelCpuResumeIntr(oldIntr);
            return SCE_ERROR_KERNEL_INVALID_INTERRUPT;
        }
    }

    info->handler = intr->handler;
    info->arg = intr->arg;
    info->gp = intr->gp;
    info->intrNum = intrNum;
    info->level = intr->level;
    if ((s32)intrNum < NUM_INTC_INTR) {
        info->enabled = isIntcIntrEnabled(intrNum);
        if (info->enabled && subIntrNum >= 0) {
            if (intr->handler == 0)
                info->enabled = 0;
            else if (intr->cb != NULL && intr->cb->cbSuspend != NULL && intr->cb->cbResume != NULL) {
                intr->cb->cbSuspend(intrNum, subIntrNum, &enabled);
                intr->cb->cbResume(intrNum, subIntrNum, enabled);
                info->enabled = (enabled != 0);
            }
        }
    } else {
        s32 status = pspCop0StateGet(COP0_STATE_STATUS);

        info->enabled = ((status & STATUS_IM & cpuIntrMask(intrNum)) != 0);
    }
    info->numSubIntrs = intr->numSubIntrs;
    info->numCalls = intr->numCalls;
    info->totalClockLo = intr->totalClockLo;
    info->totalClockHi = intr->totalClockHi;
    info->minClockLo = intr->minClockLo;
    info->minClockHi = intr->minClockHi;
    info->maxClockLo = intr->maxClockLo;
    info->maxClockHi = intr->maxClockHi;
    sceKernelCpuResumeIntr(oldIntr);
    return 0;
}

/* Subroutine sub_00002938 - Address 0x00002938 */
void *mymemset(void *dstVoid, u8 c, s32 n)
{
    u8 *dst = dstVoid;

    if (dst != NULL) {
        for (; n > 0; n--)
            *(dst++) = c;
    }
    return dstVoid;
}

/* Subroutine sub_00002968 - Address 0x00002968 */
void InterruptDisableInTable(u32 intrNum)
{
    s32 *ptr = &intInfo.enabledMask[0][intrNum >> 5];
    s32 i;

    for (i = 0; i < NUM_INTR_LEVELS; i++) {
        *ptr &= ~INTR_BIT(intrNum);
        ptr += 2;
    }
}

/* Subroutine sub_000029B0 - Address 0x000029B0 */
void sub_29B0(u32 intrNum)
{
    s32 level = intInfo.intr[intrNum].level;
    s32 *ptr = &intInfo.enabledMask[level][intrNum >> 5];

    for (; level < NUM_INTR_LEVELS; level++) {
        *ptr |= INTR_BIT(intrNum);
        ptr += 2;
    }
    if (!sceKernelIsIntrContext())
        sub_10A8(intInfo.enabledMask[NUM_INTR_LEVELS - 1]);
}

/* Subroutine sub_00002A40 - Address 0x00002A40 */
void AllLevelInterruptDisable(u32 intrNum)
{
    s32 *ptr = &intInfo.enabledMask[0][intrNum >> 5];
    s32 mask = ~INTR_BIT(intrNum);
    s32 state[2];
    s32 i;

    /* This includes the 8 masks after the levels. */
    for (i = 0; i < NUM_INTR_LEVELS + 8; i++) {
        *ptr &= mask;
        ptr += 2;
    }
    sub_1080(state);
    state[intrNum >> 5] &= mask;
    sub_10A8(state);
}

/* Subroutine sceKernelSetPrimarySyscallHandler - Address 0x00002AC8 */
s32 sceKernelSetPrimarySyscallHandler(s32 syscallId, void (*syscall)())
{
    s32 oldIntr = sceKernelCpuSuspendIntr();

    if (syscallId <= 0 || syscallId * 4 > g_syscallTable.funcTableSize + g_syscallTable.seed) {
        sceKernelCpuResumeIntr(oldIntr);
        return SCE_ERROR_KERNEL_INVALID_SYSCALL_ID;
    }
    if (g_syscallTable.syscalls[syscallId] != g_syscallTable.syscalls[0]) {
        sceKernelCpuResumeIntr(oldIntr);
        return SCE_ERROR_KERNEL_SYSCALL_HANDLER_ALREADY_EXISTS;
    }
    if ((s32)syscall >= 0) {
        sceKernelCpuResumeIntr(oldIntr);
        return SCE_ERROR_KERNEL_ILLEGAL_ADDR;
    }
    g_syscallTable.syscalls[syscallId] = syscall;
    pspCache(0x1A, &g_syscallTable.syscalls[syscallId]);
    sceKernelCpuResumeIntr(oldIntr);
    return 0;
}

/* Subroutine module_reboot_before - Address 0x00002BA0 */
s32 IntrManTerminate(void *arg0 __attribute__((unused)), s32 arg1 __attribute__((unused)),
                     s32 arg2 __attribute__((unused)), s32 arg3 __attribute__((unused)))
{
    pspCop0StateSet(COP0_STATE_STATUS, pspCop0StateGet(COP0_STATE_STATUS) & 0xFFFF7BFF);
    sceKernelReleaseIntrHandler(INTR_CPU_TIMER);
    sceKernelReleaseExceptionHandler(EXCEP_INT, (void *)intrExcepHandler);
    sceKernelReleaseExceptionHandler(EXCEP_INT, (void *)intrExcepHandler2);
    sceKernelReleaseExceptionHandler(EXCEP_SYS, (void *)syscallExcepHandler);
    return 0;
}

/* Subroutine sceKernelCpuEnableIntr - Address 0x00002C04 */
void sceKernelCpuEnableIntr()
{
    asm("mtic %0, $0" : : "r" (1));
}

/* Subroutine InterruptManagerForKernel_6FCBA912 - Address 0x00002C14 */
s32 InterruptManagerForKernel_6FCBA912(s32 set)
{
    intInfo.opt = (set == 0);
    return 0;
}

/* Subroutine sceKernelClearIntrLogging - Address 0x00002C28 */
s32 sceKernelClearIntrLogging(u32 intrNum)
{
    Interrupt *intr;
    s32 oldIntr;

    if (intrNum >= NUM_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;

    oldIntr = sceKernelCpuSuspendIntr();
    intr = &intInfo.intr[intrNum];
    intr->minClockLo = -1;
    intr->minClockHi = -1;
    intr->maxClockLo = 0;
    intr->maxClockHi = 0;
    intr->totalClockLo = 0;
    intr->totalClockHi = 0;
    intr->numCalls = 0;
    sceKernelCpuResumeIntr(oldIntr);
    return 0;
}

/* Subroutine sceKernelIsInterruptOccurred - Address 0x00002CAC */
s32 sceKernelIsInterruptOccurred(u32 intrNum)
{
    u32 state[2];

    if (intrNum >= NUM_INTC_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;
    sub_1050((s32 *)state);
    return (state[intrNum >> 5] >> (intrNum & 0x1F)) & 1;
}

/* Subroutine sceKernelDisableIntr - Address 0x00002D08 */
s32 sceKernelDisableIntr(u32 intrNum)
{
    return sceKernelSuspendIntr(intrNum, NULL);
}

/* Subroutine RegisterSubIntrruptMonitor - Address 0x00002D24 */
void RegisterSubIntrruptMonitor(MonitorCb before, MonitorCb after)
{
    intInfo.monitorCbBefore = before;
    intInfo.monitorCbAfter = after;
}

/* Subroutine ReleaseSubIntrruptMonitor - Address 0x00002D38 */
void ReleaseSubIntrruptMonitor()
{
    intInfo.monitorCbBefore = NULL;
    intInfo.monitorCbAfter = NULL;
}

/* Subroutine UnSupportIntr - Address 0x00002D4C */
s32 UnSupportIntr(u32 intrNum)
{
    s32 oldIntr;

    if (intrNum >= NUM_INTC_INTR)
        return SCE_ERROR_KERNEL_INVALID_INTERRUPT;

    oldIntr = sceKernelCpuSuspendIntr();
    sceKernelSuspendIntr(intrNum, NULL);
    intInfo.intr[intrNum].handler = INTR_UNSUPPORTED;
    intInfo.intr[intrNum].level = 0;
    sceKernelCpuResumeIntr(oldIntr);
    return 0;
}

/* Subroutine InterruptManagerForKernel_8DFBD787 - Address 0x00002DD0 */
s32 InterruptManagerForKernel_8DFBD787()
{
    s32 ret = 0;

    if (intInfo.opt2 != 0) {
        s32 *tcb = (s32 *)pspCop0CtrlGet(COP0_CTRL_TCB);

        if (tcb != NULL)
            ret = *tcb;
    }
    return ret;
}

/* Subroutine QueryIntrHandlerInfoForUser - Address 0x00002DF4 */
s32 QueryIntrHandlerInfoForUser()
{
    return SCE_ERROR_KERNEL_ERROR;
}

/* Subroutine sceKernelRegisterUserSpaceIntrStack - Address 0x00002E00 */
s32 sceKernelRegisterUserSpaceIntrStack(s32 addr, s32 size, s32 arg2)
{
    s32 oldIntr;
    s32 ret;

    if (size != USER_INTR_STACK_SIZE)
        return SCE_ERROR_INVALID_SIZE;

    oldIntr = sceKernelCpuSuspendIntr();
    if (intInfo.intrStack != 0)
        ret = SCE_ERROR_KERNEL_STACK_ALREADY_SET;
    else if (addr < 0 || arg2 < 0)
        ret = SCE_ERROR_KERNEL_INVALID_STACK_ADDRESS;
    else {
        ret = 0;
        intInfo.intrStack = addr + USER_INTR_STACK_SIZE;
        intInfo.intrStackArg = arg2;
    }
    sceKernelCpuResumeIntr(oldIntr);
    return ret;
}

/* Subroutine sceKernelGetCpuClockCounter - Address 0x00002E94 */
s32 sceKernelGetCpuClockCounter()
{
    return pspCop0StateGet(COP0_STATE_COUNT);
}

/* Subroutine sceKernelGetCpuClockCounterWide - Address 0x00002EA0 */
u64 sceKernelGetCpuClockCounterWide()
{
    s32 oldIntr = sceKernelCpuSuspendIntr();
    u32 count = pspCop0StateGet(COP0_STATE_COUNT);
    u32 hi = intInfo.clockCounterHi;

    /* The timer interrupt which increments the high word (sub_0000 in start.S) may still be pending. */
    if (count < intInfo.clockCounterLo)
        hi++;
    else
        intInfo.clockCounterLo = count;
    sceKernelCpuResumeIntr(oldIntr);
    return ((u64)hi << 32) | count;
}

/* Subroutine InterruptManagerForKernel_6DDA4D7B - Address 0x00002F0C */
u32 InterruptManagerForKernel_6DDA4D7B()
{
    return intInfo.clockCounterLo;
}

/* Subroutine InterruptManagerForKernel_E6FB16E3 - Address 0x00002F18 */
u32 InterruptManagerForKernel_E6FB16E3()
{
    return intInfo.clockCounterHi;
}

/* Subroutine sceKernelRegisterSystemCallTable - Address 0x00002F24 */
s32 sceKernelRegisterSystemCallTable(SceSyscallTable *newMap)
{
    SceSyscallTable *cur;
    SceSyscallTable *prev;
    s32 oldIntr;

    if (newMap->next != NULL)
        return SCE_ERROR_KERNEL_SYSCALLTABLE_ALREADY_REGISTERED;
    if (newMap->funcTableSize < 0 || newMap->tableSize - (s32)sizeof(SceSyscallTable) < newMap->funcTableSize)
        return SCE_ERROR_KERNEL_INVALID_SYSCALLTABLE;

    oldIntr = sceKernelCpuSuspendIntr();
    prev = &g_syscallTable;
    cur = g_syscallTable.next;
    while (cur->seed != 0) {
        prev = cur;
        cur = cur->next;
    }
    newMap->next = cur;
    prev->next = newMap;
    pspCop0CtrlSet(COP0_CTRL_SC_TABLE, (s32)g_syscallTable.next);
    sceKernelCpuResumeIntr(oldIntr);
    return 0;
}

/* Subroutine sceKernelQuerySystemCall - Address 0x00002FD8 */
s32 sceKernelQuerySystemCall(void (*sysc)())
{
    SceSyscallTable *cur;
    s32 count;
    s32 i;

    for (cur = &g_syscallTable; cur != NULL; cur = cur->next) {
        count = (cur->tableSize - (s32)sizeof(SceSyscallTable)) / 4;
        for (i = 0; i < count; i++) {
            void (*func)() = (void *)((s32)cur->syscalls[i] | 0x80000000);

            if (func == sysc) {
                cur->syscalls[i] = func;
                return cur->seed / 4 + i;
            }
        }
    }
    return -1;
}

/* Subroutine InterruptManagerForKernel_E526B767 - Address 0x00003058 */
void InterruptManagerForKernel_E526B767(s32 arg)
{
    if (arg == 0)
        mod_0E48 = 0x42000018; // eret
    if (arg == 1)
        mod_0E50 = 0x00005821; // move $t3, $zr
}

/* Subroutine sub_0000308C - Address 0x0000308C */
s32 SuspendIntc(s32 unk __attribute__((unused)), void *param __attribute__((unused)))
{
    s32 state[2];

    intInfo.count = pspCop0StateGet(COP0_STATE_COUNT);
    intInfo.compare = pspCop0StateGet(COP0_STATE_COMPARE);
    sub_1080(intInfo.intcState);
    mymemset(state, 0, sizeof(state));
    sub_10A8(state);
    return 0;
}

/* Subroutine sub_000030DC - Address 0x000030DC */
s32 ResumeIntc(s32 unk __attribute__((unused)), void *param __attribute__((unused)))
{
    sub_10A8(intInfo.intcState);
    pspCop0StateSet(COP0_STATE_COMPARE, intInfo.compare);
    pspCop0StateSet(COP0_STATE_COUNT, intInfo.count);
    return 0;
}
