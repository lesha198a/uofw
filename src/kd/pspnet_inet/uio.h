/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* The part of NetBSD 1.5's sys/sys/uio.h that pspnet_inet uses. */

#ifndef INET_UIO_H
#define INET_UIO_H

#include <common/types.h>

struct iovec {
    void *iov_base; /* 0: base address */
    u32 iov_len; /* 4: length */
};

enum uio_rw { UIO_READ, UIO_WRITE };

struct uio {
    struct iovec *uio_iov; /* 0: pointer to array of iovecs */
    s32 uio_iovcnt; /* 4: number of iovecs in array */
    s32 uio_offset; /* 8: offset into file this uio corresponds to */
    s32 uio_resid; /* 12: residual i/o count */
    enum uio_rw uio_rw; /* 16 */
}; /* size: 20 */

#endif /* INET_UIO_H */
