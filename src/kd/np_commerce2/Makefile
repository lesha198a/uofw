# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = np_commerce2
OBJS = crypto.o request.o util.o np_commerce2.o manager.o http.o core.o parse.o response.o

LIBS = -lSysMemUserForUser -lsceNetIfhandle_lib -lsceNpCore -lsceRtc -lsceNet_lib -lsceParseUri -lsceParseHttp -lsceHttp -lsceNp -lKernel_Library -lThreadManForUser -lgcc

MATCHING_CFLAGS = $(MATCHING_BASE) -O2

include $(ROOT_DIR)/lib/build.mak

# The original imports these sceNet_lib functions without calling them.
LDFLAGS += -Wl,-u,sceNetLook_ctype_table -Wl,-u,sceNetStrncmp -Wl,-u,sceNetTolower -Wl,-u,sceNetStrcmp \
    -Wl,-u,sceNetStrncasecmp -Wl,-u,sceNetStrchr -Wl,-u,sceNetToupper
