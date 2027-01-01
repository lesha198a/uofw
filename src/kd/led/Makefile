# Copyright (C) 2011, 2012 The uOFW team
# See the file COPYING for copying permission.

TARGET = led
OBJS = led.o

LIBS = -lSysMemForKernel -lsceSuspendForKernel -lsceSysEventForKernel -lSysclibForKernel -lsceSyscon_driver \
       -lsceGpio_driver -lInterruptManagerForKernel
       

MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak

