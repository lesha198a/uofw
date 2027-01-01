# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = libmp3
OBJS = libmp3.o

#DEBUG = 1

LIBS = -lKernel_Library -lThreadManForUser -lsceAudiocodec -lSysMemUserForUser

MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak

# The compiler's libgcc (not a stub library in lib/): __divdi3, linked in by the original too (0x00000000).
LIBGCC = $(shell $(CC) -print-libgcc-file-name)
LIBS += $(LIBGCC)
