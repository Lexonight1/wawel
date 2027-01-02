#include "inbound/trap_policy.h"
#include "inbound/syscall.h"
#include "smp/kernel_lock.h"
#include "arch_init.h"
#include "cp0.h"
#include "cps.h"
#include "cpu_local.h"
#include "devices.h"
#include "frame.h"
#include "interrupts.h"
#include "probe.h"
#include "sched/sched.h"
#include "smp.h"
#ifdef EXO_MAILBOX_TEST
#include "smp/mailbox.h"
#endif
#include "timer.h"

/* An address the kernel has nothing at, which the EXO_KERNEL_FAULT_TEST build writes to:
 * below the first user address. */
#define EXO_KERNEL_FAULT_TEST_ADDR 0x10000000UL

/* The cause register's exception codes. The ones not named are reserved, or belong to
 * something this kernel leaves off. */
static const char *const exception_names[32] = {
    [0]  = "Interrupt with no handler",
    [1]  = "Write to a read-only page",
    [2]  = "Page fault (load or instruction)",
    [3]  = "Page fault (store)",
    [4]  = "Address error (load or instruction)",
    [5]  = "Address error (store)",
    [6]  = "Bus error (instruction)",
    [7]  = "Bus error (load or store)",
    [8]  = "Syscall",
    [9]  = "Breakpoint",
    [10] = "Reserved instruction",
    [11] = "Coprocessor unusable",
    [12] = "Arithmetic overflow",
    [13] = "Trap instruction",
    [15] = "Floating-point exception",
    [19] = "Read of a page that may not be read",
    [20] = "Execution of a page that holds no code",
    [21] = "Vector registers disabled",
    [23] = "Watchpoint",
    [24] = "Machine check",
    [30] = "Cache error",
};

/* The exceptions that leave an address in BadVAddr: one that could not be accessed. */
#define HAS_ADDRESS (1U << EXC_TLB_MODIFIED | 1U << EXC_TLB_LOAD | 1U << EXC_TLB_STORE | \
                     1U << EXC_ADDRESS_LOAD | 1U << EXC_ADDRESS_STORE | 1U << EXC_READ_INHIBIT | \
                     1U << EXC_EXECUTE_INHIBIT)

/* Another CPU asked for this one. The interrupt is taken off before the reasons are read,
 * so a reason set after the read raises it again. A mailbox message is served without the
 * kernel lock, as on every machine: it is what a CPU that holds the lock can still be
 * told. */
static uint64_t called_by_cpu(uint64_t frame) {
    struct mips_cpu *cpu = mips_this_cpu();
    cps_call_taken(cpu->index);
    uint32_t reasons = __atomic_exchange_n(&cpu->ipi_reasons, 0, __ATOMIC_ACQ_REL);
#ifdef EXO_MAILBOX_TEST
    if (reasons & (1U << EXO_IPI_MAILBOX)) core_mailbox_dispatch();
#endif
    if (!(reasons & (1U << EXO_IPI_RESCHEDULE))) return frame | FRAME_NO_LOCK;
    exo_kernel_enter();
    return sched_reschedule(frame);
}

static uint64_t interrupted(uint64_t frame, uint32_t pending) {
    if (pending & INTERRUPT_TIMER) {
        if (!mips_timer_interrupt()) return frame | FRAME_NO_LOCK;
        exo_kernel_enter();
        return exo_timer_tick(frame);
    }
    if (pending & INTERRUPT_CPU) return called_by_cpu(frame);
    /* What raised the interrupt may have thought better of it: then there is nothing to do. */
    if (!(pending & INTERRUPT_DEVICE)) return frame | FRAME_NO_LOCK;
    exo_kernel_enter();
    uint32_t line;
    if (device_interrupt_take(&line)) exo_irq_notify(line);
    return sched_resume_after_irq(frame);
}

/* Called by trap_entry.S with the frame it has just saved and what the CPU said of the
 * exception. Returns the frame to resume, or 0 if this CPU has nothing to run. */
uint64_t mips_trap(struct trapframe *tf, uint32_t cause, uintptr_t address) {
    uint64_t frame = (uint64_t)(uintptr_t)tf;
    uint32_t code = CAUSE_CODE(cause);
    if (code == EXC_INTERRUPT) return interrupted(frame, cause & (uint32_t)tf->status & INTERRUPTS);

    struct exo_fault fault = {
        .number = code, .name = exception_names[code], .code = cause, .pc = tf->epc,
        .address = address, .has_address = HAS_ADDRESS >> code & 1,
    };
    /* An exception in the kernel is fatal, and reported before the lock is asked for:
     * this CPU may be the one holding it. All but one: a read that was made to find out
     * whether anything is there (probe.h). */
    if (!(tf->status & STATUS_USER)) {
        if (code != EXC_BUS_DATA || tf->epc != (uintptr_t)mips_probe_load) exo_kernel_fault(&fault);
        tf->epc = (uintptr_t)mips_probe_refused;
        return frame | FRAME_NO_LOCK;
    }

    exo_kernel_enter();
    /* A syscall in the instruction behind a branch would have the kernel work out where
     * the branch went. No program here has one, and one that does is refused. */
    if (code == EXC_SYSCALL && !(cause & CAUSE_DELAY_SLOT)) {
        tf->epc += 4; /* the task resumes after its syscall instruction */
#ifdef EXO_KERNEL_FAULT_TEST
        /* Fault in the kernel with the kernel lock held: tests/kernel_fault_qemu.py. */
        *(volatile uint32_t *)EXO_KERNEL_FAULT_TEST_ADDR = 1;
#endif
        return exo_syscall_enter(tf);
    }
    /* Coprocessor 1 is the floating-point registers. */
    if (code == EXC_COPROCESSOR && CAUSE_COPROCESSOR(cause) == 1) return exo_fpu_first_use(tf, &fault);
    return exo_user_fault(tf, &fault);
}

/* Called by trap_entry.S once it has moved to the stack of what runs next. */
void mips_trap_complete(void) {
    exo_kernel_leave();
}

/* The CPU has taken its exceptions to trap_entry.S since its first instructions
 * (boot_entry.S). */
void arch_traps_init(uint64_t kstack_top) {
    mips_this_cpu()->kernel_sp = (uintptr_t)kstack_top;
    device_interrupts_init();
}
