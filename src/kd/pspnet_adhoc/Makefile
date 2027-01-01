# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = pspnet_adhoc
OBJS = pspnet_adhoc.o pdp.o ptp.o gamemode.o

LIBS = -lsceWlanDrv_lib -lsceNetIfhandle_lib -lsceNet -lsceNet_lib -lsceNetAdhocAuth_lib -lKernel_Library \
	-lThreadManForUser

MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak
