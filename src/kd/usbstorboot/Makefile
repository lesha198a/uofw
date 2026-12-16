# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = usbstorboot
OBJS = usbstorboot.o

LIBS = -lSysclibForKernel -lThreadManForKernel -lIoFileMgrForKernel -lsceUsbstor_internal -lsceRtc_driver \
       -lscePspNpDrm_driver -lsceSemawm -lscePcact_driver

include $(ROOT_DIR)/lib/build.mak
