#ifndef _ARCH_ARM_32_USER_SYSCALL_H_
#define _ARCH_ARM_32_USER_SYSCALL_H_

#include <stdint.h>

/* The user-mode half of the convention in syscall_frame_arch.h: SVC with the number in r8
 * and four arguments of 64 bits in r0 to r7, the low half of each first; the result comes
 * back in r0 and r1, and the further results of the calls that have any in r2 to r7. The
 * kernel restores every other register. */

/* The SVC itself. `pairs` has the four arguments and, afterwards, what the same registers
 * hold then. */
static inline void arm_svc(uint64_t number, uint64_t pairs[4]) {
    register uint32_t r0 __asm__("r0") = (uint32_t)pairs[0];
    register uint32_t r1 __asm__("r1") = (uint32_t)(pairs[0] >> 32);
    register uint32_t r2 __asm__("r2") = (uint32_t)pairs[1];
    register uint32_t r3 __asm__("r3") = (uint32_t)(pairs[1] >> 32);
    register uint32_t r4 __asm__("r4") = (uint32_t)pairs[2];
    register uint32_t r5 __asm__("r5") = (uint32_t)(pairs[2] >> 32);
    register uint32_t r6 __asm__("r6") = (uint32_t)pairs[3];
    register uint32_t r7 __asm__("r7") = (uint32_t)(pairs[3] >> 32);
    register uint32_t r8 __asm__("r8") = (uint32_t)number;
    __asm__ volatile ("svc #0" : "+r"(r0), "+r"(r1), "+r"(r2), "+r"(r3), "+r"(r4), "+r"(r5), "+r"(r6),
                      "+r"(r7) : "r"(r8) : "memory");
    pairs[0] = (uint64_t)r1 << 32 | r0;
    pairs[1] = (uint64_t)r3 << 32 | r2;
    pairs[2] = (uint64_t)r5 << 32 | r4;
    pairs[3] = (uint64_t)r7 << 32 | r6;
}

static inline uint64_t exo_syscall4(uint64_t number, uint64_t arg0, uint64_t arg1, uint64_t arg2,
                                    uint64_t arg3) {
    uint64_t pairs[4] = {arg0, arg1, arg2, arg3};
    arm_svc(number, pairs);
    return pairs[0];
}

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

/* One argument in; the result and the three extra results out. A call that sets fewer
 * extra results leaves the others as the registers were. */
static inline uint64_t exo_syscall1_extra(uint64_t number, uint64_t arg0, uint64_t extra[3]) {
    uint64_t pairs[4] = {arg0, 0, 0, 0};
    arm_svc(number, pairs);
    for (int i = 0; i < 3; i++) extra[i] = pairs[i + 1];
    return pairs[0];
}

/* The CPU's free-running counter (the virtual counter, which the kernel lets user mode
 * read): ticks at the rate the CPU states, not instructions or clock cycles. */
static inline uint64_t exo_arch_cycles(void) {
    uint64_t now;
    __asm__ volatile ("mrrc p15, 1, %Q0, %R0, c14" : "=r"(now));
    return now;
}

#endif /* !_ARCH_ARM_32_USER_SYSCALL_H_ */
