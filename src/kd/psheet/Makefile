# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = psheet
OBJS = psheet.o bbox_api_raw.o bbox_access.o encrypt_wrapper.o decrypt_wrapper.o

LIBS = -lsceAmctrl_driver -lsceMesgIns_driver -lSysMemForKernel -lKDebugForKernel -lThreadManForKernel -lIoFileMgrForKernel -lSysclibForKernel

MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak
