#include "machine_counter.h"
#include "count.h"
#include "counter.h"
#include "cp0.h"
#include "cps.h"
#include "port_io.h"

/* The machine's counter. On a board with one CPU it is the CPU's own (CP0_COUNT). A second
 * CPU's begins when that CPU does, so where there can be one it is the counter of the
 * interrupt controller, which all CPUs read. Both count with interrupts on or off. */
static uint32_t cycles(void) {
    return cp0_read(CP0_COUNT);
}
static uint32_t (*counter)(void) = cycles;
static uint32_t halves;

void mips_counter_init(void) {
    if (cps_present()) counter = cps_counter;
    halves = count_first_halves(counter());
}

/* A reading and the halves it goes with must be close together: an interrupt between the
 * two is no matter, as long as it takes less than COUNT_KEEP_EVERY. */
uint64_t mips_counter(void) {
    return count_extend(&halves, counter());
}

/* No counter's rate is written down anywhere, so it is measured against the PC's timer
 * chip, whose rate is: how far a counter goes while the chip counts PIT_WINDOW ticks,
 * which is 20 ms. */
#define PIT_CHANNEL_0 0x40
#define PIT_COMMAND   0x43
#define PIT_WINDOW    23864U
#define PIT_START     65536U /* from where the chip counts down, when told 0 */
#define WINDOWS       3U

/* The chip's count, and the counter's at the same moment: taken between two readings of the
 * counter, several times, and the time it took least is the one believed. The CPU may be
 * an emulated one that the host stops for a while at any point. */
struct moment {
    uint32_t count, pit;
};
static struct moment moment_now(uint32_t (*count)(void)) {
    struct moment best = {0, 0};
    uint32_t shortest = UINT32_MAX;
    for (unsigned i = 0; i < 8; i++) {
        uint32_t before = count();
        outb(PIT_COMMAND, 0x00); /* channel 0: hold the count to be read */
        uint32_t pit = inb(PIT_CHANNEL_0);
        pit |= (uint32_t)inb(PIT_CHANNEL_0) << 8;
        uint32_t took = count() - before;
        if (took >= shortest) continue;
        shortest = took;
        best = (struct moment){before + took / 2, pit};
    }
    return best;
}

/* The rate over one window; 0 if the chip or the counter stands still. */
static uint64_t measure(uint32_t (*count)(void)) {
    struct moment begin = moment_now(count), end;
    uint32_t gone;
    do {
        end = moment_now(count);
        gone = (begin.pit - end.pit) & (PIT_START - 1);
        /* A chip that does not count would have this wait for good. */
        if (end.count - begin.count >= COUNT_HALF) return 0;
    } while (gone < PIT_WINDOW);
    return count_rate(end.count - begin.count, gone);
}

/* The chip begins again every 55 ms. A CPU held up for longer than what is left of that
 * misses a round of it, and finds the counter to have gone too far for the ticks it saw:
 * such a window makes the rate too high and never too low, so the lowest one is it. */
static uint64_t rate_of(uint32_t (*count)(void)) {
    /* Channel 0, both bytes, mode 2: count down from PIT_START and begin again. It would
     * interrupt each time, on a line nobody has let through. */
    outb(PIT_COMMAND, 0x34);
    outb(PIT_CHANNEL_0, 0);
    outb(PIT_CHANNEL_0, 0);
    uint64_t lowest = UINT64_MAX;
    for (unsigned i = 0; i < WINDOWS; i++) {
        uint64_t measured = measure(count);
        if (measured < lowest) lowest = measured;
    }
    return lowest;
}

uint64_t machine_counter_rate(void) {
    static uint64_t rate;
    if (!rate) rate = rate_of(counter);
    return rate;
}

uint64_t mips_cycle_rate(void) {
    static uint64_t rate;
    if (counter == cycles) return machine_counter_rate();
    if (!rate) rate = rate_of(cycles);
    return rate;
}
