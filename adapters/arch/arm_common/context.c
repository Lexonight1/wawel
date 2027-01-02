#include "context.h"
#include "cpu_local.h"
#include "frame.h"
#include "size_arch.h"

/* A new task's first frame, on top of its kernel stack: every register zero but the
 * stack pointer, and a state that returns to user mode with every interrupt on. */
uint64_t arch_init_user_context(uint64_t kstack_top, uint64_t entry_vaddr, uint64_t user_stack_top) {
    struct trapframe *tf = (struct trapframe *)(uintptr_t)(kstack_top - sizeof(struct trapframe));
    *tf = (struct trapframe){ .sp = user_stack_top, .pc = entry_vaddr, .pstate = ARM_USER_STATE };
    return (uint64_t)(uintptr_t)tf;
}

/* The CPU's own stack pointer for the kernel needs no telling: the return into a task
 * leaves it at the top of that task's kernel stack, just above the frame it resumed
 * (trap_entry.S). What is kept here is what that top must be, so that the next trap
 * from the task can be checked against it. */
void arch_set_kernel_stack(uint64_t kstack_top) {
    arm_this_cpu()->kernel_sp = kstack_top;
}
