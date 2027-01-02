#ifndef _ARCH_MIPS_COMMON_USER_ABI_ARCH_H_
#define _ARCH_MIPS_COMMON_USER_ABI_ARCH_H_

/* The MIPS half of ports/outbound/user_abi.h. */

/* User programs have the gigabyte below 2 GiB, where the shared address map lies. From
 * 2 GiB on, a 32-bit CPU's addresses are the kernel's. */
#define ARCH_USER_VADDR_MAX 0x80000000ULL
/* EM_MIPS */
#define ARCH_ELF_MACHINE    8
/* ELFCLASS32 or ELFCLASS64, as the registers are */
#define ARCH_ELF_CLASS      (__SIZEOF_POINTER__ / 4)

#endif /* !_ARCH_MIPS_COMMON_USER_ABI_ARCH_H_ */
