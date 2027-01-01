# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = sc_sascore
OBJS = sascore.o p3da.o

LIBS = -lsceMeCore_driver -lsceMeMemory_driver -lUtilsForKernel -lThreadManForKernel -lSysMemForKernel

MATCHING_CFLAGS = $(MATCHING_BASE) -O2 -fnew-ra

include $(ROOT_DIR)/lib/build.mak
