#include "fpu.h"
#include "fpu_arch.h"
#include "sched/sched.h"

static struct fpu_registers kept[MAX_TASKS];
static const struct fpu_registers new_program; /* every register zero: round to nearest, no flag */

bool arch_fpu_start(struct trapframe *tf) {
    (void)tf;
    if (!fpu_present()) return false;
    fpu_on();
    fpu_fill(&new_program);
    return true;
}

void arch_fpu_save(uint32_t slot) {
    fpu_store(&kept[slot]);
    fpu_fill(&new_program);
    fpu_off();
}

void arch_fpu_load(uint32_t slot) {
    fpu_on();
    fpu_fill(&kept[slot]);
}
