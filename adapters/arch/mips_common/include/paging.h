#ifndef _ARCH_MIPS_COMMON_PAGING_H_
#define _ARCH_MIPS_COMMON_PAGING_H_

#include <stdint.h>

/* A page table is one frame of 1,024 entries (mmu.c). The CPU knows nothing of it: it asks
 * the kernel for each translation it lacks, and trap_entry.S reads the tables then. */
typedef uint32_t page_entry_t;
#define PT_ENTRIES 1024U

/* The address space of a CPU that runs no task: a root that maps nothing. The kernel
 * itself needs no table. */
extern page_entry_t mips_kernel_root[PT_ENTRIES];

#endif /* !_ARCH_MIPS_COMMON_PAGING_H_ */
