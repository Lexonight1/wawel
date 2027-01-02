#include "arch_init.h"
#include "block.h"
#include "console.h"
#include "device_io.h"
#include "malta.h"
#include "pc/ata_pio.h"

/* The board's disks are on the IDE controller of its PC chip, whose first disk is the one
 * the kernel drives. The rule is the PC's (x86_common/ahci.c): every controller that may
 * have a disk behind it is found on the PCI bus, and one this kernel cannot look behind
 * is reported, which ends the boot. */
enum {
    PCI_IDENTITY = 0x00, /* all ones in the low half: nothing there */
    PCI_COMMAND = 0x04,
    PCI_CLASS = 0x08,    /* what it is, in the upper three bytes */
    PCI_IDE_TIMING = 0x40,
};
#define PCI_COMMAND_PORTS 1U           /* it answers at its I/O ports */
#define IDE_TIMING_DECODE 0x80008000U  /* and both of its channels do */

static uint32_t select_register(unsigned device, unsigned function, unsigned offset) {
    device_write32(MALTA_PCI_ADDRESS, 0x80000000U | device << 11 | function << 8 | offset);
    return MALTA_PCI_DATA;
}

static uint32_t pci_read(unsigned device, unsigned function, unsigned offset) {
    return device_read32(select_register(device, function, offset));
}

static void pci_write(unsigned device, unsigned function, unsigned offset, uint32_t value) {
    device_write32(select_register(device, function, offset), value);
}

static void uninspectable(const char *what) {
    kprint(what);
    block_report_uninspectable();
}

/* The IDE controller is as its reset left it: have it answer at a PC's ports, as a PC's
 * firmware would. False if it does not take it. */
static bool ide_enable(unsigned device, unsigned function) {
    pci_write(device, function, PCI_IDE_TIMING, pci_read(device, function, PCI_IDE_TIMING) | IDE_TIMING_DECODE);
    /* The upper half is the status, whose bits are cleared by writing them: written as 0. */
    pci_write(device, function, PCI_COMMAND, (pci_read(device, function, PCI_COMMAND) & 0xFFFFU) | PCI_COMMAND_PORTS);
    return pci_read(device, function, PCI_COMMAND) & PCI_COMMAND_PORTS;
}

void arch_storage_discover(const struct boot_info *info) {
    (void)info;
    bool ide = false;
    for (unsigned device = 0; device < 32; device++) {
        for (unsigned function = 0; function < 8; function++) {
            if ((pci_read(device, function, PCI_IDENTITY) & 0xFFFFU) == 0xFFFFU) continue;
            uint32_t class = pci_read(device, function, PCI_CLASS) >> 8;
            if (class >> 8 == 0x0604) {
                uninspectable("[BLOCK] Uninspectable PCI bridge.\n");
            } else if (class >> 8 == 0x0C03) {
                uninspectable("[BLOCK] Uninspectable USB controller.\n");
            } else if (class >> 16 == 0x01) {
                /* An IDE controller at a PC's ports (bits 0 and 2 of the class: at others). */
                if (!ide && class >> 8 == 0x0101 && !(class & 0x05) && ide_enable(device, function)) ide = true;
                else uninspectable("[BLOCK] Uninspectable PCI storage controller.\n");
            }
        }
    }
    if (ide) ata_pio_probe_candidates();
    else kprint("[BLOCK] No IDE controller found.\n");
}
