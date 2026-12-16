/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef SIRCS_H
#define SIRCS_H

#include <common_header.h>

/**
 * sceSIRCS_IrDA_Driver (sircs.prx): sends and receives Sony SIRC remote control codes on the infrared port. The
 * module also contains the "irda0:" device of irda.prx; the two exclude each other (SCE_ERROR_SIRCS_BUSY).
 *
 * A SIRC frame is a 2.4 ms leader mark, then the command (7 bits) and the device address (5, 8 or 13 bits), LSB
 * first; each bit is a 0.6 ms space and a mark of 1.2 ms (1) or 0.6 ms (0).
 */

/** The SIRC frame types: 12, 15 and 20 bits (7 command bits and 5, 8 or 13 address bits). */
#define SCE_SIRCS_TYPE_12BIT            12
#define SCE_SIRCS_TYPE_15BIT            15
#define SCE_SIRCS_TYPE_20BIT            20

/** A SIRC code. */
typedef struct {
    /** The frame type, SCE_SIRCS_TYPE_*. sceSircsReceive() returns 7 + the number of address bits received. */
    u8 type;
    /** The 7 command bits. */
    u8 cmd;
    /** The device address bits. */
    u16 devAddr;
} SceSircsData;

/* Error codes. */
/** The infrared port is in use (by the "irda0:" device, or the other way round). */
#define SCE_ERROR_SIRCS_BUSY            0x80290100
/** The frame type is not 12, 15 or 20. */
#define SCE_ERROR_SIRCS_INVALID_TYPE    0x80290200
/** The reception was aborted (the receiver reported an error, or it timed out with part of a frame). */
#define SCE_ERROR_SIRCS_RECV_ABORTED    0x80290300
/** The receiver got a malformed pulse, or a frame with more than 15 address bits. */
#define SCE_ERROR_SIRCS_RECV_ERROR      0x80290301
/** sceSircsReceive() timed out before any frame arrived. */
#define SCE_ERROR_SIRCS_RECV_TIMEOUT    0x80290302
/** Decoding errors: bad leader, command bit, address bit, end of frame. */
#define SCE_ERROR_SIRCS_BAD_LEADER      0x80290310
#define SCE_ERROR_SIRCS_BAD_CMD         0x80290311
#define SCE_ERROR_SIRCS_BAD_ADDR        0x80290312
#define SCE_ERROR_SIRCS_BAD_END         0x80290313

/**
 * Set up the SIRCS hardware and add the "irda0:" device. Called by module_start.
 *
 * @return 0 on success, < 0 on error.
 */
s32 sceSircsInit(void);

/**
 * Remove the "irda0:" device and release the SIRCS hardware.
 *
 * @return 0.
 */
s32 sceSircsEnd(void);

/**
 * Send a SIRC code. Each frame takes 45 ms at least (the frame period of SIRC remotes).
 *
 * @param data The code to send.
 * @param count The number of frames to send (remotes repeat a code 3 times at least).
 *
 * @return 0 on success, < 0 on error.
 */
s32 sceSircsSend(SceSircsData *data, s32 count);

/**
 * Receive a SIRC code.
 *
 * @param data Receives the code.
 * @param timeout The timeout in microseconds, or 0 to wait forever.
 *
 * @return 0 on success, < 0 on error.
 */
s32 sceSircsReceive(SceSircsData *data, SceUInt timeout);

#endif /* SIRCS_H */
