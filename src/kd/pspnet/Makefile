# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = pspnet
OBJS = config80211.o pspnet.o thread.o bpf_user.o callout.o sleep.o subr.o bpf.o bpf_filter.o if.o if_ethersubr.o \
	if_ppp.o misc.o libc.o

LIBS = -lsceNetIfhandle_lib -lsceWlanDrv_lib -lSysMemUserForUser -lKernel_Library -lThreadManForUser -lUtilsForUser -lgcc

MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak
