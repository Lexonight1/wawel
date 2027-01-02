#ifndef _ARCH_ARM_32_SYSREG_H_
#define _ARCH_ARM_32_SYSREG_H_

#include <stdbool.h>
#include <stdint.h>

/* The CPU's system registers, which the 32-bit CPU reaches by number in coprocessor 15. They
 * are called here by the names the 64-bit CPU has for the same registers (the Arm
 * Architecture Reference Manual maps the one set to the other), so that arm_common can name
 * them: TPIDR_EL1 is TPIDRPRW, TCR_EL1 is TTBCR, and the rest lose their _EL1 or _EL0. A
 * value is 64 bits wide whatever the register's width; in the assembly %Q0 is its low half
 * and %R0 its high one. */
#define CP15_READ_32(op1, at)  "mrc p15, " op1 ", %Q0, " at "\n mov %R0, #0"
#define CP15_WRITE_32(op1, at) "mcr p15, " op1 ", %Q0, " at
#define CP15_READ_64(op1, at)  "mrrc p15, " op1 ", %Q0, %R0, " at
#define CP15_WRITE_64(op1, at) "mcrr p15, " op1 ", %Q0, %R0, " at

#define CP15_MIDR_EL1(how)     CP15_##how##_32("0", "c0, c0, 0")
#define CP15_MPIDR_EL1(how)    CP15_##how##_32("0", "c0, c0, 5")
#define CP15_CPACR_EL1(how)    CP15_##how##_32("0", "c1, c0, 2")
#define CP15_TTBR0_EL1(how)    CP15_##how##_64("0", "c2")
#define CP15_TTBR1_EL1(how)    CP15_##how##_64("1", "c2")
#define CP15_TCR_EL1(how)      CP15_##how##_32("0", "c2, c0, 2")
#define CP15_DFSR(how)         CP15_##how##_32("0", "c5, c0, 0")
#define CP15_IFSR(how)         CP15_##how##_32("0", "c5, c0, 1")
#define CP15_DFAR(how)         CP15_##how##_32("0", "c6, c0, 0")
#define CP15_IFAR(how)         CP15_##how##_32("0", "c6, c0, 2")
#define CP15_TPIDR_EL1(how)    CP15_##how##_32("0", "c13, c0, 4")
#define CP15_CNTFRQ_EL0(how)   CP15_##how##_32("0", "c14, c0, 0")
#define CP15_CNTKCTL_EL1(how)  CP15_##how##_32("0", "c14, c1, 0")
#define CP15_CNTV_TVAL_EL0(how) CP15_##how##_32("0", "c14, c3, 0")
#define CP15_CNTV_CTL_EL0(how) CP15_##how##_32("0", "c14, c3, 1")
#define CP15_CNTVCT_EL0(how)   CP15_##how##_64("1", "c14")

#define sysreg_read(name) __extension__ ({ \
    uint64_t sysreg_value; \
    __asm__ volatile (CP15_##name(READ) : "=r"(sysreg_value)); \
    sysreg_value; })

#define sysreg_write(name, value) \
    __asm__ volatile (CP15_##name(WRITE) : : "r"((uint64_t)(value)))

/* The instruction-synchronisation barrier: what was written to a system register holds
 * for every instruction after it. */
#define sysreg_sync() __asm__ volatile ("isb")

/* CPSR.I: the ordinary interrupt is masked. */
#define CPSR_IRQ_MASKED     (1U << 7)

static inline bool cpu_interrupts_on(void) {
    uint32_t state;
    __asm__ volatile ("mrs %0, cpsr" : "=r"(state));
    return !(state & CPSR_IRQ_MASKED);
}
static inline void cpu_interrupts_off(void) { __asm__ volatile ("cpsid i"); }
static inline void cpu_interrupts_allow(void) { __asm__ volatile ("cpsie i"); }
static inline void cpu_everything_off(void) { __asm__ volatile ("cpsid aif"); }

/* TTBCR.EPD0: no table is walked for an address of the lower half. */
#define TCR_LOWER_HALF_OFF  (1ULL << 7)

/* CNTKCTL.PL0VCTEN: user mode may read the virtual counter. */
#define CNTKCTL_USER_COUNTER (1ULL << 1)

/* CPACR: the two fields of coprocessors 10 and 11, which are the floating-point and
 * Advanced SIMD registers. With every field 0 they are refused to everyone. */
#define CPACR_FPU_ON        (0xFULL << 20)
#define CPACR_ALL_OFF       0ULL

/* ARMv7 has no PAN: the kernel's access to a page a task can reach is not restricted, as on
 * a PC without SMAP. */
static inline bool cpu_has_pan(void) { return false; }
static inline void cpu_forbid_user_pages(void) {}

/* A call into the firmware (the Power State Coordination Interface): the function in r0,
 * three arguments, the result in r0, each of 32 bits. */
static inline int64_t cpu_firmware_call(uint64_t function, uint64_t arg1, uint64_t arg2, uint64_t arg3) {
    register uint32_t r0 __asm__("r0") = (uint32_t)function;
    register uint32_t r1 __asm__("r1") = (uint32_t)arg1;
    register uint32_t r2 __asm__("r2") = (uint32_t)arg2;
    register uint32_t r3 __asm__("r3") = (uint32_t)arg3;
    __asm__ volatile ("hvc #0" : "+r"(r0), "+r"(r1), "+r"(r2), "+r"(r3) : : "r12", "memory");
    return (int32_t)r0;
}

#endif /* !_ARCH_ARM_32_SYSREG_H_ */
