# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = avcodec
OBJS = mpegbase.o audiocodec.o videocodec.o jpeg.o avcodec.o

#DEBUG = 1

LIBS = -lsceMePower_driver -lsceMeMemory_driver -lsceMeAudio_driver -lsceMeVideo_driver -lsceMeCore_driver \
    -lsceDmacplus_driver -lThreadManForKernel -lUtilsForKernel -lSysMemForKernel

MATCHING_CFLAGS = $(MATCHING_BASE) -O2 -mno-check-zero-division

include $(ROOT_DIR)/lib/build.mak
