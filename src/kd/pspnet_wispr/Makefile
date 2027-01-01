# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = pspnet_wispr
OBJS = pspnet_wispr.o wispr_state.o wispr_http.o wispr_xml.o wispr_provider.o

LIBS = -lsceWlanDrv -lsceUtility -lsceUtility_netparam_internal -lsceNet -lsceNet_lib -lsceHttp -lsceParseHttp -lsceParseUri -lsceNetApctl -lKernel_Library -lThreadManForUser

MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak
