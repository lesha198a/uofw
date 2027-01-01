/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceVideocodec_Driver (videocodec_260.prx): thin kernel front end to the Media Engine video decoder of me_wrapper
 * (sceMeVideo_driver). Every call checks the codec context and its buffers against the caller's privilege, writes
 * back / invalidates the data cache over the buffers the ME reads or writes, then forwards the request to the ME
 * and maps its result to an error code.
 */

#include <common_imp.h>

#include <avcodec_videocodec.h>
#include <sysmem_utils_kernel.h>
#include <video/lib_mpeg.h>

SCE_MODULE_INFO("sceVideocodec_Driver", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_START
    | SCE_MODULE_ATTR_EXCLUSIVE_LOAD, 1, 3);
SCE_SDK_VERSION(SDK_VERSION);

/* Written to info->magic before the context is first passed to the ME. */
#define VIDEOCODEC_MAGIC        0x05100601

/* Size the original checks for the codec context. */
#define VIDEOCODEC_INFO_SIZE    96

/* Sizes of the buffers in the codec context. */
#define VIDEOCODEC_UNK16_SIZE(type) ((type) != 0 ? 0x100 : 0x28)
#define VIDEOCODEC_UNK44_ENTRY_SIZE 0x2C
#define VIDEOCODEC_UNK48_SIZE       100
#define VIDEOCODEC_UNK56_ENTRY_SIZE 0x148
#define VIDEOCODEC_SEI_SIZE         0xA4
#define VIDEOCODEC_UNK84_SIZE       0x10

/* Flags of info->unk52 */
#define VIDEOCODEC_FLAG_SEI     0x80000000 /* info->unk80 is used */
#define VIDEOCODEC_FLAG_UNK84   0x40000000 /* info->unk84 is used */

/* Memory below 4 MiB (physical) is the ME's: the CPU does not cache it. */
#define VIDEOCODEC_IS_ME_MEM(addr) (((u32)(addr) & 0x1FFFFFFF) < 0x400000)

/* sceMeVideo_driver / sceMeMemory_driver / sceMePower_driver (me_wrapper) */
s32 sceMeVideo_driver_C441994C(u32 type, SceVideocodecCodec *info);
s32 sceMeVideo_driver_E8CD3C75(u32 type, SceVideocodecCodec *info);
s32 sceMeVideo_driver_8768915D(u32 type, SceVideocodecCodec *info);
s32 sceMeVideo_driver_4D78330C(u32 type, SceVideocodecCodec *info);
s32 sceMeVideo_driver_8DD56014(u32 type, SceVideocodecCodec *info);
s32 sceMeVideo_driver_6D68B223(u32 type, u32 cmd, SceVideocodecCodec *info);
void *sceMeCalloc(s32 num, s32 size);
void sceMeFree(void *ptr);
s32 sceMePower_driver_984E2608(s32 arg);
s32 sceMePowerControlAvcPower(s32 on);

static s32 videocodecCheckInfo(SceVideocodecCodec *info, u32 type);
static s32 videocodecCheckInit(SceVideocodecCodec *info, u32 type);
static void videocodecFlushInit(SceVideocodecCodec *info, u32 type);
static s32 videocodecCheckDecode(SceVideocodecCodec *info, u32 type);
static void videocodecFlushDecode(SceVideocodecCodec *info, u32 type);
static void videocodecInvalidateOutput(SceVideocodecCodec *info, u32 type);
static s32 videocodecCheckStop(SceVideocodecCodec *info, u32 type);
static void videocodecFlushStop(SceVideocodecCodec *info, u32 type);
static s32 videocodecCheckDelete(SceVideocodecCodec *info, u32 type);

/* Results -4..-1 of the ME functions, followed by 0 for success. */
static const s32 g_meErrors[] = {
    SCE_MPEG_ERROR_VIDEO_FATAL, SCE_MPEG_ERROR_VIDEO_ERROR, SCE_MPEG_ERROR_VIDEO_UNMATCHED_VERSION,
    SCE_MPEG_ERROR_VIDEO_INVALID_VALUE, 0
};

/* Any result outside -4..0 is reported as SCE_MPEG_ERROR_VIDEO_FATAL. */
static inline s32 videocodecMeError(s32 ret)
{
    if ((u32)(ret - 1) < (u32)-5)
        ret = -4;
    return g_meErrors[ret + 4];
}

/* Subroutine sceVideocodecGetEDRAM - Address 0x00000000 */
s32 sceVideocodecGetEDRAM(SceVideocodecCodec *info)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = SCE_ERROR_PRIV_REQUIRED;
    if (pspK1StaBufOk(info, VIDEOCODEC_INFO_SIZE)) {
        ret = SCE_MPEG_ERROR_VIDEO_INVALID_VALUE;
        if (info->allocMem == NULL) {
            /* aligned to 64 bytes */
            info->allocMem = sceMeCalloc((info->edramSize + 63) | 63, 1);
            if (info->allocMem != NULL) {
                info->edramAddr = (void *)(((u32)info->allocMem + 63) & ~63);
                ret = SCE_ERROR_OK;
            }
        }
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceVideocodecReleaseEDRAM - Address 0x000000A0 */
s32 sceVideocodecReleaseEDRAM(SceVideocodecCodec *info)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = SCE_ERROR_PRIV_REQUIRED;
    if (pspK1StaBufOk(info, VIDEOCODEC_INFO_SIZE)) {
        ret = SCE_MPEG_ERROR_VIDEO_INVALID_VALUE;
        if (info->allocMem != NULL) {
            sceMeFree(info->allocMem);
            info->allocMem = NULL;
            info->edramAddr = NULL;
            ret = SCE_ERROR_OK;
        }
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceVideocodecOpen - Address 0x00000120 */
s32 sceVideocodecOpen(SceVideocodecCodec *info, u32 type)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = videocodecCheckInfo(info, type);
    if (ret == SCE_ERROR_OK) {
        info->magic = VIDEOCODEC_MAGIC;
        sceKernelDcacheWritebackInvalidateRange(info->unk16, VIDEOCODEC_UNK16_SIZE(type));
        ret = sceMeVideo_driver_C441994C(type, info);
        if (ret != 0) {
            /* the ME did not take the decoder: power the AVC block down again */
            sceMePower_driver_984E2608(0);
            sceMePowerControlAvcPower(0);
        }
        ret = videocodecMeError(ret);
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceVideocodecSetMemory - Address 0x000001E8 */
s32 sceVideocodecSetMemory(SceVideocodecCodec *info, u32 type)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = videocodecCheckInfo(info, type);
    if (ret >= 0 && !pspK1PtrOk(info->unk12))
        ret = SCE_ERROR_PRIV_REQUIRED;
    /* only type 0 needs it */
    if (ret == SCE_ERROR_OK && type == 0) {
        sceKernelDcacheWritebackInvalidateRange(info->unk16, VIDEOCODEC_UNK16_SIZE(0));
        ret = videocodecMeError(sceMeVideo_driver_6D68B223(0, 1, info));
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceVideocodecScanHeader - Address 0x0000029C */
s32 sceVideocodecScanHeader(SceVideocodecCodec *info, u32 type)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    if (!pspK1StaBufOk(info, VIDEOCODEC_INFO_SIZE) || !pspK1StaBufOk(info->unk16, VIDEOCODEC_UNK16_SIZE(1))
        || !pspK1DynBufOk(info->unk36, info->unk40) || !pspK1PtrOk(info->unk12)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    /* types 1 and 2 only */
    if (type - 1 >= 2) {
        pspSetK1(oldK1);
        return SCE_MPEG_ERROR_VIDEO_INVALID_VALUE;
    }
    sceKernelDcacheWritebackInvalidateRange(info->unk16, VIDEOCODEC_UNK16_SIZE(1));
    if (!VIDEOCODEC_IS_ME_MEM(info->unk36))
        sceKernelDcacheWritebackInvalidateRange(info->unk36, info->unk40);
    ret = videocodecMeError(sceMeVideo_driver_6D68B223(type, 2, info));
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceVideocodecGetVersion - Address 0x000003CC */
s32 sceVideocodecGetVersion(SceVideocodecCodec *info, u32 type)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = SCE_ERROR_PRIV_REQUIRED;
    if (pspK1StaBufOk(info, VIDEOCODEC_INFO_SIZE)) {
        ret = SCE_MPEG_ERROR_VIDEO_INVALID_VALUE;
        if (type < 3)
            ret = videocodecMeError(sceMeVideo_driver_6D68B223(type, 3, info));
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceVideocodecGetSEI - Address 0x0000045C */
s32 sceVideocodecGetSEI(SceVideocodecCodec *info, u32 type)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = SCE_MPEG_ERROR_VIDEO_INVALID_VALUE;
    /* type 0 only */
    if (type == 0) {
        ret = videocodecCheckInfo(info, 0);
        if (ret == SCE_ERROR_OK && (!pspK1StaBufOk(info->unk80, VIDEOCODEC_SEI_SIZE) || !pspK1PtrOk(info->unk12)))
            ret = SCE_ERROR_PRIV_REQUIRED;
        if (ret == SCE_ERROR_OK) {
            sceKernelDcacheWritebackInvalidateRange(info->unk16, VIDEOCODEC_UNK16_SIZE(0));
            sceKernelDcacheInvalidateRange(info->unk80, 0xC0);
            ret = videocodecMeError(sceMeVideo_driver_6D68B223(0, 5, info));
        }
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceVideocodecEndEntry - Address 0x00000540 */
s32 sceVideocodecEndEntry(void)
{
    sceMePower_driver_984E2608(0);
    sceMePowerControlAvcPower(0);
    return SCE_ERROR_OK;
}

/* Subroutine sceVideocodecInit - Address 0x00000568 */
s32 sceVideocodecInit(SceVideocodecCodec *info, u32 type)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = videocodecCheckInit(info, type);
    if (ret != SCE_ERROR_OK)
        goto end;
    videocodecFlushInit(info, type);
    ret = videocodecMeError(sceMeVideo_driver_E8CD3C75(type, info));
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceVideocodecDecode - Address 0x000005F0 */
s32 sceVideocodecDecode(SceVideocodecCodec *info, u32 type)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = videocodecCheckDecode(info, type);
    if (ret != SCE_ERROR_OK)
        goto end;
    videocodecFlushDecode(info, type);
    videocodecInvalidateOutput(info, type);
    ret = videocodecMeError(sceMeVideo_driver_8768915D(type, info));
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceVideocodecStop - Address 0x00000684 */
s32 sceVideocodecStop(SceVideocodecCodec *info, u32 type)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    ret = videocodecCheckStop(info, type);
    if (ret != SCE_ERROR_OK)
        goto end;
    videocodecFlushStop(info, type);
    videocodecInvalidateOutput(info, type);
    ret = videocodecMeError(sceMeVideo_driver_4D78330C(type, info));
end:
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceVideocodecDelete - Address 0x00000718 */
s32 sceVideocodecDelete(SceVideocodecCodec *info, u32 type)
{
    s32 oldK1;
    s32 ret;

    oldK1 = pspShiftK1();
    /* Note: the original returns 1, not the error code, when a check fails. */
    ret = (videocodecCheckDelete(info, type) != SCE_ERROR_OK);
    if (ret == 0) {
        sceKernelDcacheWritebackInvalidateRange(info->unk16, VIDEOCODEC_UNK16_SIZE(type));
        ret = videocodecMeError(sceMeVideo_driver_8DD56014(type, info));
    }
    pspSetK1(oldK1);
    return ret;
}

/* Checks the context and its unk16 buffer, and the type. */
/* Subroutine sub_000007A8 - Address 0x000007A8 */
static s32 videocodecCheckInfo(SceVideocodecCodec *info, u32 type)
{
    s32 size;

    if (!pspK1StaBufOk(info, VIDEOCODEC_INFO_SIZE))
        return SCE_ERROR_PRIV_REQUIRED;
    size = 0x28;
    if (type != 0) {
        if (type >= 3)
            return SCE_MPEG_ERROR_VIDEO_INVALID_VALUE;
        size = 0x100;
    }
    if (!pspK1DynBufOk(info->unk16, size))
        return SCE_ERROR_PRIV_REQUIRED;
    return SCE_ERROR_OK;
}

/* Subroutine sub_0000080C - Address 0x0000080C */
static s32 videocodecCheckInit(SceVideocodecCodec *info, u32 type)
{
    s32 size;

    if (!pspK1StaBufOk(info, VIDEOCODEC_INFO_SIZE) || !pspK1DynBufOk(info->edramAddr, info->edramSize)
        || !pspK1DynBufOk(info->unk28, info->unk32))
        return SCE_ERROR_PRIV_REQUIRED;
    size = 0x28;
    if (type != 0) {
        if (type >= 3)
            return SCE_MPEG_ERROR_VIDEO_INVALID_VALUE;
        size = 0x100;
    }
    if (!pspK1DynBufOk(info->unk16, size))
        return SCE_ERROR_PRIV_REQUIRED;
    return SCE_ERROR_OK;
}

/* Subroutine sub_000008B0 - Address 0x000008B0 */
static void videocodecFlushInit(SceVideocodecCodec *info, u32 type)
{
    sceKernelDcacheWritebackInvalidateRange(info->unk16, VIDEOCODEC_UNK16_SIZE(type));
    if (!VIDEOCODEC_IS_ME_MEM(info->edramAddr))
        sceKernelDcacheWritebackInvalidateRange(info->edramAddr, info->edramSize);
    sceKernelDcacheWritebackInvalidateRange(info->unk28, info->unk32);
}

/* Subroutine sub_00000924 - Address 0x00000924 */
static s32 videocodecCheckDecode(SceVideocodecCodec *info, u32 type)
{
    s32 size;

    if (!pspK1StaBufOk(info, VIDEOCODEC_INFO_SIZE) || !pspK1PtrOk(info->unk12)
        || !pspK1DynBufOk(info->edramAddr, info->edramSize) || !pspK1DynBufOk(info->unk28, info->unk32)
        || !pspK1DynBufOk(info->unk36, info->unk40))
        return SCE_ERROR_PRIV_REQUIRED;
    size = 0x28;
    if (type != 0) {
        if (type >= 3)
            return SCE_MPEG_ERROR_VIDEO_INVALID_VALUE;
        size = 0x100;
    }
    if (!pspK1StaBufOk(info->unk16, size))
        return SCE_ERROR_PRIV_REQUIRED;
    if (type != 0)
        return SCE_ERROR_OK;

    /* type 0: decoded-frame output buffers */
    if (!pspK1DynBufOk(info->unk44, info->unk60 * VIDEOCODEC_UNK44_ENTRY_SIZE)
        || !pspK1StaBufOk(info->unk48, VIDEOCODEC_UNK48_SIZE))
        return SCE_ERROR_PRIV_REQUIRED;
    if (info->unk56 != NULL && !pspK1DynBufOk(info->unk56, info->unk60 * VIDEOCODEC_UNK56_ENTRY_SIZE))
        return SCE_ERROR_PRIV_REQUIRED;
    if ((info->unk52 & VIDEOCODEC_FLAG_SEI) && info->unk80 != NULL
        && !pspK1StaBufOk(info->unk80, VIDEOCODEC_SEI_SIZE))
        return SCE_ERROR_PRIV_REQUIRED;
    if ((info->unk52 & VIDEOCODEC_FLAG_UNK84) && info->unk84 != NULL
        && !pspK1StaBufOk(info->unk84, VIDEOCODEC_UNK84_SIZE))
        return SCE_ERROR_PRIV_REQUIRED;
    return SCE_ERROR_OK;
}

/* Subroutine sub_00000AE0 - Address 0x00000AE0 */
static void videocodecFlushDecode(SceVideocodecCodec *info, u32 type)
{
    if (!VIDEOCODEC_IS_ME_MEM(info->unk36))
        sceKernelDcacheWritebackInvalidateRange(info->unk36, info->unk40);
    if (type != 0) {
        if (!VIDEOCODEC_IS_ME_MEM(info->edramAddr))
            sceKernelDcacheWritebackInvalidateRange(info->edramAddr, info->edramSize);
        sceKernelDcacheWritebackInvalidateRange(info->unk28, info->unk32);
    }
    sceKernelDcacheWritebackInvalidateRange(info->unk16, VIDEOCODEC_UNK16_SIZE(type));
}

/* Drops the cached lines of the buffers the ME writes (type 0 only). */
/* Subroutine sub_00000B8C - Address 0x00000B8C */
static void videocodecInvalidateOutput(SceVideocodecCodec *info, u32 type)
{
    if (type != 0)
        return;
    sceKernelDcacheInvalidateRange(info->unk44, (info->unk60 * VIDEOCODEC_UNK44_ENTRY_SIZE + 63) & ~63);
    sceKernelDcacheInvalidateRange(info->unk48, 64);
    if (info->unk56 != NULL)
        sceKernelDcacheInvalidateRange(info->unk56, (info->unk60 * VIDEOCODEC_UNK56_ENTRY_SIZE + 63) & ~63);
    if ((info->unk52 & VIDEOCODEC_FLAG_SEI) && info->unk80 != NULL)
        sceKernelDcacheInvalidateRange(info->unk80, 0xC0);
}

/* Subroutine sub_00000C38 - Address 0x00000C38 */
static s32 videocodecCheckStop(SceVideocodecCodec *info, u32 type)
{
    s32 size;

    if (!pspK1StaBufOk(info, VIDEOCODEC_INFO_SIZE) || !pspK1PtrOk(info->unk12))
        return SCE_ERROR_PRIV_REQUIRED;
    size = 0x28;
    if (type != 0) {
        if (type >= 3)
            return SCE_MPEG_ERROR_VIDEO_INVALID_VALUE;
        size = 0x100;
    }
    if (!pspK1StaBufOk(info->unk16, size))
        return SCE_ERROR_PRIV_REQUIRED;
    if (type != 0)
        return SCE_ERROR_OK;

    if (!pspK1DynBufOk(info->unk44, info->unk60 * VIDEOCODEC_UNK44_ENTRY_SIZE)
        || !pspK1StaBufOk(info->unk48, VIDEOCODEC_UNK48_SIZE))
        return SCE_ERROR_PRIV_REQUIRED;
    if (info->unk56 != NULL && !pspK1DynBufOk(info->unk56, info->unk60 * VIDEOCODEC_UNK56_ENTRY_SIZE))
        return SCE_ERROR_PRIV_REQUIRED;
    return SCE_ERROR_OK;
}

/* Subroutine sub_00000D2C - Address 0x00000D2C */
static void videocodecFlushStop(SceVideocodecCodec *info, u32 type)
{
    if (type != 0 && !VIDEOCODEC_IS_ME_MEM(info->edramAddr))
        sceKernelDcacheWritebackInvalidateRange(info->edramAddr, info->edramSize);
    sceKernelDcacheWritebackInvalidateRange(info->unk16, VIDEOCODEC_UNK16_SIZE(type));
}

/* Subroutine sub_00000D94 - Address 0x00000D94 */
static s32 videocodecCheckDelete(SceVideocodecCodec *info, u32 type)
{
    s32 ret;

    ret = videocodecCheckInfo(info, type);
    if (ret < 0)
        return ret;
    if (pspK1PtrOk(info->unk12))
        return ret;
    return SCE_ERROR_PRIV_REQUIRED;
}
