# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = sircs
OBJS = sircs.o irda_driver.o

# The "irda0:" device driver of irda.prx, with the hooks that keep it and SIRCS exclusive.
vpath irda_driver.c ../irda

LIBS = -lsceSysEventForKernel -lIoFileMgrForKernel -lInterruptManagerForKernel -lThreadManForKernel \
    -lsceSuspendForKernel -lsceSysreg_driver -lsceGpio_driver

MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak

CFLAGS += -DIRDA_SIRCS_LOCK
