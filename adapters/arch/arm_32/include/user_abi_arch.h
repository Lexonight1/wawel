#ifndef _ARCH_ARM_32_USER_ABI_ARCH_H_
#define _ARCH_ARM_32_USER_ABI_ARCH_H_

/* The 32-bit ARM half of ports/outbound/user_abi.h. */

/* User programs have the gigabyte below 2 GiB, where the shared address map lies, as on
 * the other machines. */
#define ARCH_USER_VADDR_MAX 0x80000000ULL
/* EM_ARM */
#define ARCH_ELF_MACHINE    40
/* ELFCLASS32 */
#define ARCH_ELF_CLASS      1

#endif /* !_ARCH_ARM_32_USER_ABI_ARCH_H_ */
