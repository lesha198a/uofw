/* Copyright (C) 2011 - 2015 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * @defgroup DNAS_ERROR DNAS Errors
 * @ingroup DNAS
 *
 * uofw/include/dnas_error.h \n
 * Defines error codes specifically for the DNAS facility. \n
 *
 * @{
 */

#ifndef DNAS_ERROR_H
#define	DNAS_ERROR_H

#include "common_header.h"

#ifdef	__cplusplus
extern "C" {
#endif

/*
    DNAS error codes
    SCE_ERROR_FACILITY_DNAS = 0x053
*/

#define SCE_DNAS_ERROR_OPERATION_FAILED         0x80530300 /*!< The requested operation failed. */
#define SCE_DNAS_ERROR_INVALID_ARGUMENTS        0x80530301 /*!< The provided arguments are not correct. */

/* libdnas (names guessed from use) */
#define SCE_DNAS_LIB_ERROR_NOT_INITIALIZED      0x80530102 /*!< sceDNASInit() was not called. */
#define SCE_DNAS_LIB_ERROR_INVALID_ARGUMENT     0x80530103 /*!< NULL pointer or zero argument. */
#define SCE_DNAS_LIB_ERROR_OUT_OF_MEMORY        0x80530104 /*!< Allocation failed or data does not fit. */
#define SCE_DNAS_LIB_ERROR_BUSY                 0x80530105 /*!< Already initialized or already started. */
#define SCE_DNAS_LIB_ERROR_ALREADY_CONNECTED    0x80530106 /*!< A socket is already open. */
#define SCE_DNAS_LIB_ERROR_BAD_STATE            0x80530181 /*!< Unexpected state transition. */
#define SCE_DNAS_LIB_ERROR_CERT_STATE           0x80530182 /*!< CA certificates loaded twice or not loaded. */
#define SCE_DNAS_LIB_ERROR_SSL                  0x80530183 /*!< SSL protocol error. */
#define SCE_DNAS_LIB_ERROR_SSL_SYSCALL          0x80530184 /*!< SSL I/O error. */
#define SCE_DNAS_LIB_ERROR_CERT_HOSTNAME        0x80530186 /*!< Certificate is for another host. */
#define SCE_DNAS_LIB_ERROR_NO_CERT              0x80530188 /*!< The server sent no certificate. */
#define SCE_DNAS_LIB_ERROR_CERT_SIGNATURE       0x80530189 /*!< Bad certificate signature. */
#define SCE_DNAS_LIB_ERROR_CERT_CHAIN           0x8053018A /*!< Broken certificate chain. */
#define SCE_DNAS_LIB_ERROR_CERT_UNKNOWN_CA      0x8053018B /*!< No CA certificate matches. */
#define SCE_DNAS_LIB_ERROR_PEM_FORMAT           0x8053018C /*!< Malformed PEM certificate. */
#define SCE_DNAS_LIB_ERROR_CA_LIST_SIZE         0x8053018D /*!< Unexpected CA list size. */
#define SCE_DNAS_LIB_ERROR_CA_LIST_COUNT        0x8053018E /*!< Unexpected number of CA certificates. */
#define SCE_DNAS_LIB_ERROR_REDIRECT_TWICE       0x8053018F /*!< Redirected a second time. */
#define SCE_DNAS_LIB_ERROR_STOPPED              0x80530190 /*!< Stop or termination was requested. */

/* libdnas_core (names guessed from use) */
#define SCE_DNAS_CORE_ERROR_PROXY_OVERFLOW      0x80530101 /*!< The proxy reply does not fit. */
#define SCE_DNAS_CORE_ERROR_SPRINTF             0x80530401 /*!< Building a request failed. */
#define SCE_DNAS_CORE_ERROR_INVALID_STATE       0x80530402 /*!< Function called out of order. */
#define SCE_DNAS_CORE_ERROR_INVALID_ARGUMENT    0x80530403 /*!< NULL buffer or zero size. */
#define SCE_DNAS_CORE_ERROR_BUFFER_OVERFLOW     0x80530404 /*!< Data does not fit in the buffer. */
#define SCE_DNAS_CORE_ERROR_DATA_TOO_LONG       0x80530411 /*!< Too much data was set. */
#define SCE_DNAS_CORE_ERROR_PROXY_STATUS        0x80530412 /*!< The proxy did not answer 200. */
#define SCE_DNAS_CORE_ERROR_PROXY_REPLY         0x80530415 /*!< The proxy reply is too short. */
#define SCE_DNAS_CORE_ERROR_REDIRECT            0x80530421 /*!< HTTP 302 to another server. */
#define SCE_DNAS_CORE_ERROR_HTTP_STATUS         0x80530422 /*!< HTTP status is neither 200 nor 302. */
#define SCE_DNAS_CORE_ERROR_REDIRECT_TWICE      0x80530423 /*!< Redirected a second time. */
#define SCE_DNAS_CORE_ERROR_REDIRECT_URL        0x80530424 /*!< Bad redirection URL. */
#define SCE_DNAS_CORE_ERROR_NO_LOCATION         0x80530425 /*!< HTTP 302 without Location. */
#define SCE_DNAS_CORE_ERROR_HTTP_MALFORMED      0x80530426 /*!< Malformed HTTP reply. */
#define SCE_DNAS_CORE_ERROR_HTTP_STATUS_LINE    0x80530427 /*!< Bad HTTP status line. */
#define SCE_DNAS_CORE_ERROR_HTTP_HEADER         0x80530429 /*!< Header line without a colon. */
#define SCE_DNAS_CORE_ERROR_CONTENT_TYPE        0x8053042A /*!< Content-Type is not image/gif. */
#define SCE_DNAS_CORE_ERROR_BODY_TOO_LONG       0x8053042B /*!< Body longer than expected. */
#define SCE_DNAS_CORE_ERROR_BODY_TOO_SHORT      0x8053042C /*!< Body shorter than expected. */
#define SCE_DNAS_CORE_ERROR_CONTENT_LENGTH      0x8053042D /*!< Unexpected Content-Length. */
#define SCE_DNAS_CORE_ERROR_NO_CONTENT_LENGTH   0x8053042E /*!< Missing Content-Length. */
#define SCE_DNAS_CORE_ERROR_LINE_TOO_LONG       0x8053042F /*!< HTTP line too long. */
#define SCE_DNAS_CORE_ERROR_MESSAGE_MAGIC       0x80530441 /*!< Bad message magic. */
#define SCE_DNAS_CORE_ERROR_MESSAGE_UNK5        0x80530442 /*!< Byte 5 of the message is not 0. */
#define SCE_DNAS_CORE_ERROR_MESSAGE_UNK6        0x80530443 /*!< Halfword 6 of the message is not 0. */
#define SCE_DNAS_CORE_ERROR_MESSAGE_TYPE        0x80530444 /*!< Unexpected message type. */
#define SCE_DNAS_CORE_ERROR_MESSAGE_HASH        0x80530445 /*!< Result does not match the challenge. */
#define SCE_DNAS_CORE_ERROR_MESSAGE_SIZE        0x80530447 /*!< Unexpected message data size. */
#define SCE_DNAS_CORE_ERROR_EMPTY_REPLY         0x80530449 /*!< Empty reply. */


#ifdef	__cplusplus
}
#endif

#endif	/* DNAS_ERROR_H */

/** @} */

