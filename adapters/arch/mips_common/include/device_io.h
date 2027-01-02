#ifndef _ARCH_MIPS_COMMON_DEVICE_IO_H_
#define _ARCH_MIPS_COMMON_DEVICE_IO_H_

#include <stdint.h>

/* The kernel's pointer to the device register at physical address `phys`, which must lie
 * in the first 512 MiB: the CPU's uncached view of them (kseg1). */
#define MIPS_KSEG1 ((uintptr_t)(intptr_t)(int32_t)0xA0000000U)

static inline volatile void *mips_device(uint32_t phys) {
    return (volatile void *)(MIPS_KSEG1 + phys);
}

static inline uint32_t device_read32(uint32_t phys) {
    return *(volatile uint32_t *)mips_device(phys);
}

/* A write has reached the device before anything that follows is done. */
static inline void device_write32(uint32_t phys, uint32_t value) {
    *(volatile uint32_t *)mips_device(phys) = value;
    __asm__ volatile ("sync" : : : "memory");
}

#endif /* !_ARCH_MIPS_COMMON_DEVICE_IO_H_ */
