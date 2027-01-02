#include "console.h"
#include "inbound/trap_policy.h"
#include "size_arch.h"
#include "sysreg.h"
#include "trap_arch.h"

static const char *const kind_names[KINDS] = {
    [KIND_RESET]          = "Reset entry",
    [KIND_UNDEFINED]      = "Undefined instruction",
    [KIND_SVC]            = "Supervisor call in the kernel",
    [KIND_PREFETCH_ABORT] = "Instruction abort",
    [KIND_DATA_ABORT]     = "Data abort",
    [KIND_HYPERVISOR]     = "Hypervisor entry",
    [KIND_IRQ]            = "Interrupt with no handler",
    [KIND_FIQ]            = "Fast interrupt with no handler",
};

/* DFSR's status field, in the form it has with long-descriptor tables: an error the memory
 * system reported after the access, which belongs to no instruction. */
#define ABORT_STATUS(syndrome) ((syndrome) & 0x3F)
#define ABORT_ASYNCHRONOUS 0x11U

struct exo_fault arm_describe_fault(unsigned vector, uint64_t pc) {
    unsigned kind = vector % KINDS;
    bool data = kind == KIND_DATA_ABORT, instruction = kind == KIND_PREFETCH_ABORT;
    uint64_t syndrome = data ? sysreg_read(DFSR) : instruction ? sysreg_read(IFSR) : 0;
    bool asynchronous = data && ABORT_STATUS(syndrome) == ABORT_ASYNCHRONOUS;
    struct exo_fault fault = {
        .number = vector,
        .name = asynchronous ? "System error" : kind_names[kind],
        .code = syndrome,
        .pc = pc,
        .address = data ? sysreg_read(DFAR) : instruction ? sysreg_read(IFAR) : 0,
        .has_address = (data && !asynchronous) || instruction,
    };
    /* Masked in the kernel, such an error arrives once a task runs, whoever's access it
     * was. It is the machine's fault and not that task's, as on the 64-bit CPU. */
    if (asynchronous) exo_kernel_fault(&fault);
    return fault;
}

/* Called by trap_entry.S for an entry nothing should arrive at: a fault in the kernel. */
__attribute__((noreturn)) void arm_kernel_trap(uintptr_t vector, uintptr_t pc) {
    struct exo_fault fault = arm_describe_fault((unsigned)vector, pc);
    exo_kernel_fault(&fault); /* without the kernel lock: this CPU may be holding it */
}
