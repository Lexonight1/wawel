#include "fpu.h"
#include "cp0.h"
#include "frame.h"
#include "sched/sched.h"

/* $f0 to $f31, of 64 bits on a 32-bit CPU too, then the control and status register. */
struct fpu_registers {
    uint64_t f[32];
    uint64_t fcsr;
};

static struct fpu_registers kept[MAX_TASKS];
static const struct fpu_registers new_program; /* every register zero: round to nearest, no flag */

#define EVERY_REGISTER \
    ".irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"

/* The kernel is compiled for a CPU without these registers; the two functions below are
 * the only ones that name them. */
#define WITH_FPU    ".set push\n .set hardfloat\n .set fp=64\n"
#define WITHOUT_FPU "\n .set pop"

/* FCSR: what the last instruction met, and what a task has asked to be an exception of
 * its own. A cause that is asked for raises it the moment both are in the register. */
#define FCSR_ENABLES(fcsr) ((fcsr) >> 7 & 31)
#define FCSR_CAUSE_SHIFT   12
#define FCSR_UNIMPLEMENTED (1U << 17) /* a cause that is always asked for */

static void store(struct fpu_registers *to) {
    uint32_t fcsr;
    __asm__ volatile (WITH_FPU EVERY_REGISTER "sdc1 $f\\n, 8 * \\n(%1)\n .endr\n"
                      "cfc1 %0, $31" WITHOUT_FPU
                      : "=&r"(fcsr) : "r"(to) : "memory");
    to->fcsr = fcsr;
}

/* A cause that would be an exception in the kernel, here, is left out: a task that has one
 * has already had the exception. */
static void fill(const struct fpu_registers *from) {
    uint32_t fcsr = (uint32_t)from->fcsr;
    fcsr &= ~(FCSR_ENABLES(fcsr) << FCSR_CAUSE_SHIFT | FCSR_UNIMPLEMENTED);
    __asm__ volatile (WITH_FPU EVERY_REGISTER "ldc1 $f\\n, 8 * \\n(%0)\n .endr\n"
                      "ctc1 %1, $31" WITHOUT_FPU
                      : : "r"(from), "r"(fcsr) : "memory");
}

static void turn(bool on) {
    uint32_t status = cp0_read(CP0_STATUS);
    cp0_write(CP0_STATUS, on ? status | STATUS_CU1 : status & ~STATUS_CU1);
}

/* The switch is STATUS_CU1. A task's own is in its saved frame, which the return to the
 * task loads: once set there it stays. This CPU's is what the kernel itself runs with,
 * and the trap entry turns it off. */
bool arch_fpu_start(struct trapframe *tf) {
    if (!(cp0_read(CP0_CONFIG1) & CONFIG1_FPU)) return false;
    turn(true);
    fill(&new_program);
    tf->status |= STATUS_CU1;
    return true;
}

/* The registers are on for the task that leaves, and off in the kernel since its trap. */
void arch_fpu_save(uint32_t slot) {
    turn(true);
    store(&kept[slot]);
    fill(&new_program);
    turn(false);
}

void arch_fpu_load(uint32_t slot) {
    turn(true);
    fill(&kept[slot]);
}
