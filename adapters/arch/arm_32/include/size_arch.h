#ifndef _ARCH_ARM_32_SIZE_ARCH_H_
#define _ARCH_ARM_32_SIZE_ARCH_H_

/* What registers of 32 bits make different in arm_common. Assembly includes this file too.
 *
 * Where things lie. As on the 64-bit CPU the kernel runs in the upper half of the address
 * space, physical address P at ARM_KERNEL_OFFSET + P, and a task has the lower half to
 * itself. A half is 2 GiB here: the devices, from physical address 0, are at 2 GiB, and RAM,
 * which begins at 1 GiB, is the last gigabyte. The two halves have a root table each
 * (TTBR1 and TTBR0), each of two entries of a gigabyte. */
#define ARM_KERNEL_OFFSET 0x80000000
#define ARM_RAM_BASE      0x40000000   /* the one address of the machine a guest may rely on */
/* How much of RAM the frame allocator manages: a gigabyte but for its last 2 MiB. The end
 * of the last frame would be address 0 here, and arithmetic on pointers would wrap. */
#define ARM_RAM_WINDOW    0x3FE00000
#define ARM_ADDRESS_BITS  31

#define ARM_NAME "32-bit ARM"

#ifndef __ASSEMBLER__
/* What an entry says of a page the kernel executes: nothing. The bit that keeps user mode
 * from executing it in 64 bits keeps everybody from it here, and user mode cannot execute
 * what it cannot read (mmu.c). */
#define ARM_KERNEL_CODE 0ULL

/* An address the kernel maps nothing at, which the EXO_KERNEL_FAULT_TEST build writes to. Its
 * own half is mapped to the last address, so it is one of the lower half, below where
 * programs lie. */
#define EXO_KERNEL_FAULT_TEST_ADDR 0x10000000U
#endif

/* The modes of the CPU (the low five bits of its state, CPSR). */
#define MODE_USER       0x10
#define MODE_SUPERVISOR 0x13
#define MODE_BITS       0x1F

/* The state a new task starts with: user mode, every interrupt on, ARM instructions. */
#define ARM_USER_STATE MODE_USER

/* MPIDR's three affinity fields: what the device tree names a CPU by ("reg"). */
#define ARM_CPU_NAME(mpidr) ((mpidr) & 0xFFFFFFULL)

#endif /* !_ARCH_ARM_32_SIZE_ARCH_H_ */
