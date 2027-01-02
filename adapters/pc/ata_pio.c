#include "pc/ata_pio.h"
#include "console.h"
#include "exo_config.h"
#include "memory_map.h"
#include "mm/pmm.h"
#include "smp.h"
#include "clock.h"
#include "port_io.h"

static exo_spinlock_t ata_lock = EXO_SPINLOCK_INIT;
/* One status wait, bounded by the kernel clock: the 30 s the AHCI paths allow a command. */
#define ATA_POLL_TIMEOUT_US 30000000ULL

static bool ata_wait(uint16_t base, bool need_data, uint8_t *status) {
    uint64_t deadline = exo_clock_deadline_us(ATA_POLL_TIMEOUT_US);
    for (;;) {
        bool expired = exo_clock_passed(deadline);
        uint8_t s = inb(base + 7);
        if (s == 0 || s == 0xFF) return false;
        if (!(s & 0x80)) {
            if (status) *status = s;
            if (s & 0x21) return false;
            if (!need_data || (s & 0x08)) return true;
        }
        if (expired) return false;
        arch_cpu_pause();
    }
}

static bool ata_wait_idle(uint16_t base) {
    uint64_t deadline = exo_clock_deadline_us(ATA_POLL_TIMEOUT_US);
    for (;;) {
        bool expired = exo_clock_passed(deadline);
        uint8_t status = inb(base + 7);
        if (!status || status == 0xFF) return false;
        if (!(status & 0x88)) return true;
        if (expired) return false;
        arch_cpu_pause();
    }
}

static bool ata_wait_complete(uint16_t base) {
    uint64_t deadline = exo_clock_deadline_us(ATA_POLL_TIMEOUT_US);
    for (;;) {
        bool expired = exo_clock_passed(deadline);
        uint8_t status = inb(base + 7);
        if (!status || status == 0xFF) return false;
        if (!(status & 0x80)) {
            if (status & 0x21) return false;
            if (!(status & 0x08)) return true;
        }
        if (expired) return false;
        arch_cpu_pause();
    }
}

static void ata_select(uint16_t base, uint16_t control, bool slave) {
    outb(base + 6, 0xA0 | (slave ? 0x10 : 0));
    for (unsigned i = 0; i < 4; i++) (void)inb(control);
}

/* Returns 0 on success, 1 for CHECK CONDITION, -1 for a transport error. */
static int atapi_packet(uint16_t base, const uint8_t packet[12], uint8_t *data,
                        unsigned data_capacity) {
    outb(base + 1, 0);
    outb(base + 4, (uint8_t)data_capacity);
    outb(base + 5, (uint8_t)(data_capacity >> 8));
    outb(base + 7, 0xA0);
    if (!ata_wait(base, true, 0)) return -1;
    for (unsigned i = 0; i < 12; i += 2)
        outw(base, (uint16_t)packet[i] | ((uint16_t)packet[i + 1] << 8));

    uint8_t status = 0;
    if (!ata_wait(base, false, &status)) return (status & 1) ? 1 : -1;
    if (status & 0x08) {
        unsigned length = inb(base + 4) | ((unsigned)inb(base + 5) << 8);
        if (!data || !length || length > data_capacity) return -1;
        for (unsigned i = 0; i < length; i += 2) {
            uint16_t word = inw(base);
            data[i] = (uint8_t)word;
            if (i + 1 < length) data[i + 1] = (uint8_t)(word >> 8);
        }
        if (!ata_wait(base, false, &status) || (status & 0x08)) return -1;
    } else if (data_capacity) {
        return -1;
    }
    return 0;
}

static bool atapi_empty(uint16_t base) {
    const uint8_t test_ready[12] = {0};
    const uint8_t request_sense[12] = {0x03, 0, 0, 0, 18};
    uint8_t sense[18] = {0};
    if (atapi_packet(base, test_ready, 0, 0) != 1) return false;
    if (atapi_packet(base, request_sense, sense, sizeof(sense)) != 0) return false;
    return (sense[0] & 0x7E) == 0x70 && (sense[2] & 0x0F) == 2 && sense[12] == 0x3A;
}

void ata_pio_probe_candidates(void) {
    static const uint16_t bases[] = {0x1F0, 0x170};
    static const uint16_t controls[] = {0x3F6, 0x376};
    for (unsigned channel = 0; channel < 2; channel++) {
        uint16_t base = bases[channel];
        for (unsigned slave = 0; slave < 2; slave++) {
            ata_select(base, controls[channel], slave != 0);
            uint8_t status = inb(base + 7);
            if (!status || status == 0xFF) continue;
            if (!ata_wait_idle(base)) {
                kprint("[BLOCK] IDE device not ready.\n");
                block_report_uninspectable();
                continue;
            }
            outb(base + 2, 0);
            outb(base + 3, 0);
            outb(base + 4, 0);
            outb(base + 5, 0);
            outb(base + 7, 0xEC);
            status = inb(base + 7);
            if (!status || status == 0xFF) {
                kprint("[BLOCK] IDE device disappeared during identify.\n");
                block_report_uninspectable();
                continue;
            }
            bool identified = ata_wait(base, true, &status);
            uint8_t mid = inb(base + 4), high = inb(base + 5);
            if (!identified && ((mid == 0x14 && high == 0xEB) ||
                                (mid == 0x69 && high == 0x96))) {
                if (!atapi_empty(base)) {
                    kprint("[BLOCK] Uninspectable ATAPI device or medium.\n");
                    block_report_uninspectable();
                }
                continue;
            }
            if (!identified) {
                kprint("[BLOCK] IDE identify failed.\n");
                block_report_uninspectable();
                continue;
            }
            uint16_t identify[256];
            for (unsigned i = 0; i < 256; i++) identify[i] = inw(base);
            if (!ata_wait_complete(base)) {
                kprint("[BLOCK] IDE identify transfer failed.\n");
                block_report_uninspectable();
                continue;
            }
            uint32_t sectors = (uint32_t)identify[60] | ((uint32_t)identify[61] << 16);
            uint32_t logical_words = 256;
            if ((identify[106] & 0xD000U) == 0x5000U)
                logical_words = (uint32_t)identify[117] | ((uint32_t)identify[118] << 16);
            if (channel || slave || !(identify[49] & (1U << 9)) ||
                sectors < EXOFS_END_LBA || logical_words != SECTOR_SIZE / 2) {
                kprint("[BLOCK] Uninspectable IDE disk.\n");
                block_report_uninspectable();
            } else if (!block_candidate_add(&ata_pio_block_ops, 0)) {
                kprint("[BLOCK] Could not register IDE disk.\n");
            }
        }
    }
    ata_select(0x1F0, 0x3F6, false);
}

static bool ata_read_sectors(uint32_t lba, uint8_t count, uint16_t *words) {
    if (!ata_wait_idle(0x1F0)) return false;

    outb(0x1F6, 0xE0 | ((lba >> 24) & 0x0F));
    outb(0x1F2, count);
    outb(0x1F3, (uint8_t)(lba & 0xFF));
    outb(0x1F4, (uint8_t)((lba >> 8) & 0xFF));
    outb(0x1F5, (uint8_t)((lba >> 16) & 0xFF));
    outb(0x1F7, 0x20);

    for (uint8_t s = 0; s < count; s++) {
        if (!ata_wait(0x1F0, true, 0)) return false;
        for (int w = 0; w < 256; w++) words[s * 256 + w] = inw(0x1F0);
    }
    return ata_wait_complete(0x1F0);
}

static bool ata_write_sectors(uint32_t lba, uint8_t count, const uint16_t *words) {
    if (!block_write_allowed(lba, count)) return false;
    if (!ata_wait_idle(0x1F0)) return false;

    outb(0x1F6, 0xE0 | ((lba >> 24) & 0x0F));
    outb(0x1F2, count);
    outb(0x1F3, (uint8_t)(lba & 0xFF));
    outb(0x1F4, (uint8_t)((lba >> 8) & 0xFF));
    outb(0x1F5, (uint8_t)((lba >> 16) & 0xFF));
    outb(0x1F7, 0x30);

    for (uint8_t s = 0; s < count; s++) {
        if (!ata_wait(0x1F0, true, 0)) return false;
        for (int w = 0; w < 256; w++) outw(0x1F0, words[s * 256 + w]);
    }
    if (!ata_wait_complete(0x1F0)) return false;
    outb(0x1F7, 0xE7);
    return ata_wait_complete(0x1F0);
}

static bool ata_locked_transfer(bool write, uint32_t lba, uint8_t count, uint64_t buf) {
    exo_spin_lock(&ata_lock);
    bool ok = write ? ata_write_sectors(lba, count, arch_phys_ptr(buf))
                    : ata_read_sectors(lba, count, arch_phys_ptr(buf));
    exo_spin_unlock(&ata_lock);
    return ok;
}

static int ata_pio_sync_io(void *ctx, uint64_t lba, uint32_t count,
                           uint64_t phys_addr, bool write) {
    (void)ctx;
    if (!count || count > DISK_MAX_SECTORS_PER_IO || lba > 0x0FFFFFFFULL ||
        count > 0x10000000ULL - lba || !phys_addr || phys_addr >= PMM_MAX_PHYS ||
        (uint64_t)count * SECTOR_SIZE > PMM_MAX_PHYS - phys_addr) return BLOCK_ERR_INVALID;
    return ata_locked_transfer(write, (uint32_t)lba, (uint8_t)count, phys_addr)
           ? BLOCK_OK : BLOCK_ERR_IO;
}

const struct block_ops ata_pio_block_ops = {
    .name = "ata-pio",
    .total_sectors = 0,
    .sync_io = ata_pio_sync_io,
    .submit_async = 0,
};
