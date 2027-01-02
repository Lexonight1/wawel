#include <stdbool.h>
#include "arch_init.h"
#include "clock.h"
#include "count.h"
#include "counter.h"
#include "cp0.h"
#include "cpu_local.h"
#include "machine_counter.h"
#include "smp.h"
#include "timer.h"

/* Every CPU has a timer, which interrupts it when its cycle counter reaches the value last
 * asked for. Asking for a new one takes a pending interrupt away. It serves two things.
 * One is the periodic tick, on one CPU at a time: the one that last turned it on. The
 * other is the clock: every CPU is interrupted a few times a minute, if by nothing else,
 * so that the clock's counter does not go round unseen (count.h). */
#define NO_CPU UINT32_MAX
static uint32_t period; /* of the tick, in cycles */
static uint32_t ticking_cpu = NO_CPU;

static void interrupt_in(uint32_t cycles) {
    cp0_write(CP0_COMPARE, cp0_read(CP0_COUNT) + cycles);
}

static uint32_t keep_every(void) {
    return count_keep_cycles(mips_cycle_rate(), machine_counter_rate());
}

static bool tick_is_mine(void) {
    return __atomic_load_n(&ticking_cpu, __ATOMIC_RELAXED) == arch_cpu_id();
}

void mips_timer_start(void) {
    interrupt_in(keep_every());
}

bool mips_timer_interrupt(void) {
    bool tick = tick_is_mine();
    interrupt_in(tick ? period : keep_every());
    machine_counter();
    return tick;
}

void arch_tick_init(uint32_t hz) {
    period = (uint32_t)(mips_cycle_rate() / (hz ? hz : 100));
    arch_tick_set(true);
}

/* Whoever turns the tick on has it, as on the other machines whose CPUs each have a timer.
 * One that is turned off runs out as an interrupt for the clock alone. */
void arch_tick_set(bool enabled) {
    if (enabled == (ticking_cpu != NO_CPU)) return;
    __atomic_store_n(&ticking_cpu, enabled ? arch_cpu_id() : NO_CPU, __ATOMIC_RELAXED);
    if (enabled) interrupt_in(period);
}
