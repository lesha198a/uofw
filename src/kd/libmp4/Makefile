# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = libmp4
OBJS = libmp4.o

LIBS = -lmp4msv -lsceMpegbase -lsceAudiocodec -lKernel_Library -lModuleMgrForUser -lThreadManForUser -lUtilsForUser -lgcc

MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak

# Imported by the original module without being called.
LDFLAGS += -Wl,-u,sceKernelDcacheInvalidateRangeForUser
