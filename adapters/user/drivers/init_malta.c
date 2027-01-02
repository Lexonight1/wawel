#include "init_task.h"
#include "com1_driver.h"

/* The part of init for the MIPS Malta board: its console is a PC's first serial port. */
bool init_machine_driver(const struct exo_device *device, struct init_driver *driver) {
    if (device->kind != EXO_DEVICE_SERIAL_COM1) return false;
    init_driver_set(driver, com1_driver_task, "com1_driver", false, false, false);
    return true;
}
