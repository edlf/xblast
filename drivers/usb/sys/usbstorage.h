#ifndef __DRIVERS_USB_SYS_USBSTORAGE_H__
#define __DRIVERS_USB_SYS_USBSTORAGE_H__

#include <stdbool.h>
#include <stdint.h>

#define USB_STORAGE_MAX_DRIVES      8
#define USB_STORAGE_MIN_SECTOR_SIZE 512
#define USB_STORAGE_MAX_SECTOR_SIZE 4096

typedef struct {
    bool         isMemoryUnit; /* Xbox memory unit, there is no partition table on those */
    unsigned int sectorSize;   /* In bytes */
    uint64_t     sectorCount;
    char         name[26]; /* Vendor and model, can be empty */
} USB_STORAGE_INFO;

void        UsbStorageInit(void);

/* True as soon as something is plugged in, it may still turn out to be unusable. */
bool        UsbStorageIsAttached(unsigned int drive);

/* What the drive calls itself, to be shown to the user. Known as soon as it's
 * plugged in. Empty if there's nothing, and only valid until it's unplugged. */
const char *UsbStorageGetName(unsigned int drive);

/*
 * The functions below wait for the drive and must be called from the main loop.
 * They return 0 or a negative error code of asm/errno.h:
 *   -ENODEV     nothing there, or it was unplugged
 *   -ENOMEDIUM  card reader without a card
 *   -ESTALE     not opened, or the card was changed since. Open it again.
 *   -EROFS      write protected
 *   -EBUSY      the USB code is already in use, or the drive isn't ready
 *   -EINVAL     sectors outside of the drive
 *   -EOPNOTSUPP not a drive that can be used
 *   -EIO        anything else
 */

/* Needed before reading or writing, and again after the drive was unplugged. */
int         UsbStorageOpen(unsigned int drive, USB_STORAGE_INFO *info);
int         UsbStorageRead(unsigned int drive, uint64_t sector, unsigned int count, void *buffer);
int         UsbStorageWrite(unsigned int drive, uint64_t sector, unsigned int count, const void *buffer);
/* Any part of the drive, in bytes. For what doesn't care about the size of the sectors. */
int         UsbStorageReadBytes(unsigned int drive, uint64_t offset, unsigned int length, void *buffer);
int         UsbStorageWriteBytes(unsigned int drive, uint64_t offset, unsigned int length, const void *buffer);
/* Call it after the last write. Drives are allowed to keep data in a cache. */
int         UsbStorageFlush(unsigned int drive);

#endif
