/* Where the kernel starts on MIPS. The board's firmware (the emulator's stand-in for it)
 * enters here in kernel mode on one CPU, with interrupts off, in the cached view of
 * physical memory the kernel is linked to run in, and hands over four words: how many
 * arguments there are, where their table is, where the table of the environment is, and
 * how much RAM the board has at address 0. The stub keeps them in mips_boot_info, takes a
 * stack, and calls kmain() with that structure. */
#include "cp0.h"
#include "frame_layout.h"

    .set    noreorder

/* What every CPU needs before it runs a line of C: the kernel's own state instead of the
 * one a reset leaves (STATUS_BEV, and the error level, at which user addresses go past the
 * page tables), its exceptions taken to the kernel's vectors, and the register that names
 * the page tables pointing at some. */
.macro CPU_BEGIN
    li      $t0, STATUS_KERNEL | STATUS_BEV
    mtc0    $t0, CP0_STATUS
    ehb
    LA      $t0, mips_vectors
    MTC0    $t0, CP0_EBASE          /* may only be written while STATUS_BEV is set */
    ehb
    li      $t0, STATUS_KERNEL
    mtc0    $t0, CP0_STATUS
    ehb
    LA      $t0, mips_kernel_root
    MTC0    $t0, CP0_SPACE
.endm

    .section .text.boot, "ax"
    .globl _start
_start:
    CPU_BEGIN
    LA      $t0, mips_boot_info
    sw      $a0, 0($t0)
    sw      $a1, 4($t0)
    sw      $a2, 8($t0)
    sw      $a3, 12($t0)
    LA      $t1, mips_cpus          /* this CPU's structure: the boot CPU's is the first */
    MTC0    $t1, CP0_THIS_CPU
    ehb
    LA      $sp, mips_boot_stack_top
    move    $a0, $t0
    jal     kmain
    ADDIU   $sp, $sp, -CALL_AREA
1:  wait
    b       1b
    nop

/* Where every other CPU starts, once the boot CPU has told the power controller to run it
 * (arch_smp_init()): as out of a reset, at this address in the uncached view, whose low
 * twelve bits must be zero. It goes on in the cached view, as the CPU whose structure the
 * boot CPU has left in mips_starting_cpu, on the idle stack that structure names. */
    .balign 4096
    .globl mips_secondary_entry
mips_secondary_entry:
    LA      $t0, 1f
    jr      $t0
    nop
1:  CPU_BEGIN
    LA      $t0, mips_starting_cpu
    LOAD    $t0, 0($t0)
    MTC0    $t0, CP0_THIS_CPU
    ehb
    LOAD    $sp, CPU_IDLE_STACK($t0)
    jal     mips_secondary_main
    ADDIU   $sp, $sp, -CALL_AREA
1:  wait
    b       1b
    nop

    .section .boot_stack, "aw", @nobits
    .balign 16
    .space  16384
mips_boot_stack_top:
