#include "firmware.h"
#include "boot_arguments.h"
#include "memory_map.h"

/* In .data, not .bss: the entry stub fills it before kmain() clears .bss. */
struct boot_info mips_boot_info __attribute__((section(".data"))) = {0};

/* Everything the firmware left lies below the RAM the kernel hands out. An address outside
 * is taken for none, and a string is read no further than it may go. */
#define FIRMWARE_BASE   0x80000000U
#define FIRMWARE_STRING 256U  /* the most of one that is looked at */
#define FIRMWARE_WORDS  64U   /* and of a table */

static const void *firmware_memory(uint32_t address, uint32_t size) {
    uint32_t at = address - FIRMWARE_BASE;
    return at && at <= ARCH_RAM_BASE - size ? arch_phys_ptr(at) : 0;
}

/* The string that word `index` of the table at `table` points to; 0 if it names none. */
static const char *table_string(uint32_t table, uint32_t index) {
    if (table % sizeof(uint32_t)) return 0;
    const uint32_t *words = firmware_memory(table, FIRMWARE_WORDS * sizeof(uint32_t));
    return words && index < FIRMWARE_WORDS ? firmware_memory(words[index], FIRMWARE_STRING) : 0;
}

static uint32_t string_length(const char *string) {
    uint32_t length = 0;
    while (length < FIRMWARE_STRING && string[length]) length++;
    return length;
}

static bool same_string(const char *string, const char *wanted) {
    uint32_t i = 0;
    while (i < FIRMWARE_STRING && wanted[i] && string[i] == wanted[i]) i++;
    return i < FIRMWARE_STRING && string[i] == wanted[i];
}

const char *firmware_variable(const char *name) {
    const char *variable;
    for (uint32_t i = 0; (variable = table_string(mips_boot_info.environment, i)); i += 2)
        if (same_string(variable, name)) return table_string(mips_boot_info.environment, i + 1);
    return 0;
}

uint64_t firmware_ram_size(void) {
    const char *text = firmware_variable("memsize");
    uint64_t size = 0;
    if (!text) return 0;
    for (unsigned i = 0; text[i]; i++) {
        if (text[i] < '0' || text[i] > '9' || i >= 10) return 0;
        size = size * 10 + (unsigned)(text[i] - '0');
    }
    return size;
}

const char *machine_boot_arguments(uint32_t *len) {
    const char *line = mips_boot_info.argument_count > 1 ? table_string(mips_boot_info.arguments, 1) : 0;
    if (line) *len = string_length(line);
    return line;
}

/* The seed is a string of hexadecimal digits. It is made into bytes of the kernel's own
 * the first time it is asked for, and the string is wiped. */
#define SEED_SIZE 32U
uint8_t *machine_random_seed(uint32_t *len) {
    static uint8_t seed[SEED_SIZE];
    static bool asked, usable;
    if (!asked) {
        asked = true;
        char *text = (char *)(uintptr_t)firmware_variable("rngseed");
        usable = text && string_length(text) == 2 * SEED_SIZE;
        for (unsigned i = 0; usable && i < SEED_SIZE; i++) {
            int high = hex_digit(text[2 * i]), low = hex_digit(text[2 * i + 1]);
            usable = high >= 0 && low >= 0;
            seed[i] = (uint8_t)(high << 4 | low);
            text[2 * i] = text[2 * i + 1] = '0';
        }
    }
    *len = SEED_SIZE;
    return usable ? seed : 0;
}
