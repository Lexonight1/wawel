#ifndef _ARCH_ARM_32_SYSCALL_FRAME_ARCH_H_
#define _ARCH_ARM_32_SYSCALL_FRAME_ARCH_H_

#include <stdint.h>

/* The 32-bit ARM half of ports/outbound/syscall_frame.h, inline because every syscall goes
 * through it.
 *
 * SVC convention. Arguments and results are 64 bits wide on every machine, so each has two
 * registers here, the low half in the first: argument n in r(2n) and r(2n + 1), the result
 * in r0 and r1, further result n in r(2n) and r(2n + 1). The four arguments take r0 to r7,
 * and the number is in r8, where the 64-bit CPU has it in x8. The further results share
 * registers with arguments, which the port allows: the syscall layer reads its arguments
 * first.
 *
 * The frame is addressed by slot, in units of one saved register, so that struct trapframe
 * stays an incomplete type for the syscall layer. frame.h, which defines the struct,
 * checks the slots against it. */
struct trapframe;

enum arm_frame_slot {
    ARM_FRAME_R0 = 0, /* and r1 to r7 behind it */
    ARM_FRAME_R8 = 8,
};

/* Pair `index` of the argument registers: 0 is r0 and r1. */
static inline uint64_t arm_pair_read(const struct trapframe *tf, unsigned index) {
    const uint32_t *pair = (const uint32_t *)tf + ARM_FRAME_R0 + 2 * index;
    return (uint64_t)pair[1] << 32 | pair[0];
}

static inline void arm_pair_write(struct trapframe *tf, unsigned index, uint64_t value) {
    uint32_t *pair = (uint32_t *)tf + ARM_FRAME_R0 + 2 * index;
    pair[0] = (uint32_t)value;
    pair[1] = (uint32_t)(value >> 32);
}

static inline uint64_t arch_syscall_number(const struct trapframe *tf) {
    return ((const uint32_t *)tf)[ARM_FRAME_R8];
}

static inline uint64_t arch_syscall_arg(const struct trapframe *tf, unsigned index) {
    return index < 4 ? arm_pair_read(tf, index) : 0;
}

static inline void arch_syscall_return(struct trapframe *tf, uint64_t value) {
    arm_pair_write(tf, 0, value);
}

static inline uint64_t arch_syscall_result(const struct trapframe *tf) {
    return arm_pair_read(tf, 0);
}

static inline void arch_syscall_return_extra(struct trapframe *tf, unsigned index, uint64_t value) {
    if (index >= 1 && index <= 3) arm_pair_write(tf, index, value);
}

#endif /* !_ARCH_ARM_32_SYSCALL_FRAME_ARCH_H_ */
