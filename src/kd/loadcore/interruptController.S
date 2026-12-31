# Copyright (C) 2011, 2012, 2013 The uOFW team
# See the file COPYING for copying permission.

#include "common_asm.h"

    .text

    .global loadCoreCpuSuspendIntr
    .global loadCoreCpuResumeIntr
    .global sub_00003D84

##
# sub_00007680
##

    .ent loadCoreCpuSuspendIntr
/* Subroutine loadCoreCpuSuspendIntr - Address 0x00007680 */
loadCoreCpuSuspendIntr:
    mfic       $v0, INTR_CTRL_STATE
	mtic       $zero, INTR_CTRL_STATE
	beqz       $v0, loc_000076A4
	nop        
	nop        
	nop        
	nop        
	nop        
	nop        
loc_000076A4: 
	jr         $ra
	nop    
    .end loadCoreCpuSuspendIntr

##
# sub_000076B4
##

    .ent loadCoreCpuResumeIntr
/* Subroutine loadCoreCpuResumeIntr - Address 0x000076B4 */
loadCoreCpuResumeIntr:
    mtic       $a0, INTR_CTRL_STATE
	nop        
	nop        
	nop        
	nop        
	jr         $ra
	nop     
    .end loadCoreCpuResumeIntr

##
# sub_00003D84
##

    .ent sub_00003D84
/* Subroutine sub_00003D84 - Address 0x00003D84 */
sub_00003D84:
    break
    j          sub_00003D84
    nop
    .end sub_00003D84


