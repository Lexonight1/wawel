#ifndef _ARCH_MIPS_64_SYSCALL_FRAME_ARCH_H_
#define _ARCH_MIPS_64_SYSCALL_FRAME_ARCH_H_

#include <stdint.h>

/* The 64-bit MIPS half of ports/outbound/syscall_frame.h, inline because every syscall goes
 * through it.
 *
 * SYSCALL convention: number in $2 (v0); arguments in $4 to $7 (a0 to a3); result in $2;
 * further results in $3, $4, $5. The second and third of those share registers with
 * arguments, which the port allows: the syscall layer reads its arguments first.
 *
 * The frame is addressed by slot, which is the register's number, so that struct trapframe
 * stays an incomplete type for the syscall layer (frame.h defines it). */
struct trapframe;

enum { MIPS_RESULT = 2, MIPS_ARGUMENT = 4 };

static inline uint64_t arch_syscall_number(const struct trapframe *tf) {
    return ((const uint64_t *)tf)[MIPS_RESULT];
}

static inline uint64_t arch_syscall_arg(const struct trapframe *tf, unsigned index) {
    return index < 4 ? ((const uint64_t *)tf)[MIPS_ARGUMENT + index] : 0;
}

static inline void arch_syscall_return(struct trapframe *tf, uint64_t value) {
    ((uint64_t *)tf)[MIPS_RESULT] = value;
}

static inline uint64_t arch_syscall_result(const struct trapframe *tf) {
    return ((const uint64_t *)tf)[MIPS_RESULT];
}

static inline void arch_syscall_return_extra(struct trapframe *tf, unsigned index, uint64_t value) {
    if (index >= 1 && index <= 3) ((uint64_t *)tf)[MIPS_RESULT + index] = value;
}

#endif /* !_ARCH_MIPS_64_SYSCALL_FRAME_ARCH_H_ */
