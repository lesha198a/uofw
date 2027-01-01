# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = libdnas_core
OBJS = libdnas_core.o message.o

LIBS = -lsceChkreg_driver -lSysMemForKernel -lModuleMgrForKernel -lsceRtc_driver -lsceMcctrl -lSysclibForKernel

MATCHING_CFLAGS = $(MATCHING_BASE) -O3 -fno-rename-registers
MATCHING_GCC = 4.0.2-sony

include $(ROOT_DIR)/lib/build.mak
