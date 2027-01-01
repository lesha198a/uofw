# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = hpremote_01g
OBJS = hpremote.o

LIBS = -lSysMemForKernel -lsceSuspendForKernel -lKDebugForKernel -lsceSysEventForKernel -lInterruptManagerForKernel -lThreadManForKernel -lsceSysreg_driver -lsceCtrl_driver -lSysclibForKernel -lsceSyscon_driver

MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak
