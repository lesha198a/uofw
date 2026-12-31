#include <sysmem_sysclib.h>

#include "kdebug.h"
#include "partition.h"

/* Subroutine sceKernelApiEvaluationInit - Address 0x0000A17C */
s32 sceKernelApiEvaluationInit()
{
    return 0;
}

/* Subroutine sceKernelRegisterApiEvaluation - Address 0x0000A184 */
s32 sceKernelRegisterApiEvaluation()
{
    return SCE_ERROR_KERNEL_ERROR;
}

/* Subroutine sceKernelApiEvaliationAddData - Address 0x0000A190 */
s32 sceKernelApiEvaliationAddData()
{
    return 0;
}

/* Subroutine sceKernelApiEvaluationReport - Address 0x0000A198 */
s32 sceKernelApiEvaluationReport()
{
    return 0;
}

/* Subroutine sceKernelSetGcovFunction - Address 0x0000A1A0 */
s32 sceKernelSetGcovFunction()
{
    return 0;
}

/* Subroutine sceKernelCallGcovFunction - Address 0x0000A1A8 */
s32 sceKernelCallGcovFunction()
{
    return 0;
}

/* Subroutine sceKernelSetGprofFunction - Address 0x0000A1B0 */
s32 sceKernelSetGprofFunction()
{
    return 0;
}

/* Subroutine sceKernelCallGprofFunction - Address 0x0000A1B8 */
s32 sceKernelCallGprofFunction()
{
    return 0;
}

/* Subroutine sceKernelCheckDebugHandler - Address 0x0000A1C0 */
int sceKernelCheckDebugHandler()
{
    SceSysmemMemoryPartition *part = MpidToCB(3);
    return _CheckDebugHandler((void *)part->addr, part->size);
}

