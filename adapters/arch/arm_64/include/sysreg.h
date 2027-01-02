#ifndef _ARCH_ARM64_SYSREG_H_
#define _ARCH_ARM64_SYSREG_H_

#include <stdbool.h>
#include <stdint.h>

/* The CPU's system registers, by the names the assembler knows them by. */
#define sysreg_read(name) __extension__ ({ \
    uint64_t sysreg_value; \
    __asm__ volatile ("mrs %0, " #name : "=r"(sysreg_value)); \
    sysreg_value; })

#define sysreg_write(name, value) \
    __asm__ volatile ("msr " #name ", %0" : : "r"((uint64_t)(value)))

/* The instruction-synchronisation barrier: what was written to a system register holds
 * for every instruction after it. */
#define sysreg_sync() __asm__ volatile ("isb")

#define CURRENT_EL(value)   (((value) >> 2) & 3)

/* DAIF: the masks of the four kinds of interrupt. I is the ordinary interrupt. */
#define DAIF_IRQ            (1ULL << 7)

static inline bool cpu_interrupts_on(void) { return !(sysreg_read(DAIF) & DAIF_IRQ); }
static inline void cpu_interrupts_off(void) { __asm__ volatile ("msr DAIFSet, #2"); }
static inline void cpu_interrupts_allow(void) { __asm__ volatile ("msr DAIFClr, #2"); }
static inline void cpu_everything_off(void) { __asm__ volatile ("msr DAIFSet, #0xf"); }

/* SCTLR_EL1.SPAN: if clear, taking an exception to EL1 sets PSTATE.PAN. */
#define SCTLR_SPAN          (1ULL << 23)

/* TCR_EL1.EPD0: no table is walked for an address of the lower half. */
#define TCR_LOWER_HALF_OFF  (1ULL << 7)

/* CNTKCTL_EL1.EL0VCTEN: user mode may read the virtual counter. */
#define CNTKCTL_USER_COUNTER (1ULL << 1)

/* ID_AA64MMFR1_EL1, bits 23 to 20: 0 if the CPU has no PAN. */
#define MMFR1_PAN(value)    (((value) >> 20) & 0xF)

static inline bool cpu_has_pan(void) { return MMFR1_PAN(sysreg_read(ID_AA64MMFR1_EL1)) != 0; }

/* Set PAN now and, with SCTLR_EL1.SPAN clear, have the CPU set it on every exception it
 * takes to the kernel. */
static inline void cpu_forbid_user_pages(void) {
    sysreg_write(SCTLR_EL1, sysreg_read(SCTLR_EL1) & ~SCTLR_SPAN);
    sysreg_sync();
    __asm__ volatile (".inst 0xd500419f"); /* msr pan, #1 */
}

/* CPACR_EL1: bits 21 and 20 open the floating-point and Advanced SIMD registers. With
 * every field 0 those, and the wider registers of SVE and SME, are refused to everyone. */
#define CPACR_FPU_ON        (3ULL << 20)
#define CPACR_ALL_OFF       0ULL

/* ID_AA64PFR0_EL1, bits 19 to 16: 15 if the CPU has no floating point. */
#define PFR0_FP(value)      (((value) >> 16) & 0xF)
#define PFR0_NO_FP          0xFU

/* ESR_EL1, bits 31 to 26: the class of the exception. */
#define ESR_CLASS(value)    (((value) >> 26) & 0x3F)

/* A call into the firmware (the Power State Coordination Interface): the function in x0,
 * three arguments, the result in x0. */
static inline int64_t cpu_firmware_call(uint64_t function, uint64_t arg1, uint64_t arg2, uint64_t arg3) {
    register uint64_t x0 __asm__("x0") = function;
    register uint64_t x1 __asm__("x1") = arg1;
    register uint64_t x2 __asm__("x2") = arg2;
    register uint64_t x3 __asm__("x3") = arg3;
    __asm__ volatile ("hvc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3) : :
                      "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15",
                      "x16", "x17", "memory");
    return (int64_t)x0;
}

#endif /* !_ARCH_ARM64_SYSREG_H_ */
