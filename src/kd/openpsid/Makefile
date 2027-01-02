# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = openpsid
OBJS = openpsid.o ddrdb.o

LIBS = -lSysMemForKernel -lThreadManForKernel -lInterruptManagerForKernel -lsceIdStorage_driver -lsceRtc_driver -lsemaphore -lgcc

MATCHING_CFLAGS = $(MATCHING_BASE) -O2 -fno-rename-registers -fno-common

include $(ROOT_DIR)/lib/build.mak
