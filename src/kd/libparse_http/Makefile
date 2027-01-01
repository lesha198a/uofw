# Copyright (C) 2011 - 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = libparse_http
OBJS = libparse_http.o libc.o

LIBS = -lKernel_Library

MATCHING_CFLAGS = $(MATCHING_BASE) -O2 -fnew-ra
libc.o: MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak
