#include "memory_map.h"
#include "firmware.h"

extern uint8_t _kernel_start[], _kernel_end[];

/* The board's memory: RAM from physical address 0, as much as the firmware says, less the
 * kernel's image. What lies under ARCH_RAM_BASE or above ARCH_RAM_LIMIT the frame
 * allocator leaves alone by itself. */
bool arch_memory_next(const struct boot_info *info, size_t *cursor, struct memory_region *out) {
    (void)info; /* the firmware's words are reached through firmware.h */
    switch ((*cursor)++) {
    case 0:
        *out = (struct memory_region){.base = 0, .len = firmware_ram_size(), .usable = true};
        return true;
    case 1:
        *out = (struct memory_region){
            .base = arch_ptr_phys(_kernel_start),
            .len = (uint64_t)(_kernel_end - _kernel_start),
            .usable = false,
        };
        return true;
    default:
        return false;
    }
}
