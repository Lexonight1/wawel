/* Host test of the kernel's half of the ARM syscall convention, the 64-bit CPU's and,
 * built as a program of 32 bits, the 32-bit one's: which saved register each number,
 * argument and result is in. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "syscall_frame.h"
#include "frame.h"

#define HIGH 0x8899AABB00000000ULL /* above the low half of each argument */

static uintptr_t x[sizeof(struct trapframe) / sizeof(uintptr_t)]; /* x[n] is register xn, or rn */
static struct trapframe *const tf = (struct trapframe *)x;

/* Every register but those of `changed` (a bit for each) holds what fill() put there. */
static void fill(void) {
    for (unsigned n = 0; n < sizeof(x) / sizeof(x[0]); n++) x[n] = 0x11110000U + n;
}
static void only_changed(uint64_t changed) {
    for (unsigned n = 0; n < sizeof(x) / sizeof(x[0]); n++)
        assert((changed >> n & 1) || x[n] == 0x11110000U + n);
}

int main(void) {
    const int wide = sizeof(uintptr_t) == 8;
    const unsigned step = wide ? 1 : 2; /* registers to a value of 64 bits */

    fill();
    assert(arch_syscall_number(tf) == 0x11110000U + 8);
    for (unsigned i = 0; i < ARCH_SYSCALL_ARGS; i++) {
        uint64_t value = HIGH + 0x80000001U + i;
        x[step * i] = (uintptr_t)value;
        if (!wide) x[1 + step * i] = (uintptr_t)(value >> 32);
        assert(arch_syscall_arg(tf, i) == value);
    }
    assert(arch_syscall_arg(tf, ARCH_SYSCALL_ARGS) == 0 && arch_syscall_arg(tf, ~0U) == 0);

    /* The result, then each further one: in the registers its argument came in, both halves,
     * and nothing else is touched. An index that names none is ignored. */
    for (unsigned i = 0; i < 4; i++) {
        uint64_t value = HIGH + 0xC0000000U + i;
        fill();
        if (i) arch_syscall_return_extra(tf, i, value);
        else arch_syscall_return(tf, value);
        assert(x[step * i] == (uintptr_t)value && (wide || x[1 + step * i] == (uintptr_t)(value >> 32)));
        only_changed((wide ? 1ULL : 3ULL) << (step * i));
        if (!i) assert(arch_syscall_result(tf) == value);
    }
    fill();
    arch_syscall_return_extra(tf, 0, 99);
    arch_syscall_return_extra(tf, 4, 99);
    only_changed(0);
    printf("ARM syscall frame test passed (%u-bit registers)\n", 8 * (unsigned)sizeof(uintptr_t));
    return 0;
}
