#ifndef _ARCH_MIPS_COMMON_USER_SYSCALL_H_
#define _ARCH_MIPS_COMMON_USER_SYSCALL_H_

#include <stdint.h>

/* The user-mode half of the syscall convention, which is each size's own: syscall_arch.h
 * has exo_syscall4() and exo_syscall1_extra() beside the kernel's half
 * (syscall_frame_arch.h). */
#include "syscall_arch.h"

static inline uint64_t exo_syscall0(uint64_t number) {
    return exo_syscall4(number, 0, 0, 0, 0);
}

static inline uint64_t exo_syscall1(uint64_t number, uint64_t arg0) {
    return exo_syscall4(number, arg0, 0, 0, 0);
}

static inline uint64_t exo_syscall2(uint64_t number, uint64_t arg0, uint64_t arg1) {
    return exo_syscall4(number, arg0, arg1, 0, 0);
}

static inline uint64_t exo_syscall3(uint64_t number, uint64_t arg0, uint64_t arg1, uint64_t arg2) {
    return exo_syscall4(number, arg0, arg1, arg2, 0);
}

/* The CPU's cycle counter, which the kernel lets user mode read. It has 32 bits and starts
 * again after some tens of seconds, and every CPU has its own: for the difference between
 * two readings close together on one CPU, and for nothing else. */
static inline uint64_t exo_arch_cycles(void) {
    uint32_t count;
    __asm__ volatile ("rdhwr %0, $2" : "=r"(count));
    return count;
}

#endif /* !_ARCH_MIPS_COMMON_USER_SYSCALL_H_ */
