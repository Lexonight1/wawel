/* Host test of the 64-bit count made of the MIPS CPU's 32-bit one (count.h): several CPUs
 * whose counters differ a little read it in any order for many rounds of the counter, and
 * it must always be the counter's true value, for each of them. */
#define _POSIX_C_SOURCE 200809L /* the barriers */
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include "../adapters/arch/mips_common/include/count.h"

static void test_edges(void) {
    uint32_t halves = 0;
    assert(count_extend(&halves, 0) == 0 && halves == 0);
    assert(count_extend(&halves, 0x7FFFFFFF) == 0x7FFFFFFF && halves == 0);
    assert(count_extend(&halves, 0x80000000U) == 0x80000000ULL && halves == 1);
    assert(count_extend(&halves, 0x80000000U) == 0x80000000ULL && halves == 1);
    /* A counter that is a little behind, across the boundary that has been counted. */
    assert(count_extend(&halves, 0x7FFFFFF0) == 0x7FFFFFF0 && halves == 1);
    assert(count_extend(&halves, 0xFFFFFFFFU) == 0xFFFFFFFFULL && halves == 1);
    assert(count_extend(&halves, 5) == 0x100000005ULL && halves == 2);
    assert(count_extend(&halves, 0xFFFFFFFEU) == 0xFFFFFFFEULL && halves == 2);
    /* The latest a new half can be noticed, and the furthest back a reading can be. */
    assert(count_extend(&halves, 0x80000000U + COUNT_KEEP_EVERY - 1) == 0x180000000ULL + COUNT_KEEP_EVERY - 1);
    assert(halves == 3);
    assert(count_extend(&halves, COUNT_KEEP_EVERY) == 0x100000000ULL + COUNT_KEEP_EVERY && halves == 3);
}

static void test_cpus(void) {
    enum { CPUS = 8, STEPS = 400000 };
    uint32_t halves = 0;
    uint64_t now = 1000;
    uint64_t behind[CPUS];
    for (unsigned i = 0; i < CPUS; i++) behind[i] = (uint64_t)rand() % 1000;
    for (unsigned step = 0; step < STEPS; step++) {
        /* Small steps, in which the boundary is met from both sides, and long ones. */
        now += rand() % 4 ? (uint64_t)rand() % 2000 : (uint64_t)rand() % (COUNT_KEEP_EVERY - 1000);
        unsigned cpu = (unsigned)rand() % CPUS;
        uint64_t true_count = now - behind[cpu];
        assert(count_extend(&halves, (uint32_t)true_count) == true_count);
        cpu = (unsigned)rand() % CPUS;
        true_count = now - behind[cpu];
        assert(count_extend(&halves, (uint32_t)true_count) == true_count);
    }
    assert(now >> 32 > 1000); /* the counter went round often enough to matter */
}

/* A counter may begin anywhere, and the count goes on from there without a jump. */
static void test_first_reading(void) {
    static const uint32_t firsts[] = {0, 1, 0x3FFFFFFF, 0x40000000, 0x7FFFFFFF, 0x80000000U, 0xBFFFFFFFU, 0xC0000000U, 0xFFFFFFFFU};
    for (unsigned i = 0; i < sizeof(firsts) / sizeof(firsts[0]); i++) {
        uint32_t halves = count_first_halves(firsts[i]);
        uint64_t count = firsts[i];
        assert(count_extend(&halves, firsts[i]) == count);
        for (unsigned step = 0; step < 20; step++) {
            count += COUNT_KEEP_EVERY - 1;
            assert(count_extend(&halves, (uint32_t)count) == count);
        }
    }
}

/* Whatever the two rates are, the clock's counter goes no further than half of what it may
 * between two interrupts, and the timer is never asked for more than it can wait. */
static void test_keep_cycles(void) {
    static const uint64_t rates[] = {1000000, 32768000, 100000000, 160000000, 1000000000, 4000000000ULL};
    for (unsigned c = 0; c < 6; c++)
        for (unsigned k = 0; k < 6; k++) {
            uint64_t cycles = count_keep_cycles(rates[c], rates[k]);
            uint64_t counted = cycles * rates[k] / rates[c];
            assert(cycles > 0 && cycles <= COUNT_KEEP_EVERY / 2 && counted <= COUNT_KEEP_EVERY / 2);
            /* and as far as it may by one of the two, so that an idle CPU is left alone */
            assert(cycles == COUNT_KEEP_EVERY / 2 || counted + rates[k] / rates[c] + 1 >= COUNT_KEEP_EVERY / 2);
        }
    assert(count_keep_cycles(160000000, 0) == COUNT_KEEP_EVERY / 2); /* a clock that stands still */
}

/* Real threads at one boundary after the other: each half is counted once. */
enum { THREADS = 4, ROUNDS = 20000 };
static uint32_t shared_halves;
static pthread_barrier_t barrier;
static void *reader(void *unused) {
    (void)unused;
    for (uint32_t round = 1; round <= ROUNDS; round++) {
        pthread_barrier_wait(&barrier);
        uint64_t count = (uint64_t)round * COUNT_HALF + 7;
        assert(count_extend(&shared_halves, (uint32_t)count) == count);
        pthread_barrier_wait(&barrier);
        assert(__atomic_load_n(&shared_halves, __ATOMIC_RELAXED) == round);
    }
    return 0;
}
static void test_threads(void) {
    pthread_t threads[THREADS];
    pthread_barrier_init(&barrier, 0, THREADS);
    for (unsigned i = 0; i < THREADS; i++) assert(!pthread_create(&threads[i], 0, reader, 0));
    for (unsigned i = 0; i < THREADS; i++) assert(!pthread_join(threads[i], 0));
}

static void test_rate(void) {
    assert(count_rate(160000000, PIT_HZ) == 160000000);
    assert(count_rate(3200000, 23864) / 10000 == 15999); /* 20 ms of a counter at 160 MHz */
    assert(count_rate(0xFFFFFFFFU, 1) == 0xFFFFFFFFULL * PIT_HZ);
    assert(count_rate(0, 100) == 0 && count_rate(100, 0) == 0);
}

int main(void) {
    test_edges();
    test_cpus();
    test_first_reading();
    test_keep_cycles();
    test_threads();
    test_rate();
    printf("MIPS counter test passed\n");
    return 0;
}
