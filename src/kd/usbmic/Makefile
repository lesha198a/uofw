# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = usbmic
OBJS = usbmic.o

LIBS = -lsceUsbBus_driver -lsceUsbAcc_internal -lSysMemForKernel -lInterruptManagerForKernel -lSysclibForKernel \
       -lThreadManForKernel -lUtilsForKernel

MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak
