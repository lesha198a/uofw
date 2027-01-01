# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = ifhandle
OBJS = ifhandle.o mbuf.o mbuf2.o

LIBS = -lsceWlanDrv_driver -lModuleMgrForKernel -lSysMemForKernel -lInitForKernel -lThreadManForKernel \
	-lInterruptManagerForKernel -lKDebugForKernel -lSysclibForKernel

MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak
