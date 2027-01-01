# Copyright (C) 2021 The uOFW team
# See the file COPYING for copying permission.

TARGET = usbacc
OBJS = usbacc.o

#DEBUG = 1

LIBS = -lsceUsbBus_driver -lInterruptManagerForKernel -lThreadManForKernel -lUtilsForKernel

MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak
