# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = codepage
OBJS = codepage.o unicode.o cp936.o cp950.o cp949.o sbcs.o cp932.o

LIBS = -lThreadManForKernel -lSysclibForKernel -lIoFileMgrForKernel

MATCHING_CFLAGS = $(MATCHING_BASE) -Os -fno-rename-registers

include $(ROOT_DIR)/lib/build.mak
