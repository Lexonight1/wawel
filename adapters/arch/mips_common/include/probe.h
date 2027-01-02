#ifndef _ARCH_MIPS_COMMON_PROBE_H_
#define _ARCH_MIPS_COMMON_PROBE_H_

#include <stdbool.h>
#include <stdint.h>

/* Read a device register that may not exist: false if nothing answers there (trap_entry.S
 * and exception.c). Once the kernel's exceptions are its own, which they are from its
 * first instructions on. */
bool mips_probe_read(const volatile void *address, uint32_t *value);

/* The one instruction of it that may be refused, and where it goes on then. */
extern const uint8_t mips_probe_load[], mips_probe_refused[];

#endif /* !_ARCH_MIPS_COMMON_PROBE_H_ */
