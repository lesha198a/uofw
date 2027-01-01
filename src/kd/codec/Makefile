# Copyright (C) 2011, 2012 The uOFW team
# See the file COPYING for copying permission.

TARGET = codec
OBJS = codec.o

LIBS = -lThreadManForKernel -lsceSysEventForKernel -lsceI2c_driver -lsceSysreg_driver -lsceGpio_driver

MATCHING_CFLAGS = $(MATCHING_BASE) -Os -fno-rename-registers -fnew-ra

include $(ROOT_DIR)/lib/build.mak

