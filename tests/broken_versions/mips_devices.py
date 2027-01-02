"""Broken versions of the MIPS board's interrupt controllers and its serial port's receiver,
the kernel's side.

Run it: python3 tests/broken_versions.py tests/broken_versions/mips_devices.py"""
TARGET = "test-mips-devices"
DEVICES = 'adapters/arch/mips_common/devices.c'
CALLS = 'adapters/arch/mips_common/machine_syscall.c'
BROKEN = [
    (DEVICES, 'the list of devices has no end', '    if (*cursor > 0) return false;\n', ''),
    (DEVICES, 'the port is listed with the keyboard\'s line', '.irq_line = PC_COM1_IRQ_LINE}', '.irq_line = PC_KBD_IRQ_LINE}'),
    (DEVICES, 'the line does not drop when it is served', '    outb(PC_COM1_PORT + UART_INT_ENABLE, 0);\n', ''),
    (DEVICES, 'the receiver does not interrupt', 'outb(PC_COM1_PORT + UART_INT_ENABLE, UART_INT_RECEIVED);', 'outb(PC_COM1_PORT + UART_INT_ENABLE, 0);'),
    (DEVICES, 'any line is opened', '    if (line != PC_COM1_IRQ_LINE) return false;\n', ''),
    (DEVICES, 'the port keeps its interrupt to itself', '    outb(PC_COM1_PORT + UART_MODEM_CONTROL, UART_MODEM_ON);\n', ''),
    (DEVICES, 'the line stays held back at the controller', '    pic_set_masked((uint8_t)line, false);\n', ''),
    (DEVICES, 'a byte from before the line was opened is not told', '    serial_line_served();\n    return true;', '    return true;'),
    (DEVICES, 'the timer chip interrupts', '    pic_set_masked(0, true);\n', ''),
    (DEVICES, 'the keyboard interrupts', '    pic_set_masked(1, true);\n', ''),
    (DEVICES, 'the controllers are not set up', '    pic_init();\n', ''),
    (DEVICES, 'an interrupt that is none is taken for line 0', 'return answer & PIC_ANSWER;', 'return true;'),
    (DEVICES, 'the second controller is never asked', '    if (*line == PIC_CASCADE) {', '    if (*line == PIC_CASCADE && !line) {'),
    (DEVICES, 'a line of the second controller is taken for one of the first', '        *line += 8;\n', ''),
    (DEVICES, 'the controllers are not told that the interrupt is served', '    pic_send_eoi((uint8_t)*line);\n', ''),
    (DEVICES, 'nor when it was thought better of', '    pic_send_eoi((uint8_t)*line);\n', '    if (found) pic_send_eoi((uint8_t)*line);\n'),
    (CALLS, 'every port may be read', 'return receiver ? inb((uint16_t)port) : (uint64_t)-1;', '(void)receiver;\n    return inb((uint16_t)port);'),
    (CALLS, 'a port beyond the last is taken for the one that shares its low bits',
     'static uint64_t serial_port_read(uint64_t port) {', 'static uint64_t serial_port_read(uint16_t port) {'),
    (CALLS, 'the receiver may not be read', 'port == PC_COM1_PORT + UART_RECEIVE || ', ''),
    (CALLS, 'the status may not be read', ' || port == PC_COM1_PORT + UART_LINE_STATUS', ''),
    (CALLS, 'the holder of any line may read the port', ' && cap->resource == PC_COM1_IRQ_LINE', ''),
    (CALLS, 'a frame passes for a line', ' && cap->type == CAP_IRQ', ''),
    (CALLS, 'serving the line does nothing', '            serial_line_served();\n', ''),
    (CALLS, 'serving the line is refused', '            result = 0;\n', ''),
    (CALLS, 'every call is taken for the board\'s own', '    if (number != SYS_PORT_IN8 && number != SYS_IRQ_DONE) return false;\n', ''),
]
