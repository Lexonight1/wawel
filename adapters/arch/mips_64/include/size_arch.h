#ifndef _ARCH_MIPS_64_SIZE_ARCH_H_
#define _ARCH_MIPS_64_SIZE_ARCH_H_

/* What registers of 64 bits make different in mips_common. Assembly includes this file
 * too: the instructions that work on a whole register, by one name in both sizes. */
#define WORD   8      /* bytes in a register, */
#define LOAD   ld     /* and how one is read from memory and written there, */
#define STORE  sd
#define ADDU   daddu  /* added, */
#define ADDIU  daddiu
#define SRL    dsrl   /* shifted, */
#define MFC0   dmfc0  /* moved from and to a register of the system coprocessor, */
#define MTC0   dmtc0
#define LA     dla    /* and given an address of the kernel's */

/* The N64 calling convention passes up to eight arguments in registers and has a function
 * called with nothing above its caller's stack pointer. */
#define CALL_AREA 0

/* Release 6 of the architecture has neither HI nor LO. */
#define HAS_HI_LO 0

/* The status register's bits that only a 64-bit CPU has: addresses of 64 bits for the
 * kernel (KX) and for a task (UX), and with them the XTLB refill vector for both. The bit
 * between them (SX) is for a mode this kernel does not use, but from release 6 on a CPU
 * keeps each of the three only if the one before it is set. */
#define STATUS_SIZE 0x000000E0

#ifndef __ASSEMBLER__
#define CPU_NAME "MIPS64"
#endif

#endif /* !_ARCH_MIPS_64_SIZE_ARCH_H_ */
