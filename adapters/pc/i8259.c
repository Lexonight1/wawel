#include "pc/i8259.h"
#include "port_io.h"

#define PIC1_CMD  0x20
#define PIC1_DATA 0x21
#define PIC2_CMD  0xA0
#define PIC2_DATA 0xA1
#define PIC_EOI   0x20

static inline void io_wait(void) {
    outb(0x80, 0);
}

void pic_init(void) {
    outb(PIC1_CMD, 0x11); io_wait();
    outb(PIC2_CMD, 0x11); io_wait();

    outb(PIC1_DATA, IRQ_BASE_VECTOR);     io_wait();
    outb(PIC2_DATA, IRQ_BASE_VECTOR + 8); io_wait();

    outb(PIC1_DATA, 0x04); io_wait();
    outb(PIC2_DATA, 0x02); io_wait();

    outb(PIC1_DATA, 0x01); io_wait();
    outb(PIC2_DATA, 0x01); io_wait();

    /* Drain any leftover PS/2 controller output byte so IRQ 1 edge triggers cleanly */
    while (inb(0x64) & 0x01) {
        (void)inb(0x60);
    }

    /* Unmask IRQ0 (timer) and IRQ1 (PS/2 keyboard): 0xFC = 1111 1100b */
    outb(PIC1_DATA, 0xFC);
    outb(PIC2_DATA, 0xFF);
}

void pic_set_masked(uint8_t irq, bool masked) {
    uint16_t port = irq < 8 ? PIC1_DATA : PIC2_DATA;
    uint8_t bit = (uint8_t)(1U << (irq & 7));
    uint8_t mask = inb(port);
    outb(port, masked ? (uint8_t)(mask | bit) : (uint8_t)(mask & ~bit));
}

void pic_send_eoi(uint8_t irq) {
    if (irq >= 8) {
        outb(PIC2_CMD, PIC_EOI);
    }
    outb(PIC1_CMD, PIC_EOI);
}
