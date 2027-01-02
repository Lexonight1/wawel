/* Where every exception arrives (EBase), and how a CPU gets back out: to a task, to the
 * code it interrupted, or to its idle loop.
 *
 * Two kinds arrive here. The one that comes all the time is a user address the CPU has no
 * translation for: the page tables are the kernel's own affair on this architecture, and
 * the CPU asks for an entry each time (the refill vectors). Everything else, a page that
 * really is not there among it, goes to mips_trap_entry.
 *
 * $26 and $27 (k0 and k1) are the kernel's by convention, and a task's only for as long as
 * it takes no exception: the entry uses them and saves neither. They are cleared on every
 * way out, so what a task finds in them is zero and not an address of the kernel's. */
#include "cp0.h"
#include "frame_layout.h"

    .set    noreorder
    .set    noat

/* Every register of the interrupted code but $0, $26, $27 and $29, the stack pointer. */
.macro FRAME_REGISTERS op
    .irp n, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 28, 30, 31
    \op     $\n, FRAME_R(\n)($sp)
    .endr
.endm

/* Put the page's entry, and the one beside it, in the translation buffer. The tables are
 * mmu.c's: the root has an entry for each 4 MiB, which is the kernel's pointer to a table
 * or 0, and that table an entry for each page, in the form the CPU takes. Only a user
 * address is looked for, all its bits regarded: one further up that shares the low ones is
 * nobody's. An entry for a page that is not there goes into the buffer as it is, zero, and
 * the access is then an exception of the other kind. */
.macro REFILL
    MFC0    $k0, CP0_BADVADDR
    SRL     $k1, $k0, 30
    xori    $k1, $k1, 1                 /* user addresses are the second gigabyte */
    bnez    $k1, mips_trap_entry
    MFC0    $k1, CP0_SPACE
    srl     $k0, $k0, 22
    sll     $k0, $k0, 2
    ADDU    $k1, $k1, $k0
    lw      $k1, 0($k1)
    beqz    $k1, mips_trap_entry
    MFC0    $k0, CP0_BADVADDR
    srl     $k0, $k0, 13                /* two pages to an entry of the buffer */
    andi    $k0, $k0, 511
    sll     $k0, $k0, 3
    ADDU    $k1, $k1, $k0
    lw      $k0, 0($k1)
    lw      $k1, 4($k1)
    mtc0    $k0, CP0_ENTRYLO0
    mtc0    $k1, CP0_ENTRYLO1
    ehb
    tlbwr
    move    $k0, $0
    move    $k1, $0
    eret
.endm

    .section .text.vectors, "ax"
    .balign 4096
    .globl mips_vectors
mips_vectors:
    REFILL                              /* 0x000: addresses of 32 bits */
    .org    mips_vectors + 0x080
    REFILL                              /* 0x080: addresses of 64 bits */
    .org    mips_vectors + 0x100
    b       mips_trap_entry             /* 0x100: a cache error */
    nop
    .org    mips_vectors + 0x180
    b       mips_trap_entry             /* 0x180: everything else */
    nop
    .org    mips_vectors + 0x200

/* From a task, the frame goes on top of that task's kernel stack; from the kernel, which
 * only its idle loop, its own faults and a probe (below) can be, on the stack in use. */
mips_trap_entry:
    mfc0    $k0, CP0_STATUS
    andi    $k0, $k0, STATUS_USER
    beqz    $k0, 1f
    move    $k1, $sp
    MFC0    $k0, CP0_THIS_CPU
    LOAD    $sp, CPU_KERNEL_SP($k0)
1:  ADDIU   $sp, $sp, -FRAME_SIZE
    STORE   $k1, FRAME_R(29)($sp)
    FRAME_REGISTERS STORE
    MFC0    $t0, CP0_EPC
    STORE   $t0, FRAME_EPC($sp)
    mfc0    $t0, CP0_STATUS
    STORE   $t0, FRAME_STATUS($sp)
#if HAS_HI_LO
    mfhi    $t0
    STORE   $t0, FRAME_HI($sp)
    mflo    $t0
    STORE   $t0, FRAME_LO($sp)
#endif
    /* What the CPU says of the exception is read now: the kernel's first access to a
     * task's memory may be an exception itself, and replaces it. */
    move    $a0, $sp
    mfc0    $a1, CP0_CAUSE
    MFC0    $a2, CP0_BADVADDR
    /* From here on the CPU is as the kernel runs, whatever the task had on. */
    li      $t0, STATUS_KERNEL
    mtc0    $t0, CP0_STATUS
    ehb

/* Exit, as on every architecture of this kernel: mips_trap() returns the frame to resume
 * or 0 for "nothing to run". The CPU moves to that frame's stack, or to its idle stack,
 * and only then gives up the kernel lock (mips_trap_complete()), because until then it
 * still stands on the stack of the task it left. */
    jal     mips_trap
    ADDIU   $sp, $sp, -CALL_AREA
    beqz    $v0, 3f
    andi    $t0, $v0, FRAME_NO_LOCK
    bnez    $t0, 4f
    move    $sp, $v0
    jal     mips_trap_complete
    ADDIU   $sp, $sp, -CALL_AREA
    ADDIU   $sp, $sp, CALL_AREA

/* Resume the frame $sp points at. Its status has the bit set that says an exception is
 * being taken (STATUS_EXL), so the CPU stays in kernel mode with interrupts off until the
 * last instruction clears it. */
mips_resume_frame:
    LOAD    $t0, FRAME_STATUS($sp)
    mtc0    $t0, CP0_STATUS
    LOAD    $t0, FRAME_EPC($sp)
    MTC0    $t0, CP0_EPC
#if HAS_HI_LO
    LOAD    $t0, FRAME_HI($sp)
    mthi    $t0
    LOAD    $t0, FRAME_LO($sp)
    mtlo    $t0
#endif
    FRAME_REGISTERS LOAD
    LOAD    $sp, FRAME_R(29)($sp)
    move    $k0, $0
    move    $k1, $0
    ehb
    eret

4:  /* The kernel lock was never taken: resume the frame, with the mark taken off. */
    b       mips_resume_frame
    ADDIU   $sp, $sp, -FRAME_NO_LOCK

3:  /* Nothing to run. */
    jal     arch_cpu_idle_stack_top
    nop
    move    $sp, $v0
    jal     mips_trap_complete
    ADDIU   $sp, $sp, -CALL_AREA
    ADDIU   $sp, $sp, CALL_AREA
/* Wait for an interrupt, with interrupts on. One taken here either leaves through a
 * task's frame or starts this loop afresh, or it was none that could give this CPU
 * anything to run, and it waits on. */
mips_idle_loop:
    ei
    ehb
    wait
    b       mips_idle_loop
    nop

/* void arch_enter_user_context(uint64_t frame): start running the task whose frame this is. */
    .globl arch_enter_user_context
arch_enter_user_context:
    b       mips_resume_frame
    move    $sp, $a0

/* void arch_enter_idle(uint64_t stack_top): this CPU has no task. */
    .globl arch_enter_idle
arch_enter_idle:
    b       mips_idle_loop
    move    $sp, $a0

/* bool mips_probe_read(const volatile uint32_t *address, uint32_t *value): read a register
 * that may not exist. Where nothing answers, the load is an exception, which mips_trap()
 * knows by its address and sends on to mips_probe_refused. */
    .globl mips_probe_read, mips_probe_load, mips_probe_refused
mips_probe_read:
mips_probe_load:
    lw      $t0, 0($a0)
    sync
    sw      $t0, 0($a1)
    jr      $ra
    li      $v0, 1
mips_probe_refused:
    jr      $ra
    move    $v0, $0
