#include "console.h"
#include "pc_devices.h"
#include "port_io.h"

/* The first serial port of a PC, and of a board with a PC's devices: a 16550 UART at I/O
 * port 0x3F8. The family's port_io.h says how an I/O port is reached. */
#define UART_DATA 0          /* with the divisor latch open: divisor low byte */
#define UART_INT_ENABLE 1    /* with the divisor latch open: divisor high byte */
#define UART_FIFO_CONTROL 2
#define UART_LINE_CONTROL 3
#define UART_LINE_STATUS 5
#define UART_TX_EMPTY 0x20

/* 38400 baud (divisor 3), 8 data bits, no parity, one stop bit, FIFOs on, no interrupts. */
void arch_console_init(void) {
    outb(PC_COM1_PORT + UART_INT_ENABLE, 0x00);
    outb(PC_COM1_PORT + UART_LINE_CONTROL, 0x80);
    outb(PC_COM1_PORT + UART_DATA, 0x03);
    outb(PC_COM1_PORT + UART_INT_ENABLE, 0x00);
    outb(PC_COM1_PORT + UART_LINE_CONTROL, 0x03);
    outb(PC_COM1_PORT + UART_FIFO_CONTROL, 0xC7);
}

void arch_console_putc(char c) {
    while ((inb(PC_COM1_PORT + UART_LINE_STATUS) & UART_TX_EMPTY) == 0) {}
    outb(PC_COM1_PORT, (uint8_t)c);
}
