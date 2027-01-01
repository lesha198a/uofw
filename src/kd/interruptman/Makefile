# Copyright (C) 2011, 2012 The uOFW team
# See the file COPYING for copying permission.

TARGET = interruptman
OBJS = start.o interruptman.o end.o

#DEBUG = 1

LIBS = -lExceptionManagerForKernel -lLoadCoreForKernel -lSysMemForKernel -lsceSuspendForKernel

MATCHING_CFLAGS = $(MATCHING_BASE) -O2 -include matching_cop0.h

include $(ROOT_DIR)/lib/build.mak

