#ifndef _ARCH_MIPS_COMMON_COUNT_H_
#define _ARCH_MIPS_COMMON_COUNT_H_

#include <stdint.h>

/* The counter of the kernel's clock (counter.c) is read as 32 bits and is round again within
 * a minute. The clock needs one that never is, so the kernel counts how often half of its range has gone by,
 * in one word that all CPUs share. */
#define COUNT_HALF    0x80000000U
/* The clock is read more often than this, by a CPU's timer interrupt if nothing else has it
 * read. It is half of a half, and that margin is what tells a counter that has just begun
 * the next half from one that is about to. */
#define COUNT_KEEP_EVERY 0x40000000U

/* How many halves have gone by when the first reading is `count`. */
static inline uint32_t count_first_halves(uint32_t count) {
    return count >> 31;
}

/* The whole count, from `count`, which the counter has just said, and the halves counted
 * so far. Any CPU may be the first to see a new half, and no lock is taken: whoever does
 * counts it, and of two that do at once one does. */
static inline uint64_t count_extend(uint32_t *halves, uint32_t count) {
    uint32_t seen = __atomic_load_n(halves, __ATOMIC_ACQUIRE), half = seen;
    uint32_t within = count & (COUNT_HALF - 1);
    if ((half & 1) != count >> 31) {
        if (within < COUNT_KEEP_EVERY) {
            /* The next half has begun. If the exchange fails, another CPU has counted it. */
            half++;
            __atomic_compare_exchange_n(halves, &seen, half, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
        } else {
            /* Another CPU has counted it, and this counter was read just before. */
            half--;
        }
    }
    return (uint64_t)half * COUNT_HALF + within;
}

/* The counter's rate, from how far it and the PC's timer chip went in the same time. The
 * chip counts down at PIT_HZ. 0 if either stood still. */
#define PIT_HZ 1193182U
static inline uint64_t count_rate(uint32_t counted, uint32_t pit_ticks) {
    return pit_ticks ? (uint64_t)counted * PIT_HZ / pit_ticks : 0;
}

/* After how many cycles a CPU's timer is to have the clock read, if the cycle counter and
 * the clock's go at these rates: at half of COUNT_KEEP_EVERY, so that an interrupt which
 * comes late is still in time. */
static inline uint32_t count_keep_cycles(uint64_t cycle_rate, uint64_t clock_rate) {
    uint64_t most = COUNT_KEEP_EVERY / 2;
    uint64_t cycles = clock_rate ? most * cycle_rate / clock_rate : most;
    return (uint32_t)(cycles < most ? cycles : most);
}

#endif /* !_ARCH_MIPS_COMMON_COUNT_H_ */
