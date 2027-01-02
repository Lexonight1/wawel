#ifndef _ARCH_ARM_64_TRAP_ARCH_H_
#define _ARCH_ARM_64_TRAP_ARCH_H_

#include <stdbool.h>
#include <stdint.h>
#include "inbound/trap_policy.h"
#include "sysreg.h"

/* What exception.c asks about the entry a trap came through (trap_entry.S), on a 64-bit
 * CPU. There are four kinds of exception, each from four places, which makes the sixteen
 * entries; from entry 8 on the place is a task. */
enum { KIND_SYNCHRONOUS, KIND_IRQ, KIND_FIQ, KIND_SERROR, KINDS };
#define FROM_TASK 8U

/* Two classes of synchronous exception (ESR_EL1); fault.c names the rest. */
#define CLASS_FPU 0x07U /* the floating-point registers are off (CPACR_EL1) */
#define CLASS_SVC 0x15U

static inline bool arm_is_interrupt(unsigned vector) { return vector % KINDS == KIND_IRQ; }

static inline bool arm_is_syscall(unsigned vector) {
    (void)vector; /* not an interrupt, and the register tells what it is */
    return ESR_CLASS(sysreg_read(ESR_EL1)) == CLASS_SVC;
}

/* Could it be that the floating-point registers are off? */
static inline bool arm_may_be_fpu(const struct exo_fault *fault) { return fault->number == CLASS_FPU; }

/* What the CPU recorded about the exception it took through entry `vector`, at `pc`. */
struct exo_fault arm_describe_fault(unsigned vector, uint64_t pc);

#endif /* !_ARCH_ARM_64_TRAP_ARCH_H_ */
