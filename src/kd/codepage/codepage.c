/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * Code page service: loads the conversion tables of a code page from flash0:/codepage/cptbl.dat
 * and converts strings between that code page, UTF-8 and UTF-16.
 */

#include <common_imp.h>
#include <iofilemgr_kernel.h>
#include <sysmem_sysclib.h>
#include <threadman_kernel.h>

#include "codepage_int.h"

SCE_MODULE_INFO("sceCodepage_Service", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_CANT_STOP
    | SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 1);
SCE_SDK_VERSION(SDK_VERSION);

static s32 g_initialized; // 0x3490
static SceCodepageInfo g_info; // 0x3494
static SceCodepageOps g_ops; // 0x34C4
static SceCodepageBufs g_bufs; // 0x34E0
static SceCodepageTableEntry g_table[CODEPAGE_TABLE_ENTRIES]; // 0x3500

static s32 codepageInit(void);
static s32 codepageLoadTable(void);
static s32 codepageReadCb(void *arg);
static s32 sbcsIsValidChar(u32 c);
static s32 cp932CheckChar(u32 c);
static s32 cp936CheckChar(u32 c);
static s32 cp950CheckChar(u32 c);
static s32 cp949CheckChar(u32 c);

/* Subroutine codepageInit - Address 0x00000000 */
static s32 codepageInit(void)
{
    s32 ret = 0;

    if (!g_initialized) {
        memset(g_table, 0, sizeof(g_table));
        ret = codepageLoadTable();
        if (ret == 0)
            g_initialized = 1;
    }
    return ret;
}

/* Subroutine codepageLoadTable - Address 0x00000064 */
static s32 codepageLoadTable(void)
{
    SceUID fd = sceIoOpen("flash0:/codepage/cptbl.dat", SCE_O_RDONLY, 0);

    if (fd < 0)
        return -1;
    if (sceIoRead(fd, g_table, sizeof(g_table)) != sizeof(g_table)) {
        sceIoClose(fd);
        return -2;
    }
    sceIoClose(fd);
    return 0;
}

/* Subroutine codepageReadCb - Address 0x000000E0 */
static s32 codepageReadCb(void *arg)
{
    SceCodepageReadArg *readArg = arg;

    if ((s32)sceIoLseek(readArg->fd, readArg->offset, SCE_SEEK_SET) < 0)
        return -5;
    if ((SceSize)sceIoRead(readArg->fd, readArg->buf, readArg->size) != readArg->size)
        return -6;
    return 0;
}

/* Subroutine sceCodepage_driver_67C9F297 - Address 0x00000144 */
s32 sceCodepage_driver_67C9F297(s32 codepage, SceCodepageInfo *info)
{
    s32 ret;
    s32 i;

    ret = codepageInit();
    if (ret != 0)
        return ret;
    if (info == NULL)
        return -4;

    for (i = 0; i < CODEPAGE_TABLE_ENTRIES; i++) {
        if (g_table[i].codepage == codepage)
            break;
    }
    if (i == CODEPAGE_TABLE_ENTRIES)
        return -3;

    info->codepage = codepage;
    info->defaultUcs = 0;
    info->defaultMb = 0;
    info->index = i;
    info->size0 = 0;
    info->size1 = 0;
    info->mbTblSize = g_table[i].mbTblSize;
    info->upperTblSize = g_table[i].upperTblSize;
    info->buf0 = NULL;
    info->buf1 = NULL;
    info->mbTbl = NULL;
    info->upperTbl = NULL;
    return 0;
}

/* Subroutine sceCodepage_driver_5692BD39 - Address 0x00000210 */
s32 sceCodepage_driver_5692BD39(SceCodepageInfo *info)
{
    SceCodepageReadArg arg;
    SceUID fd;
    s32 ret;

    if (info == NULL)
        return -4;
    if (info->size0 != 0 && info->buf0 == NULL)
        return -4;
    if (info->buf1 == NULL && info->mbTbl == NULL)
        return -4;
    if (info->upperTblSize != 0 && info->upperTbl == NULL)
        return -4;

    fd = sceIoOpen("flash0:/codepage/cptbl.dat", SCE_O_RDONLY, 0);
    if (fd < 0)
        return -1;

    if (g_table[info->index].mbTblSize != 0) {
        memset(&arg, 0, sizeof(arg));
        arg.fd = fd;
        arg.unk4 = 0;
        arg.buf = info->mbTbl;
        arg.offset = g_table[info->index].mbTblOffset;
        arg.size = g_table[info->index].mbTblSize;
        arg.unk14 = g_table[info->index].unkC;
        ret = sceKernelExtendKernelStack(0x1000, codepageReadCb, &arg);
        if (ret != 0) {
            sceIoClose(fd);
            return ret;
        }
    }
    if (g_table[info->index].upperTblSize != 0) {
        memset(&arg, 0, sizeof(arg));
        arg.fd = fd;
        arg.unk4 = 0;
        arg.buf = info->upperTbl;
        arg.offset = g_table[info->index].upperTblOffset;
        arg.size = g_table[info->index].upperTblSize;
        arg.unk14 = g_table[info->index].unk24;
        ret = sceKernelExtendKernelStack(0x1000, codepageReadCb, &arg);
        if (ret != 0) {
            sceIoClose(fd);
            return ret;
        }
    }
    sceIoClose(fd);
    return 0;
}

/* Subroutine sceCodepage_driver_CE0DC75B - Address 0x000003EC */
s32 sceCodepage_driver_CE0DC75B(s32 *size0, s32 *size1, s32 *mbTblSize, s32 *upperTblSize)
{
    if (size0 == NULL || size1 == NULL || mbTblSize == NULL || upperTblSize == NULL)
        return -4;

    *size0 = 0;
    *size1 = 0;
    *mbTblSize = 0xBB08;
    *upperTblSize = 0x80;
    return 0;
}

/* Subroutine sceCodepage_driver_EE932176 - Address 0x0000043C */
s32 sceCodepage_driver_EE932176(void)
{
    memset(&g_info, 0, sizeof(g_info));
    memset(&g_bufs, 0, sizeof(g_bufs));
    return 0;
}

/* Subroutine sceCodepage_driver_266ABDD8 - Address 0x0000047C */
s32 sceCodepage_driver_266ABDD8(void)
{
    memset(&g_info, 0, sizeof(g_info));
    memset(&g_bufs, 0, sizeof(g_bufs));
    return 0;
}

/* Subroutine sceCodepage_driver_1D0DE569 - Address 0x000004BC */
s32 sceCodepage_driver_1D0DE569(s32 *size0, s32 *size1, s32 *mbTblSize, s32 *upperTblSize)
{
    return sceCodepage_driver_CE0DC75B(size0, size1, mbTblSize, upperTblSize);
}

/* Subroutine sceCodepage_driver_039BF9E9 - Address 0x000004D8 */
s32 sceCodepage_driver_039BF9E9(void *buf0, s32 size0, void *buf1, s32 size1,
                                u16 *mbTbl, s32 mbTblSize, u8 *upperTbl, s32 upperTblSize)
{
    SceCodepageInfo info;
    SceCodepageOps ops;
    s32 ret;

    g_bufs.buf0 = buf0;
    g_bufs.size0 = size0;
    g_bufs.buf1 = buf1;
    g_bufs.size1 = size1;
    g_bufs.mbTbl = mbTbl;
    g_bufs.mbTblSize = mbTblSize;
    g_bufs.upperTbl = upperTbl;
    g_bufs.upperTblSize = upperTblSize;

    info.codepage = 1;
    ret = sceCodepage_driver_5B23BCD9(&info, &ops);
    if (ret != 0)
        return ret;
    memcpy(&g_info, &info, sizeof(g_info));
    memcpy(&g_ops, &ops, sizeof(g_ops));
    return 0;
}

/* Subroutine sceCodepage_driver_B0AE63AA - Address 0x00000578 */
s32 sceCodepage_driver_B0AE63AA(s32 codepage)
{
    SceCodepageInfo info;
    SceCodepageOps ops;
    s32 ret;

    if (g_bufs.buf0 == NULL)
        return -9;
    if (g_bufs.size1 != 0 && g_bufs.buf1 == NULL)
        return -9;
    if (g_bufs.mbTblSize != 0 && g_bufs.mbTbl == NULL)
        return -9;
    if (g_bufs.upperTblSize != 0 && g_bufs.upperTbl == NULL)
        return -9;

    memset(&info, 0, sizeof(info));
    memset(&ops, 0, sizeof(ops));
    ret = sceCodepage_driver_67C9F297(codepage, &info);
    if (ret != 0)
        return ret;
    if (g_bufs.size0 < info.size0)
        return -8;
    if (g_bufs.size1 < info.size1)
        return -8;
    if (g_bufs.mbTblSize < info.mbTblSize)
        return -8;
    if (g_bufs.upperTblSize < info.upperTblSize)
        return -8;

    info.mbTbl = g_bufs.mbTbl;
    info.buf0 = g_bufs.buf0;
    info.buf1 = g_bufs.buf1;
    info.upperTbl = g_bufs.upperTbl;
    ret = sceCodepage_driver_5692BD39(&info);
    if (ret != 0)
        return ret;
    ret = sceCodepage_driver_5B23BCD9(&info, &ops);
    if (ret != 0)
        return ret;
    memcpy(&g_info, &info, sizeof(g_info));
    memcpy(&g_ops, &ops, sizeof(g_ops));
    return 0;
}

/* Subroutine sceCodepage_driver_0AA54D6D - Address 0x0000070C */
s32 sceCodepage_driver_0AA54D6D(s32 *codepage)
{
    *codepage = g_info.codepage;
    return 0;
}

/* Subroutine sceCodepage_driver_263BC042 - Address 0x00000720 */
s32 sceCodepage_driver_263BC042(u16 *defaultUcs, u16 *defaultMb)
{
    *defaultUcs = g_info.defaultUcs;
    *defaultMb = g_info.defaultMb;
    return 0;
}

/* Subroutine sceCodepage_driver_C0A45203 - Address 0x00000740 */
s32 sceCodepage_driver_C0A45203(u16 defaultUcs, u16 defaultMb)
{
    g_info.defaultUcs = defaultUcs;
    g_info.defaultMb = defaultMb;
    return 0;
}

/* Subroutine sceCodepage_driver_47BDF633 - Address 0x00000760 */
s32 sceCodepage_driver_47BDF633(u8 *dst, SceSize size, const u16 *src)
{
    return g_ops.utf16ToMb(&g_info, dst, size, src);
}

/* Subroutine sceCodepage_driver_855C5C2E - Address 0x0000079C */
s32 sceCodepage_driver_855C5C2E(u16 *dst, SceSize size, const u8 *src)
{
    return g_ops.mbToUtf16(&g_info, dst, size, src);
}

/* Subroutine sceCodepage_driver_DCD95405 - Address 0x000007D8 */
u32 sceCodepage_driver_DCD95405(u32 c)
{
    return g_ops.toUpper(&g_info, c);
}

/* Subroutine sceCodepage_driver_014E0C72 - Address 0x00000804 */
s32 sceCodepage_driver_014E0C72(const u8 *str)
{
    u8 lead = str[0];
    u8 trail;

    switch (g_info.codepage) {
    case SCE_CODEPAGE_CP949:
        if (!((lead >= 0x81 && lead <= 0xFD) || lead == 5))
            return 0;
        trail = str[1];
        if ((trail >= 'A' && trail <= 'Z') || (trail >= 'a' && trail <= 'z'))
            return 1;
        return trail >= 0x81 && trail != 0xFF;
    case SCE_CODEPAGE_CP936:
        if (!((lead >= 0x81 && lead != 0xFF) || lead == 5))
            return 0;
        trail = str[1];
        if (trail >= 0x40 && trail <= 0x7E)
            return 1;
        return trail >= 0x80 && trail != 0xFF;
    case SCE_CODEPAGE_CP950:
        if (!((lead >= 0xA1 && lead <= 0xF9) || lead == 5))
            return 0;
        trail = str[1];
        if (trail >= 0x40 && trail <= 0x7E)
            return 1;
        return trail >= 0xA1 && trail != 0xFF;
    case SCE_CODEPAGE_CP932:
    default:
        if (!((lead >= 0x81 && lead <= 0x9F) || (lead >= 0xE0 && lead <= 0xFC) || lead == 5))
            return 0;
        trail = str[1];
        return (trail >= 0x40 && trail <= 0x7E) || (trail >= 0x80 && trail <= 0xFC);
    case 1:
    case 2:
    case 3:
    case 4:
    case 5:
    case 6:
    case 7:
    case 8:
    case 9:
    case 10:
    case 11:
    case 12:
    case 17:
        return 0;
    }
}

/* Subroutine sceCodepage_driver_11123ED1 - Address 0x00000988 */
s32 sceCodepage_driver_11123ED1(u16 c)
{
    s32 ret = 0;

    switch (g_info.codepage) {
    case 1:
    case 2:
    case 3:
    case 4:
    case 5:
    case 6:
    case 7:
    case 8:
    case 9:
    case 10:
    case 11:
    case 12:
    case 17:
        ret = 0;
        break;
    case SCE_CODEPAGE_CP932:
        ret = !((c >= 1 && c <= 126) || (c >= 0xFF62 && c <= 0xFF9E));
        break;
    case SCE_CODEPAGE_CP936:
        ret = !((c >= 1 && c <= 126) || c == 0x20AC);
        break;
    case SCE_CODEPAGE_CP949:
    case SCE_CODEPAGE_CP950:
        ret = !(c >= 1 && c <= 126);
        break;
    }
    return ret;
}

/* Subroutine sceCodepage_driver_C899572E - Address 0x00000A0C */
s32 sceCodepage_driver_C899572E(u16 *dst, SceSize size, const u8 *src)
{
    return utf8ToUtf16(dst, size, src);
}

/* Subroutine sceCodepage_driver_907CBFD2 - Address 0x00000A28 */
s32 sceCodepage_driver_907CBFD2(u8 *dst, SceSize size, const u16 *src)
{
    return utf16ToUtf8(dst, size, src);
}

/* Subroutine sceCodepage_driver_5B23BCD9 - Address 0x00000A44 */
s32 sceCodepage_driver_5B23BCD9(SceCodepageInfo *info, SceCodepageOps *ops)
{
    s32 oldK1 = pspGetK1();

    switch (info->codepage) {
    case 1:
    case 5:
    case 11:
    case 18:
    case 19:
        ops->toUpper = codepageToUpper;
        ops->strlen = sbcsStrlen;
        ops->isValidChar = sbcsIsValidChar;
        ops->utf8ToMb = sbcsFromUtf8;
        ops->mbToUtf8 = sbcsToUtf8;
        ops->utf16ToMb = sbcsFromUtf16;
        ops->mbToUtf16 = sbcsToUtf16;
        break;
    case SCE_CODEPAGE_CP932:
        ops->toUpper = codepageToUpper;
        ops->strlen = cp932Strlen;
        ops->isValidChar = cp932CheckChar;
        ops->utf8ToMb = cp932FromUtf8;
        ops->mbToUtf8 = cp932ToUtf8;
        ops->utf16ToMb = cp932FromUtf16;
        ops->mbToUtf16 = cp932ToUtf16;
        break;
    case SCE_CODEPAGE_CP936:
        ops->toUpper = codepageToUpper;
        ops->strlen = cp936Strlen;
        ops->isValidChar = cp936CheckChar;
        ops->utf8ToMb = cp936FromUtf8;
        ops->mbToUtf8 = cp936ToUtf8;
        ops->utf16ToMb = cp936FromUtf16;
        ops->mbToUtf16 = cp936ToUtf16;
        break;
    case SCE_CODEPAGE_CP949:
        ops->toUpper = codepageToUpper;
        ops->strlen = cp949Strlen;
        ops->isValidChar = cp949CheckChar;
        ops->utf8ToMb = cp949FromUtf8;
        ops->mbToUtf8 = cp949ToUtf8;
        ops->utf16ToMb = cp949FromUtf16;
        ops->mbToUtf16 = cp949ToUtf16;
        break;
    case SCE_CODEPAGE_CP950:
        ops->toUpper = codepageToUpper;
        ops->strlen = cp950Strlen;
        ops->isValidChar = cp950CheckChar;
        ops->utf8ToMb = cp950FromUtf8;
        ops->mbToUtf8 = cp950ToUtf8;
        ops->utf16ToMb = cp950FromUtf16;
        ops->mbToUtf16 = cp950ToUtf16;
        break;
    default:
        pspSetK1(oldK1);
        return -3;
    }
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sbcsIsValidChar - Address 0x00000C30 */
static s32 sbcsIsValidChar(u32 c)
{
    return c < 256;
}

/* Subroutine cp932CheckChar - Address 0x00000C38 */
static s32 cp932CheckChar(u32 c)
{
    return cp932IsValidChar(c);
}

/* Subroutine cp936CheckChar - Address 0x00000C54 */
static s32 cp936CheckChar(u32 c)
{
    return cp936IsValidChar(c);
}

/* Subroutine cp950CheckChar - Address 0x00000C70 */
static s32 cp950CheckChar(u32 c)
{
    return cp950IsValidChar(c);
}

/* Subroutine cp949CheckChar - Address 0x00000C8C */
static s32 cp949CheckChar(u32 c)
{
    return cp949IsValidChar(c);
}
