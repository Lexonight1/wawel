/* Where the kernel starts on 32-bit ARM. The emulator's loader enters here on one CPU in
 * supervisor mode with paging, the caches and every interrupt off:
 *
 *   r2  the address of the device tree if a boot loader that follows the Linux protocol
 *       started the kernel; 0 from the emulator's own loader of an ELF image, which
 *       leaves the tree at the start of RAM
 *
 * The kernel is linked to run in the upper half of the address space (size_arch.h) and
 * loaded 2 GiB below, so until paging is on this code reaches a symbol by adding the
 * difference between where it is and where it was linked. It makes two root tables: one
 * that maps the gigabyte it is running in at its own addresses, for the instruction after
 * paging goes on, and one for the upper half with that gigabyte and the gigabyte of the
 * devices. Then it jumps to where it was linked, takes a stack, and calls kmain(). */
#include "frame_layout.h"
#include "size_arch.h"

    .syntax unified
    .arm

/* A root entry that maps a gigabyte: a block, accessed, for the kernel alone. Its high
 * word says who may not execute it: of the devices, neither the kernel (bit 53) nor
 * anybody (bit 54). Of RAM nothing is said: user mode cannot read it. */
#define BLOCK_VALID   0x1
#define BLOCK_ACCESS  (1 << 10)
#define BLOCK_SHARED  (3 << 8)          /* inner shareable: every CPU sees the same memory */
#define BLOCK_NORMAL  (1 << 2)          /* memory attribute 1 of MAIR0: ordinary memory */
#define RAM_BLOCK     (BLOCK_VALID | BLOCK_ACCESS | BLOCK_SHARED | BLOCK_NORMAL)
#define DEVICE_BLOCK  (BLOCK_VALID | BLOCK_ACCESS)
#define NO_EXEC_HIGH  (3 << (53 - 32))

/* MAIR0: attribute 0 is strongly ordered memory, for devices; attribute 1 ordinary memory,
 * cached, written back. */
#define MEMORY_ATTRIBUTES 0xFF00

/* TTBCR: long-descriptor tables (bit 31), both halves 31 bits wide (32 - 1), their tables
 * in cached, inner-shareable memory. */
#define SIZE_OFFSET   (32 - ARM_ADDRESS_BITS)
#define TRANSLATION   ((1 << 31) | SIZE_OFFSET | (1 << 8) | (1 << 10) | (3 << 12) | \
                       (SIZE_OFFSET << 16) | (1 << 24) | (1 << 26) | (3 << 28))
#define LOWER_HALF_OFF (1 << 7)         /* TTBCR.EPD0 */

/* SCTLR: on are paging, the data cache, branch prediction and the instruction cache. Off
 * are the vectors' second home at the top of memory, which would put VBAR out of use, and
 * an exception taken big-endian or in Thumb, which trap_entry.S is not written for. */
#define SCTLR_ON      ((1 << 0) | (1 << 2) | (1 << 11) | (1 << 12))
#define SCTLR_OFF     ((1 << 13) | (1 << 25) | (1 << 30))

/* \register = where `symbol` is now; r4 is how far that is from where it was linked. */
.macro WHERE register, symbol
    ldr     \register, =\symbol
    add     \register, \register, r4
.endm

/* r4, for code that runs at the address it was loaded at. */
.macro FIND_OURSELVES here
    adr     r4, \here
    ldr     r1, =\here
    sub     r4, r4, r1
.endm

    .section .text.boot, "ax"
    .globl _start
_start:
    cpsid   aif                         /* every interrupt masked, whoever started us */
    mov     r8, r2                      /* the boot loader's word, kept for kmain() */
    mrs     r1, cpsr
    and     r1, r1, #MODE_BITS
    cmp     r1, #MODE_SUPERVISOR
    bne     wrong_mode
    FIND_OURSELVES _start

    /* Both tables empty. */
    WHERE   r5, boot_lower
    WHERE   r6, boot_upper
    mov     r1, r5
    mov     r2, #(2 * 4096 / 4)
    mov     r0, #0
1:  str     r0, [r1], #4
    subs    r2, r2, #1
    bne     1b

    /* The gigabyte this code runs in, at its own addresses and in the upper half. Each half
     * is two gigabytes, and the low word of an entry is all that is not 0. */
    adr     r1, _start
    lsr     r1, r1, #30                 /* which gigabyte */
    ldr     r2, =RAM_BLOCK
    orr     r2, r2, r1, lsl #30
    str     r2, [r5, r1, lsl #3]
    str     r2, [r6, r1, lsl #3]
    /* The devices' gigabyte, the first, in the upper half. */
    ldr     r2, =DEVICE_BLOCK
    ldr     r3, =NO_EXEC_HIGH
    stm     r6, {r2, r3}

    bl      paging_on
    ldr     pc, =upper                  /* the address this was linked for */
upper:
    bl      lower_half_off
    ldr     sp, =arm_boot_stack_top
    ldr     r1, =arm_vectors
    mcr     p15, 0, r1, c12, c0, 0      /* VBAR */
    ldr     r1, =arm_cpus
    mcr     p15, 0, r1, c13, c0, 4      /* TPIDRPRW, this CPU's own structure: the boot CPU's
                                         * is the first */
    ldr     r0, =arm_boot_info
    str     r8, [r0]                    /* the low half; the high one is 0 */
    bl      kmain
2:  wfi
    b       2b

/* Where every other CPU starts, when the boot CPU asks the firmware to start it
 * (arch_smp_init()): as the boot CPU was entered, in supervisor mode with paging and
 * interrupts off, at the address this code is loaded at, with r0 = its struct arm_cpu, a
 * kernel address it cannot use yet. It takes the same step up: the stub's lower table,
 * which still maps this gigabyte at its own addresses, and the kernel's own root of the
 * upper half. Then its idle stack, which its structure names. */
    .globl arm_secondary_entry
arm_secondary_entry:
    cpsid   aif
    mov     r8, r0
    FIND_OURSELVES arm_secondary_entry
    WHERE   r5, boot_lower
    WHERE   r6, arm_kernel_upper
    bl      paging_on
    ldr     pc, =secondary_upper
secondary_upper:
    bl      lower_half_off
    ldr     sp, [r8, #CPU_IDLE_STACK]
    ldr     r1, =arm_vectors
    mcr     p15, 0, r1, c12, c0, 0      /* VBAR */
    mcr     p15, 0, r8, c13, c0, 4      /* TPIDRPRW */
    bl      arm_secondary_main
3:  wfi
    b       3b

/* Turn paging on: the lower half's root is at r5 and the upper half's at r6, both
 * physical addresses. Called, and returning, at the addresses the kernel is loaded at. */
paging_on:
    ldr     r1, =TRANSLATION
    mcr     p15, 0, r1, c2, c0, 2       /* TTBCR, first: it says what the next three are */
    isb
    ldr     r1, =MEMORY_ATTRIBUTES
    mcr     p15, 0, r1, c10, c2, 0      /* MAIR0 */
    mov     r0, #0
    mcrr    p15, 0, r5, r0, c2          /* TTBR0 */
    mcrr    p15, 1, r6, r0, c2          /* TTBR1 */
    isb
    mcr     p15, 0, r0, c8, c7, 0       /* TLBIALL */
    mcr     p15, 0, r0, c7, c5, 0       /* ICIALLU: the instruction cache, and with it what */
    mcr     p15, 0, r0, c7, c5, 6       /* BPIALL: the CPU has learned of branches */
    dsb
    isb

    mrc     p15, 0, r1, c1, c0, 0       /* SCTLR */
    ldr     r2, =SCTLR_ON
    orr     r1, r1, r2
    ldr     r2, =SCTLR_OFF
    bic     r1, r1, r2
    mcr     p15, 0, r1, c1, c0, 0
    isb
    bx      lr

/* The lower half is a task's. The kernel has no further use for the mapping it took the
 * step up on: no table is walked for a lower address until this CPU is given one. */
lower_half_off:
    mrc     p15, 0, r1, c2, c0, 2
    orr     r1, r1, #LOWER_HALF_OFF
    mcr     p15, 0, r1, c2, c0, 2
    isb
    mov     r0, #0
    mcr     p15, 0, r0, c8, c7, 0       /* TLBIALL */
    dsb
    isb
    bx      lr

/* Entered in another mode, which is hypervisor mode if a loader has left the CPU there:
 * this kernel is written for supervisor mode and configures nothing above it. It says so
 * and stops. There is no device tree reader here to ask where the serial port is, so the
 * message goes to the address QEMU's virt machine has it at; on any other machine nothing
 * is printed, and the kernel stops all the same. */
wrong_mode:
    ldr     r1, =0x09000000             /* the PL011's data register on QEMU's virt machine */
    adr     r2, wrong_mode_text
3:  ldrb    r3, [r2], #1
    cmp     r3, #0
    beq     4f
5:  ldr     r0, [r1, #0x18]             /* the flag register: bit 5, transmit queue full */
    tst     r0, #(1 << 5)
    bne     5b
    str     r3, [r1]
    b       3b
4:  wfi
    b       4b
wrong_mode_text:
    .asciz  "[BOOT] FATAL: entered above EL1; this kernel runs at EL1 only.\r\n"
    .balign 4
    .ltorg

    .section .boot_tables, "aw", %nobits
    .balign 4096
boot_lower:
    .space  4096
boot_upper:
    .space  4096

    .section .boot_stack, "aw", %nobits
    .balign 16
    .space  16384
    .globl arm_boot_stack_top
arm_boot_stack_top:
