#include "com1_driver.h"
#include "pc/pc_devices.h"
#include "serial_input.h"

/* The receiver of a PC's first serial port, for the console's input (serial_input.h). Its
 * registers are I/O ports, in one page with the disk's, so the task is not given them: the
 * kernel reads the two that matter here for the holder of the port's interrupt line. */
#define UART_RECEIVE     0    /* the oldest byte received */
#define UART_LINE_STATUS 5
#define UART_DATA_READY  0x01 /* a received byte waits */

static bool com1_take(const struct serial_port *port, uint8_t *byte) {
    int64_t status = sys_port_in8(port->line, PC_COM1_PORT + UART_LINE_STATUS);
    if (status < 0) sys_exit(1); /* the line is not this task's any more */
    if (!(status & UART_DATA_READY)) return false;
    *byte = (uint8_t)sys_port_in8(port->line, PC_COM1_PORT + UART_RECEIVE);
    return true;
}

void com1_driver_task(void) {
    static const struct serial_receiver com1 = {
        0, com1_take, false, "[com1 driver] ERROR: Handed a capability it cannot identify!\n",
    };
    serial_input_run(&com1);
}
