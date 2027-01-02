#include "devices.h"
#include "interrupts.h"
#include "pc/i8259.h"
#include "pc/pc_devices.h"
#include "port_io.h"

/* The board's devices for tasks: the receiver of the serial port its console is. Of a PC's
 * keyboard, and of the display adapter a board can have, nothing is made here: nobody
 * types where there is nothing to read. */
bool arch_device_next(unsigned *cursor, struct exo_device *out) {
    if (*cursor > 0) return false;
    (*cursor)++;
    *out = (struct exo_device){.kind = EXO_DEVICE_SERIAL_COM1, .irq_line = PC_COM1_IRQ_LINE};
    return true;
}

/* The receiver's side of the port; the sender's is the console's (pc/com1_console.c). */
#define UART_INT_ENABLE    1
#define UART_INT_RECEIVED  0x01 /* interrupt while a received byte waits */
#define UART_MODEM_CONTROL 4
#define UART_MODEM_ON      0x0B /* ready to receive, and the port's interrupt passed on */

/* The line drops and, if a byte waits, rises again: the interrupt controller sees a line
 * rise, not that it is up, and a byte that came before this would never be told. */
void serial_line_served(void) {
    outb(PC_COM1_PORT + UART_INT_ENABLE, 0);
    outb(PC_COM1_PORT + UART_INT_ENABLE, UART_INT_RECEIVED);
}

bool arch_irq_line_open(uint32_t line) {
    if (line != PC_COM1_IRQ_LINE) return false;
    outb(PC_COM1_PORT + UART_MODEM_CONTROL, UART_MODEM_ON);
    pic_set_masked((uint8_t)line, false);
    serial_line_served();
    return true;
}

/* No device's queue is kept for a task here: the board has no virtio devices. */
void arch_devices_task_exit(exo_task_t task) {
    (void)task;
}

void device_interrupts_init(void) {
    pic_init();
    /* pic_init() lets a PC's two lines through, the timer chip's and the keyboard's, which
     * are nobody's here. The serial port's waits for its driver (arch_irq_line_open()). */
    pic_set_masked(0, true);
    pic_set_masked(1, true);
}

/* Ask a controller which of its lines has interrupted, which also tells it that the
 * interrupt is being served: a command, and then one read of the command port. */
#define PIC_FIRST   0x20
#define PIC_SECOND  0xA0
#define PIC_POLL    0x0C
#define PIC_ANSWER  0x80 /* one has; its number is in the low three bits */
#define PIC_CASCADE 2    /* the first controller's line that the second one is on */

static bool pic_poll(uint16_t port, uint32_t *line) {
    outb(port, PIC_POLL);
    uint8_t answer = inb(port);
    *line = answer & 7;
    return answer & PIC_ANSWER;
}

bool device_interrupt_take(uint32_t *line) {
    if (!pic_poll(PIC_FIRST, line)) return false;
    bool found = true;
    if (*line == PIC_CASCADE) {
        found = pic_poll(PIC_SECOND, line);
        *line += 8;
    }
    pic_send_eoi((uint8_t)*line);
    return found;
}
