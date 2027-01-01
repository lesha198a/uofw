# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = amctrl
OBJS = amctrl.o

LIBS = -lThreadManForKernel -lSysMemForKernel -lInitForKernel -lsemaphore

MATCHING_CFLAGS = $(MATCHING_BASE) -O2 -fno-rename-registers

include $(ROOT_DIR)/lib/build.mak
