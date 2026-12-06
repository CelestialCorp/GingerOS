#ifndef ATA_H
#define ATA_H

#include <stdint.h>

int ata_init(void);
int ata_read_sectors(uint32_t lba, uint8_t count, uint8_t* buf);
int ata_write_sectors(uint32_t lba, uint8_t count, const uint8_t* buf);
uint32_t ata_sector_count(void);

#endif
