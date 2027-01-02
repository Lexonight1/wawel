#ifndef _ARCH_COMMON_MACHINE_TREE_H_
#define _ARCH_COMMON_MACHINE_TREE_H_

#include <stdbool.h>
#include <stdint.h>
#include "fdt.h"

/* A machine that describes itself with a device tree. What its boot takes from the tree
 * is the same whatever CPU it has: its memory (tree_memory_map.c: arch_memory_next()), and
 * the seed and the arguments whoever started it left there (tree_chosen.c, which answers
 * boot_arguments.h). That code is here, once, for every such machine. So are its disks, which on these machines are virtio devices
 * the tree lists (tree_storage.c: arch_storage_discover()), and its devices for tasks
 * (tree_devices.c: arch_device_next()). The architecture says where the tree is, which
 * serial port it has, and what its interrupt controller makes of a line. */

/* The architecture's: the machine's device tree, or 0 if it was handed none that can be
 * read. */
const struct fdt *machine_fdt(void);

/* The architecture's: the interrupt line the device at `node` raises, as the number its
 * interrupt controller knows the line by; 0 if the node names none this kernel can use.
 * How a tree writes a line ("interrupts") is the controller's own convention. */
uint32_t machine_interrupt_line(const struct fdt *fdt, int node);

/* The architecture's: the task that drives the device on `line` has served it, and the
 * line, held back since it interrupted, may interrupt again. False if the controller has
 * no such line. */
bool machine_line_served(uint32_t line);

/* The architecture's: the kind of serial port its machines have, as the tree calls it and
 * as a task is told (enum exo_device_kind). */
struct machine_serial {
    const char *compatible;
    uint32_t kind;
};
extern const struct machine_serial machine_serial;

/* That port: where its registers are and which interrupt line it raises (0 if the tree
 * names none). False if the tree has no such port whose registers start a page among the
 * device addresses the kernel maps. */
bool machine_serial_port(uint64_t *registers, uint32_t *line);

/* The virtio transport at device-tree node `node`, a child of `parent`: where its
 * registers are and which interrupt line it raises (0 if the tree names none). False if
 * the registers are not among the device addresses the kernel maps. They need not start
 * a page: a caller that hands them to a task as a page asks that itself. */
bool machine_virtio_transport(const struct fdt *fdt, int parent, int node, uint64_t *registers,
                              uint32_t *line);

/* Interrupt line `line` has interrupted. True if it is the boot disk's: the disk has
 * then been served, and the architecture may let the line interrupt again. */
bool machine_disk_interrupt(uint32_t line);

/* One past the highest address of RAM the device tree describes; 0 if it describes none
 * that arch_memory_next() can read. */
uint64_t machine_ram_end(void);

#endif /* !_ARCH_COMMON_MACHINE_TREE_H_ */
