#ifndef _ADAPTERS_USER_DRIVERS_SERIAL_INPUT_H_
#define _ADAPTERS_USER_DRIVERS_SERIAL_INPUT_H_

#include <stdbool.h>
#include <stdint.h>
#include "console_ring.h"
#include "user/sdk/exo_user.h"
#include "exo_config.h"

/* The console's input on a machine whose console is a serial port. A driver task fills
 * the console input ring from the port's receiver, as the PS/2 keyboard driver does on a
 * PC: it sleeps until the port's interrupt line fires, takes every byte the port holds,
 * and rings the shell's doorbell. The kernel writes its own output to the same port and
 * never reads it.
 *
 * The task is handed its capabilities one by one and tells them apart by type: the port's
 * interrupt line, the producer's end of the ring, and the page of the port's registers,
 * unless those are where no task can have them and the kernel reads the receiver for the
 * holder of the line. What differs from one kind of port to another is how its receiver is
 * asked two things, which its driver says here (uart_driver.c for a 16550, pl011_driver.c
 * for a PL011, com1_driver.c for a 16550 among a PC's ports). */
struct serial_port {
    volatile void *registers; /* 0 if the task has none */
    cap_id_t line;
};
struct serial_receiver {
    /* Have the receiver raise the line while a byte waits, or never. 0 if the kernel does
     * the first when the line is bound. */
    void (*listen)(const struct serial_port *port, bool on);
    /* The oldest byte received, if one waits. Once none does, the line has dropped. */
    bool (*take)(const struct serial_port *port, uint8_t *byte);
    bool has_registers; /* the task is handed the page of them */
    /* What the task says, in one line, if it is handed something else. */
    const char *unidentified;
};

#define SERIAL_VADDR USER_SCRATCH_VADDR /* where the task maps the registers */

/* What a terminal sends, as the shell expects it: Enter arrives as a carriage return
 * and Backspace as DEL. 0 for a byte from 0x80 up, which is not put into the ring: there
 * such a byte is a key of the console's (console_ring.h), and a serial port has no keys,
 * so nothing a terminal sends switches consoles. */
static inline char serial_from_terminal(uint8_t byte) {
    if (byte == '\r') return '\n';
    if (byte == 0x7F) return '\b';
    return byte < 0x80 ? (char)byte : 0;
}

static inline __attribute__((noreturn)) void serial_input_run(const struct serial_receiver *receiver) {
    cap_id_t irq_cap = EXO_INVALID_CAP, ring_cap = EXO_INVALID_CAP, port_cap = EXO_INVALID_CAP;
    /* A doorbell of the task that started this one, which it never rings: holding it is
     * how that task learns that this one has ended (driver_supervise.h). */
    cap_id_t watch = EXO_INVALID_CAP;
    uint64_t port_phys = 0;
    while (irq_cap == EXO_INVALID_CAP || ring_cap == EXO_INVALID_CAP || watch == EXO_INVALID_CAP ||
           (receiver->has_registers && port_cap == EXO_INVALID_CAP)) {
        struct exo_cap_info own[8];
        cap_id_t cap;
        while ((cap = sys_cap_recv()) == EXO_INVALID_CAP) sys_yield();
        const struct exo_cap_info *info = exo_own_cap(cap, own, sizeof(own) / sizeof(own[0]));
        switch (info ? (enum cap_type)info->type : CAP_NONE) {
        case CAP_IRQ:   irq_cap = cap; break;
        case CAP_FRAME: ring_cap = cap; break;
        case CAP_DOORBELL: watch = cap; break;
        case CAP_MMIO:
            port_cap = cap;
            port_phys = info->resource; /* where the registers are: not always a page's start */
            break;
        default:
            sys_print(receiver->unidentified);
            sys_exit(1);
        }
    }
    if (sys_cap_bind(ring_cap, USER_CONSOLE_RING_VADDR, CAP_RIGHT_READ | CAP_RIGHT_WRITE) != 0) sys_exit(1);
    if (receiver->has_registers &&
        sys_cap_bind(port_cap, SERIAL_VADDR, CAP_RIGHT_READ | CAP_RIGHT_WRITE) != 0) sys_exit(1);
    struct console_ring *ring = (struct console_ring *)USER_CONSOLE_RING_VADDR;
    struct serial_port port;
    port.registers = receiver->has_registers ? exo_registers_at(SERIAL_VADDR, port_phys) : 0;
    port.line = irq_cap;

    /* Sleep until the line fires or the consumer sends something: no polling. */
    cap_id_t irq_bell = sys_mailbox_create_doorbell();
    if (irq_bell == EXO_INVALID_CAP || sys_irq_bind(irq_cap, irq_bell) != 0) sys_exit(1);
    cap_id_t consumer_bell = EXO_INVALID_CAP;
    console_ring_announce_producer(ring, (exo_task_t)sys_getpid());
    if (receiver->listen) receiver->listen(&port, true);
    /* The line may be held back from before this task was started, if a driver before it
     * ended between an interrupt and saying it had served it. A byte the port holds
     * raises it again at once. */
    if (sys_irq_done(irq_cap) != 0) sys_exit(1);

    for (;;) {
        /* Clear the wake-up reasons first, then look at every source, then sleep: a
         * reason that arrives in between makes the wait return at once. */
        sys_mailbox_take_doorbells();
        for (cap_id_t sent; (sent = sys_cap_recv()) != EXO_INVALID_CAP;) {
            if (sent == console_ring_bell(ring)) {
                /* What was put in the ring before the doorbell came was put there
                 * unannounced: ring once now, or it waits for the next key. */
                consumer_bell = sent;
                sys_mailbox_ring(consumer_bell);
            } else {
                sys_cap_revoke(sent);
            }
        }
        if (console_ring_is_shut_down(ring)) {
            if (receiver->listen) receiver->listen(&port, false);
            sys_cap_revoke(watch); /* an end in order: nobody is to start this task again */
            sys_cap_revoke(ring_cap);
            if (receiver->has_registers) sys_cap_revoke(port_cap);
            sys_cap_revoke(irq_cap);
            sys_exit(0);
        }

        int64_t pending = sys_irq_wait(irq_cap);
        if (pending < 0) sys_exit(1); /* the capability was revoked */
        if (pending == 0) {
            if (sys_mailbox_wait(true) != 0) sys_exit(1);
            continue;
        }

        bool added = false;
        for (uint8_t byte; receiver->take(&port, &byte);) {
            char ch = serial_from_terminal(byte);
            if (ch && console_ring_put(ring, ch)) added = true;
        }
        /* The port holds nothing more, so its line has dropped: let it interrupt again.
         * A byte that arrived since the last look raises it at once. */
        if (sys_irq_done(irq_cap) != 0) sys_exit(1);
        if (added && consumer_bell != EXO_INVALID_CAP) sys_mailbox_ring(consumer_bell);
    }
}

#endif /* !_ADAPTERS_USER_DRIVERS_SERIAL_INPUT_H_ */
