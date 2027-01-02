/* Stands in for two headers of adapters/arch/mips_common in the host test of the page
 * tables: tlb.h, with a variable for the register and a counter for the flushes, and
 * memory_map_arch.h, with RAM that is an array of this program. */
#ifndef _ARCH_MIPS_COMMON_TLB_H_
#define _ARCH_MIPS_COMMON_TLB_H_
#define _ARCH_MIPS_COMMON_MEMORY_MAP_ARCH_H_

#include <assert.h>
#include <stdint.h>

#define ARCH_RAM_BASE  0x00100000ULL
#define ARCH_RAM_LIMIT 0x10000000ULL

#define TEST_FRAMES 64U
static uint8_t test_ram[TEST_FRAMES * 4096] __attribute__((aligned(4096)));

static inline void *arch_phys_ptr(uint64_t phys) {
    assert(phys >= ARCH_RAM_BASE && phys < ARCH_RAM_BASE + sizeof(test_ram));
    return &test_ram[phys - ARCH_RAM_BASE];
}

extern uint32_t mips_kernel_root[];
static uint64_t kernel_root_phys;
static inline uint64_t arch_ptr_phys(const void *ptr) {
    if (ptr == mips_kernel_root) return kernel_root_phys;
    return (uint64_t)((const uint8_t *)ptr - test_ram) + ARCH_RAM_BASE;
}

static const void *root_register;
static unsigned flushes;
static inline void *mips_root_read(void) { return (void *)(uintptr_t)root_register; }
static inline void mips_root_write(const void *root) { root_register = root; }
static inline void mips_tlb_flush(void) { flushes++; }

#endif
