# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = np_auth
OBJS = np_auth.o request.o http.o ticket.o

LIBS = -lsceNpCore -lSysMemUserForUser -lsceNet -lsceNet_lib -lsceParseUri -lsceParseHttp -lsceHttp -lsceNp -lKernel_Library -lModuleMgrForUser -lThreadManForUser

MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak
