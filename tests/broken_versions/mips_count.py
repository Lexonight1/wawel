"""Broken versions of the 64-bit count made of the MIPS CPU's 32-bit one.

Run it: python3 tests/broken_versions.py tests/broken_versions/mips_count.py"""
TARGET = "test-mips-count"
COUNT = 'adapters/arch/mips_common/include/count.h'
BROKEN = [
    (COUNT, 'a new half is not counted', '            __atomic_compare_exchange_n(halves, &seen, half, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);\n', ''),
    (COUNT, 'a new half is counted by everyone who sees it',
     '__atomic_compare_exchange_n(halves, &seen, half, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);', '__atomic_fetch_add(halves, 1, __ATOMIC_ACQ_REL);'),
    (COUNT, 'the reader that counts a half does not use it', '            half++;\n            __atomic_compare_exchange_n(halves, &seen, half,',
     '            __atomic_compare_exchange_n(halves, &seen, half + 1,'),
    (COUNT, 'a counter that is a little behind is taken to be a round ahead', 'if (within < COUNT_KEEP_EVERY) {', 'if (1) {'),
    (COUNT, 'a counter that is behind is believed to have been counted', '            half--;\n', ''),
    (COUNT, 'the margin is one short', 'if (within < COUNT_KEEP_EVERY) {', 'if (within < COUNT_KEEP_EVERY - 1) {'),
    (COUNT, 'the margin is one too wide', 'if (within < COUNT_KEEP_EVERY) {', 'if (within <= COUNT_KEEP_EVERY) {'),
    (COUNT, 'the count wraps after 64 rounds', 'return (uint64_t)half * COUNT_HALF + within;', 'return (uint64_t)(half & 127) * COUNT_HALF + within;'),
    (COUNT, 'the count is computed in 32 bits', 'return (uint64_t)half * COUNT_HALF + within;', 'return half * COUNT_HALF + within;'),
    (COUNT, 'halves are told apart by the wrong bit', '(half & 1) != count >> 31', '(half & 1) != (count >> 30 & 1)'),
    (COUNT, 'the rate is computed in 32 bits', '(uint64_t)counted * PIT_HZ / pit_ticks', 'counted * PIT_HZ / pit_ticks'),
    (COUNT, 'a chip that stands still is divided by', 'pit_ticks ? (uint64_t)counted * PIT_HZ / pit_ticks : 0', '(uint64_t)counted * PIT_HZ / pit_ticks'),
    (COUNT, 'a counter is taken to begin in its first half', 'return count >> 31;', 'return 0;'),
    (COUNT, 'the clock is read only just in time', 'uint64_t most = COUNT_KEEP_EVERY / 2;', 'uint64_t most = COUNT_KEEP_EVERY;'),
    (COUNT, 'the two counters are taken to go at one rate', 'clock_rate ? most * cycle_rate / clock_rate : most', 'most'),
    (COUNT, 'the two rates are exchanged', 'most * cycle_rate / clock_rate', 'most * clock_rate / cycle_rate'),
    (COUNT, 'a slow clock has the timer wait too long', 'cycles < most ? cycles : most', 'cycles'),
    (COUNT, 'a clock that stands still is divided by', 'clock_rate ? most * cycle_rate / clock_rate : most', 'most * cycle_rate / clock_rate'),
]
