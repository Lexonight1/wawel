#ifndef _ARCH_MIPS_COMMON_MEMORY_MAP_ARCH_H_
#define _ARCH_MIPS_COMMON_MEMORY_MAP_ARCH_H_

#include <stdint.h>
#include "user_abi.h"

/* The MIPS half of ports/outbound/memory_map.h.
 *
 * The board's RAM starts at physical address 0. Its first 256 MiB are there, and above
 * them lie the devices; RAM beyond that is elsewhere and is not used. The first MiB is the
 * firmware's, which leaves the kernel's arguments in it. */
#define ARCH_RAM_BASE   0x00100000ULL
#define ARCH_RAM_LIMIT  0x10000000ULL

/* The CPU shows the kernel the first 512 MiB of physical addresses twice, without any page
 * table: cached from here on (kseg0), where the kernel runs and reaches RAM, and uncached
 * 512 MiB further up (kseg1), where it reaches devices (device_io.h). On a 64-bit CPU both
 * are the same addresses with their sign extended, at the top of the address space. */
#define MIPS_KSEG0 ((uintptr_t)(intptr_t)(int32_t)0x80000000U)

static inline void *arch_phys_ptr(uint64_t phys) {
    return (void *)(MIPS_KSEG0 + (uintptr_t)phys);
}

static inline uint64_t arch_ptr_phys(const void *ptr) {
    return (uintptr_t)ptr - MIPS_KSEG0;
}

#endif /* !_ARCH_MIPS_COMMON_MEMORY_MAP_ARCH_H_ */
