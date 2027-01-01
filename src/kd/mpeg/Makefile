# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = mpeg
OBJS = mpeg.o

LIBS = -lKernel_Library -lThreadManForUser -lUtilsForUser -lsceVideocodec -lsceAudiocodec -lsceMpegbase

MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak

# Imported by the original module without being called.
LDFLAGS += -Wl,-u,sceVideocodecGetFrameCrop -Wl,-u,sceVideocodecGetSEI
