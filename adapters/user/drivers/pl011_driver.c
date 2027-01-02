#include "pl011_driver.h"
#include "serial_input.h"

/* The receiver of a PL011 UART, for the console's input (serial_input.h): registers 32
 * bits wide (the PrimeCell UART (PL011) Technical Reference Manual, "Summary of
 * registers"). The kernel writes its console to the same port and has enabled it. */
enum {
    PL011_DATA = 0x00 / 4,           /* read: the oldest byte received, with its error bits */
    PL011_FLAGS = 0x18 / 4,
    PL011_CONTROL = 0x30 / 4,
    PL011_INT_MASK = 0x38 / 4,       /* which of its interrupts raise the line */
};
#define PL011_FLAG_RX_EMPTY     (1U << 4)
#define PL011_CONTROL_RECEIVE   (1U << 9)
/* A byte has been received; and, where the port queues them, bytes have waited in the
 * queue a while without filling it. */
#define PL011_INT_RECEIVED      ((1U << 4) | (1U << 6))

static void pl011_listen(const struct serial_port *port, bool on) {
    volatile uint32_t *registers = port->registers;
    if (on && !(registers[PL011_CONTROL] & PL011_CONTROL_RECEIVE)) registers[PL011_CONTROL] |= PL011_CONTROL_RECEIVE;
    registers[PL011_INT_MASK] = on ? PL011_INT_RECEIVED : 0;
}

static bool pl011_take(const struct serial_port *port, uint8_t *byte) {
    volatile uint32_t *registers = port->registers;
    if (registers[PL011_FLAGS] & PL011_FLAG_RX_EMPTY) return false;
    *byte = (uint8_t)registers[PL011_DATA];
    return true;
}

void pl011_driver_task(void) {
    static const struct serial_receiver pl011 = {
        pl011_listen, pl011_take, true, "[pl011 driver] ERROR: Handed a capability it cannot identify!\n",
    };
    serial_input_run(&pl011);
}
