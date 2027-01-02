#ifndef _ARCH_COMMON_BOOT_ARGUMENTS_H_
#define _ARCH_COMMON_BOOT_ARGUMENTS_H_

#include <stdbool.h>
#include <stdint.h>

/* What a machine whose firmware loads the kernel hands it besides the hardware: a line of
 * arguments and a random seed. What the kernel makes of the two is the same on every such
 * machine (named_boot_volume.c, seed_entropy.c); where they lie is the machine's to say:
 * in its device tree (tree_chosen.c), or in tables of the firmware's own. */

/* The machine's: the kernel's arguments, `len` bytes that end there or at a zero byte
 * before. 0 if it was given none. */
const char *machine_boot_arguments(uint32_t *len);

/* The machine's: the seed its firmware left, `len` bytes nobody else reads. 0 if it left
 * none. arch_entropy_hardware() clears each byte as it hands it out. */
uint8_t *machine_random_seed(uint32_t *len);

/* The identity of the volume to boot from: boot_vol=<32 hex digits> among the arguments.
 * False if absent, malformed, or all zero. */
bool machine_boot_volume_id(uint8_t id[16]);

/* The value of a hexadecimal digit, or -1: both the volume's identity and, on some
 * machines, the seed come as text. */
static inline int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

#endif /* !_ARCH_COMMON_BOOT_ARGUMENTS_H_ */
