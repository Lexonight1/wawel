#include "block.h"
#include "boot_arguments.h"
#include "exo_config.h"

/* How this machine recognises the disk to boot from (ports/outbound/block.h). There is
 * no boot loader of ours to carry an identity: whoever starts the kernel names the
 * volume among its arguments, boot_vol=<32 hex digits>, and the disk whose identity
 * sector carries that ID is the boot disk.
 *
 * The identity sector is the disk's own, outside the filesystem, at the sector where a
 * PC's disk has the boot loader that carries its ID (tools/mkdisk_image.py writes it):
 * eight bytes of magic, then the sixteen of the ID. The kernel does not look at the
 * filesystem to choose its disk, here or on a PC: what is on it, and in which format,
 * is the business of the programs that mount it. */
#define IDENTITY_LBA    STAGE2_LBA
#define IDENTITY_ID_AT  8
static const uint8_t identity_magic[IDENTITY_ID_AT] = {'E', 'X', 'O', 'V', 'O', 'L', 'I', 'D'};

bool machine_boot_volume_id(uint8_t id[16]) {
    static const char key[] = "boot_vol=";
    enum { KEY = sizeof(key) - 1, DIGITS = 32 };
    uint32_t len = 0;
    const char *args = machine_boot_arguments(&len);
    if (!args) return false;

    /* The first argument that begins with the key, at the start or after a space. */
    for (uint32_t at = 0; at < len && len - at >= KEY + DIGITS; at++) {
        if (at > 0 && args[at - 1] != ' ') continue;
        uint32_t matched = 0;
        while (matched < KEY && args[at + matched] == key[matched]) matched++;
        if (matched < KEY) continue;

        const char *digits = args + at + KEY;
        uint32_t end = at + KEY + DIGITS;
        bool nonzero = false;
        for (unsigned i = 0; i < DIGITS / 2; i++) {
            int high = hex_digit(digits[2 * i]), low = hex_digit(digits[2 * i + 1]);
            if (high < 0 || low < 0) return false;
            id[i] = (uint8_t)(high << 4 | low);
            nonzero |= id[i] != 0;
        }
        /* Exactly 32 digits, and an ID of all zeroes is "none" in a superblock. */
        return nonzero && (end == len || args[end] == ' ' || args[end] == '\0');
    }
    return false;
}

bool arch_boot_identity_present(const struct boot_info *info) {
    (void)info; /* the arguments are reached through machine_boot_arguments() */
    uint8_t id[16];
    return machine_boot_volume_id(id);
}

/* A disk is the boot disk if it has an identity sector with the ID the kernel was told.
 * An ID of all zeroes is never asked for (machine_boot_volume_id()), so a sector that
 * names none matches nothing. */
enum boot_disk_verdict arch_boot_disk_check(const struct boot_info *info,
                                            const struct boot_disk *disk) {
    (void)info;
    uint8_t wanted[16];
    bool match = machine_boot_volume_id(wanted);
    if (!disk->read(disk, IDENTITY_LBA)) return BOOT_DISK_UNREADABLE;
    for (unsigned i = 0; i < sizeof(identity_magic); i++)
        if (disk->sector[i] != identity_magic[i]) match = false;
    for (unsigned i = 0; i < sizeof(wanted); i++)
        if (disk->sector[IDENTITY_ID_AT + i] != wanted[i]) match = false;
    return match ? BOOT_DISK_MATCH : BOOT_DISK_OTHER;
}
