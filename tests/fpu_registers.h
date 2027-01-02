/* A task's floating-point registers, written and read whole by a test program. The
 * programs are built without floating point, so nothing but these two touches them. */
#ifndef _TESTS_FPU_REGISTERS_H_
#define _TESTS_FPU_REGISTERS_H_

#include <stdint.h>

#define EVERY_FPU_REGISTER \
    ".irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"

#if defined(__x86_64__) || defined(__i386__)
#ifdef __x86_64__
#define EVERY_XMM_REGISTER ".irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15\n"
enum { FPU_WORDS = 32 };
#else
#define EVERY_XMM_REGISTER ".irp n, 0,1,2,3,4,5,6,7\n"
enum { FPU_WORDS = 16 };
#endif
#define FPU_CONTROL(rounding) (0x1F80U | (uint32_t)(rounding) << 13) /* MXCSR */
static void fpu_write(const uint64_t *words, uint32_t control) {
    __asm__ volatile (EVERY_XMM_REGISTER "movdqu 16*\\n(%0), %%xmm\\n\n .endr\n"
                      "ldmxcsr %1" : : "r"(words), "m"(control) : "memory");
}
static uint32_t fpu_read(uint64_t *words) {
    uint32_t control;
    __asm__ volatile (EVERY_XMM_REGISTER "movdqu %%xmm\\n, 16*\\n(%1)\n .endr\n"
                      "stmxcsr %0" : "=m"(control) : "r"(words) : "memory");
    return control;
}
#elif defined(__riscv)
enum { FPU_WORDS = 32 };
#define FPU_CONTROL(rounding) ((uint32_t)(rounding) << 5) /* fcsr */
static void fpu_write(const uint64_t *words, uint32_t control) {
    __asm__ volatile (".option push\n .option arch, +d\n" EVERY_FPU_REGISTER "fld f\\n, 8*\\n(%0)\n .endr\n"
                      "fscsr %1\n .option pop" : : "r"(words), "r"((unsigned long)control) : "memory");
}
static uint32_t fpu_read(uint64_t *words) {
    unsigned long control;
    __asm__ volatile (".option push\n .option arch, +d\n" EVERY_FPU_REGISTER "fsd f\\n, 8*\\n(%1)\n .endr\n"
                      "frcsr %0\n .option pop" : "=&r"(control) : "r"(words) : "memory");
    return (uint32_t)control;
}
#elif defined(__aarch64__)
enum { FPU_WORDS = 64 };
#define FPU_CONTROL(rounding) ((uint32_t)(rounding) << 22) /* FPCR */
static void fpu_write(const uint64_t *words, uint32_t control) {
    __asm__ volatile (".arch_extension simd\n" EVERY_FPU_REGISTER "ldr q\\n, [%0, #16*\\n]\n .endr\n"
                      ".arch_extension nosimd\n msr FPCR, %1" : : "r"(words), "r"((uint64_t)control) : "memory");
}
static uint32_t fpu_read(uint64_t *words) {
    uint64_t control;
    __asm__ volatile (".arch_extension simd\n" EVERY_FPU_REGISTER "str q\\n, [%1, #16*\\n]\n .endr\n"
                      ".arch_extension nosimd\n mrs %0, FPCR" : "=&r"(control) : "r"(words) : "memory");
    return (uint32_t)control;
}
#elif defined(__arm__)
enum { FPU_WORDS = 32 };
#define FPU_CONTROL(rounding) ((uint32_t)(rounding) << 22) /* FPSCR */
static void fpu_write(const uint64_t *words, uint32_t control) {
    __asm__ volatile (".fpu neon\n vldmia %0!, {d0-d15}\n vldmia %0, {d16-d31}\n"
                      "vmsr fpscr, %1\n .fpu none" : "+r"(words) : "r"(control) : "memory");
}
static uint32_t fpu_read(uint64_t *words) {
    uint32_t control;
    __asm__ volatile (".fpu neon\n vstmia %1!, {d0-d15}\n vstmia %1, {d16-d31}\n"
                      "vmrs %0, fpscr\n .fpu none" : "=&r"(control), "+r"(words) : : "memory");
    return control;
}
#elif defined(__mips__)
enum { FPU_WORDS = 32 };
#define FPU_CONTROL(rounding) ((uint32_t)(rounding)) /* FCSR */
#define FCSR_FIXED (3U << 18) /* how NaNs are written: always set from release 6 on */
#define MIPS_WITH_FPU ".set push\n .set hardfloat\n .set fp=64\n"
static void fpu_write(const uint64_t *words, uint32_t control) {
    __asm__ volatile (MIPS_WITH_FPU EVERY_FPU_REGISTER "ldc1 $f\\n, 8*\\n(%0)\n .endr\n"
                      "ctc1 %1, $31\n .set pop" : : "r"(words), "r"(control) : "memory");
}
static uint32_t fpu_read(uint64_t *words) {
    uint32_t control;
    __asm__ volatile (MIPS_WITH_FPU EVERY_FPU_REGISTER "sdc1 $f\\n, 8*\\n(%1)\n .endr\n"
                      "cfc1 %0, $31\n .set pop" : "=&r"(control) : "r"(words) : "memory");
    return control & ~FCSR_FIXED;
}
#else
#error "no floating-point registers are known for this CPU"
#endif

#endif /* !_TESTS_FPU_REGISTERS_H_ */
