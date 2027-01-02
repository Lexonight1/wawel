#include "devices.h"
#include "pc/pc_devices.h"

/* A PC's devices for tasks are where they have always been: the PS/2 keyboard on
 * interrupt line 1 and the VGA adapter's text cells. A build with -DEXO_NO_DISPLAY_TEST
 * lists no display, which is how a machine without one looks to Ring 3
 * (tests/fs_router_qemu.py --no-display). */
bool arch_device_next(unsigned *cursor, struct exo_device *out) {
    static const struct exo_device devices[] = {
        {EXO_DEVICE_PS2_KEYBOARD, PC_KBD_IRQ_LINE, 0},
#ifndef EXO_NO_DISPLAY_TEST
        {EXO_DEVICE_VGA_TEXT, 0, PC_VGA_TEXT_BUFFER},
#endif
    };
    if (*cursor >= sizeof(devices) / sizeof(devices[0])) return false;
    *out = devices[(*cursor)++];
    return true;
}

/* The keyboard's line is the one the trap handler passes on to a task, and the PIC has
 * let it through since boot. */
bool arch_irq_line_open(uint32_t line) {
    return line == PC_KBD_IRQ_LINE;
}

/* A PC has no device whose queue the kernel keeps for a task. */
void arch_devices_task_exit(exo_task_t task) {
    (void)task;
}
