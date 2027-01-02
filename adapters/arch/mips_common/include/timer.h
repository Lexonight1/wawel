#ifndef _ARCH_MIPS_COMMON_TIMER_H_
#define _ARCH_MIPS_COMMON_TIMER_H_

#include <stdbool.h>
#include <stdint.h>

/* A CPU is ready to run: have its timer interrupt it often enough to keep the clock
 * (counter.c), and not yet more often than that. */
void mips_timer_start(void);

/* This CPU's timer has interrupted. True if that is the tick; false if it was only to
 * keep the clock, which has then been done. Called without the kernel lock. */
bool mips_timer_interrupt(void);

#endif /* !_ARCH_MIPS_COMMON_TIMER_H_ */
