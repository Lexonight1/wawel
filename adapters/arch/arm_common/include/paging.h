#ifndef _ARCH_ARM_COMMON_PAGING_H_
#define _ARCH_ARM_COMMON_PAGING_H_

#include <stdint.h>

/* Fill the root table of the upper half (one frame, whatever part of it the CPU reads) with the kernel's own
 * mappings, each a gigabyte block at ARM_KERNEL_OFFSET above its physical address
 * and closed to user mode: the machine's devices in the gigabyte from address 0, and RAM
 * from ARCH_RAM_BASE to `ram_end` in whole gigabytes. That is all of RAM and not only
 * the window the frame allocator manages. The entry stub's own table, which this one
 * replaces, has the first gigabyte of RAM only. */
void arm_kernel_root_init(uint64_t *root, uint64_t ram_end);

#endif /* !_ARCH_ARM_COMMON_PAGING_H_ */
