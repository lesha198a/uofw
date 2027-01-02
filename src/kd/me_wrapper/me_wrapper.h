/*
 *	ME Wrapper Module 6.60 clone
 *	Copyright (c) 2011 by mowglisanu <mowglisanu@gmain.com>
 *  Copyright (C) 2011 The uOFW team
 *  See the file COPYING for copying permission.
*/
typedef struct{
	int mutex; // 0
	int event; // 4
	int started; // 8: the image that runs on the ME (1 - 4), 0 = none
	int sema; // 12
}MERpc;

int sceMeRpcLock();
int sceMeRpcUnlock();
int sub_00001C30(void* data, int wait);
int sceMeBootStart(u32 bootCode);
int sceMePowerControlAvcPower(int arg0);

extern void me_boot_code_end();
extern void me_boot_code();

