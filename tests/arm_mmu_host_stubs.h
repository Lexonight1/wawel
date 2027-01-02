/* Stands in for two headers of the ARM machines in the host test of the ARM page
 * tables. ttbr.h: a variable for the register, and counters for the flushes.
 * memory_map_arch.h: frames are host memory, reached at their own addresses, where the
 * kernel reaches a frame in the upper half of its address space. */
#ifndef _ARCH_ARM64_TTBR_H_
#define _ARCH_ARM64_TTBR_H_
#define _ARCH_ARM_32_TTBR_H_
#define _ARCH_ARM_COMMON_MEMORY_MAP_ARCH_H_

#include <stdint.h>
#include "size_arch.h"

#define ARCH_RAM_BASE   0x40000000ULL
#define ARCH_RAM_LIMIT  0x80000000ULL

static inline void *arch_phys_ptr(uint64_t phys) { return (void *)(uintptr_t)phys; }
static inline uint64_t arch_ptr_phys(const void *ptr) { return (uint64_t)(uintptr_t)ptr; }

static uint64_t fake_ttbr0;
static unsigned flushed_pages, flushed_everything;

static inline uint64_t arch_read_ttbr0(void) { return fake_ttbr0; }
static inline void arch_write_ttbr0(uint64_t root_phys) { fake_ttbr0 = root_phys; flushed_everything++; }
static inline void arch_flush_page(uint64_t virt_addr) { (void)virt_addr; flushed_pages++; }

#endif
