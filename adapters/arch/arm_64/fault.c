#include "console.h"
#include "inbound/trap_policy.h"
#include "sysreg.h"
#include "trap_arch.h"

/* The class of a synchronous exception (ESR_EL1, bits 31 to 26; the Arm Architecture
 * Reference Manual's table of exception classes). The ones not named are not taken to
 * EL1 from a kernel or a program of this system, or are reserved. */
static const char *const class_names[64] = {
    [0x00] = "Unknown reason",
    [CLASS_FPU] = "Floating-point or vector instruction",
    [0x0E] = "Illegal execution state",
    [CLASS_SVC] = "Supervisor call",
    [0x18] = "System register access",
    [0x20] = "Instruction abort from user mode",
    [0x21] = "Instruction abort in the kernel",
    [0x22] = "Program counter misaligned",
    [0x24] = "Data abort from user mode",
    [0x25] = "Data abort in the kernel",
    [0x26] = "Stack pointer misaligned",
    [0x3C] = "Breakpoint instruction",
};

static const char *const other_names[KINDS] = {
    [KIND_IRQ]    = "Interrupt with no handler",
    [KIND_FIQ]    = "Fast interrupt with no handler",
    [KIND_SERROR] = "System error",
};

/* What the CPU recorded about the exception it took through entry `vector`, at `pc`.
 * FAR_EL1 is the address for the aborts and the misaligned program counter; for the
 * others it says nothing. */
struct exo_fault arm_describe_fault(unsigned vector, uint64_t pc) {
    uint64_t syndrome = sysreg_read(ESR_EL1);
    unsigned kind = vector % KINDS, class = ESR_CLASS(syndrome);
    bool synchronous = kind == KIND_SYNCHRONOUS;
    return (struct exo_fault){
        .number = synchronous ? class : vector,
        .name = synchronous ? class_names[class] : other_names[kind],
        .code = syndrome,
        .pc = pc,
        .address = sysreg_read(FAR_EL1),
        .has_address = synchronous && (class == 0x20 || class == 0x21 || class == 0x22 ||
                                       class == 0x24 || class == 0x25),
    };
}

/* Called by trap_entry.S for an entry nothing should arrive at: a fault in the kernel. */
__attribute__((noreturn)) void arm_kernel_trap(uintptr_t vector) {
    struct exo_fault fault = arm_describe_fault((unsigned)vector, sysreg_read(ELR_EL1));
    exo_kernel_fault(&fault); /* without the kernel lock: this CPU may be holding it */
}
