/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef CODEPAGE_KERNEL_H
#define CODEPAGE_KERNEL_H

#include "common_header.h"

/* Values of SceCodepageInfo.codepage with a multi-byte or a special case. */
#define SCE_CODEPAGE_CP932 13
#define SCE_CODEPAGE_CP936 14
#define SCE_CODEPAGE_CP949 15
#define SCE_CODEPAGE_CP950 16

/* State of a selected codepage. */
typedef struct {
    s32 codepage;       // 0x00
    u32 defaultUcs;     // 0x04: returned for unmapped characters when converting to Unicode
    u32 defaultMb;      // 0x08: returned for unmapped characters when converting from Unicode
    s32 index;          // 0x0C: index in the codepage table of cptbl.dat
    void *buf0;         // 0x10
    s32 size0;          // 0x14
    void *buf1;         // 0x18
    s32 size1;          // 0x1C
    u16 *mbTbl;         // 0x20: multi-byte to UCS-2 table
    s32 mbTblSize;      // 0x24
    u8 *upperTbl;       // 0x28: upper case of the bytes 0x80-0xFF
    s32 upperTblSize;   // 0x2C
} SceCodepageInfo;

/* Conversion functions of a codepage. */
typedef struct {
    s32 (*strlen)(SceCodepageInfo *info, const u8 *src);                                  // 0x00
    s32 (*isValidChar)(u32 c);                                                            // 0x04
    s32 (*utf8ToMb)(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src);         // 0x08
    s32 (*mbToUtf8)(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src);         // 0x0C
    s32 (*utf16ToMb)(SceCodepageInfo *info, u8 *dst, SceSize size, const u16 *src);       // 0x10
    s32 (*mbToUtf16)(SceCodepageInfo *info, u16 *dst, SceSize size, const u8 *src);       // 0x14
    u32 (*toUpper)(SceCodepageInfo *info, u32 c);                                         // 0x18
} SceCodepageOps;

s32 sceCodepage_driver_67C9F297(s32 codepage, SceCodepageInfo *info);
s32 sceCodepage_driver_5692BD39(SceCodepageInfo *info);
s32 sceCodepage_driver_CE0DC75B(s32 *size0, s32 *size1, s32 *mbTblSize, s32 *upperTblSize);
s32 sceCodepage_driver_EE932176(void);
s32 sceCodepage_driver_266ABDD8(void);
s32 sceCodepage_driver_1D0DE569(s32 *size0, s32 *size1, s32 *mbTblSize, s32 *upperTblSize);
s32 sceCodepage_driver_039BF9E9(void *buf0, s32 size0, void *buf1, s32 size1,
                                u16 *mbTbl, s32 mbTblSize, u8 *upperTbl, s32 upperTblSize);
s32 sceCodepage_driver_B0AE63AA(s32 codepage);
s32 sceCodepage_driver_0AA54D6D(s32 *codepage);
s32 sceCodepage_driver_263BC042(u16 *defaultUcs, u16 *defaultMb);
s32 sceCodepage_driver_C0A45203(u16 defaultUcs, u16 defaultMb);
s32 sceCodepage_driver_47BDF633(u8 *dst, SceSize size, const u16 *src);
s32 sceCodepage_driver_855C5C2E(u16 *dst, SceSize size, const u8 *src);
u32 sceCodepage_driver_DCD95405(u32 c);
s32 sceCodepage_driver_014E0C72(const u8 *str);
s32 sceCodepage_driver_11123ED1(u16 c);
s32 sceCodepage_driver_C899572E(u16 *dst, SceSize size, const u8 *src);
s32 sceCodepage_driver_907CBFD2(u8 *dst, SceSize size, const u16 *src);
s32 sceCodepage_driver_5B23BCD9(SceCodepageInfo *info, SceCodepageOps *ops);

#endif /* CODEPAGE_KERNEL_H */
