#ifndef _ARCH_MIPS_COMMON_CPU_LOCAL_H_
#define _ARCH_MIPS_COMMON_CPU_LOCAL_H_

#include <stddef.h>
#include <stdint.h>
#include "cp0.h"
#include "frame_layout.h"

/* What each CPU keeps for itself. Every CPU has the address of its own structure in a
 * register that user mode cannot reach (CP0_THIS_CPU). */
struct mips_cpu {
    uintptr_t kernel_sp;      /* top of the kernel stack a trap from user mode starts on */
    uintptr_t idle_stack_top; /* where this CPU waits when it has no task */
    uint32_t index;           /* this CPU's number, from 0: the boot CPU is 0 */
    uint32_t online;          /* set by the CPU itself once it can take interrupts */
    uint32_t ipi_reasons;     /* why other CPUs interrupted this one: a bit for each enum exo_ipi */
};
_Static_assert(offsetof(struct mips_cpu, kernel_sp) == CPU_KERNEL_SP, "kernel_sp");
_Static_assert(offsetof(struct mips_cpu, idle_stack_top) == CPU_IDLE_STACK, "idle_stack_top");

extern struct mips_cpu mips_cpus[];

static inline struct mips_cpu *mips_this_cpu(void) {
    return (struct mips_cpu *)cp0_read_address(CP0_THIS_CPU);
}

#endif /* !_ARCH_MIPS_COMMON_CPU_LOCAL_H_ */
