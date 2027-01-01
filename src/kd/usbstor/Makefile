# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = usbstor
OBJS = usbstor.o

LIBS = -lInterruptManagerForKernel -lSysclibForKernel -lThreadManForKernel -lUtilsForKernel -lsceUsbBus_driver -lsceIdStorage_driver

MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak
