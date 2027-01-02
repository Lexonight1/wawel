#ifndef _ARCH_MIPS_COMMON_TLB_H_
#define _ARCH_MIPS_COMMON_TLB_H_

#include <stdint.h>
#include "cp0.h"

/* The three things mmu.c asks of the CPU: read and load the register that names the root
 * table in use, and drop every translation the CPU has cached. tests/mips_mmu_host_stubs.h
 * replaces them for the host test. */
static inline void *mips_root_read(void) {
    return (void *)cp0_read_address(CP0_SPACE);
}

static inline void mips_root_write(const void *root) {
    cp0_write_address(CP0_SPACE, (uintptr_t)root);
}

/* tlbinvf, written as its number because the assembler takes the name only with an
 * extension this kernel does not use. mips_cpu_setup() has made sure the CPU has it. */
static inline void mips_tlb_flush(void) {
    __asm__ volatile (".word 0x42000004\n\tehb" : : : "memory");
}

#endif /* !_ARCH_MIPS_COMMON_TLB_H_ */
