#ifndef _ARCH_ARM64_TTBR_H_
#define _ARCH_ARM64_TTBR_H_

#include <stdint.h>
#include "sysreg.h"

/* What mmu.c asks of the CPU: read and load the register that names the lower half's
 * root table, and drop translations it has cached. tests/arm_mmu_host_stubs.h
 * replaces them for the host test. Only this CPU's cache is dropped, as on the other
 * machines: a space is loaded on the one CPU that runs its task, and a CPU drops
 * everything when it loads another. */
static inline uint64_t arch_read_ttbr0(void) {
    return sysreg_read(TTBR0_EL1);
}

/* The first barrier puts what was written to a table before the walks that follow. */
static inline void arch_flush_everything(void) {
    __asm__ volatile ("dsb ishst\n tlbi vmalle1\n dsb nsh\n isb" : : : "memory");
}

/* Every address space uses address-space ID 0, so a new root makes every cached
 * translation of the lower half stale: drop them all. */
static inline void arch_write_ttbr0(uint64_t root_phys) {
    sysreg_write(TTBR0_EL1, root_phys);
    sysreg_sync();
    arch_flush_everything();
}

/* The instruction takes the page's number, not its address. */
static inline void arch_flush_page(uint64_t virt_addr) {
    __asm__ volatile ("dsb ishst\n tlbi vae1, %0\n dsb nsh\n isb" : : "r"(virt_addr >> 12) : "memory");
}

#endif /* !_ARCH_ARM64_TTBR_H_ */
