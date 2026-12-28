/* Driver for USB Mass Storage compliant devices
 *
 * Derived from drivers/usb/storage/{transport.c,transport.h,usb.c} of
 * Linux 2.5.72:
 *
 * Current development and maintenance by:
 *   (c) 1999-2003 Matthew Dharm (mdharm-usb@one-eyed-alien.net)
 *
 * Developed with the assistance of:
 *   (c) 2000 David L. Brown, Jr. (usb-storage@davidb.org)
 *   (c) 2000 Stephen J. Gowdy (SGowdy@lbl.gov)
 *   (c) 2002-2003 Alan Stern (stern@rowland.harvard.edu)
 *
 * Initial work by:
 *   (c) 1999 Michael Gee (michael@linuxspecific.com)
 *
 * Modified for XBlast OS, December 2026:
 *  - Only the bulk-only transport is left, and only the first LUN is used.
 *  - There is no SCSI layer here, so the few SCSI commands needed are sent by
 *    this file, which also looks at the sense data and does the retries.
 *  - No threads and no aborts, transfers use usb_bulk_msg() with a timeout.
 *  - The residue of the status wrapper is used, an empty packet before the
 *    status wrapper is skipped, a drive sending too much data gets a reset,
 *    and the delay after a reset is shorter.
 *  - Xbox memory units are accepted. They get nothing but the commands known to
 *    be used by the original Xbox software: READ CAPACITY, READ and WRITE. See
 *    7.8 in spec/stock/32_ohci_usb_access.md of https://github.com/kooscode/oxos
 *    (commit 6c1ef47c82e0).
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; either version 2, or (at your option) any
 * later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc.,
 * 675 Mass Ave, Cambridge, MA 02139, USA.
 */

#include "usbstorage.h"
#include "drivers/usb/core/usb.h"
#include "drivers/usb/sys/BootUSB.h"
#include <stdlib.h>

#define US_CLASS_MASS_STORAGE 0x08
#define US_SC_SCSI            0x06 /* Transparent SCSI */
#define US_SC_XBOX_MU         0x42 /* Xbox memory unit */
#define US_PR_BULK            0x50 /* Bulk only */

#define US_MU_NAME "Xbox Memory Unit"

/* command block wrapper */
struct bulk_cb_wrap {
    uint32_t Signature;          /* contains 'USBC' */
    uint32_t Tag;                /* unique per command id */
    uint32_t DataTransferLength; /* size of data */
    uint8_t  Flags;              /* direction in bit 7 */
    uint8_t  Lun;                /* LUN normally 0 */
    uint8_t  Length;             /* of the CDB */
    uint8_t  CDB[16];            /* max command */
};

#define US_BULK_CB_WRAP_LEN 31
#define US_BULK_CB_SIGN     0x43425355 /* spells out USBC */
#define US_BULK_FLAG_IN     0x80

/* command status wrapper */
struct bulk_cs_wrap {
    uint32_t Signature; /* should = 'USBS' */
    uint32_t Tag;       /* same as original command */
    uint32_t Residue;   /* amount not transferred */
    uint8_t  Status;    /* see below */
};

#define US_BULK_CS_WRAP_LEN 13
#define US_BULK_CS_SIGN     0x53425355 /* spells out 'USBS' */
#define US_BULK_STAT_OK     0
#define US_BULK_STAT_FAIL   1

/* bulk-only class specific request */
#define US_BULK_RESET_REQUEST 0xff

/* SCSI commands */
#define TEST_UNIT_READY   0x00
#define REQUEST_SENSE     0x03
#define INQUIRY           0x12
#define READ_CAPACITY     0x25
#define READ_10           0x28
#define WRITE_10          0x2a
#define SYNCHRONIZE_CACHE 0x35
/* With 64-bit sector numbers, older and smaller drives don't know them */
#define READ_16           0x88
#define WRITE_16          0x8a
#define SERVICE_ACTION_IN 0x9e
#define READ_CAPACITY_16  0x10 /* Service action */

#define INQUIRY_LENGTH         36
#define SENSE_LENGTH           18
#define CAPACITY_LENGTH        8
#define CAPACITY_16_LENGTH     32
#define CAPACITY_16_MIN_LENGTH 12 /* The rest isn't used */

/* Sense keys */
#define NO_SENSE        0x0
#define RECOVERED_ERROR 0x1
#define NOT_READY       0x2
#define ILLEGAL_REQUEST 0x5
#define UNIT_ATTENTION  0x6
#define DATA_PROTECT    0x7
#define ABORTED_COMMAND 0xb

/* Additional sense codes */
#define ASC_MEDIUM_CHANGED 0x28
#define ASC_NO_MEDIUM      0x3a

/* Drives can stop answering for a while when they reorganize their flash */
#define US_TIMEOUT       10000 /* In milliseconds, like the next ones */
#define US_RESET_TIMEOUT 5000
#define US_RESET_DELAY   500

/* How long a drive can take to get ready after it was plugged in */
#define US_READY_TIMEOUT_MS 5000
#define US_READY_DELAY      100

/* A drive can report a couple of events before it gets to the command */
#define US_MAX_TRIES            4
#define US_MAX_TRANSPORT_ERRORS 2

/* Some drives can't do more than 120 KB at once. Each 4 KB also uses one
 * transfer descriptor. */
#define US_MAX_TRANSFER 65536

/* Sectors that the 10 byte commands can reach */
#define US_10_BYTE_SECTORS 0x100000000ULL
/* Far more than any drive, the size in bytes still fits in 64 bits */
#define US_MAX_SECTORS (1ULL << 48)

/* Result of a transport. The errors are negative. */
#define US_TRANSPORT_GOOD   0
#define US_TRANSPORT_FAILED 1 /* Transport good, command failed. There is sense data. */

struct us_data {
    struct usb_device  *pusb_dev;
    unsigned int        send_bulk_pipe;
    unsigned int        recv_bulk_pipe;
    uint8_t             ifnum;
    uint32_t            tag;

    bool                opened;
    bool                dead; /* Doesn't answer anymore, it has to be plugged in again */
    USB_STORAGE_INFO    info;

    struct bulk_cb_wrap bcb;
    struct bulk_cs_wrap bcs;
    unsigned char       sense[SENSE_LENGTH];
    unsigned char       buffer[INQUIRY_LENGTH];
    unsigned char       sector[USB_STORAGE_MAX_SECTOR_SIZE];
};

static struct us_data *us_drives[USB_STORAGE_MAX_DRIVES];

/*
 * Transport
 */

/* A stalled endpoint is ready to be used again when this returns -EPIPE. */
static int             usb_stor_bulk_transfer(struct us_data *us, unsigned int pipe, void *buf,
                                              unsigned int length, unsigned int *act_len) {
    int partial = 0;
    int result  = usb_bulk_msg(us->pusb_dev, pipe, buf, length, &partial, US_TIMEOUT);

    if (result == -EPIPE) {
        usbprintk("usb-storage: clearing endpoint halt for pipe 0x%x\n", pipe);
        if (usb_clear_halt(us->pusb_dev, pipe) < 0) {
            result = -EIO;
        }
    }

    *act_len = partial;
    return result;
}

static int usb_stor_Bulk_transport(struct us_data *us, const unsigned char *cdb, unsigned int cdb_length,
                                   void *data, unsigned int length, bool is_write, unsigned int *act_len) {
    struct bulk_cb_wrap *bcb         = &us->bcb;
    struct bulk_cs_wrap *bcs         = &us->bcs;
    unsigned int         transferred = 0;
    unsigned int         partial;
    unsigned int         used;
    int                  result;

    *act_len = 0;

    /* set up the command wrapper */
    memset(bcb, 0, sizeof(*bcb));
    bcb->Signature          = US_BULK_CB_SIGN;
    bcb->Tag                = ++us->tag;
    bcb->DataTransferLength = length;
    bcb->Flags              = (length && !is_write) ? US_BULK_FLAG_IN : 0;
    bcb->Length             = cdb_length;
    memcpy(bcb->CDB, cdb, cdb_length);

    result = usb_stor_bulk_transfer(us, us->send_bulk_pipe, bcb, US_BULK_CB_WRAP_LEN, &partial);
    if (result || partial != US_BULK_CB_WRAP_LEN) {
        return -EIO;
    }

    /* DATA STAGE. A stall ends it early, the status tells why. */
    if (length) {
        result = usb_stor_bulk_transfer(us, is_write ? us->send_bulk_pipe : us->recv_bulk_pipe,
                                        data, length, &transferred);
        if (result && result != -EPIPE) {
            return -EIO;
        }
    }

    /* See flow chart on pg 15 of the Bulk Only Transport spec for
     * an explanation of how this code works. */
    for (int i = 0; i < 2; i++) {
        memset(bcs, 0, sizeof(*bcs));
        result = usb_stor_bulk_transfer(us, us->recv_bulk_pipe, bcs, US_BULK_CS_WRAP_LEN, &partial);
        /* Once more after a stall, or if the data was followed by an empty packet */
        if (result != -EPIPE && (result || partial)) {
            break;
        }
    }
    if (result || partial != US_BULK_CS_WRAP_LEN) {
        return -EIO;
    }

    /* This includes phase errors, they need a reset too */
    if (bcs->Signature != US_BULK_CS_SIGN || bcs->Tag != bcb->Tag ||
        bcs->Status > US_BULK_STAT_FAIL) {
        usbprintk("usb-storage: bad status, sig 0x%x tag 0x%x stat 0x%x\n",
                  bcs->Signature, bcs->Tag, bcs->Status);
        return -EIO;
    }

    /* A drive can take all the data and use only a part of it */
    used     = bcs->Residue < length ? length - bcs->Residue : 0;
    *act_len = transferred < used ? transferred : used;

    return bcs->Status == US_BULK_STAT_OK ? US_TRANSPORT_GOOD : US_TRANSPORT_FAILED;
}

/* This issues a Bulk-only Reset to the device in question, including
 * clearing the subsequent endpoint halts that may occur. */
static int usb_stor_Bulk_reset(struct us_data *us) {
    int result;
    int result2;

    usbprintk("usb-storage: bulk reset\n");
    result = usb_control_msg(us->pusb_dev, usb_sndctrlpipe(us->pusb_dev, 0), US_BULK_RESET_REQUEST,
                             USB_TYPE_CLASS | USB_RECIP_INTERFACE, 0, us->ifnum, NULL, 0,
                             US_RESET_TIMEOUT);
    if (result >= 0) {
        usb_wait(US_RESET_DELAY, NULL);

        result  = usb_clear_halt(us->pusb_dev, us->recv_bulk_pipe);
        result2 = usb_clear_halt(us->pusb_dev, us->send_bulk_pipe);
        if (result >= 0 && result2 >= 0) {
            return 0;
        }
    }

    /* Most likely unplugged. Trying again could take many seconds each time. */
    us->dead = true;
    return -ENODEV;
}

/*
 * SCSI commands
 */

/* Why the last command failed. -EAGAIN if it only has to be sent again. */
static int usb_stor_get_sense(struct us_data *us) {
    static const unsigned char cdb[6] = {REQUEST_SENSE, 0, 0, 0, SENSE_LENGTH, 0};
    unsigned int               length;

    if (us->info.isMemoryUnit) {
        return -EAGAIN;
    }

    memset(us->sense, 0, sizeof(us->sense));
    if (usb_stor_Bulk_transport(us, cdb, sizeof(cdb), us->sense, SENSE_LENGTH, false, &length) !=
        US_TRANSPORT_GOOD) {
        const int result = usb_stor_Bulk_reset(us);

        return result ? result : -EIO;
    }

    usbprintk("usb-storage: key 0x%x, ASC 0x%x, ASCQ 0x%x\n",
              us->sense[2] & 0xf, us->sense[12], us->sense[13]);
    switch (us->sense[2] & 0xf) {
    case NO_SENSE:
    case RECOVERED_ERROR:
    case ABORTED_COMMAND:
        return -EAGAIN;
    case NOT_READY:
        if (us->sense[12] == ASC_NO_MEDIUM) {
            us->opened = false;
            return -ENOMEDIUM;
        }
        return -EBUSY;
    case ILLEGAL_REQUEST:
        return -EOPNOTSUPP;
    case UNIT_ATTENTION:
        /* Don't go on with a card that isn't the one that was opened */
        if (us->sense[12] == ASC_MEDIUM_CHANGED) {
            us->opened = false;
            return -ESTALE;
        }
        return -EAGAIN;
    case DATA_PROTECT:
        return -EROFS;
    default:
        return -EIO;
    }
}

/* Returns the number of bytes transferred, or an error */
static int usb_stor_command(struct us_data *us, const unsigned char *cdb, unsigned int cdb_length,
                            void *data, unsigned int length, bool is_write) {
    int transport_errors = 0;

    for (int i = 0; i < US_MAX_TRIES; i++) {
        unsigned int act_len;
        int          result = usb_stor_Bulk_transport(us, cdb, cdb_length, data, length, is_write, &act_len);

        if (result == US_TRANSPORT_GOOD) {
            return act_len;
        }

        if (result == US_TRANSPORT_FAILED) {
            result = usb_stor_get_sense(us);
            if (result != -EAGAIN) {
                return result;
            }
            continue;
        }

        result = usb_stor_Bulk_reset(us);
        if (result) {
            return result;
        }
        if (++transport_errors == US_MAX_TRANSPORT_ERRORS) {
            break;
        }
    }

    return -EIO;
}

/* Copies a text padded with spaces, returns where it ends */
static char *usb_stor_copy_name(char *to, const unsigned char *from, int length) {
    while (length && (from[length - 1] == ' ' || from[length - 1] == 0)) {
        length--;
    }
    for (int i = 0; i < length; i++) {
        *to++ = (from[i] >= ' ' && from[i] < 0x7f) ? from[i] : '?';
    }
    *to = 0;
    return to;
}

static int usb_stor_inquiry(struct us_data *us) {
    static const unsigned char cdb[6] = {INQUIRY, 0, 0, 0, INQUIRY_LENGTH, 0};
    char                      *name   = us->info.name;
    int                        result;

    memset(us->buffer, 0, sizeof(us->buffer));
    result = usb_stor_command(us, cdb, sizeof(cdb), us->buffer, INQUIRY_LENGTH, false);
    if (result == -EOPNOTSUPP) {
        return 0; /* Can do without the name. Without a capacity it isn't a drive. */
    }
    if (result < 0) {
        return result;
    }

    /* Has to be a direct access device, and not a CD-ROM for example */
    if (us->buffer[0] != 0) {
        return -EOPNOTSUPP;
    }

    name = usb_stor_copy_name(name, &us->buffer[8], 8);
    if (name != us->info.name) {
        *name++ = ' ';
    }
    usb_stor_copy_name(name, &us->buffer[16], 16);
    return 0;
}

static int usb_stor_wait_ready(struct us_data *us) {
    static const unsigned char cdb[6] = {TEST_UNIT_READY};
    const unsigned int         start  = getMS();
    int                        result;

    /* A new drive starts by reporting that its medium has changed */
    do {
        result = usb_stor_command(us, cdb, sizeof(cdb), NULL, 0, false);
        if (result != -EBUSY && result != -ESTALE) {
            break;
        }
        usb_wait(US_READY_DELAY, NULL);
    } while (getElapsedTimeSince(start) < US_READY_TIMEOUT_MS);

    return result;
}

static unsigned int usb_stor_get_be32(const unsigned char *from) {
    return ((unsigned int)from[0] << 24) | (from[1] << 16) | (from[2] << 8) | from[3];
}

static uint64_t usb_stor_get_be64(const unsigned char *from) {
    return ((uint64_t)usb_stor_get_be32(from) << 32) | usb_stor_get_be32(&from[4]);
}

static int usb_stor_read_capacity(struct us_data *us) {
    static const unsigned char cdb[10]    = {READ_CAPACITY};
    static const unsigned char cdb_16[16] = {
        SERVICE_ACTION_IN, READ_CAPACITY_16, [13] = CAPACITY_16_LENGTH};
    uint64_t     last;
    unsigned int size;
    int          result;

    result = usb_stor_command(us, cdb, sizeof(cdb), us->buffer, CAPACITY_LENGTH, false);
    if (result < 0) {
        return result;
    }
    if (result != CAPACITY_LENGTH) {
        return -EIO;
    }

    last = usb_stor_get_be32(&us->buffer[0]);
    size = usb_stor_get_be32(&us->buffer[4]);
    /* This means that the real one needs more than 32 bits */
    if (last == 0xffffffff) {
        if (us->info.isMemoryUnit) {
            return -EOPNOTSUPP;
        }
        result = usb_stor_command(us, cdb_16, sizeof(cdb_16), us->buffer, CAPACITY_16_LENGTH, false);
        if (result < 0) {
            return result;
        }
        if (result < CAPACITY_16_MIN_LENGTH) {
            return -EIO;
        }
        last = usb_stor_get_be64(&us->buffer[0]);
        size = usb_stor_get_be32(&us->buffer[8]);
    }
    if (last >= US_MAX_SECTORS || size < USB_STORAGE_MIN_SECTOR_SIZE ||
        size > USB_STORAGE_MAX_SECTOR_SIZE || (size & (size - 1))) {
        return -EOPNOTSUPP;
    }

    us->info.sectorCount = last + 1;
    us->info.sectorSize  = size;
    return 0;
}

static int usb_stor_open(struct us_data *us) {
    int result;

    us->opened       = false;
    us->info.name[0] = 0;

    if (us->info.isMemoryUnit) {
        strcpy(us->info.name, US_MU_NAME);
        result = 0;
    } else {
        result = usb_stor_inquiry(us);
        if (result == 0) {
            result = usb_stor_wait_ready(us);
        }
    }
    if (result == 0) {
        result = usb_stor_read_capacity(us);
    }

    us->opened = result == 0;
    return result;
}

static int usb_stor_read_write(struct us_data *us, uint64_t sector, unsigned int count,
                               unsigned char *buffer, bool is_write) {
    const unsigned int max_count = US_MAX_TRANSFER / us->info.sectorSize;

    if (sector > us->info.sectorCount || count > us->info.sectorCount - sector) {
        return -EINVAL;
    }

    while (count) {
        const unsigned int  now     = count < max_count ? count : max_count;
        const unsigned int  length  = now * us->info.sectorSize;
        const unsigned char cdb[10] = {
            is_write ? WRITE_10 : READ_10, 0,
            sector >> 24, sector >> 16, sector >> 8, sector, 0,
            now >> 8, now, 0};
        const unsigned char cdb_16[16] = {
            is_write ? WRITE_16 : READ_16, 0,
            sector >> 56, sector >> 48, sector >> 40, sector >> 32,
            sector >> 24, sector >> 16, sector >> 8, sector,
            0, 0, now >> 8, now, 0, 0};
        const bool is_far = sector + now > US_10_BYTE_SECTORS;
        const int  result = usb_stor_command(us, is_far ? cdb_16 : cdb, is_far ? sizeof(cdb_16) : sizeof(cdb),
                                             buffer, length, is_write);

        if (result < 0) {
            return result;
        }
        if (result != length) {
            return -EIO;
        }

        sector += now;
        count -= now;
        buffer += length;
    }

    return 0;
}

/* Sectors that are only partly written keep the rest of their content. */
static int usb_stor_transfer_bytes(struct us_data *us, uint64_t offset, unsigned int length,
                                   unsigned char *buffer, bool is_write) {
    const unsigned int size = us->info.sectorSize;
    const uint64_t     end  = us->info.sectorCount * size;

    if (offset > end || length > end - offset) {
        return -EINVAL;
    }

    while (length) {
        const uint64_t     sector = offset / size;
        const unsigned int skip   = offset % size;
        unsigned int       now;
        int                result;

        if (skip || length < size) {
            now    = size - skip < length ? size - skip : length;
            result = usb_stor_read_write(us, sector, 1, us->sector, false);
            if (result == 0 && is_write) {
                memcpy(&us->sector[skip], buffer, now);
                result = usb_stor_read_write(us, sector, 1, us->sector, true);
            } else if (result == 0) {
                memcpy(buffer, &us->sector[skip], now);
            }
        } else {
            now    = length - length % size;
            result = usb_stor_read_write(us, sector, now / size, buffer, is_write);
        }
        if (result) {
            return result;
        }

        offset += now;
        length -= now;
        buffer += now;
    }

    return 0;
}

static int usb_stor_flush(struct us_data *us) {
    static const unsigned char cdb[10] = {SYNCHRONIZE_CACHE};
    int                        result;

    if (us->info.isMemoryUnit) {
        return 0;
    }

    result = usb_stor_command(us, cdb, sizeof(cdb), NULL, 0, false);
    /* Optional, drives without a cache don't need to know it */
    return result == -EOPNOTSUPP ? 0 : result;
}

/*
 * Interface for the rest of XBlast OS
 */

/* The drive can't go away until USBUnlock(), only the hub driver removes it. */
static int usb_stor_lock(unsigned int drive, struct us_data **us, unsigned char *mask) {
    if (drive >= USB_STORAGE_MAX_DRIVES) {
        return -ENODEV;
    }
    if (!USBLock(mask)) {
        return -EBUSY;
    }

    *us = us_drives[drive];
    if (!*us || (*us)->dead) {
        USBUnlock(*mask);
        return -ENODEV;
    }
    return 0;
}

bool UsbStorageIsAttached(unsigned int drive) {
    return drive < USB_STORAGE_MAX_DRIVES && us_drives[drive];
}

const char *UsbStorageGetName(unsigned int drive) {
    if (!UsbStorageIsAttached(drive)) {
        return "";
    }
    return us_drives[drive]->info.isMemoryUnit ? US_MU_NAME : us_drives[drive]->pusb_dev->name;
}

int UsbStorageOpen(unsigned int drive, USB_STORAGE_INFO *info) {
    struct us_data *us;
    unsigned char   mask;
    int             result = usb_stor_lock(drive, &us, &mask);

    if (result) {
        return result;
    }

    result = usb_stor_open(us);
    if (result == 0) {
        *info = us->info;
    }

    USBUnlock(mask);
    return result;
}

static int usb_stor_transfer(unsigned int drive, uint64_t sector, unsigned int count,
                             void *buffer, bool is_write) {
    struct us_data *us;
    unsigned char   mask;
    int             result = usb_stor_lock(drive, &us, &mask);

    if (result) {
        return result;
    }

    result = us->opened ? usb_stor_read_write(us, sector, count, buffer, is_write) : -ESTALE;

    USBUnlock(mask);
    return result;
}

int UsbStorageRead(unsigned int drive, uint64_t sector, unsigned int count, void *buffer) {
    return usb_stor_transfer(drive, sector, count, buffer, false);
}

int UsbStorageWrite(unsigned int drive, uint64_t sector, unsigned int count, const void *buffer) {
    return usb_stor_transfer(drive, sector, count, (void *)buffer, true);
}

static int usb_stor_access_bytes(unsigned int drive, uint64_t offset, unsigned int length,
                                 void *buffer, bool is_write) {
    struct us_data *us;
    unsigned char   mask;
    int             result = usb_stor_lock(drive, &us, &mask);

    if (result) {
        return result;
    }

    result = us->opened ? usb_stor_transfer_bytes(us, offset, length, buffer, is_write) : -ESTALE;

    USBUnlock(mask);
    return result;
}

int UsbStorageReadBytes(unsigned int drive, uint64_t offset, unsigned int length, void *buffer) {
    return usb_stor_access_bytes(drive, offset, length, buffer, false);
}

int UsbStorageWriteBytes(unsigned int drive, uint64_t offset, unsigned int length, const void *buffer) {
    return usb_stor_access_bytes(drive, offset, length, (void *)buffer, true);
}

int UsbStorageFlush(unsigned int drive) {
    struct us_data *us;
    unsigned char   mask;
    int             result = usb_stor_lock(drive, &us, &mask);

    if (result) {
        return result;
    }

    result = us->opened ? usb_stor_flush(us) : -ESTALE;

    USBUnlock(mask);
    return result;
}

/*
 * Plugging and unplugging
 */

static int storage_probe(struct usb_interface *intf, const struct usb_device_id *id) {
    struct usb_device              *udev       = interface_to_usbdev(intf);
    struct usb_host_interface      *altsetting = intf->altsetting;
    struct usb_endpoint_descriptor *ep_in      = NULL;
    struct usb_endpoint_descriptor *ep_out     = NULL;
    struct us_data                 *us;
    int                             drive;

    /* We are expecting a minimum of 2 endpoints - in and out (bulk).
     * We will ignore any others. */
    for (int i = 0; i < altsetting->desc.bNumEndpoints; i++) {
        struct usb_endpoint_descriptor *ep = &altsetting->endpoint[i].desc;

        if ((ep->bmAttributes & USB_ENDPOINT_XFERTYPE_MASK) == USB_ENDPOINT_XFER_BULK) {
            if (ep->bEndpointAddress & USB_DIR_IN) {
                ep_in = ep;
            } else {
                ep_out = ep;
            }
        }
    }
    if (!ep_in || !ep_out) {
        return -ENODEV;
    }

    for (drive = 0; drive < USB_STORAGE_MAX_DRIVES; drive++) {
        if (!us_drives[drive]) {
            break;
        }
    }
    if (drive == USB_STORAGE_MAX_DRIVES) {
        return -ENOMEM;
    }

    us = malloc(sizeof(struct us_data));
    if (!us) {
        return -ENOMEM;
    }
    memset(us, 0, sizeof(struct us_data));

    us->pusb_dev          = udev;
    us->ifnum             = altsetting->desc.bInterfaceNumber;
    us->send_bulk_pipe    = usb_sndbulkpipe(udev, ep_out->bEndpointAddress & USB_ENDPOINT_NUMBER_MASK);
    us->recv_bulk_pipe    = usb_rcvbulkpipe(udev, ep_in->bEndpointAddress & USB_ENDPOINT_NUMBER_MASK);
    us->info.isMemoryUnit = altsetting->desc.bInterfaceSubClass == US_SC_XBOX_MU;

    /* No command is sent yet. A drive that is slow to start would hold up the
     * boot, even if nobody is going to use it. */
    usb_set_intfdata(intf, us);
    us_drives[drive] = us;

    usbprintk("USB storage %d connected\n", drive);
    return 0;
}

static void storage_disconnect(struct usb_interface *intf) {
    struct us_data *us = usb_get_intfdata(intf);

    if (!us) {
        return;
    }

    usb_set_intfdata(intf, NULL);
    for (int i = 0; i < USB_STORAGE_MAX_DRIVES; i++) {
        if (us_drives[i] == us) {
            us_drives[i] = NULL;
            usbprintk("USB storage %d disconnected\n", i);
        }
    }
    free(us);
}

static struct usb_device_id storage_usb_ids[] = {
    {USB_INTERFACE_INFO(US_CLASS_MASS_STORAGE, US_SC_SCSI, US_PR_BULK)},
    {USB_INTERFACE_INFO(US_CLASS_MASS_STORAGE, US_SC_XBOX_MU, US_PR_BULK)},
    {} /* Terminating entry */
};

static struct usb_driver usb_storage_driver = {
    .name       = "usb-storage",
    .probe      = storage_probe,
    .disconnect = storage_disconnect,
    .id_table   = storage_usb_ids,
};

void UsbStorageInit(void) {
    if (usb_register(&usb_storage_driver) < 0) {
        err("Unable to register storage driver");
    }
}
