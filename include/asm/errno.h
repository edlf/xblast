#ifndef _I386_ERRNO_H
#define _I386_ERRNO_H

#define ENOENT      2      /* No such file or directory */
#define EIO         5      /* I/O error */
#define EAGAIN      11     /* Try again */
#define ENOMEM      12     /* Out of memory */
#define EFAULT      14     /* Bad address */
#define EBUSY       16     /* Device or resource busy */
#define ENODEV      19     /* No such device */
#define EINVAL      22     /* Invalid argument */
#define ENOSPC      28     /* No space left on device */
#define EROFS       30     /* Read-only file system */
#define EPIPE       32     /* Broken pipe */
#define EWOULDBLOCK EAGAIN /* Operation would block */

#define ENOSR       63  /* Out of streams resources */
#define ENOLINK     67  /* Link has been severed */
#define ECOMM       70  /* Communication error on send */
#define EPROTO      71  /* Protocol error */
#define EOVERFLOW   75  /* Value too large for defined data type */
#define EILSEQ      84  /* Illegal byte sequence */
#define EMSGSIZE    90  /* Message too long */
#define EOPNOTSUPP  95  /* Operation not supported on transport endpoint */
#define ECONNRESET  104 /* Connection reset by peer */
#define ESHUTDOWN   108 /* Cannot send after transport endpoint shutdown */
#define ETIMEDOUT   110 /* Connection timed out */
#define EALREADY    114 /* Operation already in progress */
#define EINPROGRESS 115 /* Operation now in progress */
#define ESTALE      116 /* Stale NFS file handle */
#define EREMOTEIO   121 /* Remote I/O error */

#define ENOMEDIUM 123 /* No medium found */

#endif
