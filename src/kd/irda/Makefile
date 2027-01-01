# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = irda
OBJS = irda_driver.o irda.o

LIBS = -lsceSysEventForKernel -lIoFileMgrForKernel -lInterruptManagerForKernel -lThreadManForKernel \
    -lsceSuspendForKernel -lsceSysreg_driver -lsceGpio_driver

MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak
