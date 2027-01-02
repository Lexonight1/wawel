#include "timer.h"
#include "pc/i8259.h"
#include "port_io.h"
#include "clock.h"

#define PIT_CH0_DATA 0x40
#define PIT_CMD      0x43
#define PIT_BASE_HZ  1193182U

void pit_init(uint32_t hz) {
    if (hz == 0) hz = 100;
    uint32_t divisor = PIT_BASE_HZ / hz;
    if (divisor > 0xFFFF) divisor = 0xFFFF;

    /* Channel 0, lobyte/hibyte, mode 3 (square wave), binary */
    outb(PIT_CMD, 0x36);
    outb(PIT_CH0_DATA, (uint8_t)(divisor & 0xFF));
    outb(PIT_CH0_DATA, (uint8_t)((divisor >> 8) & 0xFF));
}

/* The PIT keeps counting; only its interrupt line is masked, so the tick comes back
 * within one period of being resumed. */
static bool tick_enabled = true;

void arch_tick_set(bool enabled) {
    if (enabled == tick_enabled) return;
    tick_enabled = enabled;
    pic_set_masked(0, !enabled);
}
