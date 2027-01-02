#include "uart_driver.h"
#include "serial_input.h"

/* The receiver of a 16550 UART, for the console's input (serial_input.h): registers a
 * byte wide. */
enum {
    UART_RECEIVE = 0,     /* read: the oldest byte received */
    UART_INT_ENABLE = 1,
    UART_LINE_STATUS = 5,
};
#define UART_INT_RECEIVED 0x01 /* interrupt while a received byte waits */
#define UART_DATA_READY   0x01 /* line status: a received byte waits */

static void uart_listen(const struct serial_port *port, bool on) {
    volatile uint8_t *registers = port->registers;
    registers[UART_INT_ENABLE] = on ? UART_INT_RECEIVED : 0;
}

static bool uart_take(const struct serial_port *port, uint8_t *byte) {
    volatile uint8_t *registers = port->registers;
    if (!(registers[UART_LINE_STATUS] & UART_DATA_READY)) return false;
    *byte = registers[UART_RECEIVE];
    return true;
}

void uart_driver_task(void) {
    static const struct serial_receiver uart = {
        uart_listen, uart_take, true, "[uart driver] ERROR: Handed a capability it cannot identify!\n",
    };
    serial_input_run(&uart);
}
