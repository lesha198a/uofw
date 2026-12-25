# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = umdcache
OBJS = umdcache.o list.o

LIBS = -lSysMemForKernel -lInterruptManagerForKernel -lThreadManForKernel -lDmacManForKernel -lUtilsForKernel -lsceDdr_driver -lKDebugForKernel -lSysclibForKernel

include $(ROOT_DIR)/lib/build.mak

# The original imports sceKernelDmaOpFree without calling it.
LDFLAGS += -Wl,-u,sceKernelDmaOpFree
