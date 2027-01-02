#ifndef _ARCH_MIPS_COMMON_CP0_H_
#define _ARCH_MIPS_COMMON_CP0_H_

/* The registers of the system coprocessor (the MIPS Architecture For Programmers,
 * Volume III: the Privileged Resource Architecture), each by its number and selection.
 * Assembly includes this file too. */
#include "size_arch.h"

#define CP0_INDEX     $0, 0
#define CP0_ENTRYLO0  $2, 0
#define CP0_ENTRYLO1  $3, 0
#define CP0_PAGEMASK  $5, 0
#define CP0_PAGEGRAIN $5, 1
#define CP0_WIRED     $6, 0
#define CP0_HWRENA    $7, 0
#define CP0_BADVADDR  $8, 0
#define CP0_COUNT     $9, 0
#define CP0_ENTRYHI   $10, 0
#define CP0_COMPARE   $11, 0
#define CP0_STATUS    $12, 0
#define CP0_CAUSE     $13, 0
#define CP0_EPC       $14, 0
#define CP0_PRID      $15, 0
#define CP0_EBASE     $15, 1
#define CP0_CMGCRBASE $15, 3
#define CP0_CONFIG1   $16, 1
#define CP0_CONFIG3   $16, 3
#define CP0_CONFIG4   $16, 4
#define CP0_CONFIG5   $16, 5
/* Two of the registers the architecture gives the kernel to use as it likes. */
#define CP0_SPACE     $31, 2   /* the root page table in use, as the kernel's pointer to it */
#define CP0_THIS_CPU  $31, 3   /* this CPU's struct mips_cpu */

#define STATUS_IE     0x00000001 /* interrupts on, */
#define STATUS_EXL    0x00000002 /* but not while this says an exception is being taken */
#define STATUS_USER   0x00000010 /* user mode, likewise */
#define STATUS_BEV    0x00400000 /* exceptions go to the firmware's vectors, not to EBase's */
#define STATUS_FR     0x04000000 /* 32 floating-point registers of 64 bits */
#define STATUS_CU1    0x20000000 /* the floating-point registers may be used */
/* The interrupts a CPU can be sent, as bits of both the status and the cause register:
 * what the devices' controller raises, what another CPU does, and the CPU's own timer. */
#define INTERRUPT_DEVICE 0x00000400
#define INTERRUPT_CPU    0x00000800
#define INTERRUPT_TIMER  0x00008000
#define INTERRUPTS (INTERRUPT_DEVICE | INTERRUPT_CPU | INTERRUPT_TIMER)
/* What the kernel runs with: interrupts off, but every kind let through once they are
 * on, in the kernel's idle loop or in a task. */
#define STATUS_KERNEL (STATUS_SIZE | INTERRUPTS)
#define STATUS_TASK   (STATUS_KERNEL | STATUS_USER | STATUS_EXL | STATUS_IE)

#ifndef __ASSEMBLER__
#include <stdint.h>

#define CP0_TEXT_(x) #x
#define CP0_TEXT(x) CP0_TEXT_(x)
#define CP0_READ_(instruction, type, reg, sel) ({                                  \
    type value_;                                                                    \
    __asm__ volatile (instruction " %0, " #reg ", " #sel : "=r"(value_));           \
    value_; })
#define CP0_READ(...) CP0_READ_(__VA_ARGS__)
#define CP0_WRITE_(instruction, type, value, reg, sel)                              \
    __asm__ volatile (instruction " %0, " #reg ", " #sel "\n\tehb"                  \
                      : : "r"((type)(value)) : "memory")
#define CP0_WRITE(...) CP0_WRITE_(__VA_ARGS__)

/* A register of 32 bits, and one as wide as an address: cp0_read(CP0_COUNT). A write
 * waits until it is in force (ehb). */
#define cp0_read(reg)              CP0_READ("mfc0", uint32_t, reg)
#define cp0_write(reg, value)      CP0_WRITE("mtc0", uint32_t, value, reg)
#define cp0_read_address(reg)      CP0_READ(CP0_TEXT(MFC0), uintptr_t, reg)
#define cp0_write_address(reg, value) CP0_WRITE(CP0_TEXT(MTC0), uintptr_t, value, reg)

#define PAGEGRAIN_RIE  (1U << 31) /* an entry may forbid reading, */
#define PAGEGRAIN_XIE  (1U << 30) /* and executing, */
#define PAGEGRAIN_IEC  (1U << 27) /* and each has an exception of its own */
#define CONFIG1_FPU    (1U << 0)
#define CONFIG1_TLB(config) (((config) >> 25 & 63) + 1) /* entries in the translation buffer */
#define CONFIG3_RXI    (1U << 12) /* the two bits of an entry above exist */
#define CONFIG3_CMGCR  (1U << 29) /* so does CMGCRBase */
#define CONFIG4_IE(config)    ((config) >> 29 & 3)     /* 2 and up: tlbinvf exists */
#define CONFIG4_KSCRATCH(config) ((config) >> 16 & 0xFF) /* a bit for each register $31 has */
#define CONFIG5_MSAEN  (1U << 27)
#define HWRENA_COUNT   (3U << 2)  /* user mode may read the cycle counter and its rate */

#define CAUSE_CODE(cause)        ((cause) >> 2 & 31)
#define CAUSE_COPROCESSOR(cause) ((cause) >> 28 & 3)
#define CAUSE_DELAY_SLOT         (1U << 31) /* it happened in the instruction behind EPC's, a branch */
enum exception_code {
    EXC_INTERRUPT = 0,
    EXC_TLB_MODIFIED = 1,
    EXC_TLB_LOAD = 2,
    EXC_TLB_STORE = 3,
    EXC_ADDRESS_LOAD = 4,
    EXC_ADDRESS_STORE = 5,
    EXC_BUS_DATA = 7,
    EXC_SYSCALL = 8,
    EXC_COPROCESSOR = 11,
    EXC_READ_INHIBIT = 19,
    EXC_EXECUTE_INHIBIT = 20,
};
#endif

#endif /* !_ARCH_MIPS_COMMON_CP0_H_ */
