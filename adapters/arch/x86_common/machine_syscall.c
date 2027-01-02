#include "machine_syscall.h"
#include "inbound/syscall.h"
#include "pc/pc_devices.h"
#include "port_io.h"
#ifdef EXO_AHCI_PROBE_TEST
#include "pci.h"
#endif

#ifdef EXO_AHCI_PROBE_TEST
/* SYS_PCI_CONFIG_READ: one aligned 32-bit read of a function's configuration space.
 * SYS_AHCI_PROBE_MMIO: a read-only CAP_MMIO for the ABAR of an AHCI controller. */
static void pci_probe_syscall(exo_task_t caller, uint64_t number, struct trapframe *tf) {
    uint64_t refused = number == SYS_AHCI_PROBE_MMIO ? EXO_INVALID_CAP : (uint64_t)-1;
    const struct exo_cap *cap = exo_cap_lookup(caller, (cap_id_t)arch_syscall_arg(tf, 0),
                                               CAP_RIGHT_READ);
    if (!cap || cap->type != CAP_PCI_CONFIG || arch_syscall_arg(tf, 1) > UINT16_MAX) {
        arch_syscall_return(tf, refused);
        return;
    }
    uint16_t bdf = (uint16_t)arch_syscall_arg(tf, 1);
    if (number == SYS_PCI_CONFIG_READ) {
        uint64_t offset = arch_syscall_arg(tf, 2);
        arch_syscall_return(tf, offset > 252 || (offset & 3)
                                ? refused : pci_config_read32(bdf, (uint8_t)offset));
        return;
    }
    uint32_t identity = pci_config_read32(bdf, 0);
    uint32_t class_code = pci_config_read32(bdf, 8);
    uint32_t bar = pci_config_read32(bdf, 0x24);
    uint32_t base = bar & ~0xFU;
    if ((identity & 0xFFFFU) == 0xFFFFU ||
        (class_code & 0xFFFFFF00U) != 0x01060100U ||
        (bar & 7U) != 0 || !base || (base & 0xFFFU) || base == 0xFFFFF000U) {
        arch_syscall_return(tf, refused);
        return;
    }
    arch_syscall_return(tf, exo_cap_mint(caller, CAP_MMIO, base, CAP_RIGHT_READ));
}
#endif

bool arch_dispatch_machine_syscall(exo_task_t caller, uint64_t number, struct trapframe *tf) {
    switch (number) {
    /* The keyboard's two ports, for the holder of its interrupt line. */
    case SYS_PORT_IN8: {
        uint16_t port = (uint16_t)arch_syscall_arg(tf, 1);
        const struct exo_cap *cap = exo_cap_lookup(caller, (cap_id_t)arch_syscall_arg(tf, 0),
                                                   CAP_RIGHT_READ);
        bool allowed = cap && cap->type == CAP_IRQ && cap->resource == PC_KBD_IRQ_LINE &&
                       (port == PC_KBD_DATA_PORT || port == PC_KBD_STATUS_PORT);
        arch_syscall_return(tf, allowed ? (uint64_t)inb(port) : (uint64_t)-1);
        return true;
    }

#ifdef EXO_AHCI_PROBE_TEST
    case SYS_PCI_CONFIG_READ:
    case SYS_AHCI_PROBE_MMIO:
        pci_probe_syscall(caller, number, tf);
        return true;
#endif

    default:
        return false;
    }
}
