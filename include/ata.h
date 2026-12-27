#ifndef MEHTA_ATA_H
#define MEHTA_ATA_H

#include "types.h"

#define ATA_SECTOR_SIZE 512u

/* Probe primary master IDE drive (PIO LBA28). Returns true if usable ATA disk found. */
bool     ata_init(void);
bool     ata_is_present(void);
uint32_t ata_sector_count(void);

/* Read/write `count` sectors (1..128) starting at 28-bit `lba`. */
bool     ata_read_sectors(uint32_t lba, uint8_t count, void *buf);
bool     ata_write_sectors(uint32_t lba, uint8_t count, const void *buf);

#endif
