"""Broken versions of how the MIPS board's firmware is read, and of the two files that make
the boot volume's name and the random numbers of what any machine was handed.

Run it: python3 tests/broken_versions.py tests/broken_versions/mips_firmware.py"""
TARGET = "test-mips-firmware"
FIRMWARE = 'adapters/arch/mips_common/firmware.c'
MAP = 'adapters/arch/mips_common/memory_map.c'
SEED = 'adapters/arch/arch_common/seed_entropy.c'
VOLUME = 'adapters/arch/arch_common/named_boot_volume.c'
DIGITS = 'adapters/arch/arch_common/include/boot_arguments.h'
BROKEN = [
    (FIRMWARE, 'an address beyond the first MiB is read', 'return at && at <= ARCH_RAM_BASE - size ? arch_phys_ptr(at) : 0;', '(void)size;\n    return at ? arch_phys_ptr(at) : 0;'),
    (FIRMWARE, 'what lies at the end of the first MiB is read past it', 'at <= ARCH_RAM_BASE - size', 'at <= ARCH_RAM_BASE - size + 4'),
    (FIRMWARE, 'the last place a string may lie is refused', 'at <= ARCH_RAM_BASE - size', 'at < ARCH_RAM_BASE - size'),
    (FIRMWARE, 'address 0 of RAM is taken for a table', 'return at && at <=', 'return at <='),
    (FIRMWARE, 'a table at an odd address is read', '    if (table % sizeof(uint32_t)) return 0;\n', ''),
    (FIRMWARE, 'a table without an end is read on', 'words && index < FIRMWARE_WORDS ?', 'words ?'),
    (FIRMWARE, 'a string without an end is measured on', 'while (length < FIRMWARE_STRING && string[length])', 'while (string[length])'),
    (FIRMWARE, 'a string that begins like the name passes for it', 'return i < FIRMWARE_STRING && string[i] == wanted[i];', 'return i < FIRMWARE_STRING && !wanted[i];'),
    (FIRMWARE, 'a value passes for a name', 'i += 2)', 'i++)'),
    (FIRMWARE, 'the name is returned for the value', 'return table_string(mips_boot_info.environment, i + 1);', 'return table_string(mips_boot_info.environment, i);'),
    (FIRMWARE, 'a size that is no number is believed as far as it is one', "if (text[i] < '0' || text[i] > '9' || i >= 10) return 0;", "if (text[i] < '0' || text[i] > '9') return size;"),
    (FIRMWARE, 'a size of any length is believed', " || i >= 10) return 0;", ') return 0;'),
    (FIRMWARE, "the kernel's name is taken for its arguments", 'table_string(mips_boot_info.arguments, 1)', 'table_string(mips_boot_info.arguments, 0)'),
    (FIRMWARE, 'arguments are read where none were given', 'mips_boot_info.argument_count > 1 ?', 'mips_boot_info.argument_count ?'),
    (FIRMWARE, 'a short seed is taken', 'usable = text && string_length(text) == 2 * SEED_SIZE;', 'usable = text;'),
    (FIRMWARE, 'a seed that is no number is taken', '            usable = high >= 0 && low >= 0;\n', ''),
    (FIRMWARE, 'the seed stays readable in the environment', "            text[2 * i] = text[2 * i + 1] = '0';\n", ''),
    (FIRMWARE, 'the seed is made anew at each look', '        asked = true;\n', ''),
    (FIRMWARE, 'the digits of the seed are swapped', 'seed[i] = (uint8_t)(high << 4 | low);', 'seed[i] = (uint8_t)(low << 4 | high);'),
    (FIRMWARE, 'there is always a seed', 'return usable ? seed : 0;', 'return seed;'),
    (MAP, "the kernel's image is given away", '            .usable = false,', '            .usable = true,'),
    (MAP, "the kernel's image has no length", '.len = (uint64_t)(_kernel_end - _kernel_start)', '.len = 0'),
    (MAP, 'the map has no end', '    default:\n        return false;', '    default:\n        return true;'),
    (SEED, 'a byte of the seed is given out twice', '        seed[taken + i] = 0;\n', ''),
    (SEED, 'the same eight bytes are given each time', '    taken += sizeof(*out);\n', ''),
    (SEED, 'a seed that is used up goes on giving', ' || taken > len - sizeof(*out)) return false;', ') return false;\n    taken %= len;'),
    (SEED, 'no seed is not noticed', 'if (!seed || len < sizeof(*out)', 'if (len < sizeof(*out)'),
    (VOLUME, 'the name is found in the middle of a word', "        if (at > 0 && args[at - 1] != ' ') continue;\n", ''),
    (VOLUME, 'a name with a digit too many is taken', "return nonzero && (end == len || args[end] == ' ' || args[end] == '\\0');", 'return nonzero && end <= len;'),
    (VOLUME, 'a volume of no name is taken', 'return nonzero && (', 'return ('),
    (VOLUME, 'something that is no digit is taken', '            if (high < 0 || low < 0) return false;\n', ''),
    (DIGITS, 'small letters are no digits', "    if (c >= 'a' && c <= 'f') return c - 'a' + 10;\n", ''),
    (DIGITS, 'g is a digit', "c <= 'f'", "c <= 'g'"),
]
