#ifndef _ARCH_ARM_32_USER_ACCESS_ARCH_H_
#define _ARCH_ARM_32_USER_ACCESS_ARCH_H_

/* The 32-bit ARM half of ports/outbound/user_access.h. ARMv7 cannot forbid the kernel a
 * page a task can reach (sysreg.h), so there is nothing to open: the window only keeps the
 * compiler from moving the access out of it, as on every machine. */
static inline __attribute__((always_inline)) void arch_user_access_begin(void) {
    __asm__ volatile ("" : : : "memory");
}

static inline __attribute__((always_inline)) void arch_user_access_end(void) {
    __asm__ volatile ("" : : : "memory");
}

#endif /* !_ARCH_ARM_32_USER_ACCESS_ARCH_H_ */
