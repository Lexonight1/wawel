/* What a compiler calls for 64-bit arithmetic on a CPU of 32 bits
 * (adapters/arch/arch_common/compiler_support_32.c), against this host's own instructions: every pair from a
 * list of numbers that lie at the edges of a half, and a million at random of every
 * length. The functions are renamed, so that the test does not run on them itself where
 * it is built for 32 bits. */
#include <assert.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>

#define __ashldi3    own_ashldi3
#define __lshrdi3    own_lshrdi3
#define __ashrdi3    own_ashrdi3
#define __ucmpdi2    own_ucmpdi2
#define __ctzsi2     own_ctzsi2
#define __ctzdi2     own_ctzdi2
#define __udivmoddi4 own_udivmoddi4
#define __udivdi3    own_udivdi3
#define __umoddi3    own_umoddi3
#define memset       own_memset
#define memcpy       own_memcpy
#include "../adapters/arch/arch_common/compiler_support.c"
#include "../adapters/arch/arch_common/compiler_support_32.c"
#pragma GCC diagnostic ignored "-Wpsabi" /* the result is checked by its words, not its registers */
/* The name and the results ARM's compilers have for the division. Which registers a vector
 * comes back in is the compiler's business; the order of its words is this file's. */
#include "../adapters/arch/arm_32/include/aeabi.h"

static uint64_t state = 1;
static uint64_t random64(void) {
    state ^= state << 13;
    state ^= state >> 7;
    return state ^= state << 17;
}

static void check_pair(uint64_t a, uint64_t b) {
    assert(own_ucmpdi2(a, b) == (a < b ? 0 : a == b ? 1 : 2));
    if (!b) return;
    uint64_t rest = ~a;
    assert(own_udivmoddi4(a, b, &rest) == a / b && rest == a % b);
    assert(own_udivdi3(a, b) == a / b);
    assert(own_umoddi3(a, b) == a % b);
    four_registers both = __aeabi_uldivmod(a, b);
    assert((both[0] | (uint64_t)both[1] << 32) == a / b && (both[2] | (uint64_t)both[3] << 32) == a % b);
}

static void check_one(uint64_t a) {
    for (int count = 0; count < 64; count++) {
        assert(own_ashldi3(a, count) == a << count);
        assert(own_lshrdi3(a, count) == a >> count);
        assert(own_ashrdi3((int64_t)a, count) == (int64_t)a >> count);
    }
    if (a) assert(own_ctzdi2(a) == __builtin_ctzll(a));
    if ((uint32_t)a) assert(own_ctzsi2((uint32_t)a) == __builtin_ctz((uint32_t)a));
}

/* A division by zero ends the program, and does not answer. */
static jmp_buf trapped;
static void on_trap(int number) {
    (void)number;
    longjmp(trapped, 1);
}
static void check_division_by_zero(uint64_t a) {
    signal(SIGILL, on_trap);
    signal(SIGTRAP, on_trap);
    if (!setjmp(trapped)) {
        own_udivdi3(a, 0);
        assert(!"a division by zero was answered");
    }
}

int main(void) {
    uint64_t edges[3 * 64 + 8];
    unsigned count = 0;
    for (int bit = 0; bit < 64; bit++)
        for (int step = -1; step <= 1; step++) edges[count++] = (1ULL << bit) + (uint64_t)step;
    const uint64_t more[8] = {0xFFFFFFFF00000000, 0xFFFFFFFE00000001, 0x8000000080000000, 0x7FFFFFFF7FFFFFFF,
                              1000000, 10, 0xAAAAAAAAAAAAAAAA, 0x5555555555555555};
    for (int i = 0; i < 8; i++) edges[count++] = more[i];

    for (unsigned i = 0; i < count; i++) {
        check_one(edges[i]);
        for (unsigned j = 0; j < count; j++) check_pair(edges[i], edges[j]);
    }
    for (int i = 0; i < 1000000; i++) {
        uint64_t a = random64() >> (random64() % 64), b = random64() >> (random64() % 64);
        check_pair(a, b);
        if (i % 64 == 0) check_one(a);
    }
    check_division_by_zero(5);
    check_division_by_zero(1ULL << 40);
    printf("compiler support tests passed: %u numbers at the edges, each with each, and a million at random\n", count);
    return 0;
}
