#ifndef _ARCH_ARM_COMMON_MEMORY_MAP_ARCH_H_
#define _ARCH_ARM_COMMON_MEMORY_MAP_ARCH_H_

#include <stdint.h>
#include "size_arch.h"

/* The ARM half of ports/outbound/memory_map.h.
 *
 * RAM starts at 1 GiB on QEMU's virt machine. The kernel manages the first gigabyte of it,
 * or nearly (size_arch.h). What is RAM inside the window, and what of it the firmware
 * keeps, comes from the device tree. */
#define ARCH_RAM_BASE   ((uint64_t)ARM_RAM_BASE)
#define ARCH_RAM_LIMIT  (ARCH_RAM_BASE + ARM_RAM_WINDOW)

/* The window is where user programs live, so the kernel does not use it at its own
 * addresses: every physical address, of RAM and of a device, is reached in the upper
 * half of the address space, ARM_KERNEL_OFFSET above itself. The kernel's own image
 * is there too, so a pointer into it converts like any other. */
static inline void *arch_phys_ptr(uint64_t phys) {
    return (void *)(uintptr_t)(phys + ARM_KERNEL_OFFSET);
}

static inline uint64_t arch_ptr_phys(const void *ptr) {
    return (uint64_t)(uintptr_t)ptr - ARM_KERNEL_OFFSET;
}

#endif /* !_ARCH_ARM_COMMON_MEMORY_MAP_ARCH_H_ */
