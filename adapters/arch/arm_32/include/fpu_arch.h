#ifndef _ARCH_ARM_32_FPU_ARCH_H_
#define _ARCH_ARM_32_FPU_ARCH_H_

#include <stdbool.h>
#include <stdint.h>
#include "sysreg.h"

/* The 32-bit CPU's floating-point registers, for fpu.c: d0 to d31, then the one that says
 * how to compute and what has happened. The instructions are open to the assembler between
 * the two lines below and nowhere else. */
struct fpu_registers {
    uint64_t d[32];
    uint32_t fpscr;
};

#define VFP(text) ".fpu neon\n" text "\n .fpu none"
#define FPEXC_ON (1U << 30)
#define MVFR0_REGISTERS(value) ((value) & 0xF)
#define MVFR0_32_REGISTERS 2U

static inline void fpu_store(struct fpu_registers *to) {
    uint64_t *d = to->d;
    __asm__ volatile (VFP("vstmia %0!, {d0-d15}\n vstmia %0, {d16-d31}\n vmrs %1, fpscr")
                      : "+r"(d), "=r"(to->fpscr) : : "memory");
}

static inline void fpu_fill(const struct fpu_registers *from) {
    const uint64_t *d = from->d;
    __asm__ volatile (VFP("vldmia %0!, {d0-d15}\n vldmia %0, {d16-d31}\n vmsr fpscr, %1")
                      : "+r"(d) : "r"(from->fpscr) : "memory");
}

/* Two switches: the access to the coprocessors, and then the unit's own. */
static inline void fpu_on(void) {
    sysreg_write(CPACR_EL1, CPACR_FPU_ON);
    sysreg_sync();
    __asm__ volatile (VFP("vmsr fpexc, %0") : : "r"(FPEXC_ON));
}

static inline void fpu_off(void) {
    sysreg_write(CPACR_EL1, CPACR_ALL_OFF);
    sysreg_sync();
}

/* Does this CPU have them, all 32? One without the unit keeps the access switch at 0. One
 * with 16 registers is treated as one with none: storing the others would be a fault in
 * the kernel. */
static inline bool fpu_present(void) {
    sysreg_write(CPACR_EL1, CPACR_FPU_ON);
    sysreg_sync();
    uint32_t features = 0;
    if (sysreg_read(CPACR_EL1) & CPACR_FPU_ON) __asm__ volatile (VFP("vmrs %0, mvfr0") : "=r"(features));
    fpu_off();
    return MVFR0_REGISTERS(features) == MVFR0_32_REGISTERS;
}

#endif /* !_ARCH_ARM_32_FPU_ARCH_H_ */
