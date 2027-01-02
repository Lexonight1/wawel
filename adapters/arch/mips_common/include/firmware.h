#ifndef _ARCH_MIPS_COMMON_FIRMWARE_H_
#define _ARCH_MIPS_COMMON_FIRMWARE_H_

#include <stdint.h>

/* What the board's firmware hands the kernel, as the entry stub (boot_entry.S) stores it:
 * four words of 32 bits on either size of CPU. The two tables are of words as well, each
 * the address of a string in the kernel's cached view of RAM, in the first MiB. To the
 * rest of the kernel struct boot_info is an incomplete type. */
struct boot_info {
    uint32_t argument_count;
    uint32_t arguments;   /* the kernel's name first, then what it was given */
    uint32_t environment; /* names and values in turn, ended by a 0 */
    uint32_t ram;         /* bytes of RAM at physical address 0 */
};
extern struct boot_info mips_boot_info;

/* The value of variable `name` of the firmware's environment; 0 if it has none. */
const char *firmware_variable(const char *name);

/* How many bytes of RAM the board has at physical address 0, as the environment says it
 * ("memsize"); 0 if it does not. */
uint64_t firmware_ram_size(void);

#endif /* !_ARCH_MIPS_COMMON_FIRMWARE_H_ */
