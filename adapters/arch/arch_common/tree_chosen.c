#include "boot_arguments.h"
#include "machine_tree.h"

/* A property of the device tree's /chosen, where whoever started the kernel left what it
 * was to be told. */
static const uint8_t *chosen(const char *name, uint32_t *len) {
    const struct fdt *fdt = machine_fdt();
    return fdt ? fdt_property(fdt, fdt_node(fdt, "/chosen"), name, len) : 0;
}

const char *machine_boot_arguments(uint32_t *len) {
    return (const char *)chosen("bootargs", len);
}

/* 32 bytes from QEMU. The tree is the kernel's own copy of RAM by now, and only the code
 * that hands the seed out writes to it. */
uint8_t *machine_random_seed(uint32_t *len) {
    return (uint8_t *)(uintptr_t)chosen("rng-seed", len);
}
