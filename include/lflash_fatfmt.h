/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef LFLASH_FATFMT_H
#define LFLASH_FATFMT_H

#include "common_header.h"

/** The FAT type cannot be chosen (internal, never returned). */
#define SCE_LFLASH_FATFMT_ERROR_FAT_TYPE        0x80270101
/** Bad option or argument, bad device geometry or out-of-range parameter. */
#define SCE_LFLASH_FATFMT_ERROR_INVALID_ARG     0x80270102

/**
 * Write an empty FAT12/FAT16 file system (boot sector, FATs, root directory) on a flash partition.
 *
 * The arguments are those of a command line, the first one (the program name) ignored:
 * `[options] <device>`, e.g. { "fatfmt", "lflash0:0,1" }. Options take a number (decimal, octal with a
 * leading 0 or hexadecimal with 0x; any number of leading '-' negate it) or a string:
 *
 * | Option            | Boot sector field          | Default                               |
 * |-------------------|----------------------------|---------------------------------------|
 * | -c N              | sectors per cluster        | 32 (must be a power of two below 256) |
 * | -r N              | reserved sectors           | 1                                     |
 * | -n N              | number of FATs             | 2 (at least 2)                        |
 * | -e N              | root directory entries     | 512                                   |
 * | -m N              | media descriptor           | 0xF8 (0xF0 or 0xF8..0xFF)             |
 * | -u N              | sectors per track          | 32                                    |
 * | -h N              | number of heads            | 64                                    |
 * | -o N              | hidden sectors             | from ioctl 0x554D5302 of the device   |
 * | -s N              | total sectors              | the size of the device                |
 * | -I N              | volume ID                  | ignored: always 0x06060010            |
 * | -L name           | volume label (11 chars)    | "NO NAME"                             |
 * | -O name           | OEM name (8 chars)         | "6600-FAT"                            |
 * | -cluster_align    | round the reserved area and the root directory up to whole clusters (default) |
 * | -nocluster_align  | do not                                                                       |
 * | -debug            | no effect                                                                    |
 *
 * @param argc The number of arguments.
 * @param argv The arguments.
 *
 * @return 0 on success, < 0 on error: SCE_LFLASH_FATFMT_ERROR_INVALID_ARG (also when the partition needs FAT32,
 * which is not supported), an error of the device, or -1 when a write fails.
 */
s32 sceLflashFatfmtStartFatfmt(s32 argc, char *argv[]);

#endif /* LFLASH_FATFMT_H */
