# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = lflash_fatfmt
OBJS = lflash_fatfmt.o

LIBS = -lInterruptManagerForKernel -lThreadManForKernel -lSysclibForKernel -lIoFileMgrForKernel -lsceLFatFs_driver

MATCHING_CFLAGS = $(MATCHING_BASE) -O2 -fno-rename-registers

include $(ROOT_DIR)/lib/build.mak
