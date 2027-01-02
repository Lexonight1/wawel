/* Where the kernel starts on 64-bit ARM. The emulator's loader enters here on one CPU
 * at EL1 with paging, the caches and every interrupt off (reference/arm64-port.md has
 * the measurement):
 *
 *   x0  the address of the device tree if a boot loader that follows the Linux protocol
 *       started the kernel; 0 from the emulator's own loader of an ELF image, which
 *       leaves the tree at the start of RAM
 *
 * The kernel is linked to run in the upper half of the address space (size_arch.h) and
 * loaded low, so until paging is on this code runs at addresses 0xFFFFFF8000000000 below
 * the ones it was linked for. It may name a symbol only relative to itself (adrp, adr),
 * which gives where the symbol is now. It makes two root tables: one that maps the
 * gigabyte it is running in at its own addresses, for the instruction after paging goes
 * on, and one for the upper half with that gigabyte and the gigabyte of the devices. Then
 * it jumps to where it was linked, takes a stack, and calls kmain(). */
#include "frame_layout.h"
#include "size_arch.h"

/* A level-1 entry that maps a gigabyte: a block, accessed, for the kernel alone. */
#define BLOCK_VALID   0x1
#define BLOCK_ACCESS  (1 << 10)
#define BLOCK_SHARED  (3 << 8)          /* inner shareable: every CPU sees the same memory */
#define BLOCK_NORMAL  (1 << 2)          /* memory attribute 1 of MAIR_EL1: ordinary memory */
#define BLOCK_DEVICE  (0 << 2)          /* memory attribute 0: device registers */
#define BLOCK_NO_USER_EXEC   (1 << 54)
#define BLOCK_NO_KERNEL_EXEC (1 << 53)
#define RAM_BLOCK     (BLOCK_VALID | BLOCK_ACCESS | BLOCK_SHARED | BLOCK_NORMAL | BLOCK_NO_USER_EXEC)
#define DEVICE_BLOCK  (BLOCK_VALID | BLOCK_ACCESS | BLOCK_DEVICE | BLOCK_NO_USER_EXEC | BLOCK_NO_KERNEL_EXEC)

/* MAIR_EL1: attribute 0 is device memory (no gathering, reordering or early
 * acknowledgement), attribute 1 ordinary memory, cached, written back. */
#define MEMORY_ATTRIBUTES 0xFF00

/* TCR_EL1 without the physical address size: both halves 39 bits wide (64 - 25), 4 KiB
 * pages, their tables in cached, inner-shareable memory. */
#define SIZE_OFFSET   (64 - ARM_ADDRESS_BITS)
#define TRANSLATION   (SIZE_OFFSET | (1 << 8) | (1 << 10) | (3 << 12) | \
                       (SIZE_OFFSET << 16) | (1 << 24) | (1 << 26) | (3 << 28) | (2 << 30))

#define LOWER_HALF_OFF (1 << 7)         /* TCR_EL1.EPD0 */

#define SCTLR_PAGING  (1 << 0)
#define SCTLR_DCACHE  (1 << 2)
#define SCTLR_ICACHE  (1 << 12)

    .section .text.boot, "ax"
    .globl _start
_start:
    mov     x19, x0                     /* the boot loader's word, kept for kmain() */
    msr     DAIFSet, #0xf               /* every interrupt masked, whoever started us */
    mrs     x1, CurrentEL
    cmp     x1, #(1 << 2)               /* EL1 */
    b.ne    wrong_level

    /* Both tables empty. */
    adrp    x20, boot_lower
    add     x20, x20, :lo12:boot_lower  /* where the lower half's table is now */
    adrp    x21, boot_upper
    add     x21, x21, :lo12:boot_upper
    mov     x1, x20
    mov     x2, #(2 * 4096 / 16)
1:  stp     xzr, xzr, [x1], #16
    subs    x2, x2, #1
    b.ne    1b

    /* The gigabyte this code runs in, at its own addresses and in the upper half. */
    adr     x1, _start
    lsr     x1, x1, #30                 /* which gigabyte */
    lsl     x2, x1, #30
    ldr     x3, =RAM_BLOCK
    orr     x2, x2, x3
    str     x2, [x20, x1, lsl #3]
    str     x2, [x21, x1, lsl #3]
    /* The devices' gigabyte, the first, in the upper half. */
    ldr     x2, =DEVICE_BLOCK
    str     x2, [x21]

    bl      paging_on
    ldr     x8, =upper                  /* the address this was linked for */
    br      x8
upper:
    bl      lower_half_off
    ldr     x1, =arm_boot_stack_top
    mov     sp, x1
    ldr     x1, =arm_vectors
    msr     VBAR_EL1, x1
    ldr     x1, =arm_cpus
    msr     TPIDR_EL1, x1               /* this CPU's own structure: the boot CPU's is the first */
    ldr     x0, =arm_boot_info
    str     x19, [x0]
    bl      kmain
2:  wfi
    b       2b

/* Where every other CPU starts, when the boot CPU asks the firmware to start it
 * (arch_smp_init()): as the boot CPU was entered, at EL1 with paging and interrupts off,
 * at the address this code is loaded at, with x0 = its struct arm_cpu, a kernel
 * address it cannot use yet. It takes the same step up: the stub's lower table, which
 * still maps this gigabyte at its own addresses, and the kernel's own root of the upper
 * half. Then its idle stack, which its structure names. */
    .globl arm_secondary_entry
arm_secondary_entry:
    mov     x19, x0
    msr     DAIFSet, #0xf
    adrp    x20, boot_lower
    add     x20, x20, :lo12:boot_lower
    adrp    x21, arm_kernel_upper
    add     x21, x21, :lo12:arm_kernel_upper
    bl      paging_on
    ldr     x8, =secondary_upper
    br      x8
secondary_upper:
    bl      lower_half_off
    ldr     x1, [x19, #CPU_IDLE_STACK]
    mov     sp, x1
    ldr     x1, =arm_vectors
    msr     VBAR_EL1, x1
    msr     TPIDR_EL1, x19
    bl      arm_secondary_main
3:  wfi
    b       3b

/* Turn paging on: the lower half's root is at x20 and the upper half's at x21, both
 * physical addresses. Called, and returning, at the addresses the kernel is loaded at. */
paging_on:
    ldr     x1, =MEMORY_ATTRIBUTES
    msr     MAIR_EL1, x1
    ldr     x1, =TRANSLATION
    mrs     x2, ID_AA64MMFR0_EL1        /* how wide a physical address this CPU has, */
    and     x2, x2, #7
    mov     x3, #5                      /* up to the 48 bits a table entry here can hold */
    cmp     x2, x3
    csel    x2, x2, x3, ls
    orr     x1, x1, x2, lsl #32
    msr     TCR_EL1, x1
    msr     TTBR0_EL1, x20
    msr     TTBR1_EL1, x21
    isb
    tlbi    vmalle1
    dsb     nsh
    isb

    mrs     x1, SCTLR_EL1
    ldr     x2, =(SCTLR_PAGING | SCTLR_DCACHE | SCTLR_ICACHE)
    orr     x1, x1, x2
    msr     SCTLR_EL1, x1
    isb
    ret

/* The lower half is a task's. The kernel has no further use for the mapping it took the
 * step up on: no table is walked for a lower address until this CPU is given one. */
lower_half_off:
    mrs     x1, TCR_EL1
    orr     x1, x1, #LOWER_HALF_OFF
    msr     TCR_EL1, x1
    isb
    tlbi    vmalle1
    dsb     nsh
    isb
    ret

/* Entered at EL2 or EL3: this kernel is written for EL1 and configures nothing above it.
 * It says so and stops. There is no device tree reader here to ask where the serial port
 * is, so the message goes to the address QEMU's virt machine has it at; on any other
 * machine nothing is printed, and the kernel stops all the same. */
wrong_level:
    ldr     x1, =0x09000000             /* the PL011's data register on QEMU's virt machine */
    adr     x2, wrong_level_text
3:  ldrb    w3, [x2], #1
    cbz     w3, 4f
5:  ldr     w4, [x1, #0x18]             /* the flag register: bit 5, transmit queue full */
    tbnz    w4, #5, 5b
    str     w3, [x1]
    b       3b
4:  wfi
    b       4b
wrong_level_text:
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
