# Copyright (C) 2026 The uOFW team
# See the file COPYING for copying permission.

TARGET = pspnet_inet
OBJS = aes.o inet_lib.o uipc_domain.o uipc_socket.o uipc_socket2.o uipc_syscalls.o if.o if_ethersubr.o radix.o \
	route.o rtsock.o raw_cb.o raw_usrreq.o if_loop.o slcompress.o if_arp.o in.o in4_cksum.o in_cksum.o in_pcb.o \
	in_proto.o ip_input.o ip_output.o ip_icmp.o igmp.o raw_ip.o udp_usrreq.o udpp2p_usrreq.o tcpp2p_input.o \
	tcp_input.o tcp_output.o tcp_subr.o tcp_timer.o tcp_usrreq.o if_spppsubr.o if_pppoe.o inet_core.o

LIBS = -lsceNetIfhandle_lib -lsceNet_lib -lKernel_Library -lThreadManForUser -lUtilsForUser

MATCHING_CFLAGS = $(MATCHING_BASE) -O3

include $(ROOT_DIR)/lib/build.mak
