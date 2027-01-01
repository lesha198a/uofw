# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = np_campaign
OBJS = np_campaign.o http.o request.o response.o xml.o

LIBS = -lSysMemUserForUser -lsceNet_lib -lKernel_Library -lsceNpCore -lsceHttp -lsceNp -lsceVshBridge

MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak
