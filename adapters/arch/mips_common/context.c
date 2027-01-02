#include "context.h"
#include "cp0.h"
#include "cpu_local.h"
#include "frame.h"

/* A new task's first frame, on top of its kernel stack: every register zero but the stack
 * pointer, and a status that returns to user mode with interrupts on. The floating-point
 * registers are off in it, whatever the task that spawns has. */
uint64_t arch_init_user_context(uint64_t kstack_top, uint64_t entry_vaddr, uint64_t user_stack_top) {
    struct trapframe *tf = (struct trapframe *)(uintptr_t)(kstack_top - sizeof(struct trapframe));
    *tf = (struct trapframe){
        .r[FRAME_SP] = (uintptr_t)user_stack_top - CALL_AREA,
        .epc = (uintptr_t)entry_vaddr,
        .status = STATUS_TASK,
    };
    return (uint64_t)(uintptr_t)tf;
}

/* Where the next trap from user mode on this CPU builds its frame. */
void arch_set_kernel_stack(uint64_t kstack_top) {
    mips_this_cpu()->kernel_sp = (uintptr_t)kstack_top;
}
