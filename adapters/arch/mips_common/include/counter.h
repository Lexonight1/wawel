#ifndef _ARCH_MIPS_COMMON_COUNTER_H_
#define _ARCH_MIPS_COMMON_COUNTER_H_

#include <stdint.h>

/* Choose what the kernel's clock counts by: once cps_init() has looked at what the board
 * has, and before the clock is first read for the time. */
void mips_counter_init(void);

/* How many cycles CP0_COUNT counts in a second, which is what a CPU's timer goes by. */
uint64_t mips_cycle_rate(void);

#endif /* !_ARCH_MIPS_COMMON_COUNTER_H_ */
