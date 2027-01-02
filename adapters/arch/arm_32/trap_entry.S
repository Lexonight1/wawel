/* Where every exception arrives (VBAR), and how a CPU gets back out: to a task, or to its
 * idle loop.
 *
 * The CPU has eight entries of one instruction, a kind of exception each, and it changes
 * to a mode of its own for the kind: with a stack pointer, a link register (where it was)
 * and a saved state (SPSR) of that mode's. This kernel runs in supervisor mode alone. So an
 * entry stores the last two on supervisor mode's stack, changes to that mode, and the rest
 * is as on the 64-bit CPU. The other modes' stack pointers point at no stack: an entry has
 * them for the one register it needs, to ask whether the exception was taken from a task.
 *
 * Expected are, from a task, a syscall, its faults and an interrupt, and from the kernel an
 * interrupt, since the idle loop runs with interrupts on. Every other is a fault in the
 * kernel itself: arm_kernel_trap() is told which, reports it and does not return.
 *
 * The CPU masks interrupts on every entry. It does not change what a program can set of
 * its state and the kernel relies on, but for three things: whether data is big-endian and
 * whether instructions are Thumb, which it takes from SCTLR on every entry (boot_entry.S
 * clears both there), and the monitor of an exclusive access, which the exit clears.
 *
 * Coming from a task, supervisor mode's stack pointer is the top of the task's kernel
 * stack: it was left there by the return that started the task, since a task's frame is
 * always the topmost thing on its kernel stack (arm_trap() checks that it is).
 *
 * Exit, as on every architecture of this kernel: arm_trap() returns the frame to resume
 * or 0 for "nothing to run". The CPU moves to that frame's stack, or to its idle stack,
 * and only then gives up the kernel lock (arm_trap_complete()), because until then it
 * still stands on the stack of the task it left. */
#include "frame_layout.h"
#include "size_arch.h"

    .syntax unified
    .arm

/* Entry numbers, as trap_arch.h has them: the kind, and 8 more from a task. */
#define UNDEFINED      1
#define SVC            2
#define PREFETCH_ABORT 3
#define DATA_ABORT     4
#define IRQ            6
#define FIQ            7
#define FROM_TASK      8

#define STATE_THUMB    0x20

/* Is the saved state a task's? User mode is the one whose low four bits are 0. */
.macro ASK_MODE
    mrs     sp, spsr
    tst     sp, #(MODE_BITS & ~MODE_USER)
.endm

/* The registers of user mode below the pair that is already stored: r0 to r12, and its own
 * stack pointer and link register. No flag changes. */
.macro SAVE_REGISTERS
    sub     sp, sp, #FRAME_PC
    stmia   sp, {r0-r14}^
.endm

/* Build the frame on supervisor mode's stack, and be in that mode. */
.macro BUILD_FRAME
    srsdb   sp!, #MODE_SUPERVISOR
    cps     #MODE_SUPERVISOR
    SAVE_REGISTERS
.endm

/* A fault in the kernel: (entry, where it was), on the stack the kernel was on. */
.macro KERNEL_FAULT number
    mov     r1, lr
    mov     r0, #\number
    cps     #MODE_SUPERVISOR
    b       arm_kernel_trap
.endm

    .section .text, "ax"
    .balign 32
    .globl arm_vectors
arm_vectors:
    b       unexpected          /* reset: never taken through this table */
    b       undefined
    b       supervisor_call
    b       prefetch_abort
    b       data_abort
    b       unexpected          /* the hypervisor's */
    b       interrupt
    b       fast_interrupt

unexpected:
    KERNEL_FAULT 0

/* The link register is past the instruction by its length. */
undefined:
    ASK_MODE
    bne     1f
    tst     sp, #STATE_THUMB
    subeq   lr, lr, #4
    subne   lr, lr, #2
    BUILD_FRAME
    mov     r0, #(FROM_TASK + UNDEFINED)
    b       trap_common
1:  sub     lr, lr, #4
    KERNEL_FAULT UNDEFINED

/* Taken in supervisor mode itself: the link register is where the task goes on. A call made
 * by the kernel, which makes none, is found out by where its frame is. */
supervisor_call:
    srsdb   sp!, #MODE_SUPERVISOR
    SAVE_REGISTERS
    mov     r0, #(FROM_TASK + SVC)
    b       trap_common

prefetch_abort:
    sub     lr, lr, #4
    ASK_MODE
    bne     1f
    BUILD_FRAME
    mov     r0, #(FROM_TASK + PREFETCH_ABORT)
    b       trap_common
1:  KERNEL_FAULT PREFETCH_ABORT

data_abort:
    sub     lr, lr, #8
    ASK_MODE
    bne     1f
    BUILD_FRAME
    mov     r0, #(FROM_TASK + DATA_ABORT)
    b       trap_common
1:  KERNEL_FAULT DATA_ABORT

interrupt:
    sub     lr, lr, #4
    ASK_MODE
    BUILD_FRAME
    moveq   r0, #(FROM_TASK + IRQ)
    movne   r0, #IRQ
    b       trap_common

/* Masked in the kernel until a task runs, and no device here raises one. */
fast_interrupt:
    sub     lr, lr, #4
    KERNEL_FAULT FIQ

trap_common:
    mov     r1, sp
    bl      arm_trap                    /* (entry, frame) */
    cmp     r0, #0
    beq     1f
    tst     r0, #FRAME_NO_LOCK
    bne     2f
    mov     sp, r0
    bl      arm_trap_complete

/* Resume the frame sp points at. The stack pointer ends just above it: for a task's
 * frame that is the top of its kernel stack, where its next exception starts. */
resume_frame:
    clrex
    mov     r0, #0
    mcr     p15, 0, r0, c13, c0, 2      /* TPIDRURW, which a program may write: the next
                                         * task does not read what the last one left */
    ldmia   sp, {r0-r14}^
    add     sp, sp, #FRAME_PC
    rfeia   sp!

2:  /* The kernel lock was never taken: resume the frame, with the mark taken off. */
    sub     sp, r0, #FRAME_NO_LOCK
    b       resume_frame

1:  /* Nothing to run. */
    bl      arch_cpu_idle_stack_top
    mov     sp, r0
    bl      arm_trap_complete
/* Wait for an interrupt, with interrupts on. One taken here leaves through a task's
 * frame or starts this loop afresh, unless it took no lock: then it comes back here. The
 * loop keeps nothing in a register: the frame has user mode's link register, not this
 * one's. */
idle_loop:
    cpsie   i
    wfi
    b       idle_loop

/* void arch_enter_user_context(uint64_t frame): start running the task whose frame this is. */
    .globl arch_enter_user_context
arch_enter_user_context:
    mov     sp, r0
    b       resume_frame

/* void arch_enter_idle(uint64_t stack_top): this CPU has no task. */
    .globl arch_enter_idle
arch_enter_idle:
    mov     sp, r0
    b       idle_loop
