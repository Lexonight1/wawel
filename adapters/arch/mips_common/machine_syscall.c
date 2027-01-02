#include "machine_syscall.h"
#include "inbound/syscall.h"
#include "interrupts.h"
#include "pc/pc_devices.h"
#include "port_io.h"

/* The board's own syscalls, both for the holder of the serial port's interrupt line: one
 * reads the two ports that are its receiver, and one says that the receiver has been
 * emptied and the line may interrupt again. */
#define UART_RECEIVE     0
#define UART_LINE_STATUS 5

static uint64_t serial_port_read(uint64_t port) {
    bool receiver = port == PC_COM1_PORT + UART_RECEIVE || port == PC_COM1_PORT + UART_LINE_STATUS;
    return receiver ? inb((uint16_t)port) : (uint64_t)-1;
}

bool arch_dispatch_machine_syscall(exo_task_t caller, uint64_t number, struct trapframe *tf) {
    if (number != SYS_PORT_IN8 && number != SYS_IRQ_DONE) return false;
    const struct exo_cap *cap = exo_cap_lookup(caller, (cap_id_t)arch_syscall_arg(tf, 0), CAP_RIGHT_READ);
    uint64_t result = (uint64_t)-1;
    if (cap && cap->type == CAP_IRQ && cap->resource == PC_COM1_IRQ_LINE) {
        if (number == SYS_PORT_IN8) result = serial_port_read(arch_syscall_arg(tf, 1));
        else {
            serial_line_served();
            result = 0;
        }
    }
    arch_syscall_return(tf, result);
    return true;
}
