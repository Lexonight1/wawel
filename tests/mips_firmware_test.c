/* Host test of what the MIPS board's firmware hands the kernel: its tables of strings read
 * from a first MiB that is an array of this program, the kernel's arguments with the name
 * of the boot volume among them, the seed, and the memory map made of it. Then the same
 * with tables that are wrong in every way a pointer or a text can be. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define _ARCH_MIPS_COMMON_MEMORY_MAP_ARCH_H_
#include <stdint.h>
#define ARCH_RAM_BASE  0x00100000ULL
#define ARCH_RAM_LIMIT 0x10000000ULL
static uint8_t *low_memory; /* exactly the first MiB, so that a sanitizer sees a step beyond */
static inline void *arch_phys_ptr(uint64_t phys) {
    assert(phys < ARCH_RAM_BASE);
    return low_memory + phys;
}
extern uint8_t _kernel_start[], _kernel_end[];
static inline uint64_t arch_ptr_phys(const void *ptr) { return (uintptr_t)ptr; }

#include "../adapters/arch/mips_common/firmware.c"
#include "../adapters/arch/mips_common/memory_map.c"
#include "entropy.h"

#define TABLE 0x2000U /* where QEMU's stand-in for the firmware puts it */
#define KSEG0 0x80000000U
static uint32_t *words(void) { return (uint32_t *)(void *)(low_memory + TABLE); }

/* As that stand-in does: words first, a string of up to 256 bytes for each behind them. */
static void set(unsigned index, const char *string) {
    uint32_t at = TABLE + 64 + index * 256;
    strcpy((char *)low_memory + at, string);
    words()[index] = KSEG0 + at;
}

static const char id_text[] = "00112233445566778899aabbccddeeff";
static const uint8_t id_bytes[16] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
                                     0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
static const char seed_text[] = "0123456789abcdef1032547698badcfe112233445566778899aabbccddeeff00";

static void hand_over(void) {
    memset(low_memory, 0, ARCH_RAM_BASE);
    char line[80];
    snprintf(line, sizeof(line), "quiet boot_vol=%s x", id_text);
    const char *strings[] = {"kernel.elf", line, "memsize", "268435456", "ememsize", "536870912",
                             "modetty0", "38400n8r", "rngseed", seed_text};
    for (unsigned i = 0; i < sizeof(strings) / sizeof(strings[0]); i++) set(i, strings[i]);
    mips_boot_info = (struct boot_info){2, KSEG0 + TABLE, KSEG0 + TABLE + 8, 0x10000000};
}

static void test_environment(void) {
    hand_over();
    assert(!strcmp(firmware_variable("modetty0"), "38400n8r"));
    assert(firmware_ram_size() == 268435456);
    /* A name is the whole name, and a value is not one. */
    assert(!firmware_variable("mem") && !firmware_variable("memsize2") && !firmware_variable("38400n8r"));
    assert(!firmware_variable("") && !firmware_variable("kernel.elf"));
    /* Sizes that are no number. */
    const char *const bad[] = {"", "12a", "-5", "0x100", " 64", "99999999999"};
    for (unsigned i = 1; i < sizeof(bad) / sizeof(bad[0]); i++) {
        set(3, bad[i]);
        assert(firmware_ram_size() == 0);
    }
    set(3, "");
    assert(firmware_ram_size() == 0);
    set(3, "4294967296");
    assert(firmware_ram_size() == 4294967296ULL);
    words()[2] = 0; /* the table ends before it */
    assert(firmware_ram_size() == 0 && !firmware_variable("modetty0"));
}

static void test_arguments(void) {
    uint8_t id[16];
    uint32_t len = 0;
    hand_over();
    const char *line = machine_boot_arguments(&len);
    assert(line && len == strlen(line) && !memcmp(line, "quiet ", 6));
    assert(machine_boot_volume_id(id) && !memcmp(id, id_bytes, 16));
    const char *const wrong[] = {"", "boot_vol=", "boot_vol=0011", "xboot_vol=00112233445566778899aabbccddeeff",
                                 "boot_vol=00112233445566778899aabbccddeeff0", "boot_vol=00112233445566778899aabbccddeefg",
                                 "boot_vol=00000000000000000000000000000000"};
    for (unsigned i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
        set(1, wrong[i]);
        assert(!machine_boot_volume_id(id));
    }
    hand_over();
    mips_boot_info.argument_count = 1; /* the kernel's name alone */
    assert(!machine_boot_arguments(&len) && !machine_boot_volume_id(id));
    /* A line that never ends is read no further than a string may go. */
    hand_over();
    memset(low_memory + TABLE + 64 + 256, 'a', 4096);
    assert(machine_boot_arguments(&len) && len == 256);
}

/* Addresses that are no table and no string: nothing is read through any of them. */
static void test_bad_addresses(void) {
    uint32_t len = 0;
    const uint32_t bad[] = {0, 4, KSEG0, KSEG0 + TABLE + 2, KSEG0 + (uint32_t)ARCH_RAM_BASE,
                            KSEG0 + (uint32_t)ARCH_RAM_BASE - 4, 0xA0002000U, 0xFFFFFFFCU, 0x7FFFFFFCU};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        hand_over();
        mips_boot_info.environment = mips_boot_info.arguments = bad[i];
        assert(!firmware_variable("memsize") && !machine_boot_arguments(&len) && firmware_ram_size() == 0);
        if (bad[i] == KSEG0 + TABLE + 2) continue; /* a string may begin anywhere */
        hand_over();
        words()[3] = bad[i];
        assert(firmware_ram_size() == 0);
        words()[1] = bad[i];
        assert(!machine_boot_arguments(&len));
    }
    /* The last place either may lie, whole. */
    hand_over();
    words()[3] = KSEG0 + (uint32_t)ARCH_RAM_BASE - 256;
    memcpy(low_memory + ARCH_RAM_BASE - 256, "77", 3);
    assert(firmware_ram_size() == 77);
    words()[3] += 1; /* one byte on, its end could lie outside */
    assert(firmware_ram_size() == 0);
    words()[3] -= 1;
    memset(low_memory + ARCH_RAM_BASE - 256, 'b', 256); /* and runs to its very end */
    words()[2] = words()[3];
    assert(firmware_ram_size() == 0 && !firmware_variable("bb"));
    /* A table without an end. */
    hand_over();
    for (unsigned i = 0; i < 1000; i++) words()[i] = KSEG0 + 0x9000;
    strcpy((char *)low_memory + 0x9000, "same");
    assert(!firmware_variable("memsize"));
    /* What lies beyond the words that are looked at is not found; the last of them is. */
    uint32_t *environment = words() + 2;
    strcpy((char *)low_memory + 0x9100, "far");
    environment[62] = environment[64] = KSEG0 + 0x9100;
    assert(!strcmp(firmware_variable("far"), "same"));
    environment[62] = KSEG0 + 0x9000;
    assert(!firmware_variable("far"));
}

/* In a program of its own for each case, since the seed is taken once. */
static void test_seed(const char *kind) {
    uint64_t value;
    uint32_t len = 0;
    hand_over();
    if (!strcmp(kind, "none")) words()[8] = 0;
    if (!strcmp(kind, "short")) set(9, "0123456789abcdef");
    if (!strcmp(kind, "long")) low_memory[TABLE + 64 + 9 * 256 + 64] = '0';
    if (!strcmp(kind, "text")) low_memory[TABLE + 64 + 9 * 256 + 63] = 'x';
    if (strcmp(kind, "good")) {
        assert(!machine_random_seed(&len) && !arch_entropy_hardware(&value));
        hand_over(); /* a later look finds no more than the first */
        assert(!arch_entropy_hardware(&value));
        return;
    }
    const uint64_t expected[] = {0x0123456789ABCDEFULL, 0x1032547698BADCFEULL, 0x1122334455667788ULL,
                                 0x99AABBCCDDEEFF00ULL};
    for (unsigned i = 0; i < 4; i++) {
        assert(arch_entropy_hardware(&value) && value == expected[i]);
        /* The text is gone with the first look, and each byte once it has been given. */
        assert(strspn(firmware_variable("rngseed"), "0") == 64);
        const uint8_t *seed = machine_random_seed(&len);
        for (unsigned byte = 0; byte < 32; byte++) assert(len == 32 && (seed[byte] == 0) == (byte < 8 * (i + 1) || byte == 31));
    }
    assert(!arch_entropy_hardware(&value) && !arch_entropy_hardware(&value));
}

static void test_memory_map(void) {
    struct memory_region region;
    size_t cursor = 0;
    hand_over();
    assert(arch_memory_next(0, &cursor, &region) && region.usable && region.base == 0 && region.len == 268435456);
    assert(arch_memory_next(0, &cursor, &region) && !region.usable && region.base == 0x200000 && region.len == 0x15000);
    assert(!arch_memory_next(0, &cursor, &region) && !arch_memory_next(0, &cursor, &region));
}

int main(int argc, char **argv) {
    low_memory = aligned_alloc(4096, ARCH_RAM_BASE);
    assert(low_memory);
    if (argc > 1) {
        for (int i = 1; i < argc; i++) {
            char command[4200];
            if (argv[i][0] == '-') {
                test_seed(argv[i] + 1);
                free(low_memory);
                return 0;
            }
            snprintf(command, sizeof(command), "'%s' -%s", argv[0], argv[i]);
            if (system(command)) return 1;
        }
    }
    test_environment();
    test_arguments();
    test_bad_addresses();
    test_memory_map();
    free(low_memory);
    printf("MIPS firmware test passed\n");
    return 0;
}
