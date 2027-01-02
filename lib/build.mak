# Copyright (C) 2011, 2012 The uOFW team
# See the file COPYING for copying permission.

include $(ROOT_DIR)/lib/common.mak

INCLUDE = -I$(ROOT_DIR)/include
WARNINGS = -Wall -Wextra -Werror -Wno-error=address -Wno-error=dangling-pointer -Wno-error=attribute-alias -Wno-error=incompatible-pointer-types -Wno-error=cast-function-type -Wno-pragmas

# Only keep builtins for memcpy, memset for their inline function
BUILTINS_DISABLE = -fno-builtin-bcmp \
				   -fno-builtin-bcopy \
				   -fno-builtin-bzero \
				   -fno-builtin-index \
				   -fno-builtin-memchr \
				   -fno-builtin-memcmp \
				   -fno-builtin-memcpy \
				   -fno-builtin-memmove \
				   -fno-builtin-memset \
				   -fno-builtin-printf \
				   -fno-builtin-putchar \
				   -fno-builtin-puts \
				   -fno-builtin-rindex \
				   -fno-builtin-snprintf \
				   -fno-builtin-sprintf \
				   -fno-builtin-strcat \
				   -fno-builtin-strchr \
				   -fno-builtin-strcmp \
				   -fno-builtin-strcpy \
				   -fno-builtin-strlen \
				   -fno-builtin-strnlen \
				   -fno-builtin-strncmp \
				   -fno-builtin-strncpy \
				   -fno-builtin-strpbrk \
				   -fno-builtin-strrchr \
				   -fno-builtin-strstr \
				   -fno-builtin-tolower \
				   -fno-builtin-toupper \
				   -nostdlib

CFLAGS := $(INCLUDE) -O1 -fno-toplevel-reorder -G0 $(WARNINGS) $(BUILTINS_DISABLE)
CFLAGS_S := $(INCLUDE)
LDFLAGS := -L$(ROOT_DIR)/lib -specs=$(ROOT_DIR)/lib/prxspecs -Wl,-q,-T$(ROOT_DIR)/lib/linkfile.prx

FIXUP_IMPORTS = $(ROOT_DIR)/utils/fixup-imports/psp-fixup-imports
BUILD_EXPORTS = $(ROOT_DIR)/utils/build-exports/psp-build-exports
PRXGEN = $(ROOT_DIR)/utils/kprxgen/psp-kprxgen

PRX_EXPORTS = exports.exp
EXPORT_OBJ=$(patsubst %.exp,%.o,$(PRX_EXPORTS))
EXPORT_C=$(PRX_EXPORTS:.exp=.c)

ifeq ($(DEBUG),1)
CFLAGS += -DDEBUG
LIBS := -ldebug $(LIBS) -lSysclibForKernel -lsceDisplay -lsceGe_user -lIoFileMgrForKernel -lsceSyscon_driver
endif
# MATCHING=1 builds the original code: without the changes for the installer (init, loadexec and isofs set INSTALLER = 1).
# INSTALLER=1 on the command line still wins.
ifeq ($(MATCHING),1)
INSTALLER := 0
endif
ifeq ($(INSTALLER),1)
CFLAGS += -DINSTALLER
OBJS := $(PATCH_OBJS) $(OBJS)
endif

# MATCHING=1: compile the C files with a recreation of the compiler used for the original modules, to compare the code
# with the original: GCC 3.3.6 with the PSP patches of https://github.com/krystalgamer/psp-compiler-ground (psp-gcc
# 1.11.0, with -mext) and of https://github.com/libcg/psp-gcc (branch allegrex-v3.3.6-replica).
# OLDGCC is the directory of the recreated compiler. MATCHING_CC is the command that runs it (C file, -o, flags follow).
# A module built with Sony's later compiler (psp-gcc 2.x, GCC 4.0) sets MATCHING_GCC = 4.0.2-sony; it is exported for a
# MATCHING_CC given on the command line.
# Every module sets MATCHING_CFLAGS: normally $(MATCHING_BASE) and the optimisation level that fits the original best.
# The modules do not all match yet: docs/matching.txt has the number of identical functions.
MATCHING_BASE = -G0 -g -ffunction-sections -msplit-addresses -mabi=eabi -mgp32 -mlong32 -msingle-float \
				-fno-merge-constants -fno-optimize-sibling-calls -frename-registers -march=allegrex -fno-builtin
ifeq ($(MATCHING),1)
ifndef OLDGCC
$(error MATCHING=1 needs OLDGCC=<directory of the recreated compiler>)
endif
ifndef MATCHING_CFLAGS
$(error MATCHING=1 is not supported by this module)
endif
MATCHING_GCC ?= 3.3.6-sony
export MATCHING_GCC
MATCHING_CC ?= $(OLDGCC)/bin/oldcc.py $(OLDGCC)/$(MATCHING_GCC)
endif

MODULE_STUBS=$(foreach mod,$(MODULES), $($(mod)_STUBS))

all: $(TARGET).prx

$(TARGET).elf: $(OBJS) $(EXPORT_OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) $^ $(LIBS) -o $@
	$(FIXUP_IMPORTS) $@

$(PRX_EXPORTS:.exp=.o): $(PRX_EXPORTS:.exp=.c)
	$(CC) -c $^ -o $@ $(CFLAGS) -fno-builtin

%.o: %.c
ifeq ($(MATCHING),1)
	$(MATCHING_CC) -c $^ -o $@ $(INCLUDE) $(MATCHING_CFLAGS) $(filter -D%,$(CFLAGS))
	$(STRIP) -g $@ # fixup-imports would apply the relocations of the debug sections to the code
else
	$(CC) -c $^ -o $@ $(CFLAGS)
endif

%.o: %.S
ifeq ($(MATCHING),1)
	$(MATCHING_CC) -c $^ -o $@ $(CFLAGS_S) -march=allegrex -mabi=eabi -mgp32 -idirafter $(PSPSDK)/../include
else
	$(CC) -c $^ -o $@ $(CFLAGS_S)
endif

%.prx: %.elf
	$(PRXGEN) $< $@

$(PRX_EXPORTS:.exp=.c): $(PRX_EXPORTS)
	$(BUILD_EXPORTS) -b $< > $@

clean: 
	-$(RM) $(TARGET).prx $(TARGET).elf $(EXPORT_OBJ) $(EXPORT_C) $(OBJS)

rebuild: clean all

Makefile.exp: $(PRX_EXPORTS)
	cat $(ROOT_DIR)/lib/build_stubs.mak > Makefile.exp
	$(BUILD_EXPORTS) -k $< >> Makefile.exp

exp: Makefile.exp
	make -f Makefile.exp

exp-clean: Makefile.exp
	make -f Makefile.exp clean
	-$(RM) Makefile.exp

