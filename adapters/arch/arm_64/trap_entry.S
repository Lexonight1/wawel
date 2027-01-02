/* Where every exception arrives (VBAR_EL1), and how a CPU gets back out: to a task, or
 * to its idle loop.
 *
 * The CPU has sixteen entries of 128 bytes: four kinds of exception (synchronous,
 * interrupt, fast interrupt, system error) from each of four places. Three are
 * expected: a synchronous exception from a task, which is a syscall or the task's
 * fault, and an interrupt from a task or from the kernel, where only the idle loop
 * runs with interrupts on. Every other entry is a fault in the kernel itself:
 * arm_kernel_trap() is told which entry was taken, reports it and does not return,
 * which is why such an entry may overwrite x0.
 *
 * Entry. The CPU has already changed to the kernel's stack pointer (SP_EL1) and masked
 * every interrupt. Coming from a task, that stack pointer is the top of the task's
 * kernel stack: it was left there by the return that started the task, since a task's
 * frame is always the topmost thing on its kernel stack (arm_trap() checks that it
 * is). The frame is built below it.
 *
 * Exit, as on every architecture of this kernel: arm_trap() returns the frame to
 * resume or 0 for "nothing to run". The CPU moves to that frame's stack, or to its idle
 * stack, and only then gives up the kernel lock (arm_trap_complete()), because
 * until then it still stands on the stack of the task it left. */
#include "frame_layout.h"

.macro KERNEL_FAULT number
    .balign 128
    mov     x0, #\number
    b       arm_kernel_trap
.endm

.macro TRAP number
    .balign 128
    sub     sp, sp, #FRAME_SIZE
    stp     x0, x1, [sp, #FRAME_X(0)]
    mov     x0, #\number
    b       trap_common
.endm

/* x2 to x29, a pair at a time; x0, x1 and x30 are moved where they are used. */
.macro FRAME_PAIRS op
    \op     x2, x3, [sp, #FRAME_X(2)]
    \op     x4, x5, [sp, #FRAME_X(4)]
    \op     x6, x7, [sp, #FRAME_X(6)]
    \op     x8, x9, [sp, #FRAME_X(8)]
    \op     x10, x11, [sp, #FRAME_X(10)]
    \op     x12, x13, [sp, #FRAME_X(12)]
    \op     x14, x15, [sp, #FRAME_X(14)]
    \op     x16, x17, [sp, #FRAME_X(16)]
    \op     x18, x19, [sp, #FRAME_X(18)]
    \op     x20, x21, [sp, #FRAME_X(20)]
    \op     x22, x23, [sp, #FRAME_X(22)]
    \op     x24, x25, [sp, #FRAME_X(24)]
    \op     x26, x27, [sp, #FRAME_X(26)]
    \op     x28, x29, [sp, #FRAME_X(28)]
.endm

    .section .text, "ax"
    .balign 2048
    .globl arm_vectors
arm_vectors:
    /* From the kernel on the stack pointer of user mode: the kernel never runs on it. */
    KERNEL_FAULT 0
    KERNEL_FAULT 1
    KERNEL_FAULT 2
    KERNEL_FAULT 3
    /* From the kernel. */
    KERNEL_FAULT 4
    TRAP 5
    KERNEL_FAULT 6
    KERNEL_FAULT 7
    /* From a task. */
    TRAP 8
    TRAP 9
    KERNEL_FAULT 10
    KERNEL_FAULT 11
    /* From a 32-bit task: there are none. */
    KERNEL_FAULT 12
    KERNEL_FAULT 13
    KERNEL_FAULT 14
    KERNEL_FAULT 15

trap_common:
    FRAME_PAIRS stp
    mrs     x1, SP_EL0
    stp     x30, x1, [sp, #FRAME_X(30)]     /* x30, then the task's stack pointer */
    mrs     x1, ELR_EL1
    mrs     x2, SPSR_EL1
    stp     x1, x2, [sp, #FRAME_PC]

    mov     x1, sp
    bl      arm_trap                    /* (entry, frame) */
    cbz     x0, 1f
    tbnz    x0, #0, 2f                      /* FRAME_NO_LOCK */
    mov     sp, x0
    bl      arm_trap_complete

/* Resume the frame sp points at. The stack pointer ends just above it: for a task's
 * frame that is the top of its kernel stack, where its next exception starts. */
resume_frame:
    ldp     x0, x1, [sp, #FRAME_PC]
    msr     ELR_EL1, x0
    msr     SPSR_EL1, x1
    ldp     x30, x0, [sp, #FRAME_X(30)]
    msr     SP_EL0, x0
    msr     TPIDR_EL0, xzr                  /* a program may write it: the next task does
                                             * not read what the last one left there */
    ldp     x0, x1, [sp, #FRAME_X(0)]
    FRAME_PAIRS ldp
    add     sp, sp, #FRAME_SIZE
    eret

2:  /* The kernel lock was never taken: resume the frame, with the mark taken off. */
    sub     sp, x0, #FRAME_NO_LOCK
    b       resume_frame

1:  /* Nothing to run. */
    bl      arch_cpu_idle_stack_top
    mov     sp, x0
    bl      arm_trap_complete
/* Wait for an interrupt, with interrupts on. One taken here leaves through a task's
 * frame or starts this loop afresh, unless it took no lock: then it comes back here. */
idle_loop:
    msr     DAIFClr, #2
    wfi
    b       idle_loop

/* void arch_enter_user_context(uint64_t frame): start running the task whose frame this is. */
    .globl arch_enter_user_context
arch_enter_user_context:
    mov     sp, x0
    b       resume_frame

/* void arch_enter_idle(uint64_t stack_top): this CPU has no task. */
    .globl arch_enter_idle
arch_enter_idle:
    mov     sp, x0
    b       idle_loop
