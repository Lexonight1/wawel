#ifndef _ARCH_MIPS_COMMON_INTERRUPTS_H_
#define _ARCH_MIPS_COMMON_INTERRUPTS_H_

#include <stdbool.h>
#include <stdint.h>

/* The board's devices interrupt through a PC's pair of controllers (pc/i8259.h), whose one
 * output is an input of the boot CPU, INTERRUPT_DEVICE. */

/* Set the controllers up with every line held back. */
void device_interrupts_init(void);

/* The line that has interrupted, which may then interrupt again. False if none has. */
bool device_interrupt_take(uint32_t *line);

/* The serial port's driver has emptied the receiver: a byte that has come since, or comes
 * from now on, interrupts again. */
void serial_line_served(void);

#endif /* !_ARCH_MIPS_COMMON_INTERRUPTS_H_ */
