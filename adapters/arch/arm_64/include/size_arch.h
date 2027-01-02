#ifndef _ARCH_ARM_64_SIZE_ARCH_H_
#define _ARCH_ARM_64_SIZE_ARCH_H_

/* What registers of 64 bits make different in arm_common. Assembly includes this file too.
 *
 * Where things lie. RAM begins at 1 GiB, which is where this system's programs live (the
 * shared user address map, exo_config.h). So the kernel cannot run at RAM's own addresses,
 * as it does on the PC and on RISC-V: it runs in the upper half of the address space, where
 * physical address P is at ARM_KERNEL_OFFSET + P, and a task has the lower half to itself.
 * The two halves have a root table each (TTBR1_EL1 and TTBR0_EL1), each of 512 entries
 * of a gigabyte: 39 bits of address, three levels of table, as RISC-V's Sv39. */
#define ARM_KERNEL_OFFSET 0xFFFFFF8000000000
#define ARM_RAM_BASE      0x40000000   /* the one address of the machine a guest may rely on */
#define ARM_RAM_WINDOW    0x40000000   /* how much of it the frame allocator manages */
#define ARM_KERNEL_LOAD   0x40200000   /* 2 MiB into RAM: the device tree is at its start */
#define ARM_ADDRESS_BITS  39

#define ARM_NAME "64-bit ARM"

#ifndef __ASSEMBLER__
/* What an entry says of a page the kernel executes: user mode may not (mmu.c). */
#define ARM_KERNEL_CODE (1ULL << 54)

/* An address the kernel maps nothing at, which the EXO_KERNEL_FAULT_TEST build writes to. */
#define EXO_KERNEL_FAULT_TEST_ADDR 0xFFFFFFBF00000000ULL
#endif

/* The state a new task starts with: user mode (EL0), every interrupt on. */
#define ARM_USER_STATE 0

/* MPIDR_EL1's four affinity fields: what the device tree names a CPU by ("reg"). */
#define ARM_CPU_NAME(mpidr) ((mpidr) & 0xFF00FFFFFFULL)

#endif /* !_ARCH_ARM_64_SIZE_ARCH_H_ */
