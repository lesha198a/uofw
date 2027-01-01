# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = libdnas
OBJS = libdnas.o net.o cert.o exchange.o base64.o

LIBS = -lKernel_Library -lThreadManForUser -lsceDNASCore_lib -lsceSsl_lib -lsceNetApctl -lsceNet -lsceNet_lib -lsceNetInet -lsceNetResolver -lsceCertLoader

# The original was compiled by GCC 4.0 without optimisation, and the assembler did not fill delay slots.
MATCHING_GCC = 4.0.2-sony
MATCHING_CFLAGS = $(MATCHING_BASE) -O0 -mexplicit-relocs -Wa,-O1

include $(ROOT_DIR)/lib/build.mak

# The original is built without optimisation (frame pointer, every variable on the stack), except base64.c.
CFLAGS += -O0
base64.o: CFLAGS += -O2
