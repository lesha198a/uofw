/* Copyright (C) 2011 - 2016 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * uofw/include/net/psp_net_error.h
 *
 * Defines PSP network specific error codes.
 *
 */

/**
 * PSP error value format
 *
 *  31  30  29   28 27              16 15                    0
 * +---+---+-------+------------------+-----------------------+
 * | E | C | Rsrvd | F A C I L I T Y  |  E R R O R   C O D E  |
 * +---+---+-------+------------------+-----------------------+
 *
 *  bit 31: Error
 *      1 = Error
 *      0 = Success
 *
 *  bit 30: Critical
 *      1 = Critical error
 *      0 = Normal error
 *
 *  bits 29-28: Reserved
 *      always zero
 *
 *  bits 27-16: Facility
 *      0x041 = SCE_ERROR_FACILITY_NETWORK
 *
 *  Error code format for psp_net:
 *
 *    15              8 7               0
 *    +----------------+----------------+
 *    |    MODULE ID   |   ERROR CODE   |
 *    +----------------+----------------+
 *
 *    bits 15-8: MODULE ID
 *        0x00    common error (NULL FACILITY)
 *        0x01    pspnet
 *        0x02    pspnet_inet
 *        0x03    poeclient
 *        0x04    pspnet_resolver
 *        0x05    dhcp
 *        0x06    pspnet_adhoc_auth
 *        0x07    pspnet_adhoc
 *        0x08    pspnet_adhoc_matching
 *        0x09    pspnet_netcnf
 *        0x0a    pspnet_apctl
 *        0x0b    pspnet_adhocctl
 *        0x0c    reserved01
 *        0x0d    wlan
 *        0x0e    eapol
 *        0x0f    8021x
 *        0x10    wpa_supplicant
 *        0x11    reserved02
 *        0x12    pspnet_adhoc_transfer (sample library)
 *        0x13    pspnet_adhoc_discover
 *        0x14    adhoc_dialog
 *        0x15    wispr
 *        0x16    reserved03
 *        0x17    reserved04
 *        0x18    reserved05
 *        0x19    reserved06
 *
 *    bits 7-0: PSP_net module specific error codes
 *        
 */

#ifndef PSP_NET_ERROR_H
#define	PSP_NET_ERROR_H

/* PSP_NET MODULE ID */

#define SCE_ERROR_NET_MODULE_ID_COMMON              0x00
#define SCE_ERROR_NET_MODULE_ID_CORE                0x01
#define SCE_ERROR_NET_MODULE_ID_INET                0x02
#define SCE_ERROR_NET_MODULE_ID_POECLIENT           0x03
#define SCE_ERROR_NET_MODULE_ID_RESOLVER            0x04
#define SCE_ERROR_NET_MODULE_ID_DHCP                0x05
#define SCE_ERROR_NET_MODULE_ID_ADHOC_AUTH          0x06
#define SCE_ERROR_NET_MODULE_ID_ADHOC               0x07
#define SCE_ERROR_NET_MODULE_ID_ADHOC_MATCHING      0x08
#define SCE_ERROR_NET_MODULE_ID_NETCNF              0x09
#define SCE_ERROR_NET_MODULE_ID_APCTL               0x0a
#define SCE_ERROR_NET_MODULE_ID_ADHOCCTL            0x0b
#define SCE_ERROR_NET_MODULE_ID_RESERVED01          0x0c
#define SCE_ERROR_NET_MODULE_ID_WLAN                0x0d
#define SCE_ERROR_NET_MODULE_ID_EAPOL               0x0e
#define SCE_ERROR_NET_MODULE_ID_8021x               0x0f
#define SCE_ERROR_NET_MODULE_ID_WPA                 0x10
#define SCE_ERROR_NET_MODULE_ID_RESERVED02          0x11
#define SCE_ERROR_NET_MODULE_ID_TRANSFER            0x12
#define SCE_ERROR_NET_MODULE_ID_ADHOC_DISCOVER      0x13
#define SCE_ERROR_NET_MODULE_ID_ADHOC_DIALOG        0x14
#define SCE_ERROR_NET_MODULE_ID_WISPR               0x15
#define SCE_ERROR_NET_MODULE_ID_RESERVED03          0x16
#define SCE_ERROR_NET_MODULE_ID_RESERVED04          0x17
#define SCE_ERROR_NET_MODULE_ID_RESERVED05          0x18
#define SCE_ERROR_NET_MODULE_ID_RESERVED06          0x19

/* PSP network specific error codes. */

/* 0x00 common (uOFW names) */
#define SCE_NET_ERROR_NO_MEMORY                     0x80410001
#define SCE_NET_ERROR_INVALID_ARG                   0x80410003
#define SCE_NET_ERROR_NO_REQUEST                    0x80410004 /* No interface to attach/detach. */

#define SCE_NET_ERROR_INSUFFICIENT_STACK            0x80410005

/* 0x01 pspnet (uOFW name) */
#define SCE_NET_CORE_ERROR_INVALID_ARG              0x80410103
/* 0x01 pspnet (uOFW names) */
#define SCE_NET_CORE_ERROR_NOT_FOUND                0x80410104
#define SCE_NET_CORE_ERROR_BUSY                     0x80410105
#define SCE_NET_CORE_ERROR_NO_SCAN_RESULT           0x80410106
#define SCE_NET_CORE_ERROR_JOIN_FAILED              0x80410107
#define SCE_NET_CORE_ERROR_NO_INTERFACE             0x80410180
#define SCE_NET_CORE_ERROR_INTERFACE_BUSY           0x80410181
#define SCE_NET_CORE_ERROR_IOCTL_FAILED             0x80410182
#define SCE_NET_CORE_ERROR_IOCTL_CANCELED           0x80410183
#define SCE_NET_CORE_ERROR_IOCTL_NOT_FOUND          0x80410184
#define SCE_NET_CORE_ERROR_NOT_JOINED               0x80410185

/* 0x0d wlan (uOFW name) */
#define SCE_NET_WLAN_ERROR_CANCELED                 0x80410D11

/* 0x04 psp_net_resolver (uOFW names, except ID_NOT_FOUND, ALREADY_STOPPED and NO_HOST) */

#define SCE_NET_RESOLVER_ERROR_NO_DNS_SERVER        0x80410402
#define SCE_NET_RESOLVER_ERROR_INVALID_PARAM        0x80410403
#define SCE_NET_RESOLVER_ERROR_INVALID_BUFLEN       0x80410404
#define SCE_NET_RESOLVER_ERROR_INVALID_ID           0x80410405
#define SCE_NET_RESOLVER_ERROR_NO_MORE_ID           0x80410406
#define SCE_NET_RESOLVER_ERROR_NO_MEMORY            0x80410407
#define SCE_NET_RESOLVER_ERROR_ID_NOT_FOUND         0x80410408
#define SCE_NET_RESOLVER_ERROR_BUSY                 0x80410409
#define SCE_NET_RESOLVER_ERROR_ALREADY_STOPPED      0x8041040A
#define SCE_NET_RESOLVER_ERROR_NO_SPACE             0x8041040C
#define SCE_NET_RESOLVER_ERROR_INVALID_RESPONSE     0x8041040D
#define SCE_NET_RESOLVER_ERROR_STOPPED              0x8041040E
#define SCE_NET_RESOLVER_ERROR_SOCKET               0x8041040F
#define SCE_NET_RESOLVER_ERROR_TIMEOUT              0x80410410
#define SCE_NET_RESOLVER_ERROR_NO_RECORD            0x80410411
#define SCE_NET_RESOLVER_ERROR_FORMAT               0x80410412
#define SCE_NET_RESOLVER_ERROR_SERVER_FAILURE       0x80410413
#define SCE_NET_RESOLVER_ERROR_NO_HOST              0x80410414
#define SCE_NET_RESOLVER_ERROR_NOT_IMPLEMENTED      0x80410415
#define SCE_NET_RESOLVER_ERROR_REFUSED              0x80410416
#define SCE_NET_RESOLVER_ERROR_INVALID_TYPE         0x80410417
#define SCE_NET_RESOLVER_ERROR_INVALID_HOSTNAME     0x80410418
#define SCE_NET_RESOLVER_ERROR_NOT_ASYNC            0x80410419
#define SCE_NET_RESOLVER_ERROR_NOT_STARTED          0x8041041A
#define SCE_NET_RESOLVER_ERROR_IN_PROGRESS          0x80410481 /* Internal: a non-blocking receive would block. */

/* 0x0d wlan */

#define SCE_NET_WLAN_ERROR_INVALID_ARG              0x80410D13

/* 0x13 pspnet_adhoc_discover (uOFW names) */

#define SCE_NET_ADHOC_DISCOVER_ERROR_BUSY           0x80411301 /* Started already / not completed yet. */
#define SCE_NET_ADHOC_DISCOVER_ERROR_INVALID_PARAM  0x80411302
#define SCE_NET_ADHOC_DISCOVER_ERROR_NO_SUSPEND     0x80411303 /* No WOL interrupt to suspend for, or still busy. */

/* 0x15 pspnet_wispr (uOFW names; the WISPr values are those of the WISPr 1.0 specification) */

#define SCE_NET_WISPR_ERROR_NOT_INITIALIZED         0x80411501
#define SCE_NET_WISPR_ERROR_ALREADY_INITIALIZED     0x80411502
#define SCE_NET_WISPR_ERROR_BUSY                    0x80411503
#define SCE_NET_WISPR_ERROR_REQUEST_TOO_LARGE       0x80411504
#define SCE_NET_WISPR_ERROR_INVALID_BUFLEN          0x80411505
#define SCE_NET_WISPR_ERROR_INVALID_PROVIDER        0x80411506
#define SCE_NET_WISPR_ERROR_NO_LOGOFF_URL           0x80411507
#define SCE_NET_WISPR_ERROR_REDIRECT_STATUS         0x80411510 /* Unexpected HTTP status while detecting. */
#define SCE_NET_WISPR_ERROR_LOGIN_STATUS            0x80411511 /* Unexpected HTTP status while logging in. */
#define SCE_NET_WISPR_ERROR_NOT_WISPR_REPLY         0x80411512
#define SCE_NET_WISPR_ERROR_AUTH_FAILED             0x80411513
#define SCE_NET_WISPR_ERROR_NOT_HTTPS               0x80411514
#define SCE_NET_WISPR_ERROR_HOST_TOO_SHORT          0x80411515
#define SCE_NET_WISPR_ERROR_UNTRUSTED_HOST          0x80411516
/* The reply element is not the expected one; named after the one received. */
#define SCE_NET_WISPR_ERROR_GOT_REDIRECT            0x80411520
#define SCE_NET_WISPR_ERROR_GOT_PROXY               0x80411521
#define SCE_NET_WISPR_ERROR_GOT_AUTH_REPLY          0x80411522
#define SCE_NET_WISPR_ERROR_GOT_AUTH_POLL_REPLY     0x80411523
#define SCE_NET_WISPR_ERROR_GOT_LOGOFF_REPLY        0x80411524
#define SCE_NET_WISPR_ERROR_GOT_ABORT_LOGIN_REPLY   0x80411525
#define SCE_NET_WISPR_ERROR_GOT_UNKNOWN_REPLY       0x80411526
/* Unexpected MessageType; named after the one received. */
#define SCE_NET_WISPR_ERROR_MSG_INITIAL_REDIRECT    0x80411527 /* 100 */
#define SCE_NET_WISPR_ERROR_MSG_PROXY               0x80411528 /* 110 */
#define SCE_NET_WISPR_ERROR_MSG_AUTH                0x80411529 /* 120 */
#define SCE_NET_WISPR_ERROR_MSG_LOGOFF              0x8041152A /* 130 */
#define SCE_NET_WISPR_ERROR_MSG_AUTH_POLL           0x8041152B /* 140 */
#define SCE_NET_WISPR_ERROR_MSG_ABORT_LOGIN         0x8041152C /* 150 */
#define SCE_NET_WISPR_ERROR_MSG_UNKNOWN             0x8041152D
/* Failing ResponseCode of the gateway. */
#define SCE_NET_WISPR_ERROR_RC_NO_ERROR             0x8041152E /* 0 */
#define SCE_NET_WISPR_ERROR_RC_LOGIN_SUCCEEDED      0x8041152F /* 50 */
#define SCE_NET_WISPR_ERROR_RC_LOGIN_FAILED         0x80411530 /* 100 */
#define SCE_NET_WISPR_ERROR_RC_RADIUS_ERROR         0x80411531 /* 102 */
#define SCE_NET_WISPR_ERROR_RC_ADMIN_ERROR          0x80411532 /* 105 */
#define SCE_NET_WISPR_ERROR_RC_LOGOFF_SUCCEEDED     0x80411533 /* 150 */
#define SCE_NET_WISPR_ERROR_RC_LOGIN_ABORTED        0x80411534 /* 151 */
#define SCE_NET_WISPR_ERROR_RC_PROXY                0x80411535 /* 200 */
#define SCE_NET_WISPR_ERROR_RC_AUTH_PENDING         0x80411536 /* 201 */
#define SCE_NET_WISPR_ERROR_RC_GATEWAY_ERROR        0x80411537 /* 255 */
#define SCE_NET_WISPR_ERROR_RC_UNKNOWN              0x80411538
#define SCE_NET_WISPR_ERROR_NO_LOGIN_URL            0x80411539
#define SCE_NET_WISPR_ERROR_NO_MESSAGE_TYPE         0x8041153A
#define SCE_NET_WISPR_ERROR_NO_RESPONSE_CODE        0x8041153B

#endif	/* PSP_NET_ERROR_H */

