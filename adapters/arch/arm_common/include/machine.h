#ifndef _ARCH_ARM_COMMON_MACHINE_H_
#define _ARCH_ARM_COMMON_MACHINE_H_

#include <stdbool.h>
#include <stdint.h>
#include "machine_tree.h"

/* What the kernel is handed on ARM, as the entry stub (boot_entry.S) stores it: one
 * word. Everything else the boot needs is read from the device tree when it is asked
 * for. To the rest of the kernel struct boot_info is an incomplete type. */
struct boot_info {
    uint64_t tree; /* the address of the device tree from a Linux-protocol boot loader (in x0,
                    * or in r2 on a 32-bit CPU); 0 from the emulator's loader of an ELF
                    * image, which leaves it at the start of RAM */
};
extern struct boot_info arm_boot_info;

/* Does this CPU forbid the kernel a task's pages outside the access window (PAN)? Set
 * by arch_cpu_init(); the window (user_access_arch.h) does nothing where it is false. */
extern bool arm_pan;

/* What every CPU sets up for itself before it takes a trap from user mode. */
void arm_cpu_setup(void);

#endif /* !_ARCH_ARM_COMMON_MACHINE_H_ */
