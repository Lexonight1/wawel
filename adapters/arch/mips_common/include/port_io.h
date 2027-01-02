#ifndef _ARCH_MIPS_COMMON_PORT_IO_H_
#define _ARCH_MIPS_COMMON_PORT_IO_H_

#include <stdint.h>
#include "device_io.h"
#include "malta.h"

/* The I/O ports of the board's PC devices. This CPU has no instructions for ports: the
 * bridge to the PCI bus makes port accesses of accesses to a stretch of memory. */

static inline uint8_t inb(uint16_t port) {
    return *(volatile uint8_t *)mips_device(MALTA_IO_PORTS + port);
}

static inline void outb(uint16_t port, uint8_t value) {
    *(volatile uint8_t *)mips_device(MALTA_IO_PORTS + port) = value;
    __asm__ volatile ("sync" : : : "memory");
}

static inline uint16_t inw(uint16_t port) {
    return *(volatile uint16_t *)mips_device(MALTA_IO_PORTS + port);
}

static inline void outw(uint16_t port, uint16_t value) {
    *(volatile uint16_t *)mips_device(MALTA_IO_PORTS + port) = value;
    __asm__ volatile ("sync" : : : "memory");
}

#endif /* !_ARCH_MIPS_COMMON_PORT_IO_H_ */
