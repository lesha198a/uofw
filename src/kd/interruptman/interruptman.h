/* Copyright (C) 2011, 2012 The uOFW team
   See the file COPYING for copying permission.
*/

void *mymemset(void *dstVoid, u8 c, s32 n);
s32 SuspendIntc(s32 unk, void *param);
s32 ResumeIntc(s32 unk, void *param);
void InterruptDisableInTable(u32 intrNum);
void sub_29B0(u32 intrNum);
void AllLevelInterruptDisable(u32 intrNum);

