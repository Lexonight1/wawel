#include "arch_init.h"
#include "ahci.h"
#include "pc/ata_pio.h"
#include "cpu.h"
#include "gdt.h"
#include "idt.h"
#include "pc/i8259.h"
#include "timer.h"

void arch_cpu_init(void) {
    struct cpu_info cpu;
    cpu_detect(&cpu);
    cpu_print_info(&cpu);
    cpu_enable_protections(&cpu);
}

/* AHCI first: it reports whether the legacy IDE ports are safe to probe as well. */
void arch_storage_discover(const struct boot_info *info) {
    if (ahci_discover_storage(info)) ata_pio_probe_candidates();
}

void arch_traps_init(uint64_t kstack_top) {
    gdt_init(kstack_top);
    idt_init();
    pic_init();
}

void arch_tick_init(uint32_t hz) {
    pit_init(hz);
}
