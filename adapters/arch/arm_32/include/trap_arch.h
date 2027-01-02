#ifndef _ARCH_ARM_32_TRAP_ARCH_H_
#define _ARCH_ARM_32_TRAP_ARCH_H_

#include <stdbool.h>
#include <stdint.h>
#include "inbound/trap_policy.h"

/* What exception.c asks about the entry a trap came through (trap_entry.S), on a 32-bit
 * CPU. The CPU has eight entries, one for each kind of exception and none for where it was
 * taken from; trap_entry.S adds 8 to the number if that was a task. */
enum { KIND_RESET, KIND_UNDEFINED, KIND_SVC, KIND_PREFETCH_ABORT, KIND_DATA_ABORT, KIND_HYPERVISOR,
       KIND_IRQ, KIND_FIQ, KINDS };
#define FROM_TASK 8U

static inline bool arm_is_interrupt(unsigned vector) { return vector % KINDS == KIND_IRQ; }
static inline bool arm_is_syscall(unsigned vector) { return vector % KINDS == KIND_SVC; }

/* Could it be that the floating-point registers are off? That has no exception of its own
 * here: the instruction is an undefined one, as any the CPU does not know. */
static inline bool arm_may_be_fpu(const struct exo_fault *fault) {
    return fault->number == FROM_TASK + KIND_UNDEFINED;
}

/* What the CPU recorded about the exception it took through entry `vector`, at `pc`. */
struct exo_fault arm_describe_fault(unsigned vector, uint64_t pc);

#endif /* !_ARCH_ARM_32_TRAP_ARCH_H_ */
