#ifndef _ARCH_MIPS_COMMON_USER_ACCESS_ARCH_H_
#define _ARCH_MIPS_COMMON_USER_ACCESS_ARCH_H_

/* The MIPS half of ports/outbound/user_access.h. The CPUs this kernel runs on cannot keep
 * the kernel from a task's pages, so there is no window to open: what is left is that the
 * compiler moves no access across its edges. */
static inline __attribute__((always_inline)) void arch_user_access_begin(void) {
    __asm__ volatile ("" : : : "memory");
}

static inline __attribute__((always_inline)) void arch_user_access_end(void) {
    __asm__ volatile ("" : : : "memory");
}

#endif /* !_ARCH_MIPS_COMMON_USER_ACCESS_ARCH_H_ */
