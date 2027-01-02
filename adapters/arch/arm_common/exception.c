#include "inbound/trap_policy.h"
#include "inbound/syscall.h"
#include "smp/kernel_lock.h"
#include "arch_init.h"
#include "console.h"
#include "cpu_local.h"
#include "frame.h"
#include "gic.h"
#include "machine.h"
#include "sched/sched.h"
#include "smp.h"
#ifdef EXO_MAILBOX_TEST
#include "smp/mailbox.h"
#endif
#include "size_arch.h"
#include "timer.h"
#include "trap_arch.h"

/* Called by trap_entry.S with the entry taken and the frame it has just saved: a
 * synchronous exception from a task, or an interrupt. Returns the frame to resume, or 0
 * if this CPU has nothing to run. */
uint64_t arm_trap(uintptr_t vector, struct trapframe *tf) {
    uint64_t frame = (uint64_t)(uintptr_t)tf;

    /* The entry built this frame where the CPU's own stack pointer stood, which for a
     * task must be the top of its kernel stack (trap_entry.S). Anywhere else, the kernel
     * has lost track of its stacks: stop before anything is written through them. */
    if (vector >= FROM_TASK && frame + sizeof(*tf) != arm_this_cpu()->kernel_sp) {
        struct exo_fault fault = {.number = vector, .pc = tf->pc, .address = frame, .has_address = true,
                                  .name = "Trap frame not at the top of the task's kernel stack"};
        exo_kernel_fault(&fault);
    }

    if (!arm_is_interrupt((unsigned)vector)) {
        exo_kernel_enter();
        /* The saved program counter is already past the instruction that made the call. */
        if (arm_is_syscall((unsigned)vector)) {
#ifdef EXO_KERNEL_FAULT_TEST
            /* Fault in the kernel with the kernel lock held: tests/arm_boot_qemu.py. */
            *(volatile uint32_t *)EXO_KERNEL_FAULT_TEST_ADDR = 1;
#endif
            return exo_syscall_enter(tf);
        }
        struct exo_fault fault = arm_describe_fault((unsigned)vector, tf->pc);
        return arm_may_be_fpu(&fault) ? exo_fpu_first_use(tf, &fault) : exo_user_fault(tf, &fault);
    }

    /* Another CPU asked for this one. A mailbox message is served without the kernel
     * lock, as on every machine: it is what a CPU that holds the lock can still be told. */
    uint32_t taken = arm_gic_take(), call;
    if (arm_gic_called(taken, &call)) {
        arm_gic_served(taken);
#ifdef EXO_MAILBOX_TEST
        if (call == EXO_IPI_MAILBOX) core_mailbox_dispatch();
#endif
        if (call != EXO_IPI_RESCHEDULE) return frame | FRAME_NO_LOCK;
        exo_kernel_enter();
        return sched_reschedule(frame);
    }

    exo_kernel_enter();
    uint32_t line = arm_gic_line(taken);
    if (arm_tick_taken(line)) {
        arm_gic_served(taken);
        return exo_timer_tick(frame);
    }
    /* The boot disk is served here, as the PC's is, and its line may interrupt again.
     * Any other line's driver is a task, which is told: that line is held back until
     * the task has served the device (SYS_IRQ_DONE). Left enabled, a line that stays
     * raised would only interrupt again at once. */
    if (line && !machine_disk_interrupt(line)) {
        arm_gic_disable(line);
        exo_irq_notify(line);
    }
    arm_gic_served(taken);
    return sched_resume_after_irq(frame);
}

/* Called by trap_entry.S once it has moved to the stack of what runs next. */
void arm_trap_complete(void) {
    exo_kernel_leave();
}

void arch_traps_init(uint64_t kstack_top) {
    /* The CPU's vector register has pointed at the vectors since the entry stub. Until the scheduler
     * names a task's stack, a trap from user mode has this one. */
    arm_this_cpu()->kernel_sp = kstack_top;
    arm_cpu_setup();
    if (!arm_gic_init())
        kprint("[IRQ] No interrupt controller this kernel can use: no device will interrupt.\n");
    arm_this_cpu()->gic_mask = arm_gic_cpu_init();
}
