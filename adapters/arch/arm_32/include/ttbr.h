#ifndef _ARCH_ARM_32_TTBR_H_
#define _ARCH_ARM_32_TTBR_H_

#include <stdint.h>
#include "sysreg.h"

/* What mmu.c asks of the CPU: read and load the register that names the lower half's
 * root table, and drop translations it has cached. tests/arm_mmu_host_stubs.h replaces
 * them for the host test. Only this CPU's cache is dropped, as on the other machines: a
 * space is loaded on the one CPU that runs its task, and a CPU drops everything when it
 * loads another. */
static inline uint64_t arch_read_ttbr0(void) {
    return sysreg_read(TTBR0_EL1);
}

/* The first barrier puts what was written to a table before the walks that follow. What
 * the CPU has learned of branches goes with the translations it learned them under. */
static inline void arch_flush_everything(void) {
    __asm__ volatile ("dsb ishst\n mcr p15, 0, %0, c8, c7, 0\n mcr p15, 0, %0, c7, c5, 6\n dsb nsh\n isb"
                      : : "r"(0) : "memory"); /* TLBIALL, BPIALL */
}

/* Every address space uses address-space ID 0, so a new root makes every cached
 * translation of the lower half stale: drop them all. */
static inline void arch_write_ttbr0(uint64_t root_phys) {
    sysreg_write(TTBR0_EL1, root_phys);
    sysreg_sync();
    arch_flush_everything();
}

/* The instruction takes the page's address, with the address-space ID, 0, below it. */
static inline void arch_flush_page(uint64_t virt_addr) {
    __asm__ volatile ("dsb ishst\n mcr p15, 0, %0, c8, c7, 1\n mcr p15, 0, %0, c7, c5, 6\n dsb nsh\n isb"
                      : : "r"((uint32_t)virt_addr & ~0xFFFU) : "memory"); /* TLBIMVA, BPIALL */
}

#endif /* !_ARCH_ARM_32_TTBR_H_ */
