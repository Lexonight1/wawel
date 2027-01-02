#include "idt.h"
#include "pc/i8259.h"
#include "console.h"
#include "inbound/syscall.h"
#include "inbound/trap_policy.h"
#include "sched/sched.h"
#include "smp/kernel_lock.h"
#ifdef EXO_MAILBOX_TEST
#include "smp/mailbox.h"
#endif
#include "smp.h"
#include "lapic.h"
#include "ahci_dma.h"
#include "block.h"
#include "clock.h"
#include "size_arch.h"

extern uintptr_t isr_stub_table[32];
extern void isr32(void);
extern void isr33(void);
extern void isr43(void);
extern void isr240(void);
extern void isr241(void);
extern void isr128(void);

static struct idt_entry idt[256];

static const char *const exception_names[32] = {
    [0]  = "Divide-by-Zero (#DE)",
    [1]  = "Debug (#DB)",
    [2]  = "Non-Maskable Interrupt (NMI)",
    [3]  = "Breakpoint (#BP)",
    [4]  = "Overflow (#OF)",
    [5]  = "Bound Range Exceeded (#BR)",
    [6]  = "Invalid Opcode (#UD)",
    [7]  = "Device Not Available (#NM)",
    [8]  = "Double Fault (#DF)",
    [10] = "Invalid TSS (#TS)",
    [11] = "Segment Not Present (#NP)",
    [12] = "Stack-Segment Fault (#SS)",
    [13] = "General Protection Fault (#GP)",
    [14] = "Page Fault (#PF)",
    [16] = "x87 Floating-Point (#MF)",
    [17] = "Alignment Check (#AC)",
    [18] = "Machine Check (#MC)",
    [19] = "SIMD Floating-Point (#XM)",
};

/* What a gate looks like is the register width's (idt.h). */
static void idt_set_gate(uint8_t vec, uintptr_t handler, uint8_t type_attr) {
    idt_entry_set(&idt[vec], handler, 0x08, type_attr);
}

void idt_init(void) {
    for (int i = 0; i < 256; i++) {
        idt_entry_set(&idt[i], 0, 0, 0);
    }

    for (uint8_t i = 0; i < 32; i++) {
        idt_set_gate(i, isr_stub_table[i], 0x8E);
    }
    idt_set_gate(32,   (uintptr_t)isr32,  0x8E); /* PIT Timer IRQ 0 */
    idt_set_gate(33,   (uintptr_t)isr33,  0x8E); /* PS/2 Keyboard IRQ 1 */
    idt_set_gate(AHCI_IRQ_VECTOR, (uintptr_t)isr43, 0x8E);
    idt_set_gate(LAPIC_VECTOR_RESCHEDULE, (uintptr_t)isr240, 0x8E);
#ifdef EXO_MAILBOX_TEST
    idt_set_gate(LAPIC_VECTOR_MAILBOX, (uintptr_t)isr241, 0x8E);
#endif
    idt_set_gate(0x80, (uintptr_t)isr128, 0xEE); /* Ring-3 Exokernel Hypercall */

    struct idtr idtr_val = {
        .limit = sizeof(idt) - 1,
        .base  = (uintptr_t)&idt[0],
    };

    __asm__ volatile ("lidt %0" : : "m"(idtr_val));
}

/* #NM: a floating-point instruction while CR0.TS is set (fpu_switch.h). */
#define VECTOR_NO_FPU 7

static struct exo_fault describe_fault(const struct trapframe *tf) {
    struct exo_fault fault = {
        .number = tf->vector,
        .name = tf->vector < 32 ? exception_names[tf->vector] : 0,
        .code = tf->err_code,
        .pc = trap_pc(tf),
        .has_address = tf->vector == 14, /* a page fault leaves the address in CR2 */
    };
    if (fault.has_address) {
        uintptr_t cr2;
        __asm__ volatile ("mov %%cr2, %0" : "=r"(cr2));
        fault.address = cr2;
    }
    return fault;
}

static uint64_t trap_dispatch_locked(struct trapframe *tf) {
    uint64_t cur_rsp = (uint64_t)(uintptr_t)tf;

    if (tf->vector == 3) {
        kprint("[TRAP] Caught Breakpoint (#BP) at RIP=");
        kprint_hex(trap_pc(tf));
        kprint(" -> resuming!\n");
        return cur_rsp;
    }

    /* PIT Timer IRQ 0 (vector 32) */
    if (tf->vector == 32) {
        pic_send_eoi(0);
        return exo_timer_tick(cur_rsp);
    }

    if (tf->vector == LAPIC_VECTOR_RESCHEDULE) {
        lapic_eoi();
        return sched_reschedule(cur_rsp);
    }

#ifdef EXO_AHCI_MSI_TEST
    if (tf->vector == AHCI_MSI_TEST_VECTOR) {
        ahci_msi_test_irq();
        lapic_eoi();
        return cur_rsp;
    }
#else
    if (tf->vector == AHCI_IRQ_VECTOR) {
        ahci_irq_handler();
        lapic_eoi();
        return sched_resume_after_irq(cur_rsp);
    }
#endif

    /* PS/2 Keyboard IRQ 1 (vector 33): notify delegated CAP_IRQ owner */
    if (tf->vector == 33) {
        exo_irq_notify(1);
        pic_send_eoi(1);
        return sched_resume_after_irq(cur_rsp);
    }

    /* Exokernel Hypercall Gate (int 0x80) */
    if (tf->vector == 0x80) {
#ifdef EXO_KERNEL_FAULT_TEST
        /* Fault in kernel mode with kernel_lock held: tests/kernel_fault_qemu.py. */
        *(volatile uint64_t *)(uintptr_t)EXO_KERNEL_FAULT_TEST_ADDR = 1;
#endif
        struct exo_fault fault;
        if (!trap_syscall_arguments(tf, &fault)) return exo_user_fault(tf, &fault);
        return exo_syscall_enter(tf);
    }

    /* A CPU exception in user mode ends the task, not the system. */
    if ((tf->cs & 3) == 3) {
        struct exo_fault fault = describe_fault(tf);
        return tf->vector == VECTOR_NO_FPU ? exo_fpu_first_use(tf, &fault) : exo_user_fault(tf, &fault);
    }

    /* An interrupt vector nothing handles, taken in kernel mode. */
    struct exo_fault fault = describe_fault(tf);
    exo_kernel_fault(&fault);
}

uint64_t trap_dispatch(struct trapframe *tf) {
#ifdef EXO_MAILBOX_TEST
    if (tf->vector == LAPIC_VECTOR_MAILBOX) {
        lapic_eoi();
        core_mailbox_dispatch();
        return (uint64_t)(uintptr_t)tf;
    }
#endif

    /* A CPU exception in kernel mode is fatal. #BP is the one the kernel resumes from. */
    if (tf->vector < 32 && tf->vector != 3 && (tf->cs & 3) == 0) {
        struct exo_fault fault = describe_fault(tf);
        exo_kernel_fault(&fault); /* before the lock: this CPU may be holding it */
    }

    exo_kernel_enter();
    return trap_syscall_results(trap_dispatch_locked(tf));
}

/* Called by trap_entry.S once it has moved to the stack of what runs next. */
void trap_complete(void) {
    exo_kernel_leave();
}

void idt_load_ap(void) {
    struct idtr idtr_val = {
        .limit = sizeof(idt) - 1,
        .base  = (uintptr_t)&idt[0],
    };
    __asm__ volatile ("lidt %0" : : "m"(idtr_val) : "memory");
}
