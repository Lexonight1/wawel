/* Host test of the kernel's half of the MIPS syscall convention: which saved register each
 * number, argument and result is in. Registers are named by their numbers, as the CPU has
 * them. */
#include <assert.h>
#include <stdio.h>
#include "syscall_frame.h"
#include "frame.h"

static struct trapframe frame;
static struct trapframe *const tf = &frame;
#define WORDS (sizeof(frame) / sizeof(uintptr_t))

static uintptr_t *word(unsigned n) { return (uintptr_t *)&frame + n; }
static void fill(void) {
    for (unsigned n = 0; n < WORDS; n++) *word(n) = 0x11110000U + n;
}
/* Every word but those of `changed` (a bit for each) holds what fill() put there. */
static void only_changed(uint64_t changed) {
    for (unsigned n = 0; n < WORDS; n++) assert((changed >> n & 1) || *word(n) == 0x11110000U + n);
}

#define HIGH 0x8899AABB00000000ULL /* above the low half of each value */

int main(void) {
    const int wide = sizeof(uintptr_t) == 8;
    const unsigned step = wide ? 1 : 2; /* registers to a value of 64 bits */

    fill();
    assert(arch_syscall_number(tf) == 0x11110002U);
    for (unsigned i = 0; i < ARCH_SYSCALL_ARGS; i++) {
        uint64_t value = HIGH + 0x80000001U + i;
        frame.r[4 + step * i] = (uintptr_t)value;
        if (!wide) frame.r[5 + step * i] = (uintptr_t)(value >> 32);
        assert(arch_syscall_arg(tf, i) == value);
    }
    assert(arch_syscall_arg(tf, ARCH_SYSCALL_ARGS) == 0 && arch_syscall_arg(tf, ~0U) == 0);

    /* The result, then each further one, from register 2 on, both halves, and nothing else
     * is touched. An index that names none is ignored. */
    for (unsigned i = 0; i < 4; i++) {
        uint64_t value = HIGH + 0xC0000000U + i;
        fill();
        if (i) arch_syscall_return_extra(tf, i, value);
        else arch_syscall_return(tf, value);
        unsigned first = 2 + step * i;
        assert(frame.r[first] == (uintptr_t)value && (wide || frame.r[first + 1] == (uintptr_t)(value >> 32)));
        only_changed((wide ? 1ULL : 3ULL) << first);
        if (!i) assert(arch_syscall_result(tf) == value);
    }
    fill();
    arch_syscall_return_extra(tf, 0, 99);
    arch_syscall_return_extra(tf, 4, 99);
    only_changed(0);
    printf("MIPS syscall frame test passed (%u-bit registers)\n", 8 * (unsigned)sizeof(uintptr_t));
    return 0;
}
