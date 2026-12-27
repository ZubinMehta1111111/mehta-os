#include "ata.h"
#include "io.h"
#include "proc.h"

/* Primary IDE channel I/O ports */
#define ATA_IO_BASE       0x1F0u
#define ATA_REG_DATA      (ATA_IO_BASE + 0u)
#define ATA_REG_ERROR     (ATA_IO_BASE + 1u)
#define ATA_REG_SECCOUNT  (ATA_IO_BASE + 2u)
#define ATA_REG_LBA0      (ATA_IO_BASE + 3u)
#define ATA_REG_LBA1      (ATA_IO_BASE + 4u)
#define ATA_REG_LBA2      (ATA_IO_BASE + 5u)
#define ATA_REG_HDDEVSEL  (ATA_IO_BASE + 6u)
#define ATA_REG_COMMAND   (ATA_IO_BASE + 7u)
#define ATA_REG_STATUS    (ATA_IO_BASE + 7u)
#define ATA_REG_ALTSTATUS 0x3F6u
#define ATA_REG_CONTROL   0x3F6u

/* Status bits */
#define ATA_SR_ERR  0x01u
#define ATA_SR_DRQ  0x08u
#define ATA_SR_DF   0x20u
#define ATA_SR_DRDY 0x40u
#define ATA_SR_BSY  0x80u

/* ATA commands */
#define ATA_CMD_READ_PIO    0x20u
#define ATA_CMD_WRITE_PIO   0x30u
#define ATA_CMD_CACHE_FLUSH 0xE7u
#define ATA_CMD_IDENTIFY    0xECu

#define ATA_POLL_LIMIT      100000u
#define ATA_MIN_SECTORS     160u

static bool     g_ata_present = false;
static uint32_t g_ata_sectors = 0;
static uint16_t g_identify_buf[256];

static void ata_delay_400ns(void) {
    (void)inb(ATA_REG_ALTSTATUS);
    (void)inb(ATA_REG_ALTSTATUS);
    (void)inb(ATA_REG_ALTSTATUS);
    (void)inb(ATA_REG_ALTSTATUS);
}

static bool ata_wait_not_busy(void) {
    for (uint32_t i = 0; i < ATA_POLL_LIMIT; i++) {
        uint8_t st = inb(ATA_REG_STATUS);
        if ((st & ATA_SR_BSY) == 0) {
            return true;
        }
    }
    return false;
}

static bool ata_wait_drq(void) {
    for (uint32_t i = 0; i < ATA_POLL_LIMIT; i++) {
        uint8_t st = inb(ATA_REG_STATUS);
        if (st & (ATA_SR_ERR | ATA_SR_DF)) {
            return false;
        }
        if ((st & ATA_SR_BSY) == 0 && (st & ATA_SR_DRQ)) {
            return true;
        }
    }
    return false;
}

bool ata_init(void) {
    g_ata_present = false;
    g_ata_sectors = 0;

    /* Floating bus check */
    if (inb(ATA_REG_STATUS) == 0xFFu) {
        return false;
    }

    /* Disable IDE IRQ (nIEN = 1) since we operate in pure PIO polling mode */
    outb(ATA_REG_CONTROL, 0x02u);

    /* Select primary master */
    outb(ATA_REG_HDDEVSEL, 0xA0u);
    ata_delay_400ns();

    outb(ATA_REG_SECCOUNT, 0);
    outb(ATA_REG_LBA0, 0);
    outb(ATA_REG_LBA1, 0);
    outb(ATA_REG_LBA2, 0);

    outb(ATA_REG_COMMAND, ATA_CMD_IDENTIFY);
    ata_delay_400ns();

    uint8_t st = inb(ATA_REG_STATUS);
    if (st == 0 || st == 0xFFu) {
        return false;
    }

    if (!ata_wait_not_busy()) {
        return false;
    }

    /* Non-zero LBA1/LBA2 indicates ATAPI/SATA rather than plain ATA */
    if (inb(ATA_REG_LBA1) != 0 || inb(ATA_REG_LBA2) != 0) {
        return false;
    }

    if (!ata_wait_drq()) {
        return false;
    }

    for (size_t i = 0; i < 256; i++) {
        g_identify_buf[i] = inw(ATA_REG_DATA);
    }

    uint32_t sectors = (uint32_t)g_identify_buf[60] | ((uint32_t)g_identify_buf[61] << 16);
    if (sectors < ATA_MIN_SECTORS) {
        return false;
    }

    g_ata_sectors = sectors;
    g_ata_present = true;
    return true;
}

bool ata_is_present(void) {
    return g_ata_present;
}

uint32_t ata_sector_count(void) {
    return g_ata_sectors;
}

bool ata_read_sectors(uint32_t lba, uint8_t count, void *buf) {
    if (!g_ata_present || !buf || count == 0) return false;
    if (lba >= 0x10000000u || (uint32_t)count > g_ata_sectors || lba > g_ata_sectors - (uint32_t)count) {
        return false;
    }

    proc_preempt_disable();
    bool ok = false;
    if (!ata_wait_not_busy()) goto out;

    outb(ATA_REG_HDDEVSEL, (uint8_t)(0xE0u | ((lba >> 24) & 0x0Fu)));
    ata_delay_400ns();
    outb(ATA_REG_SECCOUNT, count);
    outb(ATA_REG_LBA0, (uint8_t)(lba & 0xFFu));
    outb(ATA_REG_LBA1, (uint8_t)((lba >> 8) & 0xFFu));
    outb(ATA_REG_LBA2, (uint8_t)((lba >> 16) & 0xFFu));
    outb(ATA_REG_COMMAND, ATA_CMD_READ_PIO);

    uint8_t *dst = (uint8_t *)buf;
    for (uint8_t s = 0; s < count; s++) {
        ata_delay_400ns();
        if (!ata_wait_drq()) {
            goto out;
        }
        for (size_t i = 0; i < 256; i++) {
            uint16_t w = inw(ATA_REG_DATA);
            dst[i * 2]     = (uint8_t)(w & 0xFFu);
            dst[i * 2 + 1] = (uint8_t)((w >> 8) & 0xFFu);
        }
        dst += ATA_SECTOR_SIZE;
    }
    ok = true;
out:
    proc_preempt_enable();
    return ok;
}

bool ata_write_sectors(uint32_t lba, uint8_t count, const void *buf) {
    if (!g_ata_present || !buf || count == 0) return false;
    if (lba >= 0x10000000u || (uint32_t)count > g_ata_sectors || lba > g_ata_sectors - (uint32_t)count) {
        return false;
    }

    proc_preempt_disable();
    bool ok = false;
    if (!ata_wait_not_busy()) goto out;

    outb(ATA_REG_HDDEVSEL, (uint8_t)(0xE0u | ((lba >> 24) & 0x0Fu)));
    ata_delay_400ns();
    outb(ATA_REG_SECCOUNT, count);
    outb(ATA_REG_LBA0, (uint8_t)(lba & 0xFFu));
    outb(ATA_REG_LBA1, (uint8_t)((lba >> 8) & 0xFFu));
    outb(ATA_REG_LBA2, (uint8_t)((lba >> 16) & 0xFFu));
    outb(ATA_REG_COMMAND, ATA_CMD_WRITE_PIO);

    const uint8_t *src = (const uint8_t *)buf;
    for (uint8_t s = 0; s < count; s++) {
        ata_delay_400ns();
        if (!ata_wait_drq()) {
            goto out;
        }
        for (size_t i = 0; i < 256; i++) {
            uint16_t w = (uint16_t)src[i * 2] | ((uint16_t)src[i * 2 + 1] << 8);
            outw(ATA_REG_DATA, w);
        }
        src += ATA_SECTOR_SIZE;
    }

    /* Flush write cache so backing disk image is up to date before halt/reboot */
    outb(ATA_REG_COMMAND, ATA_CMD_CACHE_FLUSH);
    ata_delay_400ns();
    ok = ata_wait_not_busy();
out:
    proc_preempt_enable();
    return ok;
}
