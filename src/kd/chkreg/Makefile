# Copyright (C) The uOFW team
# See the file COPYING for copying permission.

TARGET = chkreg
OBJS = chkreg.o

LIBS = -lsceIdStorage_driver -lThreadManForKernel -lpspsemaphore

MATCHING_CFLAGS = $(MATCHING_BASE) -O2 -fno-rename-registers

include $(ROOT_DIR)/lib/build.mak
