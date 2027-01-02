#ifndef _ADAPTERS_USER_DRIVERS_COM1_DRIVER_H_
#define _ADAPTERS_USER_DRIVERS_COM1_DRIVER_H_

/* The console's input on a board whose console is a PC's first serial port: entry of the
 * built-in user-mode driver for its receiver. */
void com1_driver_task(void);

#endif /* !_ADAPTERS_USER_DRIVERS_COM1_DRIVER_H_ */
