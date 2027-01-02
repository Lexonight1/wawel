#ifndef _ARCH_MIPS_64_SYSCALL_ARCH_H_
#define _ARCH_MIPS_64_SYSCALL_ARCH_H_

#include <stdint.h>

/* The user-mode half of the convention in syscall_frame_arch.h: SYSCALL with the number in
 * $2 and arguments in $4 to $7; the result comes back in $2. The kernel restores every
 * other register, except for the calls that return further results in $3, $4, $5. */

static inline uint64_t exo_syscall4(uint64_t number, uint64_t arg0, uint64_t arg1, uint64_t arg2,
                                    uint64_t arg3) {
    register uint64_t r2 __asm__("$2") = number;
    register uint64_t r4 __asm__("$4") = arg0;
    register uint64_t r5 __asm__("$5") = arg1;
    register uint64_t r6 __asm__("$6") = arg2;
    register uint64_t r7 __asm__("$7") = arg3;
    __asm__ volatile ("syscall" : "+r"(r2) : "r"(r4), "r"(r5), "r"(r6), "r"(r7) : "memory");
    return r2;
}

/* One argument in; the result and the three extra results out. A call that sets fewer
 * extra results leaves the others as the registers were. */
static inline uint64_t exo_syscall1_extra(uint64_t number, uint64_t arg0, uint64_t extra[3]) {
    register uint64_t r2 __asm__("$2") = number;
    register uint64_t r3 __asm__("$3") = 0;
    register uint64_t r4 __asm__("$4") = arg0;
    register uint64_t r5 __asm__("$5") = 0;
    __asm__ volatile ("syscall" : "+r"(r2), "+r"(r3), "+r"(r4), "+r"(r5) : : "memory");
    extra[0] = r3;
    extra[1] = r4;
    extra[2] = r5;
    return r2;
}

#endif /* !_ARCH_MIPS_64_SYSCALL_ARCH_H_ */
