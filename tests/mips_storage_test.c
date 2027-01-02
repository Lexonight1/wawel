/* Host test of how the MIPS board's disks are found: storage.c on a PCI bus that is a table
 * of this program. Which controllers end the boot, which one is used, and that it is
 * turned on first, as a PC's firmware would have done. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define _ARCH_MIPS_COMMON_DEVICE_IO_H_
#include <stdint.h>
static uint32_t device_read32(uint32_t phys);
static void device_write32(uint32_t phys, uint32_t value);
#include "../adapters/arch/mips_common/storage.c"

struct function {
    uint32_t class;      /* class, subclass, interface; 0: nothing there */
    uint32_t command, timing;
    bool stuck;          /* its command register takes nothing */
};
static struct function bus[32][8];
static uint32_t selected;
static unsigned probed, reported;

static struct function *function_at(uint32_t address) {
    assert(address >> 31 && (address >> 16 & 0x7FFF) == 0 && address % 4 == 0); /* bus 0 */
    return &bus[address >> 11 & 31][address >> 8 & 7];
}

static uint32_t device_read32(uint32_t phys) {
    assert(phys == 0x1BE00CFCU);
    const struct function *f = function_at(selected);
    if (!f->class) return UINT32_MAX;
    switch (selected & 0xFF) {
    case 0x00: return 0x71118086U;
    case 0x04: return f->command | 0x02800000U;
    case 0x08: return f->class << 8 | 0x01;
    case 0x40: return f->timing;
    default: assert(!"a register nobody asked about"); return 0;
    }
}

static void device_write32(uint32_t phys, uint32_t value) {
    if (phys == 0x1BE00CF8U) {
        selected = value;
        return;
    }
    assert(phys == 0x1BE00CFCU);
    struct function *f = function_at(selected);
    assert(f->class >> 16 == 1); /* nothing but a storage controller is written to */
    if ((selected & 0xFF) == 0x04) {
        assert(value >> 16 == 0); /* its status is not cleared on the way */
        if (!f->stuck) f->command = value;
    } else {
        assert((selected & 0xFF) == 0x40);
        f->timing = value;
    }
}

void kprint(const char *text) { assert(text[0] == '['); }
void block_report_uninspectable(void) { reported++; }
void ata_pio_probe_candidates(void) {
    /* By now the controller answers at its ports, on both channels. */
    assert((bus[10][1].command & 1) && (bus[10][1].timing & 0x80008000U) == 0x80008000U);
    probed++;
}

/* The board as it is without its USB controller, then `class` at one more place. */
static void discover(unsigned device, unsigned function, uint32_t class) {
    memset(bus, 0, sizeof(bus));
    bus[0][0].class = 0x060000;
    bus[10][0].class = 0x060100;
    bus[10][1] = (struct function){.class = 0x010180, .command = 0x0004, .timing = 0x00001234};
    bus[10][3].class = 0x068000;
    if (class) bus[device][function].class = class;
    probed = reported = 0;
    arch_storage_discover(0);
}

int main(void) {
    discover(0, 0, 0);
    assert(probed == 1 && reported == 0);
    assert(bus[10][1].command == 5 && bus[10][1].timing == 0x80009234U); /* what was set before stays */
    /* What may have a disk behind it that this kernel cannot see ends the boot: another IDE
     * controller, SCSI, AHCI, NVMe, USB of each kind, a bridge to another bus. */
    const uint32_t hidden[] = {0x010180, 0x010000, 0x010601, 0x010802, 0x0C0300, 0x0C0310, 0x0C0320, 0x0C0330, 0x060400};
    for (unsigned i = 0; i < sizeof(hidden) / sizeof(hidden[0]); i++) {
        discover(31, 7, hidden[i]);
        assert(probed == 1 && reported == 1);
        discover(10, 2, hidden[i]);
        assert(probed == 1 && reported == 1);
        if (!i) continue; /* of two IDE controllers the first is used */
        discover(1, 0, hidden[i]); /* found before the one that is used */
        assert(probed == 1 && reported == 1);
    }
    /* A network card, a display, a sound card do not. */
    const uint32_t harmless[] = {0x020000, 0x030000, 0x040100, 0x0C0500};
    for (unsigned i = 0; i < sizeof(harmless) / sizeof(harmless[0]); i++) {
        discover(11, 0, harmless[i]);
        assert(probed == 1 && reported == 0);
    }
    /* An IDE controller at ports of its own choosing, on either channel, is not a PC's. */
    for (uint32_t native = 1; native <= 4; native *= 4) {
        discover(10, 1, 0x010180 | native);
        assert(probed == 0 && reported == 1);
    }
    /* Nor is one that does not turn on. */
    memset(bus, 0, sizeof(bus));
    bus[3][0] = (struct function){.class = 0x010180, .stuck = true};
    probed = reported = 0;
    arch_storage_discover(0);
    assert(probed == 0 && reported == 1);
    memset(bus, 0, sizeof(bus));
    reported = 0;
    arch_storage_discover(0);
    assert(probed == 0 && reported == 0);
    printf("MIPS storage test passed\n");
    return 0;
}
