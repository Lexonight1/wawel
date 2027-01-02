/* Host test of the MIPS board's interrupt controllers and its serial port's receiver, the
 * kernel's side: i8259.c, devices.c and machine_syscall.c as they are, on a model of the
 * two controllers and the port. A driver as com1_driver.c is one runs against them a step
 * at a time, with bytes arriving between any two steps: none may be left waiting with
 * nobody told. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The ports, in place of port_io.h. */
#define _ARCH_MIPS_COMMON_PORT_IO_H_
#include <stdint.h>
static uint8_t inb(uint16_t port);
static void outb(uint16_t port, uint8_t value);

#include "test_frame_arch.h"
#include "../adapters/pc/i8259.c"
#include "../adapters/arch/mips_common/devices.c"
#include "../adapters/arch/mips_common/machine_syscall.c"

/* One 8259A: a line that rises is remembered until the processor asks which it was. */
struct pic {
    uint8_t levels, requested, in_service, mask;
    unsigned setting_up; /* words of its initialization still to come */
    bool polled;
};
static struct pic pics[2];

static int pic_first(const struct pic *pic) {
    for (int line = 0; line < 8; line++) {
        if (pic->in_service >> line & 1) return -1; /* that one, and all behind it, wait */
        if ((pic->requested & ~pic->mask) >> line & 1) return line;
    }
    return -1;
}

static void pic_level(unsigned which, unsigned line, bool up) {
    struct pic *pic = &pics[which];
    uint8_t bit = (uint8_t)(1U << line);
    if (up && !(pic->levels & bit)) pic->requested |= bit;
    if (!up) pic->requested &= (uint8_t)~bit;
    pic->levels = up ? pic->levels | bit : pic->levels & (uint8_t)~bit;
    if (which == 1) pic_level(0, 2, pic_first(&pics[1]) >= 0);
}

static uint8_t pic_read(unsigned which, bool data) {
    struct pic *pic = &pics[which];
    if (data) return pic->mask;
    assert(pic->polled);
    pic->polled = false;
    int line = pic_first(pic);
    if (line < 0) return 0;
    pic->in_service |= (uint8_t)(1U << line);
    pic->requested &= (uint8_t)~(1U << line);
    if (which == 1) pic_level(0, 2, pic_first(pic) >= 0);
    return (uint8_t)(0x80 | line);
}

static void pic_write(unsigned which, bool data, uint8_t value) {
    struct pic *pic = &pics[which];
    if (!data && value & 0x10) {
        *pic = (struct pic){.levels = pic->levels, .setting_up = 3};
    } else if (data && pic->setting_up) {
        pic->setting_up--;
    } else if (data) {
        pic->mask = value;
    } else if (value == 0x0C) {
        pic->polled = true;
    } else {
        assert(value == 0x20); /* the highest one in service is done */
        pic->in_service &= (uint8_t)(pic->in_service - 1);
    }
    if (which == 1) pic_level(0, 2, pic_first(pic) >= 0);
}

/* The port: a queue of received bytes, and a line that is up while it holds any, if that
 * is asked for and the line is let out. */
static uint8_t queue[16];
static unsigned queued, int_enable, modem;
static bool other_port_read;

static void uart_line(void) {
    pic_level(0, 4, queued && (int_enable & 1) && (modem & 8));
}

static uint8_t inb(uint16_t port) {
    if (port == 0x20 || port == 0x21) return pic_read(0, port & 1);
    if (port == 0xA0 || port == 0xA1) return pic_read(1, port & 1);
    if (port == 0x3FD) return queued ? 0x61 : 0x60;
    if (port == 0x3F8) {
        uint8_t byte = queued ? queue[0] : 0;
        if (queued) memmove(queue, queue + 1, --queued);
        uart_line();
        return byte;
    }
    other_port_read = true;
    return 0;
}

static void outb(uint16_t port, uint8_t value) {
    if (port == 0x20 || port == 0x21) pic_write(0, port & 1, value);
    else if (port == 0xA0 || port == 0xA1) pic_write(1, port & 1, value);
    else if (port == 0x3F9) int_enable = value;
    else if (port == 0x3FC) modem = value;
    else assert(port == 0x80); /* the pause between two words */
    uart_line();
}

/* The capability table: one task holds the port's line. */
enum { DRIVER = 5, LINE = 77, OTHER_LINE = 78, A_FRAME = 79, UNREADABLE = 80 };
const struct exo_cap *exo_cap_lookup(exo_task_t owner, cap_id_t id, uint16_t rights) {
    static struct exo_cap cap;
    if (owner != DRIVER || id < LINE || id > UNREADABLE || !(rights & CAP_RIGHT_READ)) return 0;
    if (id == UNREADABLE) return 0;
    cap = (struct exo_cap){.type = id == A_FRAME ? CAP_FRAME : CAP_IRQ, .resource = id == OTHER_LINE ? 1 : 4};
    return &cap;
}

static uint64_t call(exo_task_t task, uint64_t number, uint64_t arg0, uint64_t arg1) {
    struct trapframe frame = test_syscall_frame(number, arg0, arg1, 0, 0);
    assert(arch_dispatch_machine_syscall(task, number, &frame));
    return test_syscall_result(&frame);
}

static void start(void) {
    memset(pics, 0, sizeof(pics));
    queued = int_enable = modem = 0;
    device_interrupts_init();
    assert(pics[0].mask == 0xFF && pics[1].mask == 0xFF && !pics[0].setting_up && !pics[1].setting_up);
}

static void arrive(uint8_t byte) {
    if (queued < sizeof(queue)) queue[queued++] = byte;
    uart_line();
}

static void test_lines(void) {
    uint32_t line = 99;
    start();
    other_port_read = false;
    assert(!device_interrupt_take(&line));
    for (uint32_t i = 0; i < 64; i++)
        if (i != 4) assert(!arch_irq_line_open(i));
    assert(pics[0].mask == 0xFF && pics[1].mask == 0xFF);
    arrive('x'); /* before anybody listens */
    assert(!device_interrupt_take(&line));
    assert(arch_irq_line_open(4) && pics[0].mask == 0xEF);
    assert(device_interrupt_take(&line) && line == 4 && !pics[0].in_service);
    assert(!device_interrupt_take(&line)); /* once, though the line is still up */
    /* A line of the second controller comes through the first's third. */
    pic_set_masked(2, false);
    pic_set_masked(14, false);
    pic_level(1, 6, true);
    assert(device_interrupt_take(&line) && line == 14 && !pics[1].in_service);
    /* Thought better of: the first says there is one, the second that there is none. */
    pic_level(1, 6, false);
    pic_level(0, 2, false);
    pic_level(0, 2, true);
    assert(!device_interrupt_take(&line) && !pics[0].in_service && !pics[1].in_service);

    unsigned cursor = 0;
    struct exo_device device;
    assert(arch_device_next(&cursor, &device) && device.kind == EXO_DEVICE_SERIAL_COM1 && device.irq_line == 4 &&
           device.registers == 0);
    assert(!arch_device_next(&cursor, &device) && !arch_device_next(&cursor, &device));
}

static void test_calls(void) {
    struct trapframe frame = test_syscall_frame(SYS_GETPID, 0, 0, 0, 0);
    const uint64_t refused = ~0ULL;
    start();
    assert(arch_irq_line_open(4));
    other_port_read = false;
    arrive('a');
    assert(call(DRIVER, SYS_PORT_IN8, LINE, 0x3FD) == 0x61 && call(DRIVER, SYS_PORT_IN8, LINE, 0x3F8) == 'a');
    assert(call(DRIVER, SYS_PORT_IN8, LINE, 0x3FD) == 0x60 && call(DRIVER, SYS_IRQ_DONE, LINE, 0) == 0);
    arrive('b');
    for (uint64_t port = 0; port < 0x10000; port++)
        if (port != 0x3F8 && port != 0x3FD) assert(call(DRIVER, SYS_PORT_IN8, LINE, port) == refused);
    assert(call(DRIVER, SYS_PORT_IN8, LINE, 0x103F8) == refused && !other_port_read);
    const cap_id_t not_it[] = {0, OTHER_LINE, A_FRAME, UNREADABLE, LINE + 0x10000};
    for (unsigned i = 0; i < 5; i++)
        assert(call(DRIVER, SYS_PORT_IN8, not_it[i], 0x3F8) == refused && call(DRIVER, SYS_IRQ_DONE, not_it[i], 0) == refused);
    assert(call(DRIVER + 1, SYS_PORT_IN8, LINE, 0x3F8) == refused && call(DRIVER + 1, SYS_IRQ_DONE, LINE, 0) == refused);
    assert(queued == 1);
    assert(!arch_dispatch_machine_syscall(DRIVER, SYS_GETPID, &frame));
}

/* The driver's loop (serial_input.h), one step at a time. */
static void test_no_byte_is_left(void) {
    srand(1);
    for (unsigned round = 0; round < 20000; round++) {
        uint8_t sent = 0, got = 0;
        uint32_t line;
        bool told = false, awake = true; /* it says the line is served once, at its start */
        enum { LOOK, TAKE, DONE } at = DONE;
        start();
        if (rand() % 2) arrive(sent++); /* a driver before this one left it */
        assert(arch_irq_line_open(4));
        if (rand() % 2 && device_interrupt_take(&line) && rand() % 2) told = true;
        for (unsigned step = 0; step < 60 || awake || told || pic_first(&pics[0]) >= 0; step++) {
            assert(step < 400);
            unsigned what = (unsigned)rand() % 3;
            if (what == 0 && step < 60 && queued < sizeof(queue)) arrive(sent++);
            if (what == 1 && device_interrupt_take(&line)) told = true;
            if (what != 2) continue;
            if (!awake) {
                if (!told) continue;
                told = false;
                awake = true;
                at = LOOK;
            }
            switch (at) {
            case LOOK: at = call(DRIVER, SYS_PORT_IN8, LINE, 0x3FD) & 1 ? TAKE : DONE; break;
            case TAKE: assert(call(DRIVER, SYS_PORT_IN8, LINE, 0x3F8) == got); got++; at = LOOK; break;
            case DONE: assert(call(DRIVER, SYS_IRQ_DONE, LINE, 0) == 0); awake = false; break;
            }
        }
        assert(queued == 0 && got == sent);
    }
}

int main(void) {
    test_lines();
    test_calls();
    test_no_byte_is_left();
    printf("MIPS devices test passed\n");
    return 0;
}
