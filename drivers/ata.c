#include "ata.h"

#include "io.h"

#include <stddef.h>
#include <stdint.h>

#define ATA_DATA          0x1F0
#define ATA_ERROR         0x1F1
#define ATA_SECTOR_COUNT  0x1F2
#define ATA_LBA_LOW       0x1F3
#define ATA_LBA_MID       0x1F4
#define ATA_LBA_HIGH      0x1F5
#define ATA_DRIVE         0x1F6
#define ATA_STATUS        0x1F7
#define ATA_COMMAND       0x1F7
#define ATA_ALT_STATUS    0x3F6

#define ATA_STATUS_ERR 0x01
#define ATA_STATUS_DRQ 0x08
#define ATA_STATUS_DF  0x20
#define ATA_STATUS_BSY 0x80
#define ATA_TIMEOUT    1000000U

static uint32_t disk_sectors;

static void ata_delay_400ns(void) {
    (void)inb(ATA_ALT_STATUS);
    (void)inb(ATA_ALT_STATUS);
    (void)inb(ATA_ALT_STATUS);
    (void)inb(ATA_ALT_STATUS);
}

static int ata_wait_not_busy(uint8_t* status_out) {
    for (uint32_t i = 0; i < ATA_TIMEOUT; i++) {
        uint8_t status = inb(ATA_STATUS);
        if (status == 0 || status == 0xFF) {
            return -1;
        }
        if ((status & ATA_STATUS_BSY) == 0) {
            if (status_out != NULL) {
                *status_out = status;
            }
            return 0;
        }
    }

    return -1;
}

static int ata_wait_data_request(void) {
    uint8_t status;

    for (uint32_t i = 0; i < ATA_TIMEOUT; i++) {
        status = inb(ATA_STATUS);
        if (status == 0 || status == 0xFF) {
            return -1;
        }
        if ((status & ATA_STATUS_BSY) != 0) {
            continue;
        }
        if ((status & (ATA_STATUS_ERR | ATA_STATUS_DF)) != 0) {
            (void)inb(ATA_ERROR);
            return -1;
        }
        if ((status & ATA_STATUS_DRQ) != 0) {
            return 0;
        }
    }

    return -1;
}

static int ata_validate_range(uint32_t lba, uint8_t count,
                              const void* buffer) {
    uint64_t end = (uint64_t)lba + count;

    return buffer != NULL && count != 0 && lba <= 0x0FFFFFFFU &&
           end <= disk_sectors && end <= 0x10000000ULL;
}

int ata_init(void) {
    uint16_t identify[256];
    uint8_t status;

    disk_sectors = 0;
    outb(ATA_ALT_STATUS, 0x02);
    outb(ATA_DRIVE, 0xA0);
    ata_delay_400ns();
    outb(ATA_SECTOR_COUNT, 0);
    outb(ATA_LBA_LOW, 0);
    outb(ATA_LBA_MID, 0);
    outb(ATA_LBA_HIGH, 0);
    outb(ATA_COMMAND, 0xEC);

    status = inb(ATA_STATUS);
    if (status == 0 || status == 0xFF ||
        ata_wait_not_busy(&status) != 0 ||
        (status & (ATA_STATUS_ERR | ATA_STATUS_DF)) != 0 ||
        ata_wait_data_request() != 0) {
        return -1;
    }

    for (size_t i = 0; i < 256; i++) {
        identify[i] = inw(ATA_DATA);
    }
    disk_sectors = (uint32_t)identify[60] |
                   ((uint32_t)identify[61] << 16);
    if (disk_sectors == 0) {
        return -1;
    }

    outb(ATA_ALT_STATUS, 0x02);
    return 0;
}

int ata_read_sectors(uint32_t lba, uint8_t count, uint8_t* buf) {
    uint8_t status;

    if (!ata_validate_range(lba, count, buf) ||
        ata_wait_not_busy(NULL) != 0) {
        return -1;
    }

    outb(ATA_DRIVE, (uint8_t)(0xE0U | ((lba >> 24) & 0x0FU)));
    ata_delay_400ns();
    outb(ATA_SECTOR_COUNT, count);
    outb(ATA_LBA_LOW, (uint8_t)(lba & 0xFFU));
    outb(ATA_LBA_MID, (uint8_t)((lba >> 8) & 0xFFU));
    outb(ATA_LBA_HIGH, (uint8_t)((lba >> 16) & 0xFFU));
    outb(ATA_COMMAND, 0x20);

    for (uint32_t sector = 0; sector < count; sector++) {
        if (ata_wait_data_request() != 0) {
            return -1;
        }

        for (size_t word = 0; word < 256; word++) {
            uint16_t value = inw(ATA_DATA);
            buf[sector * 512U + word * 2U] = (uint8_t)(value & 0xFFU);
            buf[sector * 512U + word * 2U + 1U] =
                (uint8_t)(value >> 8);
        }
        ata_delay_400ns();
    }

    if (ata_wait_not_busy(&status) != 0 ||
        (status & (ATA_STATUS_ERR | ATA_STATUS_DF)) != 0) {
        (void)inb(ATA_ERROR);
        return -1;
    }
    return 0;
}

int ata_write_sectors(uint32_t lba, uint8_t count, const uint8_t* buf) {
    uint8_t status;

    if (!ata_validate_range(lba, count, buf) ||
        ata_wait_not_busy(NULL) != 0) {
        return -1;
    }

    outb(ATA_DRIVE, (uint8_t)(0xE0U | ((lba >> 24) & 0x0FU)));
    ata_delay_400ns();
    outb(ATA_SECTOR_COUNT, count);
    outb(ATA_LBA_LOW, (uint8_t)(lba & 0xFFU));
    outb(ATA_LBA_MID, (uint8_t)((lba >> 8) & 0xFFU));
    outb(ATA_LBA_HIGH, (uint8_t)((lba >> 16) & 0xFFU));
    outb(ATA_COMMAND, 0x30);

    for (uint32_t sector = 0; sector < count; sector++) {
        if (ata_wait_data_request() != 0) {
            return -1;
        }

        for (size_t word = 0; word < 256; word++) {
            size_t byte = sector * 512U + word * 2U;
            uint16_t value = (uint16_t)buf[byte] |
                             ((uint16_t)buf[byte + 1U] << 8);
            outw(ATA_DATA, value);
        }
        ata_delay_400ns();
    }

    outb(ATA_COMMAND, 0xE7);
    if (ata_wait_not_busy(&status) != 0 ||
        (status & (ATA_STATUS_ERR | ATA_STATUS_DF)) != 0) {
        (void)inb(ATA_ERROR);
        return -1;
    }

    return 0;
}

uint32_t ata_sector_count(void) {
    return disk_sectors;
}
