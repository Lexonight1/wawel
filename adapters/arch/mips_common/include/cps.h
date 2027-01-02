#ifndef _ARCH_MIPS_COMMON_CPS_H_
#define _ARCH_MIPS_COMMON_CPS_H_

#include <stdbool.h>
#include <stdint.h>

/* What a board with more than one CPU has around them (MIPS calls it the Coherent
 * Processing System): a manager that says how many there are and where each begins, a
 * power controller that has them run, and an interrupt controller that every device's
 * interrupt goes through and by which one CPU interrupts another. A board with one CPU has
 * none of the three. */

/* Look for them and, if they are there, put the two controllers at the addresses malta.h
 * names and have the devices' interrupts sent to the boot CPU. */
void cps_init(void);
bool cps_present(void);

/* The interrupt controller's counter, which is the same one for every CPU. */
uint32_t cps_counter(void);

/* How many CPUs the board has: 1 if it has no such manager. */
uint32_t cps_cpu_count(void);

/* Have CPU `number` run, from `entry`: an address in the uncached view of RAM whose low
 * twelve bits are zero. */
void cps_start_cpu(uint32_t number, uintptr_t entry);

/* Let CPU `number` be interrupted by others; interrupt it; and, on that CPU, take the
 * interrupt away. */
void cps_accept_calls(uint32_t number);
void cps_call(uint32_t number);
void cps_call_taken(uint32_t number);

#endif /* !_ARCH_MIPS_COMMON_CPS_H_ */
