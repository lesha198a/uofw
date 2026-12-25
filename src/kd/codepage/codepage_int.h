/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef CODEPAGE_INT_H
#define CODEPAGE_INT_H

#include <codepage_kernel.h>

/* One entry of flash0:/codepage/cptbl.dat. */
typedef struct {
    s32 codepage;       // 0x00
    u32 unk4;           // 0x04
    s32 mbTblOffset;    // 0x08
    u32 unkC;           // 0x0C
    s32 mbTblSize;      // 0x10
    u8 unk14[12];       // 0x14
    s32 upperTblOffset; // 0x20
    u32 unk24;          // 0x24
    s32 upperTblSize;   // 0x28
} SceCodepageTableEntry;

#define CODEPAGE_TABLE_ENTRIES 16

/* Argument of the file read done on an extended stack. */
typedef struct {
    SceUID fd;          // 0x00
    u32 unk4;           // 0x04
    void *buf;          // 0x08
    s32 offset;         // 0x0C
    SceSize size;       // 0x10
    u32 unk14;          // 0x14
} SceCodepageReadArg;

/* Buffers registered by sceCodepage_driver_039BF9E9. */
typedef struct {
    void *buf0;         // 0x00
    s32 size0;          // 0x04
    void *buf1;         // 0x08
    s32 size1;          // 0x0C
    u16 *mbTbl;         // 0x10
    s32 mbTblSize;      // 0x14
    u8 *upperTbl;       // 0x18
    s32 upperTblSize;   // 0x1C
} SceCodepageBufs;

/* unicode.c */
void utf8Encode(u8 **dst, u32 c);
void utf16Encode(u16 **dst, u32 c);
u32 utf8Decode(const u8 **src);
u32 utf16Decode(const u16 **src);
s32 utf8ToUtf16(u16 *dst, SceSize size, const u8 *src);
s32 utf16ToUtf8(u8 *dst, SceSize size, const u16 *src);

/* cp936.c */
s32 cp936Strlen(SceCodepageInfo *info, const u8 *src);
s32 cp936IsValidChar(u16 c);
s32 cp936ToUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src);
s32 cp936ToUtf16(SceCodepageInfo *info, u16 *dst, SceSize size, const u8 *src);
s32 cp936FromUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src);
s32 cp936FromUtf16(SceCodepageInfo *info, u8 *dst, SceSize size, const u16 *src);

/* cp950.c */
s32 cp950Strlen(SceCodepageInfo *info, const u8 *src);
s32 cp950IsValidChar(u16 c);
s32 cp950ToUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src);
s32 cp950ToUtf16(SceCodepageInfo *info, u16 *dst, SceSize size, const u8 *src);
s32 cp950FromUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src);
s32 cp950FromUtf16(SceCodepageInfo *info, u8 *dst, SceSize size, const u16 *src);

/* cp949.c */
s32 cp949Strlen(SceCodepageInfo *info, const u8 *src);
s32 cp949IsValidChar(u16 c);
s32 cp949ToUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src);
s32 cp949ToUtf16(SceCodepageInfo *info, u16 *dst, SceSize size, const u8 *src);
s32 cp949FromUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src);
s32 cp949FromUtf16(SceCodepageInfo *info, u8 *dst, SceSize size, const u16 *src);

/* sbcs.c */
s32 sbcsStrlen(SceCodepageInfo *info, const u8 *src);
u32 codepageToUpper(SceCodepageInfo *info, u32 c);
s32 sbcsFromUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src);
s32 sbcsFromUtf16(SceCodepageInfo *info, u8 *dst, SceSize size, const u16 *src);
s32 sbcsToUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src);
s32 sbcsToUtf16(SceCodepageInfo *info, u16 *dst, SceSize size, const u8 *src);

/* cp932.c */
s32 cp932Strlen(SceCodepageInfo *info, const u8 *src);
s32 cp932IsValidChar(u16 c);
s32 cp932ToUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src);
s32 cp932ToUtf16(SceCodepageInfo *info, u16 *dst, SceSize size, const u8 *src);
s32 cp932FromUtf8(SceCodepageInfo *info, u8 *dst, SceSize size, const u8 *src);
s32 cp932FromUtf16(SceCodepageInfo *info, u8 *dst, SceSize size, const u16 *src);

#endif /* CODEPAGE_INT_H */
